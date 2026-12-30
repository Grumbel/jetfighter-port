/* SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */

/* A translator from x86 to 64-bit ARM, made from the one of Papyrus Legends. It
   translates a block at a time, up to a jump, and joins blocks whose jumps have a fixed
   target. The program's registers stay in registers of the processor. What it does not
   know is a call of the interpreter for one instruction.

   It counts the same cycles as the interpreter, so that a game runs the same way with
   both. Blocks begin where those of the interpreter do. When something ends one in the
   middle, the interpreter runs the rest.

   Flags are the most expensive part of an x86 processor. Most are never used, and a
   conditional jump usually follows the comparison, whose flags the processor still has
   then. Otherwise they go to the interpreter's variables. AF is lost at the end of a
   block unless an instruction of that block uses it: compilers and the games never
   expect that.

   Accesses go to 4 GB that are reserved for the memory. Those to the graphics memory and
   outside of all memory are signals, whose handler lets the interpreter do them. An
   instruction that had one is a call of the interpreter from then on. */

#ifdef JF2_JIT
#define _GNU_SOURCE

#include "jit.h"

#include <signal.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

enum {
    CODE_SIZE = 32 << 20,
    CODE_RESERVE = 1 << 19, /* More than the largest block. */
    MAX_BLOCKS = 1 << 16,
    MAX_INSTRUCTIONS = 512,
    BUCKETS = 1 << 14,
    TABLE_SIZE = 1 << 12, /* Targets of indirect jumps. */
    MAX_KEYS = 1 << 12, /* Real mode has one for each code segment. */
    KEY_BUCKETS = 1 << 10,
    MAX_WRITES = 64, /* Then a piece of memory is only interpreted. */
    MAX_STUBS = MAX_INSTRUCTIONS + 8,
    SLOW_SIZE = 1 << 16,
};

#define REACH (((size_t)1 << 32) + 65536) /* Of the addresses, as in platform.cpp. */
#define MAP_SIZE (REACH >> JIT_MAP_SHIFT)

/* Registers of the processor. 0 to 14 are free for each instruction, and
   those from 19 survive calls. */
enum { T0, T1, T2, T3, T4, T5, T6, T7, ADDRESS = 12, MAP = 15, CPU = 19, MEMORY, GUEST, LEFT = 29, LINK, ZERO };

enum { EQ, NE, HS, LO, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE, AL };

/* Sets of flags */
enum { C = 1, P = 2, A = 4, Z = 8, S = 16, O = 32, MOST = C | P | Z | S | O, ALL = MOST | A };

typedef struct {
    uint32_t address, end; /* Linear, empty if it is not valid any more. */
    uint32_t eip, key;
    uint32_t *code, *code_end, *gone;
    int next; /* In the bucket, or -1. */
} Block;

/* What a translation takes for granted about the segments. */
typedef struct {
    uint32_t code_base;
    unsigned zero; /* A bit for each data segment with base 0, in protected mode. */
    bool is_protected, small, small_stack;
    int next;
} Key;

typedef struct {
    uint64_t tag; /* Key and EIP. */
    const uint32_t *code;
} Target;

typedef struct Jit Jit;

struct Jit {
    uint32_t *code, *at, *limit;
    uint32_t *start; /* After the common parts. */
    uint32_t *(*enter)(Cpu *, const uint32_t *);
    uint32_t *leave, *interpret, *find, *expired, *written;

    Block blocks[MAX_BLOCKS];
    int block_count, buckets[BUCKETS];
    Target table[TABLE_SIZE];
    Key keys[MAX_KEYS];
    int key_count, key_buckets[KEY_BUCKETS];
    bool changed; /* Start over. */
    uint32_t epoch; /* Counts what was discarded. */
    int depth; /* The host runs one CPU while it answers an interrupt of another. */
    uint8_t *map, *writes;
    uint8_t slow[SLOW_SIZE]; /* By the low bits of the addresses of instructions. */

    uint32_t *places; /* The EIP for each word of the code. */

    uint8_t *memory;
    uint32_t size; /* The most that a CPU has. */
    int users;
    Jit *next;
};

/* One for each memory. */
static Jit *all;

/* A site that jit_run gets for a block at whose end no cycles are left. */
static uint32_t expired_site;

/* The CPU that a signal belongs to. */
static _Thread_local Cpu *current;
static struct sigaction previous_action;

/* Decoding */

typedef enum {
    OP_INTERPRET, OP_NOP,
    OP_ALU, OP_TEST, OP_MOV, OP_MOV_IMMEDIATE, OP_LEA, OP_XCHG, OP_MOVZX, OP_MOVSX,
    OP_INC, OP_DEC, OP_NOT, OP_NEG, OP_SHIFT, OP_RCL1, OP_DOUBLE_SHIFT,
    OP_IMUL, OP_WIDE_MUL, OP_DIV, OP_PUSH, OP_POP, OP_CWDE, OP_CDQ, OP_LEAVE,
    OP_SETCC, OP_BSWAP, OP_LODS, OP_STOS, OP_MOVS, OP_XLAT,
    OP_SET_DIRECTION, OP_SET_CARRY, OP_GET_SEGMENT, OP_SET_SEGMENT, OP_PUSH_SEGMENT,
    OP_POP_SEGMENT, OP_LOAD_FAR,
    /* The rest ends a block. */
    OP_JCC, OP_LOOP, OP_JECXZ, OP_JMP, OP_CALL, OP_RET, OP_JMP_INDIRECT, OP_CALL_INDIRECT,
} Op;

typedef enum { NONE, REGISTER, MEMORY_OPERAND, IMMEDIATE } Kind;

typedef struct {
    Kind kind;
    uint8_t reg;
} Operand;

typedef struct {
    Op op;
    uint32_t eip, next; /* EIP of this and the next instruction. */
    uint8_t bits;
    uint8_t function;   /* ALU operation, shift, condition and so on. */
    uint8_t source_bits;
    bool is_signed, by_cl, small; /* Addresses of 16 bits. */
    Operand to, from;
    /* The memory operand */
    int8_t base, index, segment;
    uint8_t scale;
    uint32_t displacement;
    uint32_t immediate;
    /* Flags */
    uint8_t reads, writes;
    uint8_t store;    /* Has to go to the variables. */
    bool keep_carry;  /* INC and DEC: there is a CF in the variables. */
    bool native;      /* Reads the flags of the processor. */
    bool set_native;  /* A later instruction does. */
    bool keeps_native;
    bool writes_memory; /* And looks at the code map. */
} Instruction;

typedef struct {
    const uint8_t *memory;
    uint32_t base, at;
} Reader;

static uint8_t next8(Reader *r) { return r->memory[r->base + r->at++]; }

static uint32_t next32(Reader *r)
{
    uint32_t value;
    memcpy(&value, r->memory + r->base + r->at, 4);
    r->at += 4;
    return value;
}

static uint32_t next_immediate(Reader *r, int bits)
{
    if (bits == 8)
        return next8(r);
    if (bits == 32)
        return next32(r);
    uint32_t low = next8(r);
    return low | (uint32_t)next8(r) << 8;
}

/* Flags that a condition needs. */
static uint8_t condition_flags(unsigned code)
{
    static const uint8_t flags[] = { O, C, Z, C | Z, S, P, S | O, S | O | Z };
    return flags[code >> 1 & 7];
}

/* The same for addresses of 16 bits. */
static unsigned decode_small(Reader *r, Instruction *i, uint8_t modrm)
{
    static const int8_t bases[] = { EBX, EBX, EBP, EBP, ESI, EDI, EBP, EBX };
    unsigned mod = modrm >> 6, rm = modrm & 7;
    int segment = DS;
    if (!mod && rm == 6) {
        i->base = -1;
        i->displacement = next_immediate(r, 16);
    } else {
        i->base = bases[rm];
        i->index = rm < 4 ? (rm & 1 ? EDI : ESI) : -1;
        if (i->base == EBP)
            segment = SS;
        if (mod == 1)
            i->displacement = (uint32_t)(int8_t)next8(r);
        else if (mod == 2)
            i->displacement = next_immediate(r, 16);
    }
    if (i->segment < 0)
        i->segment = (int8_t)segment;
    return modrm >> 3 & 7;
}

/* Reads ModRM and what belongs to it. Returns the register field. */
static unsigned decode_modrm(Reader *r, Instruction *i, Operand *place)
{
    uint8_t modrm = next8(r);
    unsigned mod = modrm >> 6, rm = modrm & 7;
    if (mod == 3) {
        *place = (Operand){ REGISTER, (uint8_t)rm };
        return modrm >> 3 & 7;
    }
    *place = (Operand){ MEMORY_OPERAND, 0 };
    if (i->small)
        return decode_small(r, i, modrm);
    i->base = (int8_t)rm;
    int segment = DS;
    if (rm == 4) {
        uint8_t sib = next8(r);
        i->base = sib & 7;
        i->index = sib >> 3 & 7;
        i->scale = sib >> 6;
        if (i->index == ESP)
            i->index = -1;
        if (i->base == ESP)
            segment = SS;
    }
    if (i->base == EBP) {
        if (mod)
            segment = SS;
        else
            i->base = -1;
    }
    if (i->segment < 0)
        i->segment = (int8_t)segment;
    if (mod == 1)
        i->displacement = (uint32_t)(int8_t)next8(r);
    else if (mod == 2 || i->base < 0)
        i->displacement = next32(r);
    return modrm >> 3 & 7;
}

static bool is_hooked(const Cpu *c, uint32_t address)
{
    if (!c->filter[address % FILTER_SIZE])
        return false;
    for (size_t i = 0; i < c->hook_count; ++i)
        if (c->hooks[i].address == address)
            return true;
    return false;
}

static void set_interpret(Instruction *i, unsigned opcode)
{
    /* The interrupts save the flags. */
    static const uint8_t with_a[] = { 0x27, 0x2f, 0x37, 0x3f, 0x9c, 0x9f, 0xcc, 0xcd, 0xce, 0xf1 };
    i->op = OP_INTERPRET;
    i->reads = MOST;
    i->writes = 0;
    i->writes_memory = false;
    for (size_t k = 0; k < sizeof with_a; ++k)
        if (opcode == with_a[k])
            i->reads = ALL;
}

/* Fills in what is known. The rest is for the interpreter, and then the
   length is not known and next is 0 if it cannot be. */
