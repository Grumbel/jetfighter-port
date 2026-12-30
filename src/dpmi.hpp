// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "cpu.h"
#include <array>
#include <cstdint>
#include <map>
#include <vector>

namespace jf2 {

// Everything about one program in protected mode. JetFighter III brings two DOS
// extenders, CauseWay for its menus and another for the simulator; both ask for
// a DPMI host. Machine is that host, see dpmi.cpp.
//
// Protected mode runs on a CPU of its own, so that each keeps its registers. Both
// see the same memory, and only one runs.
struct Dpmi {
    // Linear addresses above the 1M of real mode.
    static constexpr std::uint32_t ldt = 0x110000, ldt_size = 0x10000;
    static constexpr std::uint32_t gdt = 0x120000;
    static constexpr std::uint32_t locked_stacks = 0x130000, locked_stack_size = 0x10000;
    static constexpr unsigned locked_stack_count = 4;
    // Not lower: programs have pointers up to some megabytes before their start,
    // and CauseWay takes a file for damaged where one of these is below 0.
    static constexpr std::uint32_t heap = 0x1000000, heap_size = 32 << 20;
    static constexpr std::uint32_t memory_end = heap + heap_size;
    static constexpr std::uint32_t frame_buffer = 0xe0000000;

    struct Registers { // of either CPU
        // In the order of the structure for simulated interrupts.
        std::uint32_t edi = 0, esi = 0, ebp = 0, ebx = 0, edx = 0, ecx = 0, eax = 0, esp = 0;
        std::uint32_t eip = 0, eflags = 0;
        std::uint16_t cs = 0, ds = 0, es = 0, fs = 0, gs = 0, ss = 0;
        template <class Io> void state(Io &io) {
            io(edi, esi, ebp, ebx, edx, ecx, eax, esp, eip, eflags, cs, ds, es, fs, gs, ss);
        }
    };
    struct Address {
        std::uint16_t selector = 0;
        std::uint32_t offset = 0;
        template <class Io> void state(Io &io) { io(selector, offset); }
    };
    // What to return to from code that the host called.
    struct Frame {
        enum Kind {
            interrupt,  // DOS or BIOS answers an INT of protected mode
            hardware,   // the same for an IRQ, which leaves the registers alone
            simulated,  // INT 31h/0300h to 0302h
            irq_direct, // an IRQ handler in protected mode, from protected mode
            irq_up,     // the same from real mode
            callback,   // protected mode, called from real mode
        } kind = interrupt;
        Registers real, wide;      // before the call
        std::uint32_t address = 0; // of the register structure
        bool on_stack = false;     // the caller's flags are in an INT frame
        template <class Io> void state(Io &io) { io(kind, real, wide, address, on_stack); }
    };
    struct Callback {
        bool used = false;
        Address procedure, registers;
        template <class Io> void state(Io &io) { io(used, procedure, registers); }
    };

    uc_engine *uc = nullptr;
    bool client = false;    // a program has entered protected mode
    bool active = false;    // and the CPU is in it now
    bool wide = false;      // it is a 32-bit program
    std::uint16_t psp = 0, environment = 0;
    std::array<Address, 256> interrupts{};
    std::array<Address, 32> exceptions{};
    std::array<bool, 256> hooked{};
    std::vector<bool> selectors;
    std::map<std::uint32_t, std::uint32_t> blocks; // memory in use, by address
    std::map<std::uint16_t, std::uint16_t> dos_blocks; // selector to segment
    std::array<Callback, 16> callbacks{};
    std::vector<Frame> frames;
    unsigned stacks_used = 0; // locked stacks

    template <class Io> void state(Io &io) { // but for the CPU
        io(client, active, wide, psp, environment, interrupts, exceptions, hooked, selectors,
           blocks, dos_blocks, callbacks, frames, stacks_used);
    }
};

} // namespace jf2
