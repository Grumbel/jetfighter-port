// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The DPMI 0.9 host: protected mode for programs with a DOS extender.

#include "dpmi.hpp"
#include "machine.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <sys/mman.h>

namespace jf2 {
namespace {

using Registers = Dpmi::Registers;
using Frame = Dpmi::Frame;

constexpr std::uint16_t rom = 0xf000;
// In the ROM segment, which protected mode sees through rom_selector.
// Default interrupt handlers and exception handlers, then single traps.
constexpr std::uint32_t handlers = 0x8000, handler_size = 8, faults = 0x8800, traps = 0x9000,
                        trap_size = 4;
constexpr unsigned trap_number = 0xf8;
enum Trap : unsigned {
    enter,            // real mode calls it to switch for the first time
    real_return,      // where called real-mode code returns to
    raw_to_protected, // the raw mode switches
    raw_to_real,
    irq_return, // where interrupt handlers in protected mode return to
    fault_return,
    callback_return,
    ring3,          // reached once, when the CPU is set up
    save_state,     // nothing to save: a far return
    first_callback, // real mode calls these
    set_window = Vga::svga_number, // the function that VESA mode information names
    bad_selector,                  // loads a selector that is not there
};

constexpr unsigned first_selector = 16; // below are the host's
constexpr std::uint16_t selector_of(unsigned index) { return std::uint16_t(index * 8 + 7); }
constexpr std::uint16_t rom_selector = selector_of(1), stack_selector = selector_of(2);

constexpr std::uint8_t code_rights = 0xfa, data_rights = 0xf2;
constexpr std::uint32_t arithmetic_flags = 0x8d5, interrupt_flag = 0x200, trap_flag = 0x100,
                        nested_flag = 0x4000;
// What two changes of the mode and a handler took on a Pentium, about.
constexpr unsigned reflect_cycles = 2000;
constexpr std::uint32_t real_stack = 0xf000, real_stack_size = 0x800; // tops, going down

constexpr std::array<int, 16> register_ids{
    UC_X86_REG_EDI, UC_X86_REG_ESI, UC_X86_REG_EBP,    UC_X86_REG_EBX,
    UC_X86_REG_EDX, UC_X86_REG_ECX, UC_X86_REG_EAX,    UC_X86_REG_ESP,
    UC_X86_REG_EIP, UC_X86_REG_EFLAGS, UC_X86_REG_SS,  UC_X86_REG_CS,
    UC_X86_REG_DS,  UC_X86_REG_ES,  UC_X86_REG_FS,     UC_X86_REG_GS};

struct DpmiError {
    std::uint16_t code;
};

} // namespace

// ---------------------------------------------------------------- access

std::uint32_t Machine::wide_reg(int id) const {
    std::uint32_t value = 0;
    check(uc_reg_read(dpmi_->uc, id, &value));
    return value;
}
void Machine::wide_reg(int id, std::uint32_t value) {
    check(uc_reg_write(dpmi_->uc, id, &value));
}
void Machine::wide_half(int id, std::uint16_t value) {
    check(uc_reg_write(dpmi_->uc, id, &value));
}

Registers Machine::registers(bool of_protected) const {
    Registers r;
    std::uint32_t *const fields[]{&r.edi, &r.esi, &r.ebp, &r.ebx, &r.edx,
                                  &r.ecx, &r.eax, &r.esp, &r.eip, &r.eflags};
    std::uint16_t *const segments[]{&r.ss, &r.cs, &r.ds, &r.es, &r.fs, &r.gs};
    uc_engine *const uc = of_protected ? dpmi_->uc : uc_;
    for (unsigned i = 0; i < 10; ++i)
        check(uc_reg_read(uc, register_ids[i], fields[i]));
    for (unsigned i = 0; i < 6; ++i)
        check(uc_reg_read(uc, register_ids[10 + i], segments[i]));
    return r;
}

void Machine::registers(bool of_protected, const Registers &r) {
    const std::uint32_t *const fields[]{&r.edi, &r.esi, &r.ebp, &r.ebx, &r.edx,
                                        &r.ecx, &r.eax, &r.esp, &r.eip, &r.eflags};
    const std::uint16_t *const segments[]{&r.ss, &r.cs, &r.ds, &r.es, &r.fs, &r.gs};
    uc_engine *const uc = of_protected ? dpmi_->uc : uc_;
    // CS decides how SS is used, so the segments go first.
    for (unsigned i = 0; i < 6; ++i)
        if (const auto error = uc_reg_write(uc, register_ids[10 + i], segments[i])) {
            // A data register may still hold a selector that is gone by now.
            const std::uint16_t none = 0;
            if (i < 2)
                throw std::runtime_error("cannot load selector " + std::to_string(*segments[i]));
            check(error == UC_ERR_EXCEPTION ? uc_reg_write(uc, register_ids[10 + i], &none)
                                            : error);
        }
    for (unsigned i = 0; i < 10; ++i)
        check(uc_reg_write(uc, register_ids[i], fields[i]));
}

std::uint32_t Machine::wide_peek(std::uint32_t address, unsigned size) const {
    std::uint32_t value = 0;
    check(uc_mem_read(dpmi_->uc, address, &value, size));
    return value;
}
void Machine::wide_poke(std::uint32_t address, unsigned size, std::uint32_t value) {
    if (address < 0x100000)
        write(address, std::span(reinterpret_cast<const std::uint8_t *>(&value), size));
    else
        check(uc_mem_write(dpmi_->uc, address, &value, size));
}

std::uint64_t Machine::descriptor(std::uint16_t selector) const {
    std::uint64_t value = 0;
    std::memcpy(&value, memory_ + Dpmi::ldt + (selector & ~7u), 8);
    return value;
}
void Machine::descriptor(std::uint16_t selector, std::uint64_t value) {
    std::memcpy(memory_ + Dpmi::ldt + (selector & ~7u), &value, 8);
    // A segment register keeps what it was loaded with, so load it again.
    for (int id : {UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_FS, UC_X86_REG_GS, UC_X86_REG_SS}) {
        std::uint16_t loaded = 0;
        check(uc_reg_read(dpmi_->uc, id, &loaded));
        if (loaded == selector)
            uc_reg_write(dpmi_->uc, id, &loaded);
    }
}

std::uint32_t Machine::segment_base(std::uint16_t selector) const {
    const auto d = descriptor(selector);
    return std::uint32_t(((d >> 16) & 0xffffff) | ((d >> 32) & 0xff000000));
}
void Machine::segment_base(std::uint16_t selector, std::uint32_t base) {
    descriptor(selector, (descriptor(selector) & 0x00ffff000000ffffull) |
                             (std::uint64_t(base & 0xffffff) << 16) |
                             (std::uint64_t(base >> 24) << 56));
}
static std::uint64_t with_limit(std::uint64_t descriptor, std::uint32_t limit) {
    const bool pages = limit > 0xfffff;
    const std::uint64_t stored = pages ? limit >> 12 : limit;
    descriptor &= ~0x008f00000000ffffull;
    return descriptor | (stored & 0xffff) | ((stored >> 16) << 48) | (std::uint64_t(pages) << 55);
}

std::uint16_t Machine::new_selectors(unsigned count) {
    auto &used = dpmi_->selectors;
    for (unsigned first = first_selector; first + count <= used.size(); ++first) {
        if (std::any_of(used.begin() + first, used.begin() + first + count, [](bool b) { return b; }))
            continue;
        for (unsigned i = 0; i < count; ++i) {
            used[first + i] = true;
            descriptor(selector_of(first + i), std::uint64_t(data_rights) << 40);
        }
        return selector_of(first);
    }
    throw DpmiError{0x8011};
}

std::uint16_t Machine::new_segment(std::uint32_t base, std::uint32_t limit, std::uint8_t rights,
                                   bool wide) {
    const auto selector = new_selectors(1);
    descriptor(selector, with_limit((std::uint64_t(rights) << 40) | (std::uint64_t(wide) << 54),
                                    limit));
    segment_base(selector, base);
    return selector;
}

// ---------------------------------------------------------------- set-up

void Machine::install_protected_rom() {
    auto stub = [&](std::uint32_t offset, unsigned number, std::uint8_t last) {
        const std::uint8_t code[]{0xcd, std::uint8_t(number), last};
        write(rom * 16u + offset, code);
    };
    for (unsigned n = 0; n < 256; ++n)
        stub(handlers + n * handler_size, n, 0xcf);
    for (unsigned n = 0; n < 32; ++n)
        stub(faults + n * trap_size, trap_number, 0xcb);
    for (unsigned n = 0; n < first_callback + 16; ++n)
        stub(traps + n * trap_size, trap_number, 0xcb);
    poke8(rom * 16u + traps + save_state * trap_size, 0xcb);
    stub(traps + set_window * trap_size, trap_number, 0xcb);
    poke8(rom * 16u + traps + bad_selector * trap_size, 0x8e); // MOV DS, AX
    poke8(rom * 16u + traps + bad_selector * trap_size + 1, 0xd8);
}

void Machine::create_protected_cpu() {
    dpmi_ = std::make_unique<Dpmi>();
    check(uc_open(UC_ARCH_X86, UC_MODE_32, &dpmi_->uc));
    uc_engine *const uc = dpmi_->uc;
    check(uc_mem_map_ptr(uc, 0, 0xa0000, UC_PROT_ALL, memory_));
    map_graphics(uc);
    check(uc_mem_map_ptr(uc, 0xb0000, Dpmi::memory_end - 0xb0000, UC_PROT_ALL,
                         memory_ + 0xb0000));
    check(uc_mem_map_ptr(uc, Dpmi::frame_buffer, Vga::svga_memory_size, UC_PROT_ALL,
                         vga_.svga_memory().data()));
    add_hooks(uc, true);
    install_protected_rom();

    const uc_x86_mmr table{0, Dpmi::ldt, Dpmi::ldt_size - 1, 0x8200};
    check(uc_reg_write(uc, UC_X86_REG_LDTR, &table));
    // DOS/4GW reads the data of the BIOS through selector 40h, as under Windows.
    const std::uint64_t bios_data = with_limit(std::uint64_t(data_rights | 1) << 40, 0xffff) |
                                    (std::uint64_t(0x400) << 16);
    std::memcpy(memory_ + Dpmi::gdt + 0x40, &bios_data, 8);
    const uc_x86_mmr global{0, Dpmi::gdt, 0x47, 0};
    check(uc_reg_write(uc, UC_X86_REG_GDTR, &global));
    auto fixed = [&](std::uint16_t selector, std::uint32_t base, std::uint32_t limit,
                     std::uint8_t rights) {
        const auto d = with_limit((std::uint64_t(rights) << 40) | (1ull << 54), limit);
        std::memcpy(memory_ + Dpmi::ldt + (selector & ~7u), &d, 8);
        segment_base(selector, base);
    };
    fixed(rom_selector, rom * 16u, 0xffff, code_rights);
    fixed(stack_selector, 0, 0xffffffff, data_rights);
    // The CPU begins in ring 0. Only a return to ring 3 gets it there. Its stack
    // segment has 16 bits at first.
    const std::uint32_t esp = real_stack - 0x100;
    const std::uint32_t frame[]{traps + ring3 * trap_size, rom_selector, 0x3202, esp,
                                stack_selector};
    check(uc_mem_write(uc, esp, frame, sizeof frame));
    wide_reg(UC_X86_REG_ESP, esp);
    const auto status =
        uc_emu_start(uc, rom * 16u + handlers + 2, 0xffffffff, 0, 0); // an IRET
    if (!failure_.empty())
        throw std::runtime_error(failure_);
    check(status);
    find_pending_exception();
}

// Unicorn hands exceptions to a hook and never notes that they were delivered, so
// that the second one becomes a double fault. The mark is in the saved state
// of the CPU: the one number that a first fault turns from -1 into 13.
void Machine::find_pending_exception() {
    auto &d = *dpmi_;
    const std::size_t size = uc_context_size(d.uc);
    check(uc_context_alloc(d.uc, &d.context));
    auto state = [&] {
        check(uc_context_save(d.uc, d.context));
        const auto *bytes = reinterpret_cast<const std::uint8_t *>(d.context);
        return std::vector<std::uint8_t>(bytes, bytes + size);
    };
    const auto before = state();
    wide_reg(UC_X86_REG_EAX, Dpmi::ldt_size - 1); // a selector without a descriptor
    d.probing = true;
    check(uc_emu_start(d.uc, traps + bad_selector * trap_size, 0xffffffff, 0, 0));
    d.probing = false;
    const auto after = state();
    unsigned found = 0;
    for (std::size_t at = 0; at + 4 <= size; at += 4) {
        std::int32_t was, is;
        std::memcpy(&was, &before[at], 4);
        std::memcpy(&is, &after[at], 4);
        if (was == -1 && is == 13)
            d.pending_exception = at, ++found;
    }
    if (found != 1)
        throw std::runtime_error("this version of Unicorn keeps its exceptions elsewhere");
    clear_pending_exception();
}

void Machine::clear_pending_exception() {
    auto &d = *dpmi_;
    check(uc_context_save(d.uc, d.context));
    std::memset(reinterpret_cast<std::uint8_t *>(d.context) + d.pending_exception, 0xff, 4);
    check(uc_context_restore(d.uc, d.context));
}

// From the entry point that INT 2Fh/1687h names, called in real mode.
void Machine::enter_protected() {
    auto &d = *dpmi_;
    if (d.client)
        throw std::runtime_error("a second program in protected mode at the same time");
    d.client = true;
    d.wide = reg(UC_X86_REG_AX) & 1;
    d.psp = psp_;
    guest_cursor_.reset();
    d.environment = peek16(psp_ * 16u + 0x2c);
    d.selectors.assign(Dpmi::ldt_size / 8, false);
    d.blocks.clear();
    d.dos_blocks.clear();
    d.callbacks = {};
    d.frames.clear();
    d.stacks_used = 0;
    d.hooked.fill(false);
    std::memset(memory_ + Dpmi::ldt + first_selector * 8, 0,
                Dpmi::ldt_size - first_selector * 8);
    for (unsigned n = 0; n < 256; ++n)
        d.interrupts[n] = {rom_selector, handlers + n * handler_size};
    for (unsigned n = 0; n < 32; ++n)
        d.exceptions[n] = {rom_selector, faults + n * trap_size};

    Registers r = registers(false);
    const std::uint32_t stack = r.ss * 16u;
    const std::uint16_t ip = peek16(stack + (r.esp & 0xffff));
    const std::uint16_t cs = peek16(stack + ((r.esp + 2) & 0xffff));
    r.esp = (r.esp + 4) & 0xffff;
    r.eip = ip;
    const std::uint16_t old_ds = r.ds, old_ss = r.ss;
    r.cs = new_segment(cs * 16u, 0xffff, code_rights, false);
    r.ds = new_segment(old_ds * 16u, 0xffff, data_rights, false);
    // The size of the stack segment follows the kind of program.
    r.ss = old_ss == old_ds && !d.wide ? r.ds
                                       : new_segment(old_ss * 16u, 0xffff, data_rights, d.wide);
    r.es = new_segment(psp_ * 16u, 0xff, data_rights, false);
    r.fs = r.gs = 0;
    r.eflags = (r.eflags & 0xffff & ~(nested_flag | 1)) | 0x3002;
    if (d.environment)
        poke16(psp_ * 16u + 0x2c, new_segment(d.environment * 16u, 0xffff, data_rights, false));
    check(uc_ctl_flush_tb(d.uc)); // this memory held other programs before
    registers(true, r);
    switch_mode(true);
    if (config_.trace)
        std::cerr << "DPMI: " << (d.wide ? "32" : "16") << "-bit program " << program_ << '\n';
}

void Machine::switch_mode(bool to_protected) {
    uc_emu_stop(dpmi_->active ? dpmi_->uc : uc_);
    dpmi_->active = to_protected;
    stop_requested_ = true;
}

void Machine::leave_protected() {
    if (!dpmi_ || !dpmi_->client)
        return;
    poke16(dpmi_->psp * 16u + 0x2c, dpmi_->environment);
    dpmi_->client = false;
    dpmi_->frames.clear();
    if (dpmi_->active)
        switch_mode(false);
    else
        uc_emu_stop(uc_), stop_requested_ = true;
}

// ---------------------------------------------------------------- calls between the modes

// Runs real-mode code at an address, with all else of the registers as they
// are given. It comes back to the trap real_return.
void Machine::call_real(Registers r, std::uint16_t segment, std::uint16_t offset, bool with_flags,
                        std::span<const std::uint16_t> arguments) {
    if (!r.ss && !(r.esp & 0xffff)) {
        // A stack for each level, in memory that DOS does not hand out.
        r.esp = real_stack - std::uint32_t(dpmi_->frames.size() - 1) % 16 * real_stack_size;
        r.ss = 0;
    }
    auto push = [&](std::uint16_t value) {
        r.esp = (r.esp - 2) & 0xffff;
        poke16(r.ss * 16u + r.esp, value);
    };
    for (auto i = arguments.size(); i--;)
        push(arguments[i]);
    if (with_flags)
        push(std::uint16_t(r.eflags));
    push(rom);
    push(traps + real_return * trap_size);
    r.eflags = (r.eflags & ~trap_flag) | 0x3002;
    if (with_flags)
        r.eflags &= ~interrupt_flag;
    r.cs = segment;
    r.eip = offset;
    if (with_flags && segment == rom && serve_directly(r, offset))
        return;
    if (segment != rom)
        check(uc_ctl_flush_tb(uc_)); // protected mode may have written that code
    registers(false, r);
    switch_mode(false);
}

// An interrupt nobody in protected mode takes goes on to DOS or the BIOS.
void Machine::reflect(unsigned number, Frame::Kind kind, bool on_stack) {
    const auto offset = peek16(number * 4), segment = peek16(number * 4 + 2);
    if (!offset && !segment) {
        log_once("INT " + std::to_string(number) + " has no handler in real mode");
        protected_flag(1, true, on_stack);
        return;
    }
    cycles_ += reflect_cycles;
    Frame frame{kind, registers(false), registers(true), 0, on_stack};
    Registers r = frame.wide;
    dpmi_->frames.push_back(frame);
    r.ds = r.es = r.fs = r.gs = r.ss = 0;
    r.esp = 0;
    call_real(r, segment, offset, true);
}

// Most calls end in the host's own stub of an interrupt. Its service can work
// without running any code, which programs that wait for the mouse in a loop need:
// a change of the mode is slow. Not so where it waits or changes the program.
bool Machine::serve_directly(const Registers &r, std::uint16_t offset) {
    const unsigned number = unsigned(offset - stubs) / stub_size, ah = (r.eax >> 8) & 0xff;
    if (offset < stubs || number > 0xff || offset != stubs + number * stub_size)
        return false;
    const bool simple =
        number == 0x10 || number == 0x11 || number == 0x12 || number == 0x15 || number == 0x1a ||
        number == 0x2f || number == 0x33 || (number == 0x16 && (ah & 0xf) == 1) ||
        (number == 0x21 && ah > 0x0c && ah != 0x31 && ah != 0x4b && ah != 0x4c &&
         !(ah == 0x3f && !(r.ebx & 0xffff))); // standard input
    if (!simple)
        return false;
    Registers now = r;
    now.eip = offset + 2u;
    registers(false, now);
    host_service(number);
    now = registers(false);
    now.eflags = (now.eflags & ~0xffffu) | peek16(now.ss * 16u + ((now.esp + 4) & 0xffff));
    now.esp = (now.esp + 6) & 0xffff;
    registers(false, now);
    real_returned();
    return true;
}

void Machine::real_returned() {
    auto &d = *dpmi_;
    if (d.frames.empty())
        throw std::runtime_error("return from real mode without a call");
    const Frame frame = d.frames.back();
    d.frames.pop_back();
    const Registers now = registers(false);
    registers(false, frame.real);
    Registers wide = frame.wide;
    if (frame.kind == Frame::interrupt) {
        wide.eax = now.eax, wide.ebx = now.ebx, wide.ecx = now.ecx, wide.edx = now.edx;
        wide.esi = now.esi, wide.edi = now.edi, wide.ebp = now.ebp;
        if (!frame.on_stack)
            wide.eflags = (wide.eflags & ~arithmetic_flags) | (now.eflags & arithmetic_flags);
    } else if (frame.kind == Frame::simulated) {
        const std::uint32_t values[]{now.edi, now.esi, now.ebp, 0,
                                     now.ebx, now.edx, now.ecx, now.eax};
        for (unsigned i = 0; i < 8; ++i)
            if (i != 3)
                wide_poke(frame.address + i * 4, 4, values[i]);
        const std::uint16_t halves[]{std::uint16_t(now.eflags), now.es, now.ds, now.fs, now.gs};
        for (unsigned i = 0; i < 5; ++i)
            wide_poke(frame.address + 0x20 + i * 2, 2, halves[i]);
        if (!frame.on_stack)
            wide.eflags &= ~1u;
    }
    registers(true, wide);
    if (frame.on_stack) {
        if (frame.kind == Frame::interrupt)
            for (unsigned flag = 1; flag < 0x1000; flag <<= 1)
                if (arithmetic_flags & flag)
                    protected_flag(flag, now.eflags & flag, true);
        if (frame.kind == Frame::simulated)
            protected_flag(1, false, true);
    }
    if (!d.active)
        switch_mode(true);
}

void Machine::protected_flag(std::uint32_t flag, bool value, bool on_stack) {
    if (!on_stack) {
        const auto flags = wide_reg(UC_X86_REG_EFLAGS);
        wide_reg(UC_X86_REG_EFLAGS, value ? flags | flag : flags & ~flag);
        return;
    }
    const auto r = registers(true);
    const unsigned size = dpmi_->wide ? 4 : 2;
    const auto at = segment_base(r.ss) + (dpmi_->wide ? r.esp : r.esp & 0xffff) + 2 * size;
    const auto flags = wide_peek(at, size);
    wide_poke(at, size, value ? flags | flag : flags & ~flag);
}

void Machine::protected_push(std::uint32_t value) {
    const unsigned size = dpmi_->wide ? 4 : 2;
    const auto ss = std::uint16_t(registers(true).ss);
    const bool big = descriptor(ss) >> 54 & 1;
    auto esp = wide_reg(UC_X86_REG_ESP);
    const auto lowered = big ? esp - size : (esp & 0xffff0000) | ((esp - size) & 0xffff);
    wide_poke(segment_base(ss) + (big ? lowered : lowered & 0xffff), size, value);
    wide_reg(UC_X86_REG_ESP, lowered);
}

// Goes to a handler in protected mode as an INT does.
void Machine::protected_interrupt(unsigned number) {
    const auto target = dpmi_->interrupts[number];
    std::uint16_t cs = 0;
    check(uc_reg_read(dpmi_->uc, UC_X86_REG_CS, &cs));
    const auto flags = wide_reg(UC_X86_REG_EFLAGS), eip = wide_reg(UC_X86_REG_EIP);
    protected_push(flags);
    protected_push(cs);
    protected_push(eip);
    wide_reg(UC_X86_REG_EFLAGS, flags & ~trap_flag);
    wide_half(UC_X86_REG_CS, target.selector);
    wide_reg(UC_X86_REG_EIP, target.offset);
}

// Prepares protected mode for a call by the host, on a stack of the host.
void Machine::use_locked_stack() {
    if (dpmi_->stacks_used >= Dpmi::locked_stack_count)
        throw std::runtime_error("interrupts nest too deeply in protected mode");
    wide_half(UC_X86_REG_SS, stack_selector);
    wide_reg(UC_X86_REG_ESP,
             Dpmi::locked_stacks + ++dpmi_->stacks_used * Dpmi::locked_stack_size - 16);
}

// True if a program in protected mode has this interrupt.
bool Machine::protected_irq(unsigned vector) {
    if (!dpmi_ || !dpmi_->client)
        return false;
    auto &d = *dpmi_;
    if (!d.hooked[vector]) {
        if (!d.active)
            return false;
        reflect(vector, Frame::hardware, false);
        return true;
    }
    d.frames.push_back({d.active ? Frame::irq_direct : Frame::irq_up, registers(false),
                        registers(true), 0, false});
    use_locked_stack();
    protected_push(wide_reg(UC_X86_REG_EFLAGS));
    protected_push(rom_selector);
    protected_push(traps + irq_return * trap_size);
    wide_reg(UC_X86_REG_EFLAGS, 0x3002);
    wide_half(UC_X86_REG_CS, d.interrupts[vector].selector);
    wide_reg(UC_X86_REG_EIP, d.interrupts[vector].offset);
    if (!d.active)
        switch_mode(true);
    return true;
}

void Machine::protected_returned(bool from_callback) {
    auto &d = *dpmi_;
    if (d.frames.empty())
        throw std::runtime_error("return in protected mode without a call");
    const Frame frame = d.frames.back();
    d.frames.pop_back();
    --d.stacks_used;
    if (from_callback) {
        // The registers for real mode are where ES:EDI points now.
        const auto now = registers(true);
        const auto at = segment_base(now.es) + (d.wide ? now.edi : now.edi & 0xffff);
        registers(false, simulated_registers(at));
    } else
        registers(false, frame.real);
    registers(true, frame.wide);
    if (frame.kind != Frame::irq_direct)
        switch_mode(false);
}

Registers Machine::simulated_registers(std::uint32_t at) const {
    auto wide = [&](unsigned offset) { return wide_peek(at + offset, 4); };
    auto half = [&](unsigned offset) { return std::uint16_t(wide_peek(at + offset, 2)); };
    Registers r;
    r.edi = wide(0), r.esi = wide(4), r.ebp = wide(8), r.ebx = wide(16), r.edx = wide(20);
    r.ecx = wide(24), r.eax = wide(28);
    r.eflags = half(0x20) | 0x3002u;
    r.es = half(0x22), r.ds = half(0x24), r.fs = half(0x26), r.gs = half(0x28);
    r.eip = half(0x2a), r.cs = half(0x2c), r.esp = half(0x2e), r.ss = half(0x30);
    return r;
}

void Machine::real_callback(unsigned index) {
    auto &d = *dpmi_;
    const auto &callback = d.callbacks.at(index);
    if (!callback.used)
        throw std::runtime_error("call of a free real-mode callback");
    const Registers r = registers(false);
    const auto at = segment_base(callback.registers.selector) + callback.registers.offset;
    const std::uint32_t values[]{r.edi, r.esi, r.ebp, 0, r.ebx, r.edx, r.ecx, r.eax};
    for (unsigned i = 0; i < 8; ++i)
        wide_poke(at + i * 4, 4, values[i]);
    const std::uint16_t halves[]{std::uint16_t(r.eflags),
                                 r.es,
                                 r.ds,
                                 r.fs,
                                 r.gs,
                                 std::uint16_t(r.eip),
                                 r.cs,
                                 std::uint16_t(r.esp),
                                 r.ss};
    for (unsigned i = 0; i < 9; ++i)
        wide_poke(at + 0x20 + i * 2, 2, halves[i]);
    d.frames.push_back({Frame::callback, r, registers(true), at, false});
    const auto selector = stack_window(r.ss);
    use_locked_stack();
    protected_push(0x3202);
    protected_push(rom_selector);
    protected_push(traps + callback_return * trap_size);
    wide_half(UC_X86_REG_DS, selector);
    wide_reg(UC_X86_REG_ESI, r.esp & 0xffff);
    wide_half(UC_X86_REG_ES, callback.registers.selector);
    wide_reg(UC_X86_REG_EDI, callback.registers.offset);
    wide_reg(UC_X86_REG_EFLAGS, 0x3002);
    wide_half(UC_X86_REG_CS, callback.procedure.selector);
    wide_reg(UC_X86_REG_EIP, callback.procedure.offset);
    switch_mode(true);
}

// One selector to a real-mode segment, reused.
std::uint16_t Machine::stack_window(std::uint16_t segment) {
    constexpr std::uint16_t selector = selector_of(3);
    descriptor(selector, with_limit(std::uint64_t(data_rights) << 40, 0xffff));
    segment_base(selector, segment * 16u);
    return selector;
}

// ---------------------------------------------------------------- traps and interrupts

// True if this INT in real mode was one of the host's own.
bool Machine::real_trap(unsigned number) {
    if (number != trap_number || !dpmi_ || reg(UC_X86_REG_CS) != rom)
        return false;
    const unsigned at = reg(UC_X86_REG_IP) - 2;
    if (at < traps)
        return false;
    const unsigned trap = (at - traps) / trap_size;
    if (trap == enter)
        enter_protected();
    else if (trap == real_return)
        real_returned();
    else if (trap == raw_to_protected) {
        Registers r = registers(false);
        r.ds = std::uint16_t(r.eax), r.es = std::uint16_t(r.ecx), r.ss = std::uint16_t(r.edx);
        r.esp = dpmi_->wide ? r.ebx : r.ebx & 0xffff;
        r.cs = std::uint16_t(r.esi), r.eip = dpmi_->wide ? r.edi : r.edi & 0xffff;
        r.fs = r.gs = 0;
        r.eflags = (r.eflags & ~nested_flag) | 0x3002;
        check(uc_ctl_flush_tb(dpmi_->uc)); // real mode may have written that code
        registers(true, r);
        switch_mode(true);
    } else if (trap == set_window) {
        const auto ax = reg(UC_X86_REG_AX);
        reg(UC_X86_REG_AX, 0x4f05);
        vesa();
        reg(UC_X86_REG_AX, ax);
    } else if (trap >= first_callback)
        real_callback(trap - first_callback);
    else
        throw std::runtime_error("unexpected trap in real mode");
    return true;
}

void Machine::protected_trap(std::uint32_t offset) {
    if (offset >= faults && offset < traps) {
        const auto number = (offset - faults) / trap_size;
        throw std::runtime_error("exception " + std::to_string(number) + " in protected mode");
    }
    switch ((offset - traps) / trap_size) {
    case ring3:
        uc_emu_stop(dpmi_->uc);
        break;
    case irq_return:
        protected_returned(false);
        break;
    case callback_return:
        protected_returned(true);
        break;
    case raw_to_real: {
        Registers r = registers(true);
        r.ds = std::uint16_t(r.eax), r.es = std::uint16_t(r.ecx), r.ss = std::uint16_t(r.edx);
        r.esp = r.ebx & 0xffff;
        r.cs = std::uint16_t(r.esi), r.eip = r.edi & 0xffff;
        r.fs = r.gs = 0;
        check(uc_ctl_flush_tb(uc_));
        registers(false, r);
        switch_mode(false);
        break;
    }
    case fault_return: {
        // The handler's far return left the rest of the frame.
        const unsigned size = dpmi_->wide ? 4 : 2;
        const auto now = registers(true);
        auto item = [&](unsigned i) {
            return wide_peek(segment_base(now.ss) + now.esp + i * size, size);
        };
        Registers r = now;
        r.eip = item(1), r.cs = std::uint16_t(item(2)), r.eflags = item(3) | 0x3002;
        r.esp = item(4), r.ss = std::uint16_t(item(5));
        --dpmi_->stacks_used;
        registers(true, r);
        break;
    }
    default:
        throw std::runtime_error("unexpected trap in protected mode");
    }
}

void Machine::on_protected_interrupt(unsigned number) {
    if (dpmi_->probing) {
        uc_emu_stop(dpmi_->uc);
        return;
    }
    const Registers r = registers(true);
    if (r.cs == rom_selector) {
        if (number == trap_number) {
            protected_trap(r.eip - 2);
            return;
        }
        if (r.eip == handlers + number * handler_size + 2) {
            protected_default(number, true);
            return;
        }
    }
    const auto code = segment_base(r.cs) + r.eip;
    const bool software = (wide_peek(code - 2, 1) == 0xcd && wide_peek(code - 1, 1) == number) ||
                          (number == 3 && wide_peek(code - 1, 1) == 0xcc) ||
                          (number == 4 && wide_peek(code - 1, 1) == 0xce);
    if (!software) {
        protected_fault(number);
        return;
    }
    if (dpmi_->hooked[number])
        protected_interrupt(number);
    else
        protected_default(number, false);
}

void Machine::protected_fault(unsigned number) {
    auto &d = *dpmi_;
    if (number == 1) { // a single step, which is handled like an interrupt
        if (d.hooked[1])
            protected_interrupt(1);
        return;
    }
    clear_pending_exception();
    if (config_.trace)
        std::cerr << "exception " << number << ' ' << describe_cpu() << '\n';
    const auto target = d.exceptions[number & 31];
    if (target.selector == rom_selector)
        throw std::runtime_error("exception " + std::to_string(number) + " in protected mode");
    const Registers r = registers(true);
    use_locked_stack();
    for (std::uint32_t value : {std::uint32_t(r.ss), r.esp, r.eflags, std::uint32_t(r.cs), r.eip,
                                0u, std::uint32_t(rom_selector), traps + fault_return * trap_size})
        protected_push(value);
    wide_reg(UC_X86_REG_EFLAGS, 0x3002);
    wide_half(UC_X86_REG_CS, target.selector);
    wide_reg(UC_X86_REG_EIP, target.offset);
}

// What an interrupt does that the program has not taken.
void Machine::protected_default(unsigned number, bool on_stack) {
    if (number == 0x31) {
        const auto ax = std::uint16_t(wide_reg(UC_X86_REG_EAX));
        if (config_.trace && ax >> 8 > 2 && ax != 0x0300 && ax >> 8 != 9)
            std::cerr << "DPMI " << describe_cpu() << '\n';
        try {
            protected_flag(1, false, on_stack);
            dpmi_service(ax, on_stack);
        } catch (const DpmiError &error) {
            if (config_.trace)
                std::cerr << "     error " << std::hex << error.code << std::dec << '\n';
            wide_half(UC_X86_REG_AX, error.code);
            protected_flag(1, true, on_stack);
        }
        return;
    }
    if (number == 0x2f) {
        const auto ax = std::uint16_t(wide_reg(UC_X86_REG_EAX));
        if (ax == 0x1686) { // the CPU is in protected mode
            wide_half(UC_X86_REG_AX, 0);
            return;
        }
        if (ax == 0x168a) // no extensions
            return;
    }
    if (number < 8 && number != 5) // breakpoints and the like
        return;
    reflect(number, Frame::interrupt, on_stack);
}

void Machine::dpmi_service(std::uint16_t function, bool on_stack) {
    auto &d = *dpmi_;
    const Registers r = registers(true);
    const auto bx = std::uint16_t(r.ebx), cx = std::uint16_t(r.ecx), dx = std::uint16_t(r.edx);
    const auto bl = std::uint8_t(bx);
    const std::uint32_t edi = d.wide ? r.edi : r.edi & 0xffff;
    const std::uint32_t pair_cx_dx = (std::uint32_t(cx) << 16) | dx;
    const std::uint32_t pair_bx_cx = (std::uint32_t(bx) << 16) | cx;
    auto set = [&](int id, std::uint16_t value) { wide_half(id, value); };
    auto set_pair = [&](int high, int low, std::uint32_t value) {
        set(high, std::uint16_t(value >> 16));
        set(low, std::uint16_t(value));
    };
    auto set_offset = [&](int id, int half, std::uint32_t value) {
        if (d.wide)
            wide_reg(id, value);
        else
            wide_half(half, std::uint16_t(value));
    };
    auto valid = [&](std::uint16_t selector) {
        if (!(selector & 4) || !d.selectors[selector >> 3])
            throw DpmiError{0x8022};
        return std::uint16_t(selector | 3);
    };
    // Memory: first fit between the blocks in use.
    auto place = [&](std::uint32_t size) {
        std::uint32_t at = Dpmi::heap;
        for (const auto &[address, used] : d.blocks) {
            if (address - at >= size)
                break;
            at = address + used;
        }
        if (size > Dpmi::memory_end - at)
            throw DpmiError{0x8013};
        return at;
    };
    auto rounded = [](std::uint32_t size) {
        if (!size || size > Dpmi::heap_size)
            throw DpmiError{0x8013};
        return (size + 4095) & ~4095u;
    };
    auto dos_segment = [&](std::uint16_t selector) {
        const auto found = d.dos_blocks.find(selector);
        if (found == d.dos_blocks.end())
            throw DpmiError{9};
        return found;
    };

    switch (function) {
    case 0x0000:
        if (!cx)
            throw DpmiError{0x8021};
        set(UC_X86_REG_AX, new_selectors(cx));
        break;
    case 0x0001: {
        const auto selector = valid(bx);
        d.selectors[selector >> 3] = false;
        descriptor(selector, 0);
        for (int id : {UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_FS, UC_X86_REG_GS}) {
            std::uint16_t loaded = 0;
            check(uc_reg_read(d.uc, id, &loaded));
            if (loaded == selector)
                wide_half(id, 0);
        }
        break;
    }
    case 0x0002: { // Always the same selector for the same segment.
        for (unsigned i = first_selector; i < d.selectors.size(); ++i)
            if (d.selectors[i] && descriptor(selector_of(i)) == segment_descriptor(bx)) {
                set(UC_X86_REG_AX, selector_of(i));
                return;
            }
        set(UC_X86_REG_AX, new_segment(bx * 16u, 0xffff, data_rights | 1, false));
        break;
    }
    case 0x0003:
        set(UC_X86_REG_AX, 8);
        break;
    case 0x0006:
        set_pair(UC_X86_REG_CX, UC_X86_REG_DX, segment_base(valid(bx)));
        break;
    case 0x0007:
        segment_base(valid(bx), pair_cx_dx);
        break;
    case 0x0008:
        if (pair_cx_dx > 0xfffff && (pair_cx_dx & 0xfff) != 0xfff)
            throw DpmiError{0x8021};
        descriptor(valid(bx), with_limit(descriptor(valid(bx)), pair_cx_dx));
        break;
    case 0x0009: {
        const auto selector = valid(bx);
        if (!(cx & 0x10))
            throw DpmiError{0x8021};
        descriptor(selector, (descriptor(selector) & ~0x00d0ff0000000000ull) |
                                 (std::uint64_t((cx & 0xff) | 0x60) << 40) |
                                 (std::uint64_t(cx & 0xd000) << 40));
        break;
    }
    case 0x000a: {
        const auto source = valid(bx), copy = new_selectors(1);
        descriptor(copy, (descriptor(source) & ~(0x0full << 40)) | (2ull << 40));
        set(UC_X86_REG_AX, copy);
        break;
    }
    case 0x000b: {
        const auto value = descriptor(valid(bx));
        const auto at = segment_base(r.es) + edi;
        wide_poke(at, 4, std::uint32_t(value));
        wide_poke(at + 4, 4, std::uint32_t(value >> 32));
        break;
    }
    case 0x000c: {
        const auto at = segment_base(r.es) + edi;
        descriptor(valid(bx), wide_peek(at, 4) | (std::uint64_t(wide_peek(at + 4, 4)) << 32) |
                                  (0x60ull << 40));
        break;
    }
    case 0x000d: {
        const unsigned index = bx >> 3;
        if (!(bx & 4) || index < first_selector || d.selectors[index])
            throw DpmiError{0x8022};
        d.selectors[index] = true;
        break;
    }
    case 0x0100: {
        std::uint16_t largest = 0;
        const auto segment = allocate(bx, d.psp, largest);
        if (!segment) {
            set(UC_X86_REG_BX, largest);
            throw DpmiError{8};
        }
        const auto selector = new_segment(segment * 16u, std::max(1u, bx * 16u) - 1, data_rights,
                                          false);
        d.dos_blocks[selector] = segment;
        set(UC_X86_REG_AX, segment);
        set(UC_X86_REG_DX, selector);
        break;
    }
    case 0x0101: {
        const auto found = dos_segment(dx);
        release(found->second);
        d.selectors[dx >> 3] = false;
        d.dos_blocks.erase(found);
        break;
    }
    case 0x0102: {
        const auto found = dos_segment(dx);
        std::uint16_t largest = 0;
        if (!resize(found->second, bx, largest)) {
            set(UC_X86_REG_BX, largest);
            throw DpmiError{8};
        }
        descriptor(dx, with_limit(descriptor(dx), std::max(1u, bx * 16u) - 1));
        break;
    }
    case 0x0200:
        set(UC_X86_REG_CX, peek16(bl * 4u + 2));
        set(UC_X86_REG_DX, peek16(bl * 4u));
        break;
    case 0x0201:
        poke16(bl * 4u + 2, cx);
        poke16(bl * 4u, dx);
        break;
    case 0x0202:
    case 0x0204: {
        if (function == 0x0202 && bl > 31)
            throw DpmiError{0x8021};
        const auto a = function == 0x0202 ? d.exceptions[bl] : d.interrupts[bl];
        set(UC_X86_REG_CX, a.selector);
        set_offset(UC_X86_REG_EDX, UC_X86_REG_DX, a.offset);
        break;
    }
    case 0x0203:
    case 0x0205: {
        if (function == 0x0203 && bl > 31)
            throw DpmiError{0x8021};
        const Dpmi::Address a{cx, d.wide ? r.edx : dx};
        if (function == 0x0203)
            d.exceptions[bl] = a;
        else {
            d.interrupts[bl] = a;
            d.hooked[bl] = cx != rom_selector;
        }
        break;
    }
    case 0x0300:
    case 0x0301:
    case 0x0302: {
        const auto at = segment_base(r.es) + edi;
        auto real = simulated_registers(at);
        std::uint16_t segment = real.cs, offset = std::uint16_t(real.eip);
        if (function == 0x0300) {
            segment = peek16(bl * 4u + 2);
            offset = peek16(bl * 4u);
        }
        std::vector<std::uint16_t> arguments;
        const auto stack = segment_base(r.ss) + (d.wide ? r.esp : r.esp & 0xffff) +
                           (on_stack ? (d.wide ? 12 : 6) : 0);
        for (unsigned i = 0; i < cx; ++i)
            arguments.push_back(std::uint16_t(wide_peek(stack + i * 2, 2)));
        cycles_ += reflect_cycles;
        d.frames.push_back({Frame::simulated, registers(false), r, at, on_stack});
        call_real(real, segment, offset, function != 0x0301, arguments);
        break;
    }
    case 0x0303: {
        const auto found = std::find_if(d.callbacks.begin(), d.callbacks.end(),
                                        [](const auto &c) { return !c.used; });
        if (found == d.callbacks.end())
            throw DpmiError{0x8015};
        *found = {true, {r.ds, d.wide ? r.esi : r.esi & 0xffff}, {r.es, edi}};
        set(UC_X86_REG_CX, rom);
        set(UC_X86_REG_DX, std::uint16_t(traps + (first_callback + (found - d.callbacks.begin())) *
                                                     trap_size));
        break;
    }
    case 0x0304: {
        const unsigned index = (dx - traps) / trap_size - first_callback;
        if (cx != rom || index >= d.callbacks.size())
            throw DpmiError{0x8024};
        d.callbacks[index].used = false;
        break;
    }
    case 0x0305:
        set(UC_X86_REG_AX, 0);
        set(UC_X86_REG_BX, rom);
        set(UC_X86_REG_CX, traps + save_state * trap_size);
        set(UC_X86_REG_SI, rom_selector);
        set_offset(UC_X86_REG_EDI, UC_X86_REG_DI, traps + save_state * trap_size);
        break;
    case 0x0306:
        set(UC_X86_REG_BX, rom);
        set(UC_X86_REG_CX, traps + raw_to_protected * trap_size);
        set(UC_X86_REG_SI, rom_selector);
        set_offset(UC_X86_REG_EDI, UC_X86_REG_DI, traps + raw_to_real * trap_size);
        break;
    case 0x0400:
        set(UC_X86_REG_AX, 0x005a);
        set(UC_X86_REG_BX, 0x0005); // 32-bit, no virtual memory
        set(UC_X86_REG_CX, 0x0005); // a Pentium
        set(UC_X86_REG_DX, 0x0870);
        break;
    case 0x0500: {
        std::uint32_t largest = 0, total = 0, at = Dpmi::heap;
        auto gap = [&](std::uint32_t end) {
            largest = std::max(largest, end - at);
            total += end - at;
        };
        for (const auto &[address, used] : d.blocks) {
            gap(address);
            at = address + used;
        }
        gap(Dpmi::memory_end);
        const std::uint32_t pages = total / 4096, all = Dpmi::heap_size / 4096;
        const std::uint32_t values[]{largest, largest / 4096, largest / 4096, all,
                                     pages,   pages,          all,            pages,
                                     0};
        const auto to = segment_base(r.es) + edi;
        for (unsigned i = 0; i < 12; ++i)
            wide_poke(to + i * 4, 4, i < 9 ? values[i] : 0xffffffff);
        break;
    }
    case 0x0501: {
        const auto size = rounded(pair_bx_cx), at = place(size);
        d.blocks[at] = size;
        set_pair(UC_X86_REG_BX, UC_X86_REG_CX, at);
        set_pair(UC_X86_REG_SI, UC_X86_REG_DI, at);
        break;
    }
    case 0x0502:
        if (!d.blocks.erase((r.esi << 16) | (r.edi & 0xffff)))
            throw DpmiError{0x8023};
        break;
    case 0x0503: {
        const std::uint32_t old = (r.esi << 16) | (r.edi & 0xffff), size = rounded(pair_bx_cx);
        const auto found = d.blocks.find(old);
        if (found == d.blocks.end())
            throw DpmiError{0x8023};
        const auto had = found->second;
        const auto next = std::next(found);
        std::uint32_t at = old;
        if (size > (next == d.blocks.end() ? Dpmi::memory_end : next->first) - old) {
            at = place(size);
            const auto data = std::vector<std::uint8_t>(memory_ + old, memory_ + old + had);
            check(uc_mem_write(d.uc, at, data.data(), data.size()));
            d.blocks.erase(found);
        }
        d.blocks[at] = size;
        set_pair(UC_X86_REG_BX, UC_X86_REG_CX, at);
        set_pair(UC_X86_REG_SI, UC_X86_REG_DI, at);
        break;
    }
    case 0x0600: // Memory is never paged out.
    case 0x0601:
    case 0x0602:
    case 0x0603:
    case 0x0702:
    case 0x0703:
        break;
    case 0x0604:
        set(UC_X86_REG_BX, 0);
        set(UC_X86_REG_CX, 4096);
        break;
    case 0x0800:
        if (pair_bx_cx >= 0x100000 &&
            (pair_bx_cx < Dpmi::frame_buffer ||
             pair_bx_cx >= Dpmi::frame_buffer + Vga::svga_memory_size))
            throw DpmiError{0x8021};
        break; // at the address it has
    case 0x0801:
        break;
    case 0x0900:
    case 0x0901:
    case 0x0902: {
        const auto flags = wide_reg(UC_X86_REG_EFLAGS);
        check(uc_reg_write(d.uc, UC_X86_REG_AL,
                           (flags & interrupt_flag) ? "\1" : "\0"));
        if (function != 0x0902)
            wide_reg(UC_X86_REG_EFLAGS, function & 1 ? flags | interrupt_flag
                                                     : flags & ~interrupt_flag);
        if (function != 0x0902 && on_stack)
            protected_flag(interrupt_flag, function & 1, true);
        break;
    }
    case 0x0e00:
        set(UC_X86_REG_AX, 0x0045); // a coprocessor, of a Pentium
        break;
    case 0x0e01:
        break;
    default:
        log_once("unhandled DPMI function");
        throw DpmiError{0x8001};
    }
}

std::uint64_t Machine::segment_descriptor(std::uint16_t segment) const {
    const std::uint32_t base = segment * 16u;
    return 0xffff | (std::uint64_t(base) << 16) | (std::uint64_t(data_rights | 1) << 40);
}

} // namespace jf2