static void decode_known(Reader *r, Instruction *i, unsigned opcode, bool wide, const Key *key)
{
    const bool other = wide != key->small; /* Jumps of the other size. */
    int word = wide ? 16 : 32;
    int bits = opcode & 1 ? word : 8;
    i->bits = (uint8_t)bits;
    if (opcode < 0x40 && (opcode & 7) < 6) {
        i->op = OP_ALU;
        i->function = opcode >> 3 & 7;
        if ((opcode & 7) >= 4) {
            i->to = (Operand){ REGISTER, EAX };
            i->from.kind = IMMEDIATE;
            i->immediate = next_immediate(r, bits);
        } else {
            Operand place;
            Operand reg = { REGISTER, (uint8_t)decode_modrm(r, i, &place) };
            i->to = opcode & 2 ? reg : place;
            i->from = opcode & 2 ? place : reg;
        }
        return;
    }
    switch (opcode) {
    case 0x40 ... 0x4f:
        i->op = opcode < 0x48 ? OP_INC : OP_DEC;
        i->bits = (uint8_t)word;
        i->to = (Operand){ REGISTER, opcode & 7 };
        return;
    case 0x50 ... 0x57:
        i->op = OP_PUSH;
        i->bits = (uint8_t)word;
        i->from = (Operand){ REGISTER, opcode & 7 };
        return;
    case 0x58 ... 0x5f:
        i->op = OP_POP;
        i->bits = (uint8_t)word;
        i->to = (Operand){ REGISTER, opcode & 7 };
        return;
    case 0x68: case 0x6a:
        i->op = OP_PUSH;
        i->bits = (uint8_t)word;
        i->from.kind = IMMEDIATE;
        i->immediate = opcode == 0x68 ? next_immediate(r, word) : (uint32_t)(int8_t)next8(r);
        return;
    case 0x69: case 0x6b:
        i->op = OP_IMUL;
        i->bits = (uint8_t)word;
        i->to = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->from) };
        i->immediate = opcode == 0x69 ? next_immediate(r, word) : (uint32_t)(int8_t)next8(r);
        i->function = 1; /* Has an immediate. */
        return;
    case 0x2af:
        i->op = OP_IMUL;
        i->bits = (uint8_t)word;
        i->to = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->from) };
        return;
    case 0x70 ... 0x7f:
    case 0x280 ... 0x28f:
        if (other)
            break;
        i->op = OP_JCC;
        i->function = opcode & 15;
        i->immediate = opcode < 0x200 ? (uint32_t)(int8_t)next8(r) : next_immediate(r, word);
        i->immediate += r->at;
        if (wide)
            i->immediate &= 0xffff;
        return;
    case 0x80: case 0x81: case 0x82: case 0x83:
        i->op = OP_ALU;
        i->function = (uint8_t)decode_modrm(r, i, &i->to);
        i->from.kind = IMMEDIATE;
        i->immediate = opcode == 0x83 ? (uint32_t)(int8_t)next8(r) : next_immediate(r, bits);
        return;
    case 0x84: case 0x85:
        i->op = OP_TEST;
        i->from = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->to) };
        return;
    case 0x86: case 0x87:
        i->op = OP_XCHG;
        i->from = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->to) };
        return;
    case 0x88: case 0x89:
        i->op = OP_MOV;
        i->from = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->to) };
        return;
    case 0x8a: case 0x8b:
        i->op = OP_MOV;
        i->to = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->from) };
        return;
    case 0x8d:
        i->op = OP_LEA;
        i->to = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->from) };
        i->bits = (uint8_t)word;
        if (i->from.kind != MEMORY_OPERAND)
            break;
        return;
    case 0x90:
        i->op = OP_NOP;
        return;
    case 0x91 ... 0x97:
        i->op = OP_XCHG;
        i->bits = (uint8_t)word;
        i->to = (Operand){ REGISTER, opcode & 7 };
        i->from = (Operand){ REGISTER, EAX };
        return;
    case 0x98:
        i->op = OP_CWDE;
        i->bits = (uint8_t)word;
        return;
    case 0x99:
        i->op = OP_CDQ;
        i->bits = (uint8_t)word;
        return;
    case 0xa0 ... 0xa3: {
        Operand place = { MEMORY_OPERAND, 0 }, eax = { REGISTER, EAX };
        i->op = OP_MOV;
        i->displacement = next_immediate(r, i->small ? 16 : 32);
        i->to = opcode & 2 ? place : eax;
        i->from = opcode & 2 ? eax : place;
        if (i->segment < 0)
            i->segment = DS;
        return;
    }
    case 0xa4: case 0xa5: i->op = OP_MOVS; return;
    case 0xaa: case 0xab: i->op = OP_STOS; return;
    case 0xac: case 0xad: i->op = OP_LODS; return;
    case 0xa8: case 0xa9:
        i->op = OP_TEST;
        i->to = (Operand){ REGISTER, EAX };
        i->from.kind = IMMEDIATE;
        i->immediate = next_immediate(r, bits);
        return;
    case 0xb0 ... 0xbf:
        i->op = OP_MOV_IMMEDIATE;
        i->bits = bits = opcode < 0xb8 ? 8 : (uint8_t)word;
        i->to = (Operand){ REGISTER, opcode & 7 };
        i->immediate = next_immediate(r, bits);
        return;
    case 0xc6: case 0xc7:
        i->op = OP_MOV_IMMEDIATE;
        decode_modrm(r, i, &i->to);
        i->immediate = next_immediate(r, bits);
        return;
    case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xd2: case 0xd3: {
        i->op = OP_SHIFT;
        i->function = (uint8_t)decode_modrm(r, i, &i->to);
        i->by_cl = opcode >= 0xd2;
        i->immediate = (opcode < 0xd0 ? next8(r) : 1) & 31;
        unsigned count = i->immediate;
        if ((i->function == 2 || i->function == 3) && !i->by_cl && count == 1) {
            i->op = OP_RCL1;
            return;
        }
        if (i->by_cl ? (i->function & 4) == 0 : count == 0 || count >= (unsigned)bits)
            break;
        if (i->function == 2 || i->function == 3)
            break;
        return;
    }
    case 0x2a4: case 0x2a5: case 0x2ac: case 0x2ad:
        if (wide)
            break;
        i->op = OP_DOUBLE_SHIFT;
        i->bits = 32;
        i->from = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->to) };
        i->function = opcode >= 0x2a8; /* Right. */
        i->by_cl = opcode & 1;
        if (!i->by_cl) {
            i->immediate = next8(r) & 31;
            if (!i->immediate)
                break;
        }
        return;
    case 0xf6: case 0xf7: {
        unsigned function = decode_modrm(r, i, &i->to);
        if (function < 2) {
            i->op = OP_TEST;
            i->from.kind = IMMEDIATE;
            i->immediate = next_immediate(r, bits);
        } else if (function < 4) {
            i->op = function == 2 ? OP_NOT : OP_NEG;
        } else if (bits != 8 || function < 6) {
            i->op = function < 6 ? OP_WIDE_MUL : OP_DIV;
            i->is_signed = function & 1;
        } else {
            break;
        }
        return;
    }
    case 0xfe: case 0xff: {
        unsigned function = decode_modrm(r, i, &i->to);
        if (function < 2) {
            i->op = function ? OP_DEC : OP_INC;
            return;
        }
        if (bits == 8 || (other && function < 6))
            break;
        i->from = i->to;
        i->to.kind = NONE;
        if (function == 2)
            i->op = OP_CALL_INDIRECT;
        else if (function == 4)
            i->op = OP_JMP_INDIRECT;
        else if (function == 6)
            i->op = OP_PUSH;
        else
            break;
        return;
    }
    case 0xc2: case 0xc3:
        if (other)
            break;
        i->bits = (uint8_t)word;
        i->op = OP_RET;
        i->immediate = opcode == 0xc2 ? next_immediate(r, 16) : 0;
        return;
    case 0xc9:
        i->bits = (uint8_t)word;
        i->op = OP_LEAVE;
        return;
    case 0xe2: case 0xe3:
        if (other)
            break;
        i->op = opcode == 0xe2 ? OP_LOOP : OP_JECXZ;
        i->immediate = (uint32_t)(int8_t)next8(r);
        i->immediate += r->at;
        if (wide)
            i->immediate &= 0xffff;
        return;
    case 0xe8: case 0xe9: case 0xeb:
        if (other)
            break;
        i->bits = (uint8_t)word;
        i->op = opcode == 0xe8 ? OP_CALL : OP_JMP;
        i->immediate = opcode == 0xeb ? (uint32_t)(int8_t)next8(r) : next_immediate(r, word);
        i->immediate += r->at;
        if (wide)
            i->immediate &= 0xffff;
        return;
    case 0x290 ... 0x29f:
        i->op = OP_SETCC;
        i->bits = 8;
        i->function = opcode & 15;
        decode_modrm(r, i, &i->to);
        return;
    case 0x2b6: case 0x2b7: case 0x2be: case 0x2bf:
        i->op = opcode < 0x2b8 ? OP_MOVZX : OP_MOVSX;
        i->source_bits = opcode & 1 ? 16 : 8;
        i->bits = (uint8_t)word;
        i->to = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->from) };
        return;
    case 0x2c8 ... 0x2cf:
        if (wide)
            break;
        i->op = OP_BSWAP;
        i->to = (Operand){ REGISTER, opcode & 7 };
        return;
    case 0xd7:
        i->op = OP_XLAT;
        if (i->segment < 0)
            i->segment = DS;
        return;
    case 0xf8: case 0xf9:
        i->op = OP_SET_CARRY;
        i->function = opcode & 1;
        return;
    case 0xfc: case 0xfd:
        i->op = OP_SET_DIRECTION;
        i->function = opcode & 1;
        return;
    case 0x8c:
        i->op = OP_GET_SEGMENT;
        i->function = (uint8_t)decode_modrm(r, i, &i->to);
        i->bits = i->to.kind == REGISTER ? (uint8_t)word : 16;
        if (i->function > GS)
            break;
        return;
    case 0x06: case 0x0e: case 0x16: case 0x1e: case 0x2a0: case 0x2a8:
        i->op = OP_PUSH_SEGMENT;
        i->bits = (uint8_t)word;
        i->function = opcode == 0x2a0 ? FS : opcode == 0x2a8 ? GS : opcode >> 3;
        return;
    /* These have to look at descriptors in protected mode. */
    case 0x8e:
        if (key->is_protected)
            break;
        i->op = OP_SET_SEGMENT;
        i->bits = 16;
        i->function = (uint8_t)decode_modrm(r, i, &i->from);
        if (i->function > GS || i->function == CS)
            break;
        return;
    case 0x07: case 0x17: case 0x1f: case 0x2a1: case 0x2a9:
        if (key->is_protected)
            break;
        i->op = OP_POP_SEGMENT;
        i->bits = (uint8_t)word;
        i->function = opcode == 0x2a1 ? FS : opcode == 0x2a9 ? GS : opcode >> 3;
        return;
    case 0xc4: case 0xc5:
        if (key->is_protected)
            break;
        i->op = OP_LOAD_FAR;
        i->bits = (uint8_t)word;
        i->function = opcode == 0xc4 ? ES : DS;
        i->to = (Operand){ REGISTER, (uint8_t)decode_modrm(r, i, &i->from) };
        if (i->from.kind != MEMORY_OPERAND)
            break;
        return;
    }
    i->op = OP_INTERPRET;
}

/* Lengths of what the interpreter runs, which has to go on after it. */
static uint32_t interpreted_length(Reader r, unsigned opcode, bool wide, bool small)
{
    static const uint8_t with_modrm[] = {
        0x62, 0x63, 0x8c, 0x8e, 0x8f, 0xc4, 0xc5, 0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xdd, 0xde, 0xdf,
        0xd0, 0xd1, 0xd2, 0xd3, 0x8d, 0xfe, 0xff,
    };
    static const uint8_t alone[] = {
        0x06, 0x07, 0x0e, 0x16, 0x17, 0x1e, 0x1f, 0x27, 0x2f, 0x37, 0x3f, 0x60, 0x61, 0x6c, 0x6d, 0x6e,
        0x6f, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f, 0xa4, 0xa5, 0xa6, 0xa7, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf,
        0xc9, 0xd6, 0xd7, 0xec, 0xed, 0xee, 0xef, 0xf5, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd,
    };
    Instruction unused = { .segment = -1, .small = small };
    Operand place;
    int word = wide ? 16 : 32;
    if (opcode < 0x40 && (opcode & 7) < 6) {
        if ((opcode & 7) >= 4)
            return r.at + (opcode & 1 ? (uint32_t)word / 8 : 1);
        decode_modrm(&r, &unused, &place);
        return r.at;
    }
    if ((opcode >= 0x50 && opcode < 0x60) || opcode == 0x2a0 || opcode == 0x2a1 || opcode == 0x2a8 ||
        opcode == 0x2a9)
        return r.at;
    for (size_t i = 0; i < sizeof alone; ++i)
        if (opcode == alone[i])
            return r.at;
    for (size_t i = 0; i < sizeof with_modrm; ++i)
        if (opcode == with_modrm[i]) {
            decode_modrm(&r, &unused, &place);
            return r.at;
        }
    switch (opcode) {
    case 0xa0 ... 0xa3: return r.at + (small ? 2 : 4);
    case 0x68: return r.at + (uint32_t)word / 8;
    case 0x6a: case 0xd4: case 0xd5: case 0xe4: case 0xe5: case 0xe6: case 0xe7: return r.at + 1;
    case 0xc8: return r.at + 3;
    case 0x69: case 0x81: case 0xc7:
        decode_modrm(&r, &unused, &place);
        return r.at + (uint32_t)word / 8;
    case 0x80: case 0x83: case 0xc6: case 0x6b: case 0xc0: case 0xc1: case 0x2a4: case 0x2ac: case 0x2ba:
        decode_modrm(&r, &unused, &place);
        return r.at + 1;
    case 0xf6: case 0xf7: {
        unsigned function = decode_modrm(&r, &unused, &place);
        return function >= 2 ? r.at : r.at + (opcode == 0xf6 ? 1 : (uint32_t)word / 8);
    }
    case 0x240 ... 0x24f:
    case 0x2a3: case 0x2a5: case 0x2ab: case 0x2ad: case 0x2af: case 0x2b0: case 0x2b1: case 0x2b2:
    case 0x2b3: case 0x2b4: case 0x2b5: case 0x2bb: case 0x2bc: case 0x2bd: case 0x2c0: case 0x2c1:
    case 0x202: case 0x203: case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89:
    case 0x8a: case 0x8b: case 0x2b6: case 0x2b7: case 0x2be: case 0x2bf: case 0x290 ... 0x29f:
        decode_modrm(&r, &unused, &place);
        return r.at;
    }
    return 0;
}

static bool ends_block(const Instruction *i)
{
    return i->op >= OP_JCC || (i->op == OP_INTERPRET && !i->next);
}

static bool is_slow(const Cpu *c, uint32_t address)
{
    return c->jit->slow[address % SLOW_SIZE];
}

