// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "machine.hpp"
#include "font8x8_basic.h"
#include "jetfighter3.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <sys/mman.h>

namespace jf2 {
namespace {
constexpr std::uint32_t memory_size = 0x110000; // 1M plus the high memory area
constexpr std::uint16_t rom = 0xf000;
constexpr std::uint16_t font_offset = 0xfa6e; // where the IBM ROM keeps it

std::string hex(unsigned value, int digits = 4) {
    char text[16];
    std::snprintf(text, sizeof text, "%0*X", digits, value);
    return text;
}
} // namespace

Machine::Machine(Drive &drive, Config config)
    : drive_(drive), config_(config), opl_(config.sound_blaster) {
    if (!config_.cycles_per_ms)
        throw std::runtime_error("cycles must not be zero");
    // Fresh pages are zero, and those never used cost nothing.
    void *const pages = ::mmap(nullptr, Dpmi::memory_end, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (pages == MAP_FAILED)
        throw std::bad_alloc();
    memory_ = static_cast<std::uint8_t *>(pages);
    if (config_.sound_blaster)
        blaster_.emplace(memory_);
    try {
        check(uc_open(UC_ARCH_X86, UC_MODE_16, &uc_));
        check(uc_mem_map_ptr(uc_, 0, 0xa0000, UC_PROT_ALL, memory_));
        map_graphics(uc_);
        check(uc_mem_map_ptr(uc_, 0xb0000, memory_size - 0xb0000, UC_PROT_ALL, memory_ + 0xb0000));
        add_hooks(uc_, false);
        install_rom();
    } catch (...) {
        if (uc_)
            uc_close(uc_);
        ::munmap(memory_, Dpmi::memory_end);
        throw;
    }
}

Machine::~Machine() {
    for (auto &entry : handles_)
        close_handle(entry);
    if (dpmi_)
        uc_context_free(dpmi_->context), uc_close(dpmi_->uc);
    uc_close(uc_);
    ::munmap(memory_, Dpmi::memory_end);
}

void Machine::map_graphics(uc_engine *uc) {
    check(uc_mmio_map(
        uc, 0xa0000, 0x10000,
        [](uc_engine *, std::uint64_t offset, unsigned size, void *self) -> std::uint64_t {
            auto &vga = static_cast<Machine *>(self)->vga_;
            std::uint64_t value = 0;
            for (unsigned i = 0; i < size; ++i)
                value |= std::uint64_t(vga.read(std::uint16_t(offset + i))) << (8 * i);
            return value;
        },
        this,
        [](uc_engine *, std::uint64_t offset, unsigned size, std::uint64_t value, void *self) {
            auto &vga = static_cast<Machine *>(self)->vga_;
            for (unsigned i = 0; i < size; ++i)
                vga.write(std::uint16_t(offset + i), std::uint8_t(value >> (8 * i)));
        },
        this));
}

void Machine::add_hooks(uc_engine *uc, bool of_protected) {
    uc_hook hook;
    const auto on_int = of_protected
                            ? +[](uc_engine *, std::uint32_t n, void *self) {
                                  auto &m = *static_cast<Machine *>(self);
                                  m.guarded([&] { m.on_protected_interrupt(n); });
                              }
                            : +[](uc_engine *, std::uint32_t n, void *self) {
                                  auto &m = *static_cast<Machine *>(self);
                                  m.guarded([&] { m.on_interrupt(n); });
                              };
    check(uc_hook_add(uc, &hook, UC_HOOK_INTR, reinterpret_cast<void *>(on_int), this, 1, 0));
    check(uc_hook_add(uc, &hook, UC_HOOK_BLOCK,
                      reinterpret_cast<void *>(
                          +[](uc_engine *, std::uint64_t address, std::uint32_t size, void *self) {
                              static_cast<Machine *>(self)->on_block(address, size);
                          }),
                      this, 1, 0));
    check(uc_hook_add(uc, &hook, UC_HOOK_INSN_INVALID,
                      reinterpret_cast<void *>(+[](uc_engine *, void *self) -> bool {
                          auto &m = *static_cast<Machine *>(self);
                          bool handled = false;
                          m.guarded([&] {
                              if (m.in_protected()) {
                                  m.protected_fault(6);
                                  handled = true;
                              } else
                                  handled = m.on_invalid();
                          });
                          return handled;
                      }),
                      this, 1, 0));
    check(uc_hook_add(uc, &hook, UC_HOOK_INSN,
                      reinterpret_cast<void *>(+[](uc_engine *, std::uint32_t port, int size,
                                                   void *self) -> std::uint32_t {
                          auto &m = *static_cast<Machine *>(self);
                          std::uint32_t value = 0xffffffff;
                          m.guarded([&] { value = m.port_in(port, size); });
                          return value;
                      }),
                      this, 1, 0, UC_X86_INS_IN));
    check(uc_hook_add(uc, &hook, UC_HOOK_INSN,
                      reinterpret_cast<void *>(+[](uc_engine *, std::uint32_t port, int size,
                                                   std::uint32_t value, void *self) {
                          auto &m = *static_cast<Machine *>(self);
                          m.guarded([&] { m.port_out(port, size, value); });
                      }),
                      this, 1, 0, UC_X86_INS_OUT));
}

void Machine::check(uc_err error) const {
    if (error != UC_ERR_OK)
        throw std::runtime_error(std::string("Unicorn: ") + uc_strerror(error));
}

template <class F> void Machine::guarded(F &&function) {
    // Exceptions must not unwind through Unicorn's C frames.
    try {
        function();
    } catch (const std::exception &error) {
        fail(error.what());
    }
}

void Machine::fail(const std::string &message) {
    if (failure_.empty())
        failure_ = message;
    uc_emu_stop(running());
}

void Machine::log_once(const std::string &message) {
    if (logged_.insert(message).second)
        std::cerr << "jetfighter: " << message << " at " << describe_cpu() << '\n';
}

std::uint16_t Machine::reg(int id) const {
    std::uint16_t value = 0;
    check(uc_reg_read(uc_, id, &value));
    return value;
}
void Machine::reg(int id, std::uint16_t value) { check(uc_reg_write(uc_, id, &value)); }
std::uint8_t Machine::reg8(int id) const {
    std::uint8_t value = 0;
    check(uc_reg_read(uc_, id, &value));
    return value;
}
void Machine::reg8(int id, std::uint8_t value) { check(uc_reg_write(uc_, id, &value)); }

std::vector<std::uint8_t> Machine::read(std::uint32_t address, std::size_t size) const {
    std::vector<std::uint8_t> data(size);
    if (size)
        check(uc_mem_read(uc_, address, data.data(), size));
    return data;
}
void Machine::write(std::uint32_t address, std::span<const std::uint8_t> data) {
    if (data.empty())
        return;
    check(uc_mem_write(uc_, address, data.data(), data.size()));
    // Unicorn drops translated code where it is told of the write, so tell the
    // other CPU as well. Graphics memory must see it only once.
    if (dpmi_ && dpmi_->client && (address + data.size() <= 0xa0000 || address >= 0xb0000))
        check(uc_mem_write(dpmi_->uc, address, data.data(), data.size()));
}
std::uint8_t Machine::peek8(std::uint32_t address) const {
    std::uint8_t value = 0;
    check(uc_mem_read(uc_, address, &value, 1));
    return value;
}
std::uint16_t Machine::peek16(std::uint32_t address) const {
    return peek8(address) | (peek8(address + 1) << 8);
}
void Machine::poke8(std::uint32_t address, std::uint8_t value) {
    write(address, std::span(&value, 1));
}
void Machine::poke16(std::uint32_t address, std::uint16_t value) {
    const std::uint8_t bytes[2]{std::uint8_t(value), std::uint8_t(value >> 8)};
    write(address, bytes);
}
std::string Machine::read_string(std::uint32_t address, char terminator) const {
    std::string text;
    while (text.size() < 65535) {
        const char c = char(peek8(address++));
        if (c == terminator)
            break;
        text += c;
    }
    return text;
}

std::string Machine::describe_cpu() const {
    if (in_protected()) {
        const auto r = registers(true);
        return program_ + " " + hex(r.cs) + ":" + hex(r.eip, 8) + " EAX=" + hex(r.eax, 8) +
               " EBX=" + hex(r.ebx, 8) + " ECX=" + hex(r.ecx, 8) + " EDX=" + hex(r.edx, 8) +
               " ESI=" + hex(r.esi, 8) + " EDI=" + hex(r.edi, 8) + " EBP=" + hex(r.ebp, 8) +
               " DS=" + hex(r.ds) + " ES=" + hex(r.es) + " SS:ESP=" + hex(r.ss) + ":" +
               hex(r.esp, 8);
    }
    return program_ + " " + hex(reg(UC_X86_REG_CS)) + ":" + hex(reg(UC_X86_REG_IP)) +
           " AX=" + hex(reg(UC_X86_REG_AX)) + " BX=" + hex(reg(UC_X86_REG_BX)) +
           " CX=" + hex(reg(UC_X86_REG_CX)) + " DX=" + hex(reg(UC_X86_REG_DX)) +
           " SI=" + hex(reg(UC_X86_REG_SI)) + " DI=" + hex(reg(UC_X86_REG_DI)) +
           " BP=" + hex(reg(UC_X86_REG_BP)) + " DS=" + hex(reg(UC_X86_REG_DS)) +
           " ES=" + hex(reg(UC_X86_REG_ES)) + " SS:SP=" + hex(reg(UC_X86_REG_SS)) + ":" +
           hex(reg(UC_X86_REG_SP));
}

void Machine::install_rom() {
    for (unsigned n = 0; n < 256; ++n) {
        std::vector<std::uint8_t> code{0xcd, std::uint8_t(n)};
        if (n == 8)
            code.insert(code.end(), {0xcd, 0x1c}); // user timer hook
        if (n == 8 || n == 9)
            code.insert(code.end(), {0x50, 0xb0, 0x20, 0xe6, 0x20, 0x58}); // EOI
        code.push_back(0xcf);
        const std::uint16_t offset = stubs + n * stub_size;
        write(linear(rom, offset), code);
        // Leave the user range empty; programs test it for resident drivers.
        const bool empty = (n >= 0x60 && n < 0x70) || n >= 0x78;
        poke16(n * 4, empty ? 0 : offset);
        poke16(n * 4 + 2, empty ? 0 : rom);
    }
    // The mouse's interrupt calls a program's handler with the registers that
    // deliver_mouse_events() leaves behind this code.
    constexpr std::uint8_t mouse[]{0x60,
                                   0x1e,
                                   0x06, // PUSHA; PUSH DS; PUSH ES
                                   0x2e,
                                   0xa1,
                                   mouse_values,
                                   mouse_code >> 8, // MOV AX, CS:[events]
                                   0x2e,
                                   0x8b,
                                   0x1e,
                                   mouse_values + 2,
                                   mouse_code >> 8, // MOV BX, CS:[buttons]
                                   0x2e,
                                   0x8b,
                                   0x0e,
                                   mouse_values + 4,
                                   mouse_code >> 8, // MOV CX, CS:[x]
                                   0x2e,
                                   0x8b,
                                   0x16,
                                   mouse_values + 6,
                                   mouse_code >> 8, // MOV DX, CS:[y]
                                   0x2e,
                                   0x8b,
                                   0x36,
                                   mouse_values + 8,
                                   mouse_code >> 8, // MOV SI, CS:[motion x]
                                   0x2e,
                                   0x8b,
                                   0x3e,
                                   mouse_values + 10,
                                   mouse_code >> 8, // MOV DI, CS:[motion y]
                                   0x2e,
                                   0xff,
                                   0x1e,
                                   mouse_values + 12,
                                   mouse_code >> 8, // CALL FAR CS:[handler]
                                   0x07,
                                   0x1f,
                                   0x61,
                                   0xcf}; // POP ES; POP DS; POPA; IRET
    static_assert(sizeof mouse <= mouse_values);
    write(linear(rom, mouse_code), mouse);
    poke16(0x74 * 4, mouse_code);
    for (unsigned c = 0; c < 256; ++c) {
        std::array<std::uint8_t, 8> rows{};
        for (unsigned y = 0; y < 8; ++y)
            for (unsigned bit = 0; bit < 8 && c < 128; ++bit)
                rows[y] |= ((font8x8_basic[c][y] >> bit) & 1) << (7 - bit);
        // CP437 shades, blocks and box lines. A line character is described
        // by the arms it has: up 1, down 2, left 4, right 8.
        constexpr std::uint8_t arms[]{3,  7,  7,  7,  6,  6,  7,  3,  6,  5,  5,  5,  6,  9,
                                      13, 14, 11, 12, 15, 11, 11, 9,  10, 13, 14, 11, 12, 15,
                                      13, 13, 14, 14, 9,  9,  10, 10, 15, 15, 5,  10};
        if (c >= 0xb0 && c <= 0xb2)
            for (unsigned y = 0; y < 8; ++y)
                rows[y] = c == 0xb0   ? (y & 1 ? 0x88 : 0x22)
                          : c == 0xb1 ? (y & 1 ? 0xaa : 0x55)
                                      : (y & 1 ? 0x77 : 0xdd);
        else if (c >= 0xb3 && c <= 0xda) {
            const unsigned arm = arms[c - 0xb3];
            for (unsigned y = 0; y < 8; ++y)
                rows[y] = ((arm & 1 && y <= 3) || (arm & 2 && y >= 3) ? 0x18 : 0) |
                          (y == 3 ? (arm & 4 ? 0xf8 : 0) | (arm & 8 ? 0x1f : 0) : 0);
        } else if (c >= 0xdb && c <= 0xdf)
            for (unsigned y = 0; y < 8; ++y)
                rows[y] = c == 0xdb   ? 255
                          : c == 0xdc ? (y >= 4 ? 255 : 0)
                          : c == 0xdd ? 0xf0
                          : c == 0xde ? 0x0f
                                      : (y < 4 ? 255 : 0);
        vga_.glyph(c, rows);
        const auto at =
            c < 128 ? linear(rom, font_offset) + c * 8 : linear(rom, 0x4000) + (c - 128) * 8;
        write(at, rows);
        write(linear(rom, 0x5000) + c * 8, rows);
        std::array<std::uint8_t, 14> tall14{};
        std::array<std::uint8_t, 16> tall16{};
        for (unsigned y = 0; y < 14; ++y)
            tall14[y] = rows[y * 8 / 14];
        for (unsigned y = 0; y < 16; ++y)
            tall16[y] = rows[y / 2];
        write(linear(rom, 0x6000) + c * 14, tall14);
        write(linear(rom, 0x7000) + c * 16, tall16);
    }
    poke16(0x1f * 4, 0x4000);
    poke16(0x43 * 4, font_offset);
    const std::uint8_t reset[]{0xf4, 0, 0, 0, 0, '0', '1', '/', '0', '1', '/', '9', '1', 0, 0xfc};
    write(linear(rom, 0xfff0), reset);

    // BIOS data area.
    poke16(0x410, 0x1021); // 80x25 color, joystick
    poke16(0x413, 640);
    poke16(0x41a, 0x1e);
    poke16(0x41c, 0x1e);
    poke16(0x480, 0x1e);
    poke16(0x482, 0x3e);
    std::tm now = guest_time();
    const std::uint32_t ticks =
        std::uint32_t((now.tm_hour * 3600 + now.tm_min * 60 + now.tm_sec) * 1193182ull / 65536);
    poke16(0x46c, std::uint16_t(ticks));
    poke16(0x46e, std::uint16_t(ticks >> 16));
    set_video_mode(3);
}

// ---------------------------------------------------------------- time

void Machine::sync() {
    const std::uint64_t scaled = cycles_ * Pit::frequency + cycle_fraction_;
    const std::uint64_t rate = config_.cycles_per_ms * 1000ull;
    const std::uint64_t ticks = scaled / rate;
    cycle_fraction_ = scaled % rate;
    budget_ -= std::min(budget_, cycles_);
    cycles_ = 0;
    clock_ += ticks;
    pit_.advance(ticks);
    if (blaster_)
        blaster_->advance(ticks);
}

void Machine::on_block(std::uint64_t address, std::uint32_t size) {
    if ((stop_requested_ || cycles_ >= budget_) && !block_interrupt_shadow()) {
        uc_emu_stop(running());
        return;
    }
    last_block_ = std::uint32_t(address);
    last_size_ = size;
    // Average real-mode instruction length, close enough for pacing.
    cycles_ += (size + 2) / 3;
}

bool Machine::block_interrupt_shadow() const {
    // An IRQ must not separate a load of SS from the following load of SP.
    // Unicorn ends the translation block at such a load.
    if (last_size_ < 1 || last_size_ > 0x1000)
        return false;
    std::uint8_t tail[4]{};
    const unsigned count = std::min<std::uint32_t>(4, last_size_);
    if (uc_mem_read(running(), last_block_ + last_size_ - count, tail + 4 - count, count) !=
        UC_ERR_OK)
        return false;
    return tail[3] == 0x17 || (tail[2] == 0x8e && (tail[3] & 0xf8) == 0xd0) ||
           (tail[1] == 0x8e && (tail[2] & 0xf8) == 0x50) || (tail[0] == 0x8e && tail[1] == 0x16) ||
           (tail[0] == 0x8e && (tail[1] & 0xf8) == 0x90);
}

bool Machine::interrupts_enabled() const {
    return (in_protected() ? wide_reg(UC_X86_REG_EFLAGS) : reg(UC_X86_REG_FLAGS)) & flag_interrupt;
}

void Machine::poll_interrupts() {
    if (!keyboard_full_ && !scancodes_.empty() && clock_ >= keyboard_next_) {
        keyboard_data_ = scancodes_.front();
        scancodes_.pop_front();
        keyboard_full_ = true;
        // One byte per millisecond, about what a keyboard sends.
        keyboard_next_ = clock_ + Pit::frequency / 1000;
    }
    if (!interrupts_enabled())
        return;
    auto deliver = [this](unsigned vector) {
        if (!protected_irq(vector))
            this->deliver(vector);
    };
    if (pit_.pending() && !(pic_mask_ & 1) && !(pic_service_ & 1)) {
        pit_.acknowledge();
        pic_service_ |= 1;
        deliver(8);
    } else if (keyboard_full_ && !(pic_mask_ & 2) && !(pic_service_ & 3)) {
        keyboard_full_ = false;
        pic_service_ |= 2;
        deliver(9);
    } else if (blaster_ && blaster_->pending() && !(pic_mask_ >> SoundBlaster::irq & 1) &&
               !pic_service_) {
        pic_service_ |= 1 << SoundBlaster::irq;
        deliver(8 + SoundBlaster::irq);
    } else if (mouse_.events && !pic_service_) {
        deliver_mouse_events();
        deliver(0x74);
    }
}

void Machine::deliver_mouse_events() {
    aim_motion();
    const std::uint16_t values[]{
        mouse_.events,           std::uint16_t(mouse_.buttons),  std::uint16_t(mouse_.x),
        std::uint16_t(mouse_.y), std::uint16_t(mouse_.motion_x), std::uint16_t(mouse_.motion_y),
        mouse_.handler_offset,   mouse_.handler_segment};
    for (unsigned i = 0; i < std::size(values); ++i)
        poke16(linear(rom, mouse_code + mouse_values + 2 * i), values[i]);
    mouse_.events = 0;
}

void Machine::run_until(std::uint64_t target_us) {
    const std::uint64_t target = target_us * Pit::frequency / 1000000;
    const std::uint64_t rate = config_.cycles_per_ms * 1000ull;
    while (!exited_ && clock_ < target) {
        poll_interrupts();
        // Stop at the next timer edge. While an interrupt waits for the
        // guest to become ready, look again every 20 us. A loop of BIOS calls through
        // a DOS extender takes about that long for each and enables interrupts only
        // in between, so there look again at once.
        const std::uint64_t again = dpmi_ && dpmi_->client && !interrupts_enabled() ? 1 : 24;
        std::uint64_t ticks = std::min(target - clock_, pit_.until_irq());
        if (blaster_) {
            ticks = std::min(ticks, blaster_->until_irq());
            if (blaster_->pending() && !(pic_mask_ >> SoundBlaster::irq & 1))
                ticks = std::min(ticks, again);
        }
        if (pit_.pending() || keyboard_full_ || !scancodes_.empty() || mouse_.events)
            ticks = std::min(ticks, again);
        ticks = std::max<std::uint64_t>(ticks, 1);
        budget_ = std::max<std::uint64_t>(1, (ticks * rate + Pit::frequency - 1) / Pit::frequency);
        stop_requested_ = idle_ = false;
        const bool wide = in_protected();
        const std::uint32_t begin =
            wide ? wide_reg(UC_X86_REG_EIP) : linear(reg(UC_X86_REG_CS), reg(UC_X86_REG_IP));
        const auto status = uc_emu_start(running(), begin, 0xffffffff, 0, 0);
        if (!failure_.empty())
            throw std::runtime_error(failure_ + " at " + describe_cpu());
        if (status != UC_ERR_OK) {
            std::string bytes;
            const auto at = in_protected() ? segment_base(registers(true).cs) + registers(true).eip
                                           : linear(reg(UC_X86_REG_CS), reg(UC_X86_REG_IP));
            for (unsigned i = 0; i < 16; ++i)
                if (std::uint8_t byte = 0; !uc_mem_read(running(), at + i, &byte, 1))
                    bytes += " " + hex(byte, 2);
            throw std::runtime_error(std::string("guest stopped: ") + uc_strerror(status) + " at " +
                                     describe_cpu() + " code" + bytes);
        }
        if (idle_ && cycles_ < budget_)
            cycles_ = budget_;
        sync();
    }
}

// ---------------------------------------------------------------- interrupts

void Machine::push(std::uint16_t value) {
    const std::uint16_t sp = reg(UC_X86_REG_SP) - 2;
    poke16(linear(reg(UC_X86_REG_SS), sp), value);
    reg(UC_X86_REG_SP, sp);
}

void Machine::deliver(unsigned vector) {
    const auto offset = peek16(vector * 4), segment = peek16(vector * 4 + 2);
    if (!offset && !segment)
        throw std::runtime_error("INT " + hex(vector, 2) + " has no handler");
    const auto flags = reg(UC_X86_REG_FLAGS);
    push(flags);
    push(reg(UC_X86_REG_CS));
    push(reg(UC_X86_REG_IP));
    reg(UC_X86_REG_FLAGS, flags & ~(flag_interrupt | flag_trap));
    reg(UC_X86_REG_CS, segment);
    reg(UC_X86_REG_IP, offset);
}

void Machine::on_interrupt(unsigned number) {
    // Only a vector's own stub asks for the host service. The timer stub also
    // raises INT 1Ch, which belongs to the guest if it hooked that.
    if (reg(UC_X86_REG_CS) == rom && reg(UC_X86_REG_IP) == stubs + number * stub_size + 2)
        host_service(number);
    else if (real_trap(number))
        return;
    // Of the interrupts that DOS and the BIOS raise, a program in protected mode
    // gets the ones that are meant for programs.
    else if ((number == 0x1c || number == 0x23 || number == 0x24) && dpmi_ && dpmi_->client &&
             dpmi_->hooked[number])
        protected_irq(number);
    else
        deliver(number);
}

bool Machine::on_invalid() {
    const auto cs = reg(UC_X86_REG_CS), ip = reg(UC_X86_REG_IP);
    const auto code = read(linear(cs, ip), 3);
    // Unicorn reports a software INT 6 here as well.
    if (cs == rom)
        throw std::runtime_error("unhandled invalid opcode");
    if (code[0] == 0xcd && code[1] == 6) {
        reg(UC_X86_REG_IP, ip + 2);
        deliver(6);
        return true;
    }
    // MOV to and from the 386/486 test registers. JetFighter II reads TR6
    // and TR7 as part of its processor checks; QEMU does not have them.
    if (code[0] == 0x0f && (code[1] == 0x24 || code[1] == 0x26) && code[2] >= 0xc0) {
        constexpr int ids[]{UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
                            UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI};
        auto &test = test_registers_[(code[2] >> 3) & 7];
        if (code[1] == 0x24)
            check(uc_reg_write(uc_, ids[code[2] & 7], &test));
        else
            check(uc_reg_read(uc_, ids[code[2] & 7], &test));
        reg(UC_X86_REG_IP, ip + 3);
        return true;
    }
    log_once("invalid opcode, delivered as INT 6");
    deliver(6);
    return true;
}

void Machine::frame_flag(std::uint16_t flag, bool value) {
    const auto address = linear(reg(UC_X86_REG_SS), reg(UC_X86_REG_SP) + 4);
    const auto flags = peek16(address);
    poke16(address, value ? flags | flag : flags & ~flag);
}

void Machine::wait_and_retry() {
    // Run the stub's INT again once something has had a chance to happen.
    reg(UC_X86_REG_IP, reg(UC_X86_REG_IP) - 2);
    reg(UC_X86_REG_FLAGS, reg(UC_X86_REG_FLAGS) | flag_interrupt);
    idle_ = stop_requested_ = true;
    uc_emu_stop(uc_);
}

void Machine::host_service(unsigned number) {
    switch (number) {
    case 0x00:
        std::cerr << "jetfighter: divide error at " << describe_cpu() << '\n';
        terminate(255, 0);
        break;
    case 0x08:
        bios_timer();
        break;
    case 0x09:
        bios_keyboard();
        break;
    case 0x10:
        int10();
        break;
    case 0x11:
        reg(UC_X86_REG_AX, peek16(0x410));
        break;
    case 0x12:
        reg(UC_X86_REG_AX, peek16(0x413));
        break;
    case 0x15:
        int15();
        break;
    case 0x16:
        int16();
        break;
    case 0x1a:
        int1a();
        break;
    case 0x20:
        terminate(0, 0);
        break;
    case 0x21:
        int21();
        break;
    case 0x28: // DOS idle
        idle_ = stop_requested_ = true;
        uc_emu_stop(uc_);
        break;
    case 0x2f:
        int2f();
        break;
    case 0x33:
        int33();
        break;
    case 0x01:
    case 0x02:
    case 0x03:
    case 0x04:
    case 0x05:
    case 0x07:
    case 0x0a:
    case 0x0b:
    case 0x0c:
    case 0x0d:
    case 0x0e:
    case 0x0f:
    case 0x1b:
    case 0x1c:
    case 0x23:
    case 0x70:
    case 0x74:
    case 0x75:
        break;
    default:
        log_once("unhandled INT " + hex(number, 2) + " AX=" + hex(reg(UC_X86_REG_AX)));
        frame_flag(flag_carry, true);
    }
}

// ---------------------------------------------------------------- ports

std::uint32_t Machine::port_in(std::uint32_t port, int size) {
    sync();
    std::uint32_t value = 0;
    for (int i = 0; i < size; ++i)
        value |= std::uint32_t(port_in8(std::uint16_t(port + i))) << (8 * i);
    return value;
}
void Machine::port_out(std::uint32_t port, int size, std::uint32_t value) {
    sync();
    for (int i = 0; i < size; ++i)
        port_out8(std::uint16_t(port + i), std::uint8_t(value >> (8 * i)));
}

std::uint8_t Machine::port_in8(std::uint16_t port) {
    if (vga_.handles_port(port))
        return vga_.in(port, now_us());
    if ((port >= 0x40 && port <= 0x43) || port == 0x61)
        return pit_.in(port);
    if (blaster_) {
        if (SoundBlaster::handles_port(port))
            return blaster_->in(port);
        if (port >= SoundBlaster::base && port < SoundBlaster::base + 10)
            return opl_.in(port & 3, now_us());
    }
    switch (port) {
    case 0x20:
        return pic_reads_service_ ? pic_service_ : 0;
    case 0x21:
        return pic_mask_;
    case 0x60:
        if (keyboard_full_ && (pic_mask_ & 2))
            keyboard_full_ = false; // polled without IRQ 1
        return keyboard_data_;
    case 0x64:
        return 0x14 | (keyboard_full_ ? 1 : 0);
    case 0x201: {
        // Each axis is a one-shot whose length follows the stick. Software
        // times it by counting reads, so count reads as well: the result then
        // does not depend on the emulated speed.
        const unsigned reads = joystick_reads_ < 1000 ? joystick_reads_++ : 1000;
        auto running = [&](double axis) {
            return reads < unsigned(std::lround(Joystick::center +
                                                Joystick::reach * std::clamp(axis, -1.0, 1.0)));
        };
        const int third = !dpmi_ || running(joystick.rudder) ? 4 : 0;
        return 0xc0 | (joystick.buttons[0] ? 0 : 0x10) | (joystick.buttons[1] ? 0 : 0x20) | 8 |
               third | (running(joystick.x) ? 1 : 0) | (running(joystick.y) ? 2 : 0);
    }
    case 0x38a:
    case 0x38b:
        if (!blaster_)
            break;
        [[fallthrough]];
    case 0x388:
    case 0x389:
        return opl_.in(port, now_us());
    default:
        break;
    }
    log_once("read of absent port " + hex(port));
    return 0xff;
}

void Machine::port_out8(std::uint16_t port, std::uint8_t value) {
    if (vga_.handles_port(port)) {
        vga_.out(port, value);
        return;
    }
    if ((port >= 0x40 && port <= 0x43) || port == 0x61) {
        pit_.out(port, value);
        // The next timer edge may have moved closer than the current slice.
        if (port == 0x40) {
            stop_requested_ = true;
        }
        return;
    }
    if (blaster_) {
        if (SoundBlaster::handles_port(port)) {
            blaster_->out(port, value);
            stop_requested_ = true; // the end of a block may have moved closer
            return;
        }
        if (port >= SoundBlaster::base && port < SoundBlaster::base + 10) {
            opl_.out(port & 3, value, now_us());
            return;
        }
    }
    switch (port) {
    case 0x20:
        if ((value & 0x18) == 8) { // OCW3
            if (value & 2)
                pic_reads_service_ = value & 1;
            return;
        }
        if (value == 0x20) // Non-specific EOI ends the highest priority.
            pic_service_ &= pic_service_ - 1;
        else if ((value & 0xf8) == 0x60)
            pic_service_ &= ~(1 << (value & 7));
        if (pit_.pending() || keyboard_full_ || !scancodes_.empty())
            stop_requested_ = true;
        return;
    case 0x21:
        pic_mask_ = value;
        return;
    case 0x201:
        joystick_reads_ = 0;
        return;
    case 0x38a:
    case 0x38b:
        if (!blaster_)
            break;
        [[fallthrough]];
    case 0x388:
    case 0x389:
        opl_.out(port, value, now_us());
        return;
    default:
        break;
    }
    log_once("write to absent port " + hex(port));
}

// ---------------------------------------------------------------- host side

void Machine::key(std::uint16_t code, bool down) {
    if (scancodes_.size() > 64)
        return;
    if (code >> 8)
        scancodes_.push_back(code >> 8);
    scancodes_.push_back((code & 0x7f) | (down ? 0 : 0x80));
}

void Machine::move_mouse(double x, double y) {
    const int nx = std::clamp(int(x * 640), mouse_.min_x, mouse_.max_x);
    const int rows = vga_.text_mode() ? 200 : vga_.height();
    // The third game asks for the mouse in text mode and never sets a range.
    const int ny = std::clamp(int(y * rows), mouse_.min_y, vga_.svga() ? rows - 1 : mouse_.max_y);
    mouse_.motion_x += nx - mouse_.x;
    mouse_.motion_y += ny - mouse_.y;
    if (nx != mouse_.x || ny != mouse_.y)
        mouse_.events |= mouse_.handler_events & 1;
    mouse_.x = nx;
    mouse_.y = ny;
}

void Machine::nudge_mouse(double dx, double dy) {
    const double rows = vga_.text_mode() ? 200 : vga_.height();
    nudge_x_ += dx * 640;
    nudge_y_ += dy * rows;
    const double x = std::trunc(nudge_x_), y = std::trunc(nudge_y_);
    nudge_x_ -= x;
    nudge_y_ -= y;
    move_mouse((mouse_.x + x + 0.5) / 640, (mouse_.y + y + 0.5) / rows);
}

Screen Machine::screen() const {
    if (const auto third = dpmi_ ? third_simulator(memory()) : std::nullopt)
        return third->menu ? Screen::panel : Screen::flight;
    if (!simulator_data_)
        return Screen::main_menu;
    // The first is set while a menu or the pause stops the world, and bit 6 of
    // the other once the briefing is over.
    const Simulator &sim = Simulator::of(game_);
    return peek8(simulator_data_ + sim.menu_shown) || !(peek8(simulator_data_ + sim.briefed) & 0x40)
               ? Screen::panel
               : Screen::flight;
}

void Machine::watch(std::uint32_t address, std::function<void()> callback) {
    watches_.push_back(add_watch(address, std::move(callback)));
}

std::unique_ptr<Machine::Watch> Machine::add_watch(std::uint32_t address,
                                                   std::function<void()> callback) {
    uc_engine *const uc = dpmi_ && address >= Dpmi::heap ? dpmi_->uc : uc_;
    std::unique_ptr<Watch> added(new Watch{this, std::move(callback), uc, 0});
    Watch &w = *added;
    check(uc_hook_add(
        uc, &w.hook, UC_HOOK_CODE,
        reinterpret_cast<void *>(+[](uc_engine *, std::uint64_t, std::uint32_t, void *watch) {
            auto &entry = *static_cast<Watch *>(watch);
            if (entry.machine->failure_.empty())
                entry.machine->guarded(entry.callback);
        }),
        &w, address, address));
    // Code that was already translated does not know about the watch.
    check(uc_ctl_flush_tb(uc));
    return added;
}

// Full Burn's menus have a campaign on two CDs each. They want one by its label in the
// first CD drive and ask the player for it, so it gets there just before they look.
void Machine::change_cds() {
    constexpr std::uint32_t looks = 0x10bd44a;
    if (drive_.cd_count() < 2)
        return;
    cd_check_ = add_watch(looks, [this] {
        // lea edx,[ebp-198h]; mov eax,offset drive; call label_of; lea edx,[ebp-134h]
        constexpr std::uint8_t begins[]{0x8d, 0x95, 0x68, 0xfe, 0xff, 0xff, 0xb8},
            ends[]{0x8d, 0x95, 0xcc, 0xfe, 0xff, 0xff};
        const auto memory = this->memory();
        if (!std::ranges::equal(memory.subspan(looks, std::size(begins)), begins) ||
            !std::ranges::equal(memory.subspan(looks + 16, std::size(ends)), ends))
            return;
        const std::uint32_t wanted = wide_register(UC_X86_REG_EBP) - 0x134;
        std::string label;
        while (wanted + label.size() < memory.size() && label.size() < 11 &&
               memory[wanted + label.size()])
            label += char(memory[wanted + label.size()]);
        drive_.insert(label);
    });
}

void Machine::clear_watches() {
    for (const auto &w : watches_) {
        check(uc_hook_del(w->uc, w->hook));
        check(uc_ctl_flush_tb(w->uc));
    }
    watches_.clear();
}

// Called when the simulator is about to load the pilot's settings.
void Machine::prepare_simulator() {
    // xor ax,ax; test word [4528h],-1; je +3; mov ax,[452Ah]; mov [42A2h],al
    constexpr std::uint8_t code[]{0x33, 0xc0, 0xf7, 0x06, 0x28, 0x45, 0xff, 0xff,
                                  0x74, 0x03, 0xa1, 0x2a, 0x45, 0xa2, 0xa2, 0x42};
    const auto memory = read(0, 0xa0000);
    const auto found = std::search(memory.begin(), memory.end(), std::begin(code), std::end(code));
    if (found == memory.end())
        return;
    simulator_data_ = reg(UC_X86_REG_DS) * 16u;
    game_ = Game::jetfighter2;
    // The joystick is off for a pilot who never saved a setting. Turn the
    // first instruction into "mov al,1" to have it on instead.
    constexpr std::uint8_t on[]{0xb0, 0x01};
    write(std::uint32_t(found - memory.begin()), on);
}

// The same for JetFighter I, whose settings are in JFCON.DAT. Whether the
// joystick is on is one of them, see calibrated_joystick().
void Machine::prepare_first_simulator() {
    const Simulator &sim = Simulator::of(Game::jetfighter1);
    const std::uint32_t data = reg(UC_X86_REG_DS) * 16u;
    const std::int64_t renderer = std::int64_t(data) + (sim.renderer - sim.vars) * 16;
    if (renderer < 0 ||
        !std::ranges::equal(read(std::uint32_t(renderer) + sim.signature_at, sim.signature.size()),
                            sim.signature))
        return;
    simulator_data_ = data;
    game_ = Game::jetfighter1;
}

void Machine::mouse_button(unsigned index, bool down) {
    if (index > 2 || bool(mouse_.buttons & (1 << index)) == down)
        return;
    mouse_.buttons ^= 1 << index;
    mouse_.events |= mouse_.handler_events & (1 << (1 + 2 * index + !down));
    auto &h = mouse_.history[index];
    ++(down ? h.presses : h.releases);
    (down ? h.press_x : h.release_x) = mouse_.x;
    (down ? h.press_y : h.release_y) = mouse_.y;
}

std::vector<std::uint32_t> Machine::pixels() {
    auto image = vga_.pixels(read(0xb8000, 32768));
    if (mouse_.visibility >= 0) {
        // The driver's default arrow, drawn on the host copy only.
        const int w = vga_.width(), h = vga_.height();
        const int mx = mouse_.x * w / 640, my = vga_.text_mode() ? mouse_.y * 2 : mouse_.y;
        for (int y = 0; y < 11; ++y)
            for (int x = 0; x <= y && x < 8; ++x)
                if (mx + x < w && my + y < h && (y < 8 || x < 11 - y))
                    image[std::size_t(my + y) * w + mx + x] =
                        x == 0 || x == y || y == 10 ? 0xff000000 : 0xffffffff;
    }
    return image;
}

std::vector<std::int16_t> Machine::take_audio() {
    auto audio = opl_.take_audio(now_us());
    const auto fresh = pit_.take_audio();
    speaker_.insert(speaker_.end(), fresh.begin(), fresh.end());
    // Both streams follow the same clock but round differently.
    const std::size_t frames = std::min(audio.size() / 2, speaker_.size());
    for (std::size_t i = 0; i < frames; ++i)
        for (unsigned side = 0; side < 2; ++side) {
            auto &sample = audio[i * 2 + side];
            sample = std::int16_t(std::clamp(int(sample) + speaker_[i], -32768, 32767));
        }
    speaker_.erase(speaker_.begin(), speaker_.begin() + std::ptrdiff_t(frames));
    if (blaster_) {
        const auto samples = blaster_->take_audio();
        digital_.insert(digital_.end(), samples.begin(), samples.end());
        const auto count = std::min(audio.size(), digital_.size());
        for (std::size_t i = 0; i < count; ++i)
            audio[i] = std::int16_t(std::clamp(int(audio[i]) + digital_[i], -32768, 32767));
        digital_.erase(digital_.begin(), digital_.begin() + std::ptrdiff_t(count));
    }
    return audio;
}

} // namespace jf2
