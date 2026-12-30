/* SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */

/* Translates the program's code to that of 64-bit ARM. The interpreter runs what is
   rare, such as ports and interrupts. */

#ifndef JF2_JIT_H
#define JF2_JIT_H

#include "cpu_core.h"

/* The code map has a byte for each piece of memory of this size, which is not 0 if
   there are translations of code in it. */
enum { JIT_MAP_SHIFT = 4 };

/* False if it cannot be used. All CPUs with the same memory share the translations. */
bool jit_open(Cpu *c);
void jit_close(Cpu *c);
/* Runs from c->eip until something stops the CPU. */
void jit_run(Cpu *c);
/* The program has written into a marked piece. Returns whether there was code. */
bool jit_written(Cpu *c, uint32_t address, uint32_t size);
/* The host has. */
void jit_changed(Cpu *c, uint32_t address, uint32_t size);
/* There is another hook at an address, or one less. */
void jit_hooked(Cpu *c, uint32_t address);

#endif