static void decode(const Cpu *c, const Key *key, uint32_t eip, Instruction *i)
{
    const uint32_t base = key->code_base;
    Reader r = { c->memory, base, eip };
    bool wide = key->small, small = key->small, repeat = false;
    unsigned opcode;
    *i = (Instruction){ .eip = eip, .base = -1, .index = -1, .segment = -1 };
    for (;;) {
        opcode = next8(&r);
        if (opcode == 0x66)
            wide = !key->small;
        else if (opcode == 0x67)
            small = !key->small;
        else if (opcode == 0xf2 || opcode == 0xf3)
            repeat = true;
        else if (opcode == 0x26 || opcode == 0x2e || opcode == 0x36 || opcode == 0x3e)
            i->segment = opcode >> 3 & 3;
        else if (opcode == 0x64 || opcode == 0x65)
            i->segment = opcode == 0x64 ? FS : GS;
        else
            break;
        if (r.at - eip > 8)
            break;
    }
    if (opcode == 0x0f)
        opcode = 0x200 | next8(&r);
    i->small = small;
    Reader after = r;
    if (!repeat && !is_hooked(c, base + eip) && !is_slow(c, base + eip))
        decode_known(&r, i, opcode, wide, key);
    i->next = r.at;
    if (i->op == OP_INTERPRET) {
        set_interpret(i, opcode);
        i->next = interpreted_length(after, opcode, wide, small);
        /* A hook may stop before any instruction. The next look decodes it. */
        return;
    }

    /* The flags */
    unsigned f = i->function;
    i->keeps_native = true;
    switch (i->op) {
    case OP_ALU:
        i->writes = ALL;
        i->reads = f == 2 || f == 3 ? C : 0;
        i->keeps_native = false;
        break;
    case OP_TEST: case OP_NEG: case OP_IMUL: case OP_WIDE_MUL:
        i->writes = ALL;
        i->keeps_native = false;
        break;
    case OP_INC: case OP_DEC:
        i->writes = ALL & ~C;
        i->keeps_native = false;
        break;
    case OP_SHIFT:
        i->keeps_native = false;
        i->writes = i->by_cl ? 0 : f < 2 ? C | O : ALL;
        break;
    case OP_RCL1:
        i->reads = C;
        i->writes = C | O;
        i->keeps_native = false;
        break;
    case OP_DOUBLE_SHIFT:
        i->keeps_native = false;
        i->writes = i->by_cl ? 0 : ALL;
        break;
    case OP_JCC: case OP_SETCC:
        i->reads = condition_flags(f);
        break;
    case OP_SET_CARRY:
        i->reads = O;
        i->writes = C;
        i->keeps_native = false;
        break;
    case OP_DIV: case OP_LODS: case OP_STOS: case OP_MOVS:
        i->keeps_native = false;
        break;
    default:
        break;
    }
    bool on_stack = i->to.kind == MEMORY_OPERAND && i->base == ESP && i->segment == SS && !i->small;
    i->writes_memory = i->op == OP_STOS || i->op == OP_MOVS ||
                       (i->to.kind == MEMORY_OPERAND && !on_stack && i->op != OP_TEST &&
                        i->op != OP_WIDE_MUL && i->op != OP_DIV && !(i->op == OP_ALU && f == 7));
}

/* Whether instructions may be read there. */
static bool is_code(const Cpu *c, uint32_t address)
{
    return address < c->size - 64 && address - (c->hole - 64) >= c->hole_size + 64;
}

/* Which flags may be used from an address on. */
static uint8_t flags_used(const Cpu *c, const Key *key, uint32_t eip, int depth)
{
    uint8_t open = MOST, used = 0;
    for (int count = 0; count < 12 && open; ++count) {
        Instruction i;
        if (!is_code(c, key->code_base + eip))
            break;
        decode(c, key, eip, &i);
        if (i.op == OP_INTERPRET)
            break;
        used |= open & i.reads;
        open &= (uint8_t)~i.writes;
        if (!open)
            return used;
        switch (i.op) {
        case OP_JCC: case OP_LOOP: case OP_JECXZ:
            if (!depth)
                return used | open;
            return used | (open & (flags_used(c, key, i.next, depth - 1) |
                                   flags_used(c, key, i.immediate, depth - 1)));
        case OP_JMP: case OP_CALL:
            eip = i.immediate;
            break;
        case OP_RET: case OP_JMP_INDIRECT: case OP_CALL_INDIRECT:
            return used | open;
        default:
            eip = i.next;
        }
    }
    return used | open;
}

/* What the flags of the processor hold. */
typedef enum { NATIVE_NONE, NATIVE_ADD, NATIVE_SUB, NATIVE_LOGIC, NATIVE_STEP } Native;

static Native native_kind(const Instruction *i)
{
    switch (i->op) {
    case OP_ALU:
        if ((i->function == 2 || i->function == 3) && i->bits != 32)
            return NATIVE_NONE; /* Z is not right. */
        return i->function == 0 || i->function == 2 ? NATIVE_ADD
               : i->function == 1 || i->function == 4 || i->function == 6 ? NATIVE_LOGIC : NATIVE_SUB;
    case OP_TEST: return NATIVE_LOGIC;
    case OP_NEG: return NATIVE_SUB;
    case OP_INC: case OP_DEC: return NATIVE_STEP;
    default: return NATIVE_NONE;
    }
}

/* The processor's condition for one of x86, or AL if it has none. */
static unsigned native_condition(Native kind, unsigned code)
{
    static const uint8_t conditions[][8] = {
        [NATIVE_NONE] = { AL, AL, AL, AL, AL, AL, AL, AL },
        [NATIVE_ADD] = { VS, HS, EQ, AL, MI, AL, LT, LE },
        [NATIVE_SUB] = { VS, LO, EQ, LS, MI, AL, LT, LE },
        [NATIVE_LOGIC] = { AL, AL, EQ, EQ, MI, AL, MI, LE },
        [NATIVE_STEP] = { VS, AL, EQ, AL, MI, AL, LT, LE },
    };
    unsigned condition = conditions[kind][code >> 1 & 7];
    return condition == AL ? AL : condition ^ (code & 1);
}

/* Decides for each instruction where its flags have to go. */
static void plan_flags(Instruction *list, int count, uint8_t used_after)
{
    int producer = -1;
    for (int k = 0; k < count; ++k) {
        Instruction *i = &list[k];
        if (producer >= 0 && i->reads && i->op != OP_INTERPRET) {
            Native kind = native_kind(&list[producer]);
            if (i->op == OP_ALU)
                i->native = kind == (i->function == 2 ? NATIVE_ADD : NATIVE_SUB);
            else if (i->op == OP_JCC || i->op == OP_SETCC)
                i->native = native_condition(kind, i->function) != AL;
            if (i->native)
                list[producer].set_native = true;
            else
                producer = -1; /* Looking at the variables takes a comparison. */
        }
        if (native_kind(i) != NATIVE_NONE)
            producer = k;
        else if (!i->keeps_native)
            producer = -1;
    }
    uint8_t live = used_after, stored = used_after;
    for (int k = count - 1; k >= 0; --k) {
        Instruction *i = &list[k];
        if (i->writes_memory) /* It may leave the block. */
            stored |= live & MOST;
        i->store = stored & i->writes;
        i->keep_carry = stored & C;
        live = (uint8_t)((live & ~i->writes) | i->reads);
        stored = (uint8_t)((stored & ~i->writes) | (i->native ? 0 : i->reads));
        /* The interpreter does shifts that may leave the flags alone. */
        if ((i->op == OP_SHIFT && i->by_cl && live) ||
            (i->op == OP_DOUBLE_SHIFT && i->by_cl && live)) {
            set_interpret(i, 0);
            live = stored = MOST;
        }
    }
}

/* Emitting */

/* What is after the block: a jump to another, a look at changed code, no cycles left,
   or the end of a translation in the middle of a block. */
typedef enum { STUB_LINK, STUB_WRITTEN, STUB_EXPIRED } StubKind;

typedef struct {
    uint32_t *site;
    StubKind kind;
    uint32_t eip;
} Stub;

typedef struct {
    Cpu *c;
    Jit *j;
    const Key *key;
    Stub stubs[MAX_STUBS];
    int stub_count;
    uint32_t eip; /* Of the block. */
} Emitter;

static void emit(Jit *j, uint32_t word) { *j->at++ = word; }

/* Register operands: rd, rn and rm. The bases of the instructions are for 32
   bits, and WIDE makes them 64. */
#define WIDE 0x80000000u
#define LSR_OPERAND (1u << 22) /* Shifts the last operand right instead. */
#define G(index) ((unsigned)GUEST + (index))
enum {
    ADD = 0x0b000000, ADDS = 0x2b000000, SUB = 0x4b000000, SUBS = 0x6b000000,
    AND = 0x0a000000, ORR = 0x2a000000, EOR = 0x4a000000, ANDS = 0x6a000000, ORN = 0x2a200000,
    ADCS = 0x3a000000, SBCS = 0x7a000000,
    LSLV = 0x1ac02000, LSRV = 0x1ac02400, ASRV = 0x1ac02800, RORV = 0x1ac02c00,
    UDIV = 0x1ac00800, SDIV = 0x1ac00c00,
    LDR = 0xb8604800, LDRH = 0x78604800, LDRB = 0x38604800, LDRSH = 0x78e04800, LDRSB = 0x38e04800,
    STR = 0xb8204800, STRH = 0x78204800, STRB = 0x38204800,
};

static void op3(Jit *j, uint32_t base, unsigned rd, unsigned rn, unsigned rm)
{
    emit(j, base | rm << 16 | rn << 5 | rd);
}

/* The last operand is shifted left. */
static void op3_shifted(Jit *j, uint32_t base, unsigned rd, unsigned rn, unsigned rm, unsigned shift)
{
    emit(j, base | rm << 16 | shift << 10 | rn << 5 | rd);
}

static void move(Jit *j, unsigned rd, unsigned rm)
{
    if (rd != rm)
        op3(j, ORR, rd, ZERO, rm);
}

static void move_immediate(Jit *j, unsigned rd, uint32_t value)
{
    if (value >> 16 == 0xffff) {
        emit(j, 0x12800000 | (~value & 0xffff) << 5 | rd);
    } else if (value && !(value & 0xffff)) {
        emit(j, 0x52a00000 | value >> 16 << 5 | rd);
    } else {
        emit(j, 0x52800000 | (value & 0xffff) << 5 | rd);
        if (value >> 16)
            emit(j, 0x72a00000 | value >> 16 << 5 | rd);
    }
}

static void move_pointer(Jit *j, unsigned rd, uintptr_t value)
{
    emit(j, 0xd2800000 | (uint32_t)(value & 0xffff) << 5 | rd);
    for (unsigned i = 1; i < 4; ++i)
        emit(j, 0xf2800000 | i << 21 | (uint32_t)(value >> 16 * i & 0xffff) << 5 | rd);
}

/* ADD, ADDS, SUB or SUBS with a constant. Leaves the same flags as with a
   register. Uses the scratch register if it does not fit. */
static void add_immediate(Jit *j, uint32_t base, unsigned rd, unsigned rn, uint32_t value, unsigned scratch)
{
    /* The opposite of a negative number. */
    if (value > 0xffffff && -value <= 0xffffff && (-value < 4096 || !(-value & 0xfff))) {
        base ^= ADD ^ SUB;
        value = -value;
    }
    uint32_t form = base - ADD + 0x11000000;
    /* Register 31 is the stack pointer in some of these. */
    if (rn != ZERO && value < 4096) {
        emit(j, form | value << 10 | rn << 5 | rd);
    } else if (rn != ZERO && value <= 0xffffff && !(value & 0xfff)) {
        emit(j, form | 1 << 22 | value >> 12 << 10 | rn << 5 | rd);
    } else {
        move_immediate(j, scratch, value);
        op3(j, base, rd, rn, scratch);
    }
}

/* A rotated run of ones, repeated. */
static bool encode_mask(uint32_t value, uint32_t *fields)
{
    if (!value || value == UINT32_MAX)
        return false;
    for (unsigned size = 2; size <= 32; size *= 2) {
        uint32_t ones = size == 32 ? UINT32_MAX : (1u << size) - 1, part = value & ones;
        bool repeats = true;
        for (unsigned at = size; at < 32; at += size)
            repeats = repeats && (value >> at & ones) == part;
        if (!repeats)
            continue;
        unsigned count = (unsigned)__builtin_popcount(part);
        for (unsigned turn = 0; turn < size; ++turn) {
            uint32_t run = (1u << count) - 1;
            uint32_t turned = turn ? (run >> turn | run << (size - turn)) & ones : run;
            if (turned == part) {
                *fields = turn << 16 | ((~(2 * size - 1) & 0x3f) | (count - 1)) << 10;
                return true;
            }
        }
        return false;
    }
    return false;
}

/* AND, ORR, EOR or ANDS with a constant */
static void logic_immediate(Jit *j, uint32_t base, unsigned rd, unsigned rn, uint32_t value, unsigned scratch)
{
    uint32_t fields;
    if (encode_mask(value, &fields)) {
        emit(j, base - AND + 0x12000000 + fields + (rn << 5 | rd));
    } else {
        move_immediate(j, scratch, value);
        op3(j, base, rd, rn, scratch);
    }
}

static void shift_left(Jit *j, unsigned rd, unsigned rn, unsigned count)
{
    emit(j, 0x53000000 | ((32 - count) & 31) << 16 | (31 - count) << 10 | rn << 5 | rd);
}

static void shift_right(Jit *j, unsigned rd, unsigned rn, unsigned count)
{
    emit(j, 0x53000000 | count << 16 | 31 << 10 | rn << 5 | rd);
}

static void shift_right_signed(Jit *j, unsigned rd, unsigned rn, unsigned count)
{
    emit(j, 0x13000000 | count << 16 | 31 << 10 | rn << 5 | rd);
}

/* rn above rm, shifted right */
static void extract(Jit *j, unsigned rd, unsigned rn, unsigned rm, unsigned count)
{
    emit(j, 0x13800000 | rm << 16 | count << 10 | rn << 5 | rd);
}

