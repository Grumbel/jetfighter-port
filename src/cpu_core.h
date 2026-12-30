/* SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */

/* The state of the CPU, for the interpreter (cpu.c) and the translator (jit.c). */

#ifndef JF2_CPU_CORE_H
#define JF2_CPU_CORE_H

#include "cpu.h"

enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
enum { ES, CS, SS, DS, FS, GS };
enum { FLAG_C = 1, FLAG_P = 4, FLAG_A = 0x10, FLAG_Z = 0x40, FLAG_S = 0x80, FLAG_T = 0x100,
       FLAG_D = 0x400, FLAG_O = 0x800 };
enum { FILTER_SIZE = 4096 };

typedef struct {
    double value;
    /* Programs copy 64-bit integers through the FPU, which needs all bits. */
    int64_t integer;
    bool exact;
} Real;

typedef struct {
    uint32_t address;
    uc_hook id;
    void (*callback)(uc_engine *, uint64_t, uint32_t, void *);
    void *user;
} CodeHook;

struct uc_struct {
    uint32_t r[8];
    uint32_t base[6];
    /* Flags are kept as the last result, sign-extended, and carries. Bit 31
       of the carries is CF and bit 30 is CF ^ OF. Bit 3 is AF. Bit 0 inverts
       SF and bits 8 to 15 change the byte whose parity is PF. */
    uint32_t result, carries;
    uint32_t other_flags; /* The rest, in place. */
    uint8_t *memory;
    /* Accesses within the main memory but outside of the hole for the graphics
       memory are fast. The hole begins 7 bytes early, for the longest access. */
    uint32_t size, hole, hole_size;
    uint32_t fetch_limit;
    uint32_t stack_mask; /* A stack segment has 16 or 32 bits. */
    uint32_t eip;
    uint16_t selector[6];
    bool is_protected;
    bool small; /* A 16-bit code segment. */
    bool stop;
    bool interrupted; /* The last instruction is not one to step after. */
    uc_err error;
    uint32_t gdt, gdt_limit, ldt, ldt_limit;
    uint32_t debug[8];

    uint64_t *cycles, own_cycles;
    const uint64_t *budget;
    uint64_t own_budget;
    uint64_t (*time)(void *);
    void *time_user;
    uint64_t (*steady)(void *, uint32_t, uint32_t);
    void *steady_user;

    Real st[8];
    unsigned top;
    uint8_t empty; /* A bit for each physical register. */
    uint16_t control, status;

    /* The piece of memory besides the main one. */
    uint8_t *more;
    uint32_t more_begin, more_size;
    uint32_t graphics, graphics_size;
    uc_cb_mmio_read_t graphics_read;
    uc_cb_mmio_write_t graphics_write;

    void (*on_interrupt)(uc_engine *, uint32_t, void *);
    uint32_t (*on_in)(uc_engine *, uint32_t, int, void *);
    void (*on_out)(uc_engine *, uint32_t, int, uint32_t, void *);
    bool (*on_invalid)(uc_engine *, void *);
    void (*on_write)(uc_engine *, uc_mem_type, uint64_t, int, int64_t, void *);
    void *interrupt_user, *in_user, *out_user, *invalid_user, *write_user;
    void *graphics_read_user, *graphics_write_user;
    CodeHook *hooks;
    size_t hook_count, last_hook;
    uint8_t filter[FILTER_SIZE]; /* By the low bits of the address. */

    /* What a call that runs one instruction leaves for the next: how many bytes of
       the block it has behind it. The time that a block takes follows from its size. */
    uint32_t begun;
    bool whole; /* Such a call runs the rest of the block. */

    /* For jit.c. The map is NULL if nothing is translated. */
    struct Jit *jit;
    uint8_t *code_map;
    uint32_t key;
    int64_t left, left_before; /* Cycles until the budget is used up. */
};

typedef struct uc_struct Cpu;

/* Runs one instruction, or the rest of a block. */
void cpu_step(Cpu *c);
/* Accesses that need more than the main memory. */
uint64_t cpu_read_slowly(Cpu *c, uint32_t address, uint32_t size);
void cpu_write_slowly(Cpu *c, uint32_t address, uint64_t value, uint32_t size);

#endif
