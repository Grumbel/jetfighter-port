/* SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#ifndef JF2_CPU_H
#define JF2_CPU_H

/* The CPU: an interpreter for real mode and for programs in protected mode. It
   comes from Papyrus Legends and has the part of Unicorn's interface that this
   program uses, so that tests/cpu.sh can compare the two. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#else
#include <stdbool.h>
#endif

typedef struct uc_struct uc_engine;
typedef size_t uc_hook;

typedef enum { UC_ARCH_X86 = 4 } uc_arch;
/* Real mode, and protected mode with segments of 16 and 32 bits. */
typedef enum { UC_MODE_16 = 1 << 1, UC_MODE_32 = 1 << 2 } uc_mode;
typedef enum {
    UC_ERR_OK,
    UC_ERR_NOMEM,
    UC_ERR_ARG,
    UC_ERR_MEMORY,
    UC_ERR_INSN_INVALID,
    UC_ERR_EXCEPTION, /* Also for a selector that cannot be loaded. */
} uc_err;

typedef enum { UC_MEM_WRITE = 17 } uc_mem_type;

enum {
    UC_PROT_ALL = 7,
    UC_HOOK_INTR = 1 << 0, /* Interrupts and exceptions other than 6. */
    UC_HOOK_INSN = 1 << 1,
    UC_HOOK_CODE = 1 << 2, /* For a single address. */
    UC_HOOK_MEM_WRITE = 1 << 11,
    UC_HOOK_INSN_INVALID = 1 << 14,
    UC_X86_INS_IN = 1,
    UC_X86_INS_OUT,
};

enum {
    /* In the order of the instruction encoding. */
    UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
    UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI,
    UC_X86_REG_ES, UC_X86_REG_CS, UC_X86_REG_SS, UC_X86_REG_DS, UC_X86_REG_FS, UC_X86_REG_GS,
    UC_X86_REG_AX, UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_BX,
    UC_X86_REG_SP, UC_X86_REG_BP, UC_X86_REG_SI, UC_X86_REG_DI,
    UC_X86_REG_AL, UC_X86_REG_CL, UC_X86_REG_DL, UC_X86_REG_BL,
    UC_X86_REG_AH, UC_X86_REG_CH, UC_X86_REG_DH, UC_X86_REG_BH,
    UC_X86_REG_EIP, UC_X86_REG_EFLAGS, UC_X86_REG_IP, UC_X86_REG_FLAGS,
    UC_X86_REG_GDTR, UC_X86_REG_LDTR,
    UC_X86_REG_FPCW, UC_X86_REG_FPSW, UC_X86_REG_FPTAG,
};

typedef struct {
    uint16_t selector;
    uint64_t base;
    uint32_t limit, flags;
} uc_x86_mmr;

typedef uint64_t (*uc_cb_mmio_read_t)(uc_engine *uc, uint64_t offset, unsigned size, void *user);
typedef void (*uc_cb_mmio_write_t)(uc_engine *uc, uint64_t offset, unsigned size, uint64_t value,
                                   void *user);

uc_err uc_open(uc_arch arch, uc_mode mode, uc_engine **uc);
uc_err uc_close(uc_engine *uc);
const char *uc_strerror(uc_err error);

/* First the main memory, which begins at 0, then maybe one more piece. The
   graphics memory may lie on top of the main memory. */
uc_err uc_mem_map_ptr(uc_engine *uc, uint64_t address, uint64_t size, uint32_t permissions,
                      void *memory);
uc_err uc_mmio_map(uc_engine *uc, uint64_t address, size_t size, uc_cb_mmio_read_t read,
                   void *read_user, uc_cb_mmio_write_t write, void *write_user);
uc_err uc_mem_read(uc_engine *uc, uint64_t address, void *bytes, size_t size);
uc_err uc_mem_write(uc_engine *uc, uint64_t address, const void *bytes, size_t size);

/* The size of the value is that of the register. */
uc_err uc_reg_read(uc_engine *uc, int reg, void *value);
uc_err uc_reg_write(uc_engine *uc, int reg, const void *value);

/* Not in Unicorn: all that the program can notice of the CPU, but for the memory. To be
   used while it does not run. What a segment register has loaded is part of it, so
   restoring one does not look at the descriptor tables. */
typedef struct {
    uint32_t r[8], base[6], debug[8];
    uint32_t result, carries, other_flags, stack_mask, eip;
    uint32_t gdt, gdt_limit, ldt, ldt_limit, top;
    double real[8];
    int64_t integer[8];
    uint16_t selector[6], control, status;
    uint8_t exact[8], empty, small;
} uc_state;
void uc_save(const uc_engine *uc, uc_state *state);
void uc_restore(uc_engine *uc, const uc_state *state);

uc_err uc_hook_add(uc_engine *uc, uc_hook *hook, int type, void *callback, void *user,
                   uint64_t begin, uint64_t end, ...);
uc_err uc_hook_del(uc_engine *uc, uc_hook hook); /* Only for UC_HOOK_CODE. */

/* Not in Unicorn: the CPU adds what it executes to cycles, about one for each
   instruction, however often a string instruction repeats, and stops at the end
   of a block once that reaches budget. RDTSC calls time. */
void uc_set_clock(uc_engine *uc, uint64_t *cycles, const uint64_t *budget,
                  uint64_t (*time)(void *user), void *user);

/* Not in Unicorn either: steady says for how many cycles from now, at least, these bits
   of a port will stay as they are. Loops that only wait for one of them are skipped until
   then. The program cannot tell: it gets the same values at the same cycles. */
void uc_set_steady(uc_engine *uc, uint64_t (*steady)(void *user, uint32_t port, uint32_t bits),
                   void *user);

/* As in Unicorn, begin is a linear address in real mode, but EIP in protected
   mode. Only with a count does it stop at the linear address until. */
/* Translates the program for this computer's processor from now on, if this was compiled
   for one that src/jit.c knows. The memory has to be that of GuestMemory (platform.hpp),
   and all of it has to be mapped already. */
bool uc_translate(uc_engine *uc);
uc_err uc_emu_start(uc_engine *uc, uint64_t begin, uint64_t until, uint64_t timeout, size_t count);
/* From a hook: stops at the end of the block. */
uc_err uc_emu_stop(uc_engine *uc);

#ifdef __cplusplus
}
#endif

#endif