static void bits_unsigned(Jit *j, unsigned rd, unsigned rn, unsigned from, unsigned width)
{
    emit(j, 0x53000000 | from << 16 | (from + width - 1) << 10 | rn << 5 | rd);
}

static void bits_signed(Jit *j, unsigned rd, unsigned rn, unsigned from, unsigned width)
{
    emit(j, 0x13000000 | from << 16 | (from + width - 1) << 10 | rn << 5 | rd);
}

/* Replaces bits of rd with the lowest of rn. */
static void bits_insert(Jit *j, unsigned rd, unsigned rn, unsigned to, unsigned width)
{
    emit(j, 0x33000000 | ((32 - to) & 31) << 16 | (width - 1) << 10 | rn << 5 | rd);
}

static void set_if(Jit *j, unsigned rd, unsigned condition)
{
    emit(j, 0x1a800400 | (unsigned)ZERO << 16 | (condition ^ 1) << 12 | (unsigned)ZERO << 5 | rd);
}

/* Variables of the CPU */
static void load_variable(Jit *j, unsigned rt, size_t offset)
{
    emit(j, 0xb9400000 | (uint32_t)offset / 4 << 10 | (unsigned)CPU << 5 | rt);
}

static void store_variable(Jit *j, unsigned rt, size_t offset)
{
    emit(j, 0xb9000000 | (uint32_t)offset / 4 << 10 | (unsigned)CPU << 5 | rt);
}

static void load_pointer(Jit *j, unsigned rt, size_t offset)
{
    emit(j, 0xf9400000 | (uint32_t)offset / 8 << 10 | (unsigned)CPU << 5 | rt);
}

static void load_half(Jit *j, unsigned rt, size_t offset)
{
    emit(j, 0x79400000 | (uint32_t)offset / 2 << 10 | (unsigned)CPU << 5 | rt);
}

static void store_half(Jit *j, unsigned rt, size_t offset)
{
    emit(j, 0x79000000 | (uint32_t)offset / 2 << 10 | (unsigned)CPU << 5 | rt);
}

static void store_long(Jit *j, unsigned rt, size_t offset)
{
    emit(j, 0xf9000000 | (uint32_t)offset / 8 << 10 | (unsigned)CPU << 5 | rt);
}

static void store_pair(Jit *j, unsigned first, unsigned second, size_t offset)
{
    emit(j, 0x29000000 | (uint32_t)offset / 4 << 15 | second << 10 | (unsigned)CPU << 5 | first);
}

static void load_pair(Jit *j, unsigned first, unsigned second, size_t offset)
{
    emit(j, 0x29400000 | (uint32_t)offset / 4 << 15 | second << 10 | (unsigned)CPU << 5 | first);
}

static void put_branch(uint32_t *site, const uint32_t *target)
{
    *site = 0x14000000 | ((uint32_t)(target - site) & 0x3ffffff);
}

static void branch(Jit *j, const uint32_t *target)
{
    put_branch(j->at++, target);
}

static void call(Jit *j, const uint32_t *target)
{
    put_branch(j->at, target);
    *j->at++ |= 0x80000000;
}

/* The distance of B.cond, CBZ and CBNZ, filled in later. */
static void land(uint32_t *site, const uint32_t *target)
{
    *site |= ((uint32_t)(target - site) & 0x7ffff) << 5;
}

static uint32_t *branch_if(Jit *j, unsigned condition)
{
    emit(j, 0x54000000 | condition);
    return j->at - 1;
}

static uint32_t *branch_if_zero(Jit *j, unsigned rt, bool zero)
{
    emit(j, (zero ? 0x34000000 : 0x35000000) | rt);
    return j->at - 1;
}

/* Whether there are no cycles left: LEFT is negative. */
static uint32_t *branch_if_expired(Jit *j)
{
    emit(j, 0xb7f80000 | LEFT); /* tbnz x29,63 */
    return j->at - 1;
}

/* Its distance is shorter. */
static void land_near(uint32_t *site, const uint32_t *target)
{
    *site |= ((uint32_t)(target - site) & 0x3fff) << 5;
}

/* Operands */

/* Adds the base of a segment. Returns the register with the sum. */
static unsigned add_segment(Emitter *e, unsigned reg, int segment)
{
    if (segment == CS) {
        if (!e->key->code_base)
            return reg;
        move_immediate(e->j, T6, e->key->code_base);
    } else {
        if (e->key->zero >> segment & 1)
            return reg;
        load_variable(e->j, T6, offsetof(Cpu, base) + 4 * (size_t)segment);
    }
    op3(e->j, ADD, ADDRESS, reg, T6);
    return ADDRESS;
}

/* Calculates the address without its segment. */
static unsigned effective(Emitter *e, const Instruction *i, unsigned to)
{
    Jit *j = e->j;
    if (i->base < 0 && i->index < 0) {
        move_immediate(j, to, i->small ? i->displacement & 0xffff : i->displacement);
        return to;
    }
    unsigned at;
    if (i->small) {
        at = G((unsigned)i->base);
        if (i->index >= 0) {
            op3(j, ADD, to, at, G((unsigned)i->index));
            at = to;
        }
        if (i->displacement) {
            add_immediate(j, ADD, to, at, (uint32_t)(int16_t)i->displacement, T6);
            at = to;
        }
        bits_unsigned(j, to, at, 0, 16);
        return to;
    }
    if (i->index < 0) {
        at = G((unsigned)i->base);
    } else {
        if (i->base >= 0)
            op3_shifted(j, ADD, to, G((unsigned)i->base), G((unsigned)i->index), i->scale);
        else if (i->scale)
            shift_left(j, to, G((unsigned)i->index), i->scale);
        at = i->base < 0 && !i->scale ? G((unsigned)i->index) : to;
    }
    if (i->displacement) {
        add_immediate(j, ADD, to, at, i->displacement, T6);
        at = to;
    }
    return at;
}

/* Returns the register with the linear address. */
static unsigned linear(Emitter *e, const Instruction *i)
{
    unsigned at = add_segment(e, effective(e, i, ADDRESS), i->segment);
    if (i->writes_memory && at != ADDRESS) {
        move(e->j, ADDRESS, at); /* For a look at the code map in the end. */
        at = ADDRESS;
    }
    return at;
}

static void load(Jit *j, int bits, unsigned rt, unsigned at)
{
    op3(j, bits == 8 ? LDRB : bits == 16 ? LDRH : LDR, rt, MEMORY, at);
}

static void store(Jit *j, int bits, unsigned rt, unsigned at)
{
    op3(j, bits == 8 ? STRB : bits == 16 ? STRH : STR, rt, MEMORY, at);
}

/* Returns a register with the operand in its low bits. The others may be
   anything. Sets at if it is in memory. */
static unsigned get(Emitter *e, const Instruction *i, const Operand *o, int bits, unsigned to, unsigned *at)
{
    switch (o->kind) {
    case REGISTER:
        if (bits != 8 || o->reg < 4)
            return G(o->reg);
        bits_unsigned(e->j, to, G(o->reg & 3), 8, 8);
        return to;
    case MEMORY_OPERAND:
        *at = linear(e, i);
        load(e->j, bits, to, *at);
        return to;
    default:
        move_immediate(e->j, to, i->immediate);
        return to;
    }
}

static void put(Emitter *e, const Operand *o, int bits, unsigned from, unsigned at)
{
    if (o->kind == MEMORY_OPERAND)
        store(e->j, bits, from, at);
    else if (bits == 32)
        move(e->j, G(o->reg), from);
    else if (bits == 16)
        bits_insert(e->j, G(o->reg), from, 0, 16);
    else
        bits_insert(e->j, G(o->reg & 3), from, o->reg & 4 ? 8 : 0, 8);
}

/* Flags */

/* Stores the result, which is sign-extended, and what the processor's flags
   say. Does not change them. If AF is wanted, T7 has a ^ b ^ result. */
static void store_flags(Emitter *e, const Instruction *i, Native kind, unsigned result)
{
    Jit *j = e->j;
    if (!i->store)
        return;
    if (!(i->store & ~Z)) {
        store_variable(j, result, offsetof(Cpu, result));
        return;
    }
    bool step = kind == NATIVE_STEP;
    if (kind == NATIVE_LOGIC || !(i->store & (C | O | A) || (step && i->keep_carry))) {
        store_pair(j, result, ZERO, offsetof(Cpu, result));
        return;
    }
    if (step && !i->keep_carry) {
        set_if(j, T3, VS);
    } else {
        if (step) {
            load_variable(j, T3, offsetof(Cpu, carries));
            shift_right(j, T3, T3, 31);
        } else {
            set_if(j, T3, kind == NATIVE_ADD ? HS : LO);
        }
        set_if(j, T4, VS);
        op3(j, EOR, T4, T4, T3);
        op3_shifted(j, ORR, T3, T4, T3, 1);
    }
    shift_left(j, T3, T3, 30);
    if (i->store & A) {
        bits_unsigned(j, T4, T7, 4, 1);
        op3_shifted(j, ORR, T3, T3, T4, 3);
    }
    store_pair(j, result, T3, offsetof(Cpu, result));
}

/* Compares the variables. Returns the processor's condition. */
static unsigned test_stored(Emitter *e, unsigned code)
{
    Jit *j = e->j;
    size_t result = offsetof(Cpu, result), carries = offsetof(Cpu, carries);
    unsigned condition = MI, value = T1;
    switch (code >> 1 & 7) {
    case 0: /* O */
        load_variable(j, T1, carries);
        op3_shifted(j, EOR, T1, T1, T1, 1);
        break;
    case 1: /* C */
        load_variable(j, T1, carries);
        break;
    case 2: /* Z */
        load_variable(j, T1, result);
        condition = EQ;
        break;
    case 3: /* C or Z */
        load_pair(j, T0, T1, result);
        break;
    case 4: /* S */
        load_pair(j, T0, T1, result);
        op3_shifted(j, EOR, T1, T0, T1, 31);
        break;
    case 5: /* P */
        load_pair(j, T0, T1, result);
        op3_shifted(j, EOR | LSR_OPERAND, T1, T0, T1, 8);
        op3_shifted(j, EOR | LSR_OPERAND, T1, T1, T1, 4);
        op3_shifted(j, EOR | LSR_OPERAND, T1, T1, T1, 2);
        op3_shifted(j, EOR | LSR_OPERAND, T1, T1, T1, 1);
        logic_immediate(j, AND, T1, T1, 1, T2);
        condition = EQ;
        break;
    default: /* S and O differ, or that or Z. */
        load_pair(j, T0, T1, result);
        op3_shifted(j, EOR, T2, T0, T1, 31);
        op3_shifted(j, EOR, T1, T1, T1, 1);
        op3(j, EOR, T1, T1, T2);
        break;
    }
    if ((code >> 1 & 7) == 3 || (code >> 1 & 7) == 7) {
        add_immediate(j, SUBS, ZERO, T0, 0, T2);
        /* CCMP: compares the other if that was not 0, or else sets N. */
        emit(j, 0x7a400800 | (unsigned)NE << 12 | value << 5 | 8);
    } else {
        add_immediate(j, SUBS, ZERO, value, 0, T2);
    }
    return condition ^ (code & 1);
}

static unsigned test_condition(Emitter *e, const Instruction *i, Native kind)
{
    return i->native ? native_condition(kind, i->function) : test_stored(e, i->function);
}

/* Instructions */

static void emit_logic(Jit *j, unsigned function, unsigned rd, unsigned a, unsigned b)
{
    op3(j, function == 1 ? ORR : function == 4 ? AND : EOR, rd, a, b);
}

/* Turns the stored CF into the processor's, unless it is there. */
static void load_stored_carry(Emitter *e, const Instruction *i, bool borrow)
{
    Jit *j = e->j;
    if (i->native)
        return;
    load_variable(j, T5, offsetof(Cpu, carries));
    if (borrow)
        op3(j, ORN, T5, ZERO, T5);
    op3(j, ADDS, ZERO, T5, T5);
}

static void emit_alu(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned function = i->op == OP_TEST ? 4 : i->function, at = 0;
    bool compare = i->op == OP_TEST || function == 7, flags = i->store || i->set_native;
    bool logic = function == 1 || function == 4 || function == 6;
    bool constant = i->from.kind == IMMEDIATE;
    Native kind = native_kind(i);
    uint32_t value = i->immediate;
    unsigned a = get(e, i, &i->to, i->bits, T0, &at);
    unsigned b = constant ? 0 : get(e, i, &i->from, i->bits, T1, &at);
    bool halves = i->store & A && !logic;
    if (constant && (halves || function == 2 || function == 3 || (i->bits != 32 && flags && !logic))) {
        move_immediate(j, T1, value);
        b = T1;
        constant = false;
    }
    if (halves)
        op3(j, EOR, T7, a, b);

    unsigned r = compare ? T2 : i->to.kind == REGISTER && i->bits == 32 ? G(i->to.reg) : T2;
    if ((function == 2 || function == 3) && i->bits != 32 && flags) {
        /* At the upper end. Below it are ones that hand on the carry. */
        unsigned up = 32u - i->bits;
        load_stored_carry(e, i, function == 3);
        shift_left(j, T5, a, up);
        if (function == 2)
            logic_immediate(j, ORR, T5, T5, (1u << up) - 1, T3);
        shift_left(j, T4, b, up);
        op3(j, function == 2 ? ADCS : SBCS, T5, T5, T4);
        shift_right_signed(j, T2, T5, up);
        if (halves)
            op3(j, EOR, T7, T7, T2);
        store_flags(e, i, function == 2 ? NATIVE_ADD : NATIVE_SUB, T2);
    } else if (i->bits == 32 || !flags || logic) {
        if (logic) {
            if (constant)
                logic_immediate(j, function == 1 ? ORR : function == 4 ? AND : EOR, r, a, value, T1);
            else
                emit_logic(j, function, r, a, b);
        } else if (function == 2 || function == 3) {
            load_stored_carry(e, i, function == 3);
            op3(j, function == 2 ? ADCS : SBCS, r, a, b);
        } else {
            bool add = function == 0, set = i->set_native || i->store & (C | O);
            uint32_t base = add ? (set ? ADDS : ADD) : set ? SUBS : SUB;
            unsigned to = compare && !i->store ? ZERO : r;
            /* Without flags, 31 would be the stack pointer. */
            if (to == ZERO && !set)
                return;
            if (constant)
                add_immediate(j, base, to, a, value, T1);
            else
                op3(j, base, to, a, b);
        }
        if (logic && flags) {
            unsigned extended = r;
            if (i->bits != 32) {
                extended = T5;
                bits_signed(j, T5, r, 0, i->bits);
            }
            if (i->set_native)
                op3(j, ANDS, ZERO, extended, extended);
            store_flags(e, i, kind, extended);
        } else if (flags) {
            if (halves)
                op3(j, EOR, T7, T7, r);
            store_flags(e, i, kind, r);
        }
    } else {
        /* At the upper end of the registers, so that the flags are right. */
        unsigned up = 32u - i->bits;
        shift_left(j, T5, a, up);
        op3_shifted(j, function == 0 ? ADDS : SUBS, T5, T5, b, up);
        if (i->store) {
            shift_right_signed(j, T2, T5, up);
            if (halves)
                op3(j, EOR, T7, T7, T2);
            store_flags(e, i, kind, T2);
        } else if (!compare) {
            shift_right(j, T2, T5, up);
        }
    }
    if (!compare)
        put(e, &i->to, i->bits, r, at);
}

/* INC, DEC and NEG */
static void emit_step(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned at = 0, a = get(e, i, &i->to, i->bits, T0, &at);
    unsigned r = i->to.kind == REGISTER && i->bits == 32 ? G(i->to.reg) : T2, up = 32u - i->bits;
    bool flags = i->store || i->set_native;
    if (i->store & A) {
        if (i->op == OP_NEG)
            move(j, T7, a);
        else
            logic_immediate(j, EOR, T7, a, 1, T1);
    }
    if (up && flags) {
        shift_left(j, T5, a, up);
        if (i->op == OP_NEG)
            op3(j, SUBS, T5, ZERO, T5);
        else
            add_immediate(j, i->op == OP_INC ? ADDS : SUBS, T5, T5, 1u << up, T1);
        shift_right_signed(j, T2, T5, up);
    } else if (i->op == OP_NEG) {
        op3(j, flags ? SUBS : SUB, r, ZERO, a);
    } else {
        add_immediate(j, i->op == OP_INC ? (flags ? ADDS : ADD) : flags ? SUBS : SUB, r, a, 1, T1);
    }
    if (i->store & A)
        op3(j, EOR, T7, T7, r);
    store_flags(e, i, native_kind(i), r);
    put(e, &i->to, i->bits, r, at);
}

/* Result and carries, of which T3 has bits 30 and 31. */
static void store_shift_flags(Emitter *e, const Instruction *i, unsigned result)
{
    if (!i->store)
        return;
    if (i->store & ~Z)
        store_pair(e->j, result, T3, offsetof(Cpu, result));
    else
        store_variable(e->j, result, offsetof(Cpu, result));
}

static void emit_shift(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned at = 0, a = get(e, i, &i->to, i->bits, T0, &at), count = i->immediate, up = 32u - i->bits;
    unsigned r = i->to.kind == REGISTER && i->bits == 32 ? G(i->to.reg) : T2;
    bool left = i->function == 4 || i->function == 6, carries = i->store & ~Z;
    if (up && (i->by_cl ? !left : i->function < 2)) {
        if (i->function < 2) {
            /* Copies fill the register. */
            move(j, T2, a);
            a = T2;
            if (i->bits == 8)
                bits_insert(j, T2, T2, 8, 8);
            bits_insert(j, T2, T2, 16, 16);
        } else {
            if (i->function == 5)
                bits_unsigned(j, T0, a, 0, i->bits);
            else
                bits_signed(j, T0, a, 0, i->bits);
            a = T0;
        }
    }
    if (i->by_cl) { /* The flags are not used. */
        op3(j, left ? LSLV : i->function == 5 ? LSRV : ASRV, r, a, G(ECX));
        put(e, &i->to, i->bits, r, at);
        return;
    }
    if (i->function < 2) {
        extract(j, r, a, a, i->function ? count : 32 - count);
        if (i->store) {
            if (i->function)
                shift_right(j, T4, r, 30);
            else
                extract(j, T4, r, r, 31);
            load_variable(j, T3, offsetof(Cpu, carries));
            bits_insert(j, T3, T4, 30, 2);
            store_variable(j, T3, offsetof(Cpu, carries));
        }
        put(e, &i->to, i->bits, r, at);
        return;
    }
    if (up && !left) {
        if (i->function == 5)
            bits_unsigned(j, T0, a, 0, i->bits);
        else
            bits_signed(j, T0, a, 0, i->bits);
        a = T0;
    }
    if (carries && left) {
        shift_left(j, T3, a, up + count - 1);
        logic_immediate(j, AND, T3, T3, 0xc0000000, T4);
    } else if (carries) {
        bits_unsigned(j, T3, a, count - 1, 1);
        if (i->function == 5 && count == 1) {
            /* OF is the old sign. */
            bits_unsigned(j, T4, a, i->bits - 1u, 1);
            op3(j, EOR, T4, T4, T3);
            op3_shifted(j, ORR, T3, T4, T3, 1);
        } else {
            op3_shifted(j, ORR, T3, T3, T3, 1);
        }
        shift_left(j, T3, T3, 30);
    }
    if (left)
        shift_left(j, r, a, count);
    else if (i->function == 5)
        shift_right(j, r, a, count);
    else
        shift_right_signed(j, r, a, count);
    if (up && i->store) {
        bits_signed(j, T5, r, 0, i->bits);
        store_shift_flags(e, i, T5);
    } else {
        store_shift_flags(e, i, r);
    }
    put(e, &i->to, i->bits, r, at);
}

/* RCL and RCR by one */
static void emit_rotate_carry(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned at = 0, a = get(e, i, &i->to, i->bits, T0, &at), bits = i->bits;
    load_variable(j, T3, offsetof(Cpu, carries));
    shift_right(j, T4, T3, 31);
    if (i->function == 2) {
        op3_shifted(j, ORR, T2, T4, a, 1);
        if (i->store) /* CF and what makes OF from it are the two highest bits. */
            shift_right(j, T5, a, bits - 2);
    } else {
        bits_unsigned(j, T2, a, 1, bits - 1);
        op3_shifted(j, ORR, T2, T2, T4, bits - 1);
        if (i->store) {
            /* OF is whether the sign changed. */
            bits_unsigned(j, T1, a, bits - 1, 1);
            op3(j, EOR, T1, T1, T4);
            bits_unsigned(j, T4, a, 0, 1);
            op3(j, EOR, T1, T1, T4);
            op3_shifted(j, ORR, T5, T1, T4, 1);
        }
    }
    if (i->store) {
        bits_insert(j, T3, T5, 30, 2);
        store_variable(j, T3, offsetof(Cpu, carries));
    }
    put(e, &i->to, i->bits, T2, at);
}

static void emit_double_shift(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned at = 0, a = get(e, i, &i->to, 32, T0, &at), b = G(i->from.reg), count = i->immediate;
    unsigned r = i->to.kind == REGISTER ? G(i->to.reg) : T2;
    bool right = i->function;
    if (i->by_cl) {
        op3_shifted(j, ORR | WIDE, T3, right ? a : b, right ? b : a, 32);
        logic_immediate(j, AND, T4, G(ECX), 31, T5);
        op3(j, (right ? LSRV : LSLV) | WIDE, T3, T3, T4);
        if (right)
            move(j, r, T3);
        else
            emit(j, 0xd360fc00 | T3 << 5 | r); /* lsr r,T3,32 */
    } else {
        bool carries = i->store & ~Z;
        if (carries && right) {
            /* The last bit that leaves, and what was there before that. */
            bits_unsigned(j, T3, a, count - 1, 1);
            if (count > 1)
                extract(j, T4, b, a, count - 1);
            else
                move(j, T4, a);
        } else if (carries) {
            shift_left(j, T3, a, count - 1);
            logic_immediate(j, AND, T3, T3, 0xc0000000, T4);
        }
        extract(j, r, right ? b : a, right ? a : b, right ? count : 32 - count);
        if (carries && right) {
            /* OF is whether the sign changed. */
            op3(j, EOR, T4, T4, r);
            shift_right(j, T4, T4, 31);
            op3(j, EOR, T4, T4, T3);
            op3_shifted(j, ORR, T3, T4, T3, 1);
            shift_left(j, T3, T3, 30);
        }
        store_shift_flags(e, i, r);
    }
    put(e, &i->to, 32, r, at);
}

/* The flags of a product in T2, whose low half may have been copied. */
static void store_product_flags(Emitter *e, const Instruction *i, bool is_signed)
{
    Jit *j = e->j;
    if (!i->store)
        return;
    unsigned carries = ZERO;
    if (i->store & (C | O)) {
        if (is_signed) {
            emit(j, 0xeb20c000 | T2 << 16 | T2 << 5 | ZERO); /* cmp x2,w2,sxtw */
        } else {
            emit(j, 0xd360fc00 | T2 << 5 | T3); /* lsr x3,x2,32 */
            add_immediate(j, SUBS, ZERO, T3, 0, T4);
        }
        set_if(j, T3, NE);
        shift_left(j, T3, T3, 31);
        carries = T3;
    }
    store_pair(j, T2, carries, offsetof(Cpu, result));
}

/* AX times another 16 bits, to DX and AX. */
static void emit_short_multiply(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned at = 0, b = get(e, i, &i->to, 16, T1, &at);
    if (i->is_signed) {
        bits_signed(j, T0, G(EAX), 0, 16);
        bits_signed(j, T1, b, 0, 16);
    } else {
        bits_unsigned(j, T0, G(EAX), 0, 16);
        bits_unsigned(j, T1, b, 0, 16);
    }
    op3(j, 0x1b007c00, T2, T0, T1); /* mul */
    shift_right(j, T4, T2, 16);
    bits_insert(j, G(EAX), T2, 0, 16);
    bits_insert(j, G(EDX), T4, 0, 16);
    if (!i->store)
        return;
    bits_signed(j, T5, T2, 0, 16);
    if (i->is_signed)
        op3(j, SUBS, ZERO, T2, T5);
    else
        add_immediate(j, SUBS, ZERO, T4, 0, T3);
    set_if(j, T3, NE);
    shift_left(j, T3, T3, 31);
    store_pair(j, T5, T3, offsetof(Cpu, result));
}

/* Products that fit into 32 bits, to AX or a register of 16 bits. */
static void emit_narrow_multiply(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    bool wide = i->op == OP_WIDE_MUL, is_signed = !wide || i->is_signed;
    unsigned at = 0, b = get(e, i, wide ? &i->to : &i->from, i->bits, T1, &at);
    unsigned a = wide ? G(EAX) : G(i->to.reg);
    if (is_signed)
        bits_signed(j, T1, b, 0, i->bits);
    else
        bits_unsigned(j, T1, b, 0, i->bits);
    if (!wide && i->function)
        move_immediate(j, T0, (uint32_t)(int16_t)i->immediate);
    else if (is_signed)
        bits_signed(j, T0, a, 0, i->bits);
    else
        bits_unsigned(j, T0, a, 0, i->bits);
    op3(j, 0x1b007c00, T2, T0, T1); /* mul */
    bits_insert(j, a, T2, 0, 16);
    if (!i->store)
        return;
    bits_signed(j, T5, T2, 0, i->bits);
    if (is_signed) {
        op3(j, SUBS, ZERO, T2, T5);
    } else {
        shift_right(j, T4, T2, i->bits);
        add_immediate(j, SUBS, ZERO, T4, 0, T3);
    }
    set_if(j, T3, NE);
    shift_left(j, T3, T3, 31);
    store_pair(j, T5, T3, offsetof(Cpu, result));
}

static void emit_multiply(Emitter *e, const Instruction *i)
{
    if (i->bits == 16 && i->op == OP_WIDE_MUL) {
        emit_short_multiply(e, i);
        return;
    }
    if (i->bits != 32) {
        emit_narrow_multiply(e, i);
        return;
    }
    Jit *j = e->j;
    unsigned at = 0, a, b;
    bool wide = i->op == OP_WIDE_MUL, is_signed = !wide || i->is_signed;
    if (wide) {
        a = G(EAX);
        b = get(e, i, &i->to, 32, T1, &at);
    } else {
        b = get(e, i, &i->from, 32, T1, &at);
        a = i->function ? T0 : G(i->to.reg);
        if (i->function)
            move_immediate(j, T0, i->immediate);
    }
    op3(j, is_signed ? 0x9b207c00 : 0x9ba07c00, T2, a, b);
    if (wide) {
        move(j, G(EAX), T2);
        emit(j, 0xd360fc00 | T2 << 5 | G(EDX));
    } else {
        move(j, G(i->to.reg), T2);
    }
    store_product_flags(e, i, is_signed);
}

static void emit_interpret(Emitter *e, uint32_t eip, uint32_t next)
{
    move_immediate(e->j, T0, eip);
    move_immediate(e->j, T1, next);
    move_immediate(e->j, T2, eip - e->eip);
    call(e->j, e->j->interpret);
}

/* DX and AX by 16 bits */
static void emit_short_divide(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned at = 0, b = get(e, i, &i->to, 16, T1, &at);
    if (i->is_signed)
        bits_signed(j, T3, b, 0, 16);
    else
        bits_unsigned(j, T3, b, 0, 16);
    uint32_t *zero = branch_if_zero(j, T3, true);
    bits_unsigned(j, T2, G(EAX), 0, 16);
    bits_insert(j, T2, G(EDX), 16, 16);
    op3(j, i->is_signed ? SDIV : UDIV, T4, T2, T3);
    if (i->is_signed)
        bits_signed(j, T5, T4, 0, 16);
    else
        bits_unsigned(j, T5, T4, 0, 16);
    op3(j, SUBS, ZERO, T4, T5);
    uint32_t *overflow = branch_if(j, NE);
    emit(j, 0x1b008000 | T3 << 16 | T2 << 10 | T4 << 5 | T5); /* msub w5,w4,w3,w2 */
    bits_insert(j, G(EAX), T4, 0, 16);
    bits_insert(j, G(EDX), T5, 0, 16);
    uint32_t *done = j->at++;
    land(zero, j->at);
    land(overflow, j->at);
    emit_interpret(e, i->eip, i->next); /* It raises the exception. */
    put_branch(done, j->at);
}

static void emit_divide(Emitter *e, const Instruction *i)
{
    if (i->bits == 16) {
        emit_short_divide(e, i);
        return;
    }
    Jit *j = e->j;
    unsigned at = 0, b = get(e, i, &i->to, 32, T1, &at);
    uint32_t *failed[2] = { NULL, NULL };
    op3_shifted(j, ORR | WIDE, T2, G(EAX), G(EDX), 32);
    if (i->is_signed) {
        failed[0] = branch_if_zero(j, b, true);
        emit(j, 0x93407c00 | b << 5 | T3); /* sxtw x3,b */
        op3(j, SDIV | WIDE, T4, T2, T3);
        emit(j, 0xeb20c000 | T4 << 16 | T4 << 5 | ZERO);
        failed[1] = branch_if(j, NE);
    } else {
        op3(j, SUBS, ZERO, G(EDX), b);
        failed[0] = branch_if(j, HS); /* Also if b is 0. */
        move(j, T3, b);
        op3(j, UDIV | WIDE, T4, T2, T3);
    }
    emit(j, 0x9b008000 | T3 << 16 | T2 << 10 | T4 << 5 | T5); /* msub x5,x4,x3,x2 */
    move(j, G(EAX), T4);
    move(j, G(EDX), T5);
    uint32_t *done = j->at++;
    for (int k = 0; k < 2; ++k)
        if (failed[k])
            land(failed[k], j->at);
    emit_interpret(e, i->eip, i->next); /* It raises the exception. */
    put_branch(done, j->at);
}

/* Returns the register with the linear address of what is so many bytes above the top. */
static unsigned stack(Emitter *e, unsigned pointer, uint32_t above)
{
    unsigned at = pointer;
    if (above) {
        add_immediate(e->j, ADD, ADDRESS, at, above, T6);
        at = ADDRESS;
    }
    if (e->key->small_stack) {
        bits_unsigned(e->j, ADDRESS, at, 0, 16);
        at = ADDRESS;
    }
    return add_segment(e, at, SS);
}

/* Changes ESP or its low half. */
static void move_stack(Emitter *e, unsigned from, uint32_t by)
{
    if (e->key->small_stack) {
        add_immediate(e->j, ADD, T5, from, by, T6);
        bits_insert(e->j, G(ESP), T5, 0, 16);
    } else {
        add_immediate(e->j, ADD, G(ESP), from, by, T6);
    }
}

static void push(Emitter *e, unsigned value, int bits)
{
    move_stack(e, G(ESP), -((uint32_t)bits / 8));
    store(e->j, bits, value, stack(e, G(ESP), 0));
}

/* To T0. */
static void pop(Emitter *e, unsigned pointer, int bits, uint32_t more)
{
    load(e->j, bits, T0, stack(e, pointer, 0));
    move_stack(e, pointer, (uint32_t)bits / 8 + more);
}

/* In real mode */
static void set_segment(Emitter *e, unsigned index, unsigned from)
{
    store_half(e->j, from, offsetof(Cpu, selector) + 2 * index);
    bits_unsigned(e->j, T3, from, 0, 16);
    shift_left(e->j, T3, T3, 4);
    store_variable(e->j, T3, offsetof(Cpu, base) + 4 * index);
}

/* Adds T5 to an index register. */
static void advance(Emitter *e, const Instruction *i, unsigned index)
{
    if (i->small) {
        op3(e->j, ADD, T6, G(index), T5);
        bits_insert(e->j, G(index), T6, 0, 16);
    } else {
        op3(e->j, ADD, G(index), G(index), T5);
    }
}

static unsigned string_address(Emitter *e, const Instruction *i, unsigned index, int segment)
{
    unsigned at = G(index);
    if (i->small) {
        bits_unsigned(e->j, ADDRESS, at, 0, 16);
        at = ADDRESS;
    }
    return add_segment(e, at, segment);
}

static void emit_string(Emitter *e, const Instruction *i)
{
    Jit *j = e->j;
    unsigned size = i->bits / 8u;
    /* The direction flag is bit 10. */
    load_variable(j, T4, offsetof(Cpu, other_flags));
    bits_unsigned(j, T4, T4, 10, 1);
    move_immediate(j, T5, size);
    op3_shifted(j, SUB, T5, T5, T4, size == 1 ? 1 : size == 2 ? 2 : 3);
    unsigned value = G(EAX);
    if (i->op != OP_STOS) {
        load(j, i->bits, T0, string_address(e, i, ESI, i->segment < 0 ? DS : i->segment));
        advance(e, i, ESI);
        value = T0;
    }
    if (i->op == OP_LODS) {
        put(e, &(Operand){ REGISTER, EAX }, i->bits, T0, 0);
        return;
    }
    move(j, ADDRESS, string_address(e, i, EDI, ES));
    store(j, i->bits, value, ADDRESS);
    advance(e, i, EDI);
}

static void add_stub(Emitter *e, uint32_t *site, StubKind kind, uint32_t eip)
{
    e->stubs[e->stub_count++] = (Stub){ site, kind, eip };
}

/* After an instruction that has written to ADDRESS. */
static void check_written(Emitter *e, uint32_t next)
{
    Jit *j = e->j;
    shift_right(j, T6, ADDRESS, JIT_MAP_SHIFT);
    op3(j, LDRB, T6, MAP, T6);
    add_stub(e, branch_if_zero(j, T6, false), STUB_WRITTEN, next);
}

static Block *find_block(Jit *j, uint32_t eip, uint32_t key)
{
    for (int k = j->buckets[(eip ^ key << 9) % BUCKETS]; k >= 0; k = j->blocks[k].next)
        if (j->blocks[k].eip == eip && j->blocks[k].key == key && j->blocks[k].end)
            return &j->blocks[k];
    return NULL;
}

/* Goes to a block that may not be there yet. */
static void link_to(Emitter *e, uint32_t eip)
{
    Jit *j = e->j;
    add_stub(e, branch_if_expired(j), STUB_EXPIRED, eip);
    const Block *block = find_block(j, eip, e->c->key);
    if (block)
        branch(j, block->code);
    else
        add_stub(e, j->at++, STUB_LINK, eip);
}

/* Takes the cycles of the block, whose last instruction this is. Keeps the flags. */
static void count_cycles(Emitter *e, const Instruction *last)
{
    uint32_t cycles = (last->eip - e->eip + 5) / 3;
    emit(e->j, 0xd1000000 | cycles << 10 | LEFT << 5 | LEFT); /* sub x29,x29,n */
}

/* The end of a block with two ways out. */
static void link_both(Emitter *e, uint32_t *taken, const Instruction *i)
{
    link_to(e, i->next);
    land(taken, e->j->at);
    link_to(e, i->immediate);
}

static void emit_instruction(Emitter *e, const Instruction *i, Native native)
{
    Jit *j = e->j;
    unsigned at = 0, a, b;
    switch (i->op) {
    case OP_INTERPRET: emit_interpret(e, i->eip, i->next); break;
    case OP_NOP: break;
    case OP_ALU: case OP_TEST: emit_alu(e, i); break;
    case OP_INC: case OP_DEC: case OP_NEG: emit_step(e, i); break;
    case OP_SHIFT: emit_shift(e, i); break;
    case OP_RCL1: emit_rotate_carry(e, i); break;
    case OP_DOUBLE_SHIFT: emit_double_shift(e, i); break;
    case OP_IMUL: case OP_WIDE_MUL: emit_multiply(e, i); break;
    case OP_DIV: emit_divide(e, i); break;
    case OP_LODS: case OP_STOS: case OP_MOVS: emit_string(e, i); break;
    case OP_NOT:
        a = get(e, i, &i->to, i->bits, T0, &at);
        op3(j, ORN, T2, ZERO, a);
        put(e, &i->to, i->bits, T2, at);
        break;
    case OP_MOV:
        /* Straight to the register, if there is nothing to keep. */
        if (i->to.kind == REGISTER && i->from.kind == MEMORY_OPERAND && i->bits == 32) {
            load(j, 32, G(i->to.reg), linear(e, i));
            break;
        }
        a = get(e, i, &i->from, i->bits, T0, &at);
        if (i->to.kind == MEMORY_OPERAND)
            at = linear(e, i);
        put(e, &i->to, i->bits, a, at);
        break;
    case OP_MOV_IMMEDIATE:
        if (i->to.kind == REGISTER && i->bits == 32) {
            move_immediate(j, G(i->to.reg), i->immediate);
            break;
        }
        if (i->to.kind == MEMORY_OPERAND)
            at = linear(e, i);
        a = ZERO;
        if (i->immediate) {
            move_immediate(j, T0, i->immediate);
            a = T0;
        }
        put(e, &i->to, i->bits, a, at);
        break;
    case OP_LEA:
        a = effective(e, i, ADDRESS);
        put(e, &i->to, i->bits, a, 0);
        break;
    case OP_XCHG:
        a = get(e, i, &i->to, i->bits, T0, &at);
        b = get(e, i, &i->from, i->bits, T1, &at);
        move(j, T0, a);
        put(e, &i->to, i->bits, b, at);
        put(e, &i->from, i->bits, T0, at);
        break;
    case OP_MOVZX: case OP_MOVSX: {
        unsigned to = i->bits == 32 ? G(i->to.reg) : T2;
        bool byte = i->source_bits == 8;
        if (i->from.kind == MEMORY_OPERAND) {
            at = linear(e, i);
            op3(j, i->op == OP_MOVZX ? (byte ? LDRB : LDRH) : byte ? LDRSB : LDRSH, to, MEMORY, at);
        } else {
            unsigned from = byte ? G(i->from.reg & 3) : G(i->from.reg), low = byte && i->from.reg & 4 ? 8 : 0;
            if (i->op == OP_MOVZX)
                bits_unsigned(j, to, from, low, i->source_bits);
            else
                bits_signed(j, to, from, low, i->source_bits);
        }
        if (i->bits == 16)
            put(e, &i->to, 16, to, 0);
        break;
    }
    case OP_CWDE:
        bits_signed(j, i->bits == 32 ? G(EAX) : T0, G(EAX), 0, i->bits / 2u);
        if (i->bits == 16)
            bits_insert(j, G(EAX), T0, 0, 16);
        break;
    case OP_CDQ:
        bits_signed(j, i->bits == 32 ? G(EDX) : T0, G(EAX), i->bits - 1u, 1);
        if (i->bits == 16)
            bits_insert(j, G(EDX), T0, 0, 16);
        break;
    case OP_BSWAP: op3(j, 0x5ac00800, G(i->to.reg), G(i->to.reg), 0); break;
    case OP_SETCC: {
        unsigned condition = test_condition(e, i, native);
        set_if(j, T0, condition);
        if (i->to.kind == MEMORY_OPERAND)
            at = linear(e, i);
        put(e, &i->to, 8, T0, at);
        break;
    }
    case OP_XLAT:
        bits_unsigned(j, ADDRESS, G(EAX), 0, 8);
        op3(j, ADD, ADDRESS, ADDRESS, G(EBX));
        if (i->small)
            bits_unsigned(j, ADDRESS, ADDRESS, 0, 16);
        load(j, 8, T0, add_segment(e, ADDRESS, i->segment));
        put(e, &(Operand){ REGISTER, EAX }, 8, T0, 0);
        break;
    case OP_SET_DIRECTION:
        load_variable(j, T0, offsetof(Cpu, other_flags));
        logic_immediate(j, i->function ? ORR : AND, T0, T0, i->function ? 0x400 : ~0x400u, T1);
        store_variable(j, T0, offsetof(Cpu, other_flags));
        break;
    case OP_SET_CARRY:
        load_variable(j, T3, offsetof(Cpu, carries));
        op3_shifted(j, EOR, T4, T3, T3, 1);
        shift_right(j, T4, T4, 31); /* OF */
        if (i->function)
            logic_immediate(j, EOR, T4, T4, 3, T1);
        bits_insert(j, T3, T4, 30, 2);
        store_variable(j, T3, offsetof(Cpu, carries));
        break;
    case OP_GET_SEGMENT:
        load_half(j, T0, offsetof(Cpu, selector) + 2u * i->function);
        if (i->to.kind == MEMORY_OPERAND)
            at = linear(e, i);
        put(e, &i->to, i->bits, T0, at);
        break;
    case OP_SET_SEGMENT:
        a = get(e, i, &i->from, 16, T0, &at);
        set_segment(e, i->function, a);
        break;
    case OP_PUSH_SEGMENT:
        load_half(j, T0, offsetof(Cpu, selector) + 2u * i->function);
        push(e, T0, i->bits);
        break;
    case OP_POP_SEGMENT:
        /* The other half is not read, but the pointer skips it. */
        load(j, 16, T0, stack(e, G(ESP), 0));
        move_stack(e, G(ESP), i->bits / 8u);
        set_segment(e, i->function, T0);
        break;
    case OP_LOAD_FAR:
        at = linear(e, i);
        load(j, i->bits, T0, at);
        add_immediate(j, ADD, T1, at, i->bits / 8u, T6);
        load(j, 16, T1, T1);
        set_segment(e, i->function, T1);
        put(e, &i->to, i->bits, T0, 0);
        break;
    case OP_PUSH:
        a = get(e, i, &i->from, i->bits, T0, &at);
        if (a == G(ESP)) {
            move(j, T0, a);
            a = T0;
        }
        push(e, a, i->bits);
        break;
    case OP_POP:
        pop(e, G(ESP), i->bits, 0);
        put(e, &i->to, i->bits, T0, 0);
        break;
    case OP_LEAVE:
        pop(e, G(EBP), i->bits, 0);
        put(e, &(Operand){ REGISTER, EBP }, i->bits, T0, 0);
        break;
    case OP_JCC:
        a = test_condition(e, i, native);
        count_cycles(e, i);
        link_both(e, branch_if(j, a), i);
        break;
    case OP_LOOP:
        count_cycles(e, i);
        a = G(ECX);
        add_immediate(j, SUB, i->small ? T0 : a, a, 1, T6);
        if (i->small) {
            bits_insert(j, a, T0, 0, 16);
            bits_unsigned(j, T0, a, 0, 16);
            a = T0;
        }
        link_both(e, branch_if_zero(j, a, false), i);
        break;
    case OP_JECXZ:
        count_cycles(e, i);
        a = G(ECX);
        if (i->small) {
            bits_unsigned(j, T0, a, 0, 16);
            a = T0;
        }
        link_both(e, branch_if_zero(j, a, true), i);
        break;
    case OP_JMP:
        count_cycles(e, i);
        link_to(e, i->immediate);
        break;
    case OP_CALL:
        move_immediate(j, T0, i->next);
        push(e, T0, i->bits);
        count_cycles(e, i);
        link_to(e, i->immediate);
        break;
    case OP_RET:
        pop(e, G(ESP), i->bits, i->immediate);
        count_cycles(e, i);
        branch(j, j->find);
        break;
    case OP_JMP_INDIRECT: case OP_CALL_INDIRECT:
        a = get(e, i, &i->from, i->bits, T0, &at);
        if (i->bits == 16)
            bits_unsigned(j, T0, a, 0, 16);
        else
            move(j, T0, a);
        if (i->op == OP_CALL_INDIRECT) {
            move_immediate(j, T1, i->next);
            push(e, T1, i->bits);
        }
        count_cycles(e, i);
        branch(j, j->find);
        break;
    }
    if (i->writes_memory)
        check_written(e, i->next);
}

/* Parts that all blocks use */

/* The interpreter for one instruction. Returns whether to leave. */
static uint32_t step(Cpu *c, uint32_t next);
static uint32_t look_at_written(Cpu *c, uint32_t address);

static void save_registers(Jit *j, bool save)
{
    for (unsigned i = 0; i < 8; i += 2)
        (save ? store_pair : load_pair)(j, G(i), G(i + 1), offsetof(Cpu, r) + 4 * i);
}

static void emit_common(Jit *j)
{
    enum { FRAME = 112, STACK_POINTER = 31 };
    j->at = j->code;
    /* enter(c, code) */
    uint32_t *enter = j->at;
    emit(j, 0xa9800000 | ((uint32_t)(-FRAME / 8) & 0x7f) << 15 | LINK << 10 | STACK_POINTER << 5 | LEFT);
    for (unsigned i = 0; i < 10; i += 2)
        emit(j, 0xa9000000 | (2 + i) << 15 | (CPU + i + 1) << 10 | STACK_POINTER << 5 | (CPU + i));
    op3(j, ORR | WIDE, CPU, ZERO, 0);
    op3(j, ORR | WIDE, 17, ZERO, 1);
    load_pointer(j, MEMORY, offsetof(Cpu, memory));
    load_pointer(j, MAP, offsetof(Cpu, code_map));
    save_registers(j, false);
    load_pointer(j, LEFT, offsetof(Cpu, left));
    emit(j, 0xd61f0000 | 17 << 5); /* br x17 */

    /* W0 is the next EIP, X1 the jump that wants to go there, or 0, and W2 how many bytes
       of a block are done. */
    j->leave = j->at;
    store_variable(j, T0, offsetof(Cpu, eip));
    store_variable(j, T2, offsetof(Cpu, begun));
    save_registers(j, true);
    store_long(j, LEFT, offsetof(Cpu, left));
    op3(j, ORR | WIDE, 0, ZERO, 1);
    for (unsigned i = 0; i < 10; i += 2)
        emit(j, 0xa9400000 | (2 + i) << 15 | (CPU + i + 1) << 10 | STACK_POINTER << 5 | (CPU + i));
    emit(j, 0xa8c00000 | FRAME / 8 << 15 | LINK << 10 | STACK_POINTER << 5 | LEFT);
    emit(j, 0xd65f03c0); /* ret */

    /* W0 is the EIP of the instruction, W1 that of the next one and W2 as above. */
    j->interpret = j->at;
    emit(j, 0xf9000000 | 96 / 8 << 10 | STACK_POINTER << 5 | LINK);
    store_variable(j, T0, offsetof(Cpu, eip));
    store_variable(j, T2, offsetof(Cpu, begun));
    store_long(j, LEFT, offsetof(Cpu, left));
    save_registers(j, true);
    op3(j, ORR | WIDE, 0, ZERO, CPU);
    move_pointer(j, 16, (uintptr_t)step);
    emit(j, 0xd63f0000 | 16 << 5); /* blr x16 */
    save_registers(j, false);
    load_pointer(j, LEFT, offsetof(Cpu, left));
    load_pointer(j, MAP, offsetof(Cpu, code_map));
    uint32_t *stay = branch_if_zero(j, T0, true);
    load_variable(j, T0, offsetof(Cpu, eip));
    load_variable(j, T2, offsetof(Cpu, begun));
    move_immediate(j, T1, 0);
    branch(j, j->leave);
    land(stay, j->at);
    emit(j, 0xf9400000 | 96 / 8 << 10 | STACK_POINTER << 5 | LINK);
    emit(j, 0xd65f03c0);

    /* A block has used up the cycles. W0 is the next EIP. */
    j->expired = j->at;
    move_pointer(j, T1, (uintptr_t)&expired_site);
    move_immediate(j, T2, 0);
    branch(j, j->leave);

    /* W0 is the target of a jump that depends on the program. */
    j->find = j->at;
    land_near(branch_if_expired(j), j->expired);
    move_pointer(j, T3, (uintptr_t)j->table);
    load_variable(j, T1, offsetof(Cpu, key));
    op3_shifted(j, ORR | WIDE, T1, T0, T1, 32);
    logic_immediate(j, AND, T2, T0, TABLE_SIZE - 1, T4);
    op3_shifted(j, ADD | WIDE, T3, T3, T2, 4);
    emit(j, 0xa9400000 | T4 << 10 | T3 << 5 | T2); /* ldp x2,x4,[x3] */
    op3(j, SUBS | WIDE, ZERO, T2, T1);
    uint32_t *missing = branch_if(j, NE);
    emit(j, 0xd61f0000 | T4 << 5);
    land(missing, j->at);
    move_immediate(j, T1, 0);
    move_immediate(j, T2, 0);
    branch(j, j->leave);

    /* A store may have changed code. Keeps the flags, and returns whether it did. */
    j->written = j->at;
    emit(j, 0xd53b4200 | T1); /* mrs x1,nzcv */
    emit(j, 0xa9000000 | 96 / 8 << 15 | T1 << 10 | STACK_POINTER << 5 | LINK);
    op3(j, ORR | WIDE, 0, ZERO, CPU);
    move(j, T1, ADDRESS);
    move_pointer(j, 16, (uintptr_t)look_at_written);
    emit(j, 0xd63f0000 | 16 << 5);
    load_pointer(j, MAP, offsetof(Cpu, code_map));
    emit(j, 0xa9400000 | 96 / 8 << 15 | T1 << 10 | STACK_POINTER << 5 | LINK);
    emit(j, 0xd51b4200 | T1); /* msr nzcv,x1 */
    emit(j, 0xd65f03c0);

    j->start = j->at;
    __builtin___clear_cache((char *)j->code, (char *)j->at);
    /* A union because C has no such cast. */
    union {
        uint32_t *data;
        uint32_t *(*function)(Cpu *, const uint32_t *);
    } entry = { .data = enter };
    j->enter = entry.function;
}

/* Blocks */

static void start_over(Jit *j)
{
    j->at = j->start;
    j->block_count = 0;
    j->changed = false;
    j->key_count = 0;
    memset(j->buckets, 0xff, sizeof j->buckets);
    memset(j->key_buckets, 0xff, sizeof j->key_buckets);
    memset(j->table, 0xff, sizeof j->table);
    memset(j->map, 0, (j->size >> JIT_MAP_SHIFT) + 1);
    memset(j->writes, 0, (j->size >> JIT_MAP_SHIFT) + 1);
}

/* Sets the CPU's key. Returns whether it is another one. */
static bool find_key(Cpu *c)
{
    Jit *j = c->jit;
    Key key = { .code_base = c->base[CS], .is_protected = c->is_protected, .small = c->small,
                .small_stack = c->stack_mask == 0xffff };
    if (c->is_protected)
        for (unsigned i = ES; i <= GS; ++i)
            key.zero |= (unsigned)(!c->base[i] && i != CS) << i;
    const uint32_t before = c->key;
    int *bucket = &j->key_buckets[(key.code_base >> 4 ^ key.zero << 4) % KEY_BUCKETS];
    for (int k = *bucket; k >= 0; k = j->keys[k].next) {
        const Key *known = &j->keys[k];
        if (known->code_base == key.code_base && known->zero == key.zero && known->small == key.small &&
            known->small_stack == key.small_stack && known->is_protected == key.is_protected) {
            c->key = (uint32_t)k;
            return c->key != before;
        }
    }
    if (j->key_count == MAX_KEYS) {
        j->changed = true; /* Later, as translated code may be running. */
        return true;
    }
    key.next = *bucket;
    *bucket = j->key_count;
    c->key = (uint32_t)j->key_count;
    j->keys[j->key_count++] = key;
    return true;
}

/* Whether an instruction may be in memory that changes all the time. */
static bool is_restless(const Jit *j, uint32_t address)
{
    return j->writes[address >> JIT_MAP_SHIFT] >= MAX_WRITES ||
           j->writes[(address + 15) >> JIT_MAP_SHIFT] >= MAX_WRITES;
}

/* Needs room for the largest block. */
static Block *translate(Cpu *c)
{
    Jit *j = c->jit;
    static _Thread_local Instruction list[MAX_INSTRUCTIONS];
    static _Thread_local Emitter emitter;
    Emitter *e = &emitter;
    const Key *key = &j->keys[c->key];
    e->c = c;
    e->j = j;
    e->key = key;
    e->stub_count = 0;
    e->eip = c->eip;
    uint32_t base = key->code_base, eip = c->eip;
    int count = 0;
    do {
        decode(c, key, eip, &list[count]);
        eip = list[count].next;
    } while (!ends_block(&list[count++]) && count < MAX_INSTRUCTIONS &&
             is_code(c, base + eip) && !is_restless(j, base + eip));
    const Instruction *last = &list[count - 1];
    uint8_t used = MOST;
    if (last->op == OP_JCC || last->op == OP_LOOP || last->op == OP_JECXZ)
        used = flags_used(c, key, last->next, 2) | flags_used(c, key, last->immediate, 2);
    else if (last->op == OP_JMP || last->op == OP_CALL)
        used = flags_used(c, key, last->immediate, 2);
    plan_flags(list, count, used);

    Block *block = &j->blocks[j->block_count];
    uint32_t *begin = j->at;
    *block = (Block){ .address = base + c->eip, .eip = c->eip, .key = c->key, .code = begin };
    /* The interpreter's instructions at the end have no known length. */
    block->end = last->next ? base + last->next : base + last->eip + 15;
    int *bucket = &j->buckets[(block->eip ^ block->key << 9) % BUCKETS];
    block->next = *bucket;
    *bucket = j->block_count++;

    Native native = NATIVE_NONE;
    for (int k = 0; k < count; ++k) {
        const uint32_t *from = j->at;
        emit_instruction(e, &list[k], native);
        for (; from < j->at; ++from)
            j->places[from - j->code] = list[k].eip;
        if (native_kind(&list[k]) != NATIVE_NONE)
            native = native_kind(&list[k]);
    }
    if (!ends_block(last)) {
        /* The interpreter goes on. */
        move_immediate(j, T0, last->next);
        move_immediate(j, T1, 0);
        move_immediate(j, T2, last->next - e->eip);
        branch(j, j->leave);
    }

    /* The first ones, as their distance is limited. */
    for (int k = 0; k < e->stub_count; ++k)
        if (e->stubs[k].kind == STUB_EXPIRED) {
            land_near(e->stubs[k].site, j->at);
            move_immediate(j, T0, e->stubs[k].eip);
            branch(j, j->expired);
        }
    block->gone = j->at;
    move_immediate(j, T0, block->eip);
    branch(j, j->find);
    for (int k = 0; k < e->stub_count; ++k) {
        const Stub *stub = &e->stubs[k];
        if (stub->kind == STUB_LINK) {
            put_branch(stub->site, j->at);
            /* adr x1,site */
            uint32_t distance = (uint32_t)(stub->site - j->at);
            emit(j, 0x10000000 | (distance & 0x7ffff) << 5 | T1);
            move_immediate(j, T0, stub->eip);
            move_immediate(j, T2, 0);
            branch(j, j->leave);
        } else if (stub->kind == STUB_WRITTEN) {
            land(stub->site, j->at);
            call(j, j->written);
            land(branch_if_zero(j, T0, true), stub->site + 1);
            move_immediate(j, T0, stub->eip);
            move_immediate(j, T1, 0);
            move_immediate(j, T2, stub->eip - e->eip);
            branch(j, j->leave);
        }
    }
    block->code_end = j->at;
    /* From 7 bytes before, for stores that begin there. */
    uint32_t first = block->address < 7 ? 0 : block->address - 7;
    for (uint32_t at = first >> JIT_MAP_SHIFT; at <= (block->end - 1) >> JIT_MAP_SHIFT; ++at)
        c->code_map[at] = 1;
    __builtin___clear_cache((char *)begin, (char *)j->at);
    return block;
}

/* Jumps to the block look for another one from now on. The memory stays, as this may be
   the block that runs. */
static void discard(Jit *j, Block *block)
{
    put_branch(block->code, block->gone);
    __builtin___clear_cache((char *)block->code, (char *)(block->code + 1));
    Target *target = &j->table[block->eip % TABLE_SIZE];
    if (target->code == block->code)
        target->tag = UINT64_MAX;
    block->end = 0;
    ++j->epoch;
}

/* Whether there was one that contains any of these bytes. */
static bool discard_range(Jit *j, uint32_t address, uint32_t size)
{
    const uint32_t before = j->epoch;
    for (int i = 0; i < j->block_count; ++i) {
        Block *b = &j->blocks[i];
        if (b->end && b->address < address + size && address < b->end)
            discard(j, b);
    }
    return j->epoch != before;
}

bool jit_written(Cpu *c, uint32_t address, uint32_t size)
{
    Jit *j = c->jit;
    uint32_t piece = address >> JIT_MAP_SHIFT;
    bool found = false;
    if (j->writes[piece] < MAX_WRITES && ++j->writes[piece] == MAX_WRITES) {
        found = discard_range(j, piece << JIT_MAP_SHIFT, (1u << JIT_MAP_SHIFT) + 7);
        c->code_map[piece] = 0;
        /* The end of the last instruction may be in the next piece, which is not looked
           at after a write that begins in this one. is_restless keeps code away. */
    }
    return discard_range(j, address, size) || found;
}

static uint32_t look_at_written(Cpu *c, uint32_t address)
{
    return jit_written(c, address, 4);
}

void jit_changed(Cpu *c, uint32_t address, uint32_t size)
{
    Jit *j = c->jit;
    if (!j || !size || address >= j->size)
        return;
    const uint32_t first = address >> JIT_MAP_SHIFT, last = (address + size - 1) >> JIT_MAP_SHIFT;
    if (memchr(j->map + first, 1, last - first + 1))
        discard_range(j, address, size);
}

void jit_hooked(Cpu *c, uint32_t address)
{
    if (c->jit)
        discard_range(c->jit, address, 1);
}

/* Between the cycles that are left for the translated code and the host's counter. */
static void take_cycles(Cpu *c)
{
    *c->cycles += (uint64_t)(c->left_before - c->left);
    c->left_before = c->left;
}

static void give_cycles(Cpu *c)
{
    const uint64_t cycles = *c->cycles, budget = *c->budget;
    /* The last one that is left ends it. */
    c->left = budget <= cycles ? -1 : budget - cycles > INT64_MAX ? INT64_MAX : (int64_t)(budget - cycles) - 1;
    c->left_before = c->left;
}

static uint32_t step(Cpu *c, uint32_t next)
{
    Jit *j = c->jit;
    const uint32_t epoch = j->epoch;
    take_cycles(c);
    cpu_step(c);
    give_cycles(c);
    /* Without begun it was the end of a block. */
    return !c->begun || c->stop || c->error || c->eip != next || find_key(c) || j->changed ||
           j->epoch != epoch;
}

/* Accesses to the graphics memory and to what is outside of all memory */

/* Which instruction has this code follows from the EIP that is kept for it. */
static void mark_slow(Jit *j, const Block *b, const uint32_t *at)
{
    const uint32_t offset = (uint32_t)(at - j->code);
    j->slow[(j->keys[b->key].code_base + j->places[offset]) % SLOW_SIZE] = 1;
}

static bool answer_fault(Cpu *c, ucontext_t *context)
{
    Jit *j = c->jit;
    uint32_t *at = (uint32_t *)context->uc_mcontext.pc;
    if (at < j->start || at >= j->at)
        return false;
    /* Loads and stores with MEMORY and another register */
    const uint32_t word = *at;
    if ((word & 0x3f20fc00) != 0x38204800 || (word >> 5 & 31) != MEMORY)
        return false;
    typeof(context->uc_mcontext.regs[0]) *regs = context->uc_mcontext.regs;
    const uint32_t size = 1u << (word >> 30), kind = word >> 22 & 3, rt = word & 31;
    const uint32_t address = (uint32_t)regs[word >> 16 & 31];
    c->left = (int64_t)regs[LEFT];
    take_cycles(c);
    if (kind) {
        uint64_t value = cpu_read_slowly(c, address, size);
        if (kind == 3)
            value = size == 1 ? (uint32_t)(int8_t)value : (uint32_t)(int16_t)value;
        if (rt != ZERO)
            regs[rt] = value;
    } else {
        uint64_t value = rt == ZERO ? 0 : regs[rt];
        cpu_write_slowly(c, address, size == 4 ? (uint32_t)value : value & ((1u << 8 * size) - 1), size);
    }
    give_cycles(c);
    /* An error stops the CPU at the end of the block. */
    regs[LEFT] = c->error ? (uint64_t)-1 : (uint64_t)c->left;
    context->uc_mcontext.pc += 4;

    for (int i = 0; i < j->block_count; ++i) {
        Block *b = &j->blocks[i];
        if (!b->end || at < b->code || at >= b->code_end)
            continue;
        mark_slow(j, b, at);
        discard(j, b);
        break;
    }
    return true;
}

static void on_fault(int number, siginfo_t *info, void *context)
{
    Cpu *c = current;
    uintptr_t address = (uintptr_t)info->si_addr;
    if (c && address - (uintptr_t)c->memory < REACH && answer_fault(c, context))
        return;
    /* A mistake of this program. It happens again after the return. */
    sigaction(number, &previous_action, NULL);
}

/* The interpreter for a block, or the rest of one. */
static void interpret_block(Cpu *c)
{
    c->whole = true;
    cpu_step(c);
    c->whole = false;
    c->begun = 0;
}

void jit_run(Cpu *c)
{
    Jit *j = c->jit;
    Cpu *const before = current;
    current = c;
    ++j->depth;
    c->begun = 0;
    uint32_t *site = NULL;
    /* What stops the CPU in the middle of a block does so at its end. */
    while (c->begun || (!c->stop && !c->error && !(c->other_flags & FLAG_T))) {
        const uint32_t address = c->base[CS] + c->eip;
        /* Others may be in the middle of what start_over forgets. */
        if (j->depth == 1 && (j->changed || j->limit - j->at < CODE_RESERVE / 4 || j->block_count == MAX_BLOCKS)) {
            start_over(j);
            site = NULL;
        }
        if (c->begun || !is_code(c, address) || is_restless(j, address)) {
            interpret_block(c);
            site = NULL;
            continue;
        }
        find_key(c);
        Block *block = j->changed ? NULL : find_block(j, c->eip, c->key);
        if (!block && !j->changed && j->limit - j->at >= CODE_RESERVE / 4 && j->block_count < MAX_BLOCKS)
            block = translate(c);
        if (!block) {
            if (j->depth > 1)
                interpret_block(c);
            site = NULL;
            continue;
        }
        if (site) {
            put_branch(site, block->code);
            __builtin___clear_cache((char *)site, (char *)(site + 1));
        }
        j->table[c->eip % TABLE_SIZE] = (Target){ (uint64_t)c->key << 32 | c->eip, block->code };
        give_cycles(c);
        site = j->enter(c, block->code);
        take_cycles(c);
        if (site == &expired_site) {
            c->stop = true;
            site = NULL;
        }
    }
    --j->depth;
    current = before;
}

static void free_jit(Jit *j)
{
    if (j->places != MAP_FAILED)
        munmap(j->places, CODE_SIZE);
    if (j->code != MAP_FAILED)
        munmap(j->code, CODE_SIZE);
    if (j->map != MAP_FAILED)
        munmap(j->map, MAP_SIZE);
    if (j->writes != MAP_FAILED)
        munmap(j->writes, MAP_SIZE);
    free(j);
}

static Jit *new_jit(uint8_t *memory)
{
    Jit *j = calloc(1, sizeof *j);
    if (!j)
        return NULL;
    j->memory = memory;
    j->code = mmap(NULL, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    j->places = mmap(NULL, CODE_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    /* Only the pages for the parts in use are ever there. */
    j->map = mmap(NULL, MAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    j->writes = mmap(NULL, MAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (j->code == MAP_FAILED || j->places == MAP_FAILED || j->map == MAP_FAILED || j->writes == MAP_FAILED) {
        free_jit(j);
        return NULL;
    }
    j->limit = j->code + CODE_SIZE / 4;
    emit_common(j);
    start_over(j);
    if (!all) {
        struct sigaction action = { .sa_sigaction = on_fault, .sa_flags = SA_SIGINFO | SA_NODEFER };
        sigaction(SIGSEGV, &action, &previous_action);
    }
    j->next = all;
    all = j;
    return j;
}

bool jit_open(Cpu *c)
{
    if (c->jit || !c->memory || getenv("JETFIGHTER_NO_JIT"))
        return false;
    if (c->graphics_size &&
        mprotect(c->memory + c->graphics, c->graphics_size, PROT_NONE))
        return false;
    Jit *j = all;
    while (j && j->memory != c->memory)
        j = j->next;
    if (!j)
        j = new_jit(c->memory);
    if (!j)
        return false;
    ++j->users;
    if (j->size < c->size)
        j->size = c->size;
    c->jit = j;
    c->code_map = j->map;
    return true;
}

void jit_close(Cpu *c)
{
    Jit *j = c->jit;
    if (!j)
        return;
    c->jit = NULL;
    c->code_map = NULL;
    if (--j->users)
        return;
    Jit **link = &all;
    while (*link != j)
        link = &(*link)->next;
    *link = j->next;
    if (!all)
        sigaction(SIGSEGV, &previous_action, NULL);
    free_jit(j);
}

#endif
