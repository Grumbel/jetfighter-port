// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "machine.hpp"
#include "prefetch.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace jf2 {
namespace {
// Programs start above 64K, as LOADFIX arranges, so that old EXEPACK stubs
// do not depend on address wrap-around. MCBs live in guest memory.
constexpr std::uint16_t arena = 0x1000, arena_end = 0xa000;
// The "list of lists" of AH=52h, in the ROM segment between the interrupt stubs and the fonts.
constexpr std::uint16_t lists_segment = 0xf000, lists_offset = 0x2010;
constexpr std::array<int, 14> saved_registers{
    UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX,   UC_X86_REG_SI,
    UC_X86_REG_DI, UC_X86_REG_BP, UC_X86_REG_SP, UC_X86_REG_DS,   UC_X86_REG_ES,
    UC_X86_REG_SS, UC_X86_REG_CS, UC_X86_REG_IP, UC_X86_REG_FLAGS};

std::uint16_t word(std::span<const std::uint8_t> data, std::size_t offset) {
    if (offset + 2 > data.size())
        throw DosError(11, "truncated executable");
    return data[offset] | (data[offset + 1] << 8);
}
} // namespace

// ---------------------------------------------------------------- memory

void Machine::check_mcb(std::uint16_t mcb) const {
    const auto type = peek8(mcb * 16u);
    if (type != 'M' && type != 'Z')
        throw DosError(7, "memory control block destroyed");
}

void Machine::reset_arena() {
    poke8(arena * 16, 'Z');
    poke16(arena * 16 + 1, 0);
    poke16(arena * 16 + 3, arena_end - arena - 1);
}

void Machine::merge_free(std::uint16_t mcb) {
    for (;;) {
        const std::uint32_t at = mcb * 16u;
        if (peek8(at) == 'Z')
            return;
        const std::uint16_t next = mcb + 1 + peek16(at + 3);
        check_mcb(next);
        if (peek16(next * 16u + 1))
            return;
        poke8(at, peek8(next * 16u));
        poke16(at + 3, peek16(at + 3) + 1 + peek16(next * 16u + 3));
    }
}

std::uint16_t Machine::allocate(std::uint16_t paragraphs, std::uint16_t owner,
                                std::uint16_t &largest) {
    largest = 0;
    std::uint16_t best = 0;
    for (std::uint16_t mcb = arena;;) {
        check_mcb(mcb);
        const std::uint32_t at = mcb * 16u;
        if (!peek16(at + 1)) {
            merge_free(mcb);
            const auto size = peek16(at + 3);
            largest = std::max(largest, size);
            const unsigned strategy = allocation_strategy_ & 3;
            if (size >= paragraphs &&
                (!best || strategy == 2 || (strategy == 1 && size < peek16(best * 16u + 3))))
                best = mcb;
        }
        if (peek8(at) == 'Z')
            break;
        mcb += 1 + peek16(at + 3);
    }
    if (!best)
        return 0;
    const std::uint32_t at = best * 16u;
    const auto size = peek16(at + 3);
    if (size > paragraphs) {
        const bool from_top = (allocation_strategy_ & 3) == 2;
        const std::uint16_t first = from_top ? size - paragraphs - 1 : paragraphs;
        const std::uint32_t rest = (best + 1u + first) * 16;
        poke8(rest, peek8(at));
        poke16(rest + 1, 0);
        poke16(rest + 3, size - first - 1);
        poke8(at, 'M');
        poke16(at + 3, first);
        if (from_top) {
            poke16(rest + 1, owner);
            return best + 2 + first;
        }
    }
    poke16(at + 1, owner);
    return best + 1;
}

void Machine::release(std::uint16_t segment) {
    const std::uint16_t mcb = segment - 1;
    if (mcb < arena || mcb >= arena_end)
        throw DosError(9, "invalid memory block");
    const auto type = peek8(mcb * 16u);
    if (type != 'M' && type != 'Z')
        throw DosError(9, "invalid memory block");
    poke16(mcb * 16u + 1, 0);
}

bool Machine::resize(std::uint16_t segment, std::uint16_t paragraphs, std::uint16_t &largest) {
    const std::uint16_t mcb = segment - 1;
    if (mcb < arena || mcb >= arena_end)
        throw DosError(9, "invalid memory block");
    check_mcb(mcb);
    merge_free(mcb);
    const std::uint32_t at = mcb * 16u;
    largest = peek16(at + 3);
    if (paragraphs > largest)
        return false;
    if (paragraphs < largest) {
        const std::uint32_t rest = (segment + std::uint32_t(paragraphs)) * 16;
        poke8(rest, peek8(at));
        poke16(rest + 1, 0);
        poke16(rest + 3, largest - paragraphs - 1);
        poke8(at, 'M');
        poke16(at + 3, paragraphs);
    }
    return true;
}

// ---------------------------------------------------------------- processes

void Machine::make_psp(std::uint16_t segment, std::uint16_t top, std::uint16_t environment,
                       std::string_view tail) {
    const std::uint32_t at = segment * 16u;
    write(at, std::vector<std::uint8_t>(256, 0));
    poke16(at, 0x20cd);
    poke16(at + 2, top);
    const std::uint8_t far_call[]{0x9a, 0xc0, 0xfe, 0x1d, 0xf0};
    write(at + 5, far_call);
    for (unsigned i = 0; i < 6; ++i)
        poke16(at + 0x0a + i * 2, peek16(0x22 * 4 + i * 2));
    poke16(at + 0x16, psp_ ? psp_ : segment);
    for (unsigned i = 0; i < 20; ++i)
        poke8(at + 0x18 + i, i < 5 ? std::uint8_t(i) : 0xff);
    poke16(at + 0x2c, environment);
    poke16(at + 0x32, 20);
    poke16(at + 0x34, 0x18);
    poke16(at + 0x36, segment);
    poke16(at + 0x38, 0xffff);
    poke16(at + 0x3a, 0xffff);
    const std::uint8_t dispatcher[]{0xcd, 0x21, 0xcb};
    write(at + 0x50, dispatcher);
    for (unsigned fcb : {0x5c, 0x6c})
        write(at + fcb + 1, std::vector<std::uint8_t>(11, ' '));
    const auto length = std::min<std::size_t>(tail.size(), 126);
    poke8(at + 0x80, std::uint8_t(length));
    for (std::size_t i = 0; i < length; ++i)
        poke8(at + 0x81 + std::uint32_t(i), std::uint8_t(tail[i]));
    poke8(at + 0x81 + std::uint32_t(length), 13);
}

void Machine::execute(std::string_view program, std::string_view tail,
                      std::uint16_t parent_environment) {
    const auto name = drive_.resolve(program);
    auto file = drive_.load(program);
    if (auto plain = decrypt_prefetch_stub(file))
        file = std::move(*plain);
    simulator_data_ = 0;
    const bool mz = file.size() >= 28 &&
                    ((file[0] == 'M' && file[1] == 'Z') || (file[0] == 'Z' && file[1] == 'M'));
    std::size_t header = 0, image = file.size();
    unsigned minimum = 0x1000, maximum = 0xffff;
    if (mz) {
        header = word(file, 8) * 16u;
        const std::size_t pages = word(file, 4), last = word(file, 2) & 511;
        const std::size_t length = pages * 512 - (last ? 512 - last : 0);
        if (length < header || header > file.size())
            throw DosError(11, "invalid MZ header in " + name);
        image = std::min(length, file.size()) - header;
        minimum = 16 + unsigned(image + 15) / 16 + word(file, 10);
        maximum = std::max<unsigned>(
            minimum, std::min<unsigned>(0xffff, 16 + unsigned(image + 15) / 16 + word(file, 12)));
    } else if (image > 0xfe00)
        throw DosError(11, "COM image is too large: " + name);

    // Environment block: variables, an empty string, one trailing string.
    std::string environment;
    if (parent_environment) {
        for (auto at = parent_environment * 16u; peek8(at);) {
            auto entry = read_string(at);
            at += std::uint32_t(entry.size()) + 1;
            // JF3.EXE sets this for the CauseWay extender of the menus, which
            // would otherwise drive the CPU's own protected mode.
            if (drive_.has_directories() && entry == "CAUSEWAY=NOVM")
                entry = "CAUSEWAY=DPMI NOVM";
            environment += entry + '\0';
        }
    } else {
        environment = std::string("COMSPEC=C:\\COMMAND.COM\0PATH=C:\\\0", 32);
        if (drive_.has_directories()) // for programs that are started without JF3.EXE
            environment += std::string("CAUSEWAY=DPMI NOVM") + '\0';
    }
    environment += '\0';
    environment += '\1';
    environment += '\0';
    environment += drive_.full_name(program) + '\0';

    std::uint16_t largest = 0;
    const auto strategy = std::exchange(allocation_strategy_, 0);
    const auto env = allocate(std::uint16_t((environment.size() + 15) / 16), 8, largest);
    std::uint16_t block = 0;
    if (env) {
        allocate(0xffff, 8, largest);
        if (largest >= minimum)
            block = allocate(std::uint16_t(std::min<unsigned>(largest, maximum)), 8, largest);
    }
    allocation_strategy_ = strategy;
    if (!block) {
        if (env)
            release(env);
        throw DosError(8, "not enough memory for " + name);
    }
    poke16((env - 1) * 16u + 1, block);
    poke16((block - 1) * 16u + 1, block);
    write(env * 16u, std::span(reinterpret_cast<const std::uint8_t *>(environment.data()),
                               environment.size()));

    if (psp_) {
        Saved saved;
        for (std::size_t i = 0; i < saved_registers.size(); ++i)
            saved.regs[i] = reg(saved_registers[i]);
        saved.program = program_;
        saved.psp = psp_;
        saved.child_psp = block;
        parents_.push_back(saved);
    }
    const std::uint16_t top = block + peek16((block - 1) * 16u + 3);
    make_psp(block, top, env, tail);
    psp_ = dta_segment_ = block;
    dta_offset_ = 0x80;
    program_ = name;

    const std::uint16_t load = block + 16;
    write(load * 16u, std::span(file).subspan(header, image));
    std::uint16_t cs = block, ip = 0x100, ss = block, sp = 0xfffe;
    if (mz) {
        for (unsigned i = 0; i < word(file, 6); ++i) {
            const auto at = word(file, 24) + i * 4u;
            const auto target = linear(load + word(file, at + 2), word(file, at));
            if (target >= arena_end * 16u)
                throw DosError(11, "relocation outside memory in " + name);
            poke16(target, peek16(target) + load);
        }
        ss = load + word(file, 14);
        sp = word(file, 16);
        ip = word(file, 20);
        cs = load + word(file, 22);
    } else
        poke16(linear(ss, sp), 0); // RET reaches the INT 20h in the PSP
    for (int id : saved_registers)
        reg(id, 0);
    reg(UC_X86_REG_SS, ss);
    reg(UC_X86_REG_SP, sp);
    reg(UC_X86_REG_DS, block);
    reg(UC_X86_REG_ES, block);
    reg(UC_X86_REG_FLAGS, 0x7202); // IOPL and NT read as set on a 386
    reg(UC_X86_REG_CX, 0x00ff);
    reg(UC_X86_REG_DX, block);
    reg(UC_X86_REG_CS, cs);
    reg(UC_X86_REG_IP, ip);
    if (config_.trace)
        std::cerr << "EXEC " << name << " \"" << tail << "\" PSP " << std::hex << block << std::dec
                  << '\n';
}

void Machine::start(std::string_view program, std::string_view tail) {
    if (psp_)
        throw std::runtime_error("a program is already running");
    reset_arena();
    handles_.resize(5);
    for (auto &entry : handles_)
        entry = {-1, true, true, 0, 2, "CON", ""};
    execute(program, tail, 0);
}

void Machine::load_overlay(std::string_view program, std::uint16_t segment,
                           std::uint16_t relocation) {
    auto file = drive_.load(program);
    if (auto plain = decrypt_prefetch_stub(file))
        file = std::move(*plain);
    std::size_t header = 0;
    const bool mz = file.size() >= 28 && file[0] == 'M' && file[1] == 'Z';
    if (mz)
        header = std::min<std::size_t>(word(file, 8) * 16u, file.size());
    if (segment * 16u + file.size() - header > arena_end * 16u)
        throw DosError(8, "overlay does not fit");
    write(segment * 16u, std::span(file).subspan(header));
    for (unsigned i = 0; mz && i < word(file, 6); ++i) {
        const auto at = word(file, 24) + i * 4u;
        const auto target = linear(segment + word(file, at + 2), word(file, at));
        if (target >= arena_end * 16u)
            throw DosError(11, "relocation outside memory");
        poke16(target, peek16(target) + relocation);
    }
}

void Machine::terminate(std::uint8_t code, unsigned reason, std::uint16_t keep) {
    if (config_.trace)
        std::cerr << "EXIT " << program_ << " code " << std::hex << unsigned(code) << std::dec
                  << '\n';
    return_code_ = std::uint16_t(code | (reason << 8));
    leave_protected();
    // A program may have switched to a PSP of its own (AH=26h and AH=50h).
    // Free what belongs to either one.
    const std::uint16_t first_psp = parents_.empty() ? psp_ : parents_.back().child_psp;
    auto owned = [&](std::uint16_t owner) {
        return owner && (owner == psp_ || owner == first_psp);
    };
    for (std::size_t i = 5; i < handles_.size(); ++i)
        if (owned(handles_[i].owner))
            close_handle(handles_[i]);
    for (unsigned i = 0; i < 6; ++i)
        poke16(0x22 * 4 + i * 2, peek16(first_psp * 16u + 0x0a + i * 2));
    if (reason == 3) {
        std::uint16_t largest = 0;
        resize(psp_, keep, largest);
    } else
        for (std::uint16_t mcb = arena;;) {
            check_mcb(mcb);
            const std::uint32_t at = mcb * 16u;
            if (owned(peek16(at + 1)))
                poke16(at + 1, 0);
            if (peek8(at) == 'Z')
                break;
            mcb += 1 + peek16(at + 3);
        }
    if (parents_.empty()) {
        exited_ = true;
        exit_code_ = code;
        uc_emu_stop(uc_);
        return;
    }
    const auto saved = parents_.back();
    parents_.pop_back();
    for (std::size_t i = 0; i < saved_registers.size(); ++i)
        reg(saved_registers[i], saved.regs[i]);
    program_ = saved.program;
    psp_ = saved.psp;
    dta_segment_ = psp_;
    dta_offset_ = 0x80;
    frame_flag(flag_carry, false);
}

// ---------------------------------------------------------------- handles

unsigned Machine::new_handle(int fd, std::string name, unsigned access) {
    std::size_t number = 5;
    while (number < handles_.size() && handles_[number].open)
        ++number;
    if (number >= 255) {
        ::close(fd);
        throw DosError(4, "too many open files");
    }
    if (number >= handles_.size())
        handles_.resize(number + 1);
    // The current directory may change, and so may the CD in a drive.
    name = drive_.resolve(name);
    const unsigned drive = drive_.has_directories() ? drive_.drive_of(name) : 2;
    handles_[number] = {fd,
                        false,
                        true,
                        psp_,
                        access,
                        std::move(name),
                        drive_.is_cd(drive) ? drive_.label(drive) : ""};
    return unsigned(number);
}

Machine::Handle &Machine::handle(unsigned number) {
    if (number >= handles_.size() || !handles_[number].open)
        throw DosError(6, "invalid handle");
    return handles_[number];
}

void Machine::close_handle(Handle &entry) {
    if (entry.fd >= 0)
        ::close(entry.fd);
    entry = Handle{};
}

std::vector<std::uint8_t> Machine::read_handle(Handle &entry, unsigned count) {
    std::vector<std::uint8_t> data(count);
    std::size_t done = 0;
    while (done < count) {
        const auto got = ::read(entry.fd, data.data() + done, count - done);
        if (got < 0)
            throw DosError(5, "read failed");
        if (!got)
            break;
        done += std::size_t(got);
    }
    data.resize(done);
    return data;
}

void Machine::console(std::uint8_t character) {
    if (character == 9) {
        do
            teletype(' ', 7);
        while (peek8(0x450) & 7);
    } else
        teletype(character, 7);
    if (config_.trace)
        std::cerr << char(character);
}

std::tm Machine::guest_time() const {
    const std::time_t now = config_.start_time + std::time_t(now_us() / 1000000);
    return platform::local_time(now);
}

void Machine::find_next() {
    if (search_.empty())
        throw DosError(18, "no more files");
    const auto entry = search_.front();
    search_.erase(search_.begin());
    const auto at = linear(dta_segment_, dta_offset_);
    poke8(at + 0x15, entry.attributes);
    poke16(at + 0x16, entry.time);
    poke16(at + 0x18, entry.date);
    poke16(at + 0x1a, std::uint16_t(entry.size));
    poke16(at + 0x1c, std::uint16_t(entry.size >> 16));
    std::array<std::uint8_t, 13> name{};
    std::copy_n(entry.name.begin(), std::min<std::size_t>(12, entry.name.size()), name.begin());
    write(at + 0x1e, name);
}

// ---------------------------------------------------------------- INT 21h

void Machine::int21() {
    const unsigned function = reg8(UC_X86_REG_AH);
    if (config_.trace) {
        // Polling calls would drown everything else.
        const bool poll = (function >= 6 && function <= 0x0c) || function == 0x2a ||
                          function == 0x2c || function == 2;
        if (!poll) {
            char line[160];
            std::snprintf(line, sizeof line, "%9.3f INT21 ", double(now_us()) / 1000);
            std::cerr << line << describe_cpu();
            if (in_protected()) { // DOS works with the registers of real mode
                std::snprintf(line, sizeof line, " real AX=%04X BX=%04X CX=%04X DX=%04X",
                              unsigned(reg(UC_X86_REG_AX)), unsigned(reg(UC_X86_REG_BX)),
                              unsigned(reg(UC_X86_REG_CX)), unsigned(reg(UC_X86_REG_DX)));
                std::cerr << line;
            }
            if (function == 0x3c || function == 0x3d || function == 0x41 || function == 0x4b ||
                function == 0x4e || function == 0x6c)
                std::cerr
                    << " \""
                    << read_string(linear(reg(UC_X86_REG_DS),
                                          reg(function == 0x6c ? UC_X86_REG_SI : UC_X86_REG_DX)))
                           .substr(0, 64)
                    << '"';
            std::cerr << '\n';
        }
    }
    try {
        dos_call(function);
    } catch (const DosError &error) {
        if (config_.trace)
            std::cerr << "      error " << error.code << ": " << error.what() << '\n';
        reg(UC_X86_REG_AX, std::uint16_t(error.code));
        frame_flag(flag_carry, true);
    }
}

void Machine::dos_call(unsigned function) {
    const auto al = reg8(UC_X86_REG_AL), dl = reg8(UC_X86_REG_DL);
    const auto bx = reg(UC_X86_REG_BX), cx = reg(UC_X86_REG_CX), dx = reg(UC_X86_REG_DX);
    const auto ds_dx = linear(reg(UC_X86_REG_DS), dx);
    auto success = [&] { frame_flag(flag_carry, false); };
    // Returns false after arranging a retry when no key is waiting.
    auto read_key = [&](std::uint8_t &character) {
        if (pending_scan_) {
            character = std::exchange(pending_scan_, 0);
            return true;
        }
        const auto key = take_bios_key();
        if (!key) {
            wait_and_retry();
            return false;
        }
        character = key & 255;
        if (!character)
            pending_scan_ = key >> 8;
        return true;
    };
    switch (function) {
    case 0x00:
        terminate(0, 0);
        break;
    case 0x01:
    case 0x07:
    case 0x08: {
        std::uint8_t c = 0;
        if (read_key(c)) {
            reg8(UC_X86_REG_AL, c);
            if (function == 1)
                console(c);
        }
        break;
    }
    case 0x02:
        console(dl);
        break;
    case 0x06:
        if (dl != 0xff) {
            console(dl);
            reg8(UC_X86_REG_AL, dl);
        } else {
            const bool ready = pending_scan_ || bios_key_pending();
            std::uint8_t c = 0;
            if (ready)
                read_key(c);
            reg8(UC_X86_REG_AL, c);
            frame_flag(flag_zero, !ready);
        }
        break;
    case 0x09:
        for (char c : read_string(ds_dx, '$'))
            console(std::uint8_t(c));
        break;
    case 0x0a: {
        // The partial line lives in the guest buffer, its length at +1.
        // wait_and_retry() re-enters here, so a marker tells a new line.
        const unsigned limit = peek8(ds_dx);
        if (!line_active_) {
            line_active_ = true;
            poke8(ds_dx + 1, 0);
        }
        for (;;) {
            std::uint8_t c = 0;
            if (!read_key(c))
                return;
            unsigned length = peek8(ds_dx + 1);
            if (c == 13) {
                poke8(ds_dx + 2 + length, 13);
                line_active_ = false;
                console(13);
                return;
            }
            if (c == 8 && length) {
                poke8(ds_dx + 1, std::uint8_t(length - 1));
                console(8);
                console(' ');
                console(8);
            } else if (c >= 32 && length + 1 < limit) {
                poke8(ds_dx + 2 + length, c);
                poke8(ds_dx + 1, std::uint8_t(length + 1));
                console(c);
            }
        }
    }
    case 0x0b:
        reg8(UC_X86_REG_AL, pending_scan_ || bios_key_pending() ? 0xff : 0);
        break;
    case 0x0c:
        poke16(0x41a, peek16(0x41c));
        pending_scan_ = 0;
        if (al == 1 || al == 6 || al == 7 || al == 8 || al == 0x0a) {
            // A retry must not flush again, so continue as the subfunction.
            reg8(UC_X86_REG_AH, al);
            dos_call(al);
        }
        break;
    case 0x0d:
        break;
    case 0x0e:
        drive_.select(dl);
        reg8(UC_X86_REG_AL, std::uint8_t(3 + drive_.cd_count()));
        break;
    case 0x19:
        reg8(UC_X86_REG_AL, std::uint8_t(drive_.current()));
        break;
    case 0x1a:
        dta_segment_ = reg(UC_X86_REG_DS);
        dta_offset_ = dx;
        break;
    case 0x25:
        poke16(al * 4u, dx);
        poke16(al * 4u + 2, reg(UC_X86_REG_DS));
        break;
    case 0x26: {
        // Copy the current PSP; the caller moves its own code in behind it.
        const auto copy = read(psp_ * 16u, 256);
        write(dx * 16u, copy);
        for (unsigned i = 0; i < 6; ++i)
            poke16(dx * 16u + 0x0a + i * 2, peek16(0x22 * 4 + i * 2));
        break;
    }
    case 0x29: { // parse a file name at DS:SI into the FCB at ES:DI
        constexpr std::string_view separators = ":.;,=+\t ";
        const auto segment = reg(UC_X86_REG_DS);
        const auto fcb = linear(reg(UC_X86_REG_ES), reg(UC_X86_REG_DI));
        auto si = reg(UC_X86_REG_SI);
        auto at = [&](unsigned ahead = 0) {
            return char(peek8(linear(segment, std::uint16_t(si + ahead))));
        };
        auto ends = [&](char c) {
            return static_cast<unsigned char>(c) <= ' ' || separators.find(c) != separators.npos ||
                   std::string_view("<>|/\\\"[]").find(c) != std::string_view::npos;
        };
        bool wildcard = false, bad_drive = false;
        // An absent field is blanked unless its bit in AL says to keep it.
        auto field = [&](unsigned offset, unsigned size, bool present, unsigned keep) {
            if (!present && (al & keep))
                return;
            unsigned n = 0;
            for (; present && !ends(at()); ++si) {
                if (n >= size)
                    continue;
                if (at() == '*') {
                    for (; n < size; ++n)
                        poke8(fcb + offset + n, '?');
                    wildcard = true;
                    continue;
                }
                wildcard |= at() == '?';
                const char c = at();
                poke8(fcb + offset + n++, std::uint8_t(c >= 'a' && c <= 'z' ? c - 32 : c));
            }
            for (; n < size; ++n)
                poke8(fcb + offset + n, ' ');
        };
        while (at() == ' ' || at() == '\t')
            ++si;
        if ((al & 1) && at() && separators.find(at()) != separators.npos)
            for (++si; at() == ' ' || at() == '\t';)
                ++si;
        if (!ends(at()) && at(1) == ':') {
            const auto drive = (at() | 32) - 'a' + 1;
            bad_drive = !drive_.present(unsigned(drive - 1));
            poke8(fcb, std::uint8_t(drive));
            si += 2;
        } else if (!(al & 2))
            poke8(fcb, 0);
        field(1, 8, !ends(at()), 4);
        const bool dot = at() == '.';
        si += dot;
        field(9, 3, dot, 8);
        reg(UC_X86_REG_SI, si);
        reg8(UC_X86_REG_AL, bad_drive ? 0xff : wildcard);
        break;
    }
    case 0x2a: {
        const auto now = guest_time();
        reg(UC_X86_REG_CX, std::uint16_t(now.tm_year + 1900));
        reg8(UC_X86_REG_DH, std::uint8_t(now.tm_mon + 1));
        reg8(UC_X86_REG_DL, std::uint8_t(now.tm_mday));
        reg8(UC_X86_REG_AL, std::uint8_t(now.tm_wday));
        break;
    }
    case 0x2c: {
        const auto now = guest_time();
        reg8(UC_X86_REG_CH, std::uint8_t(now.tm_hour));
        reg8(UC_X86_REG_CL, std::uint8_t(now.tm_min));
        reg8(UC_X86_REG_DH, std::uint8_t(now.tm_sec));
        reg8(UC_X86_REG_DL, std::uint8_t(now_us() / 10000 % 100));
        break;
    }
    case 0x2b:
    case 0x2d: // The guest clock stays tied to the host.
        reg8(UC_X86_REG_AL, 0);
        break;
    case 0x2e:
        break;
    case 0x2f:
        reg(UC_X86_REG_ES, dta_segment_);
        reg(UC_X86_REG_BX, dta_offset_);
        break;
    case 0x30:
        reg(UC_X86_REG_AX, 0x0005); // DOS 5.0
        reg(UC_X86_REG_BX, 0xff00);
        reg(UC_X86_REG_CX, 0);
        break;
    case 0x31:
        terminate(al, 3, dx);
        break;
    case 0x33:
        if (al == 0)
            reg8(UC_X86_REG_DL, 0);
        else if (al == 6)
            reg(UC_X86_REG_BX, 0x0005);
        break;
    case 0x35:
        reg(UC_X86_REG_BX, peek16(al * 4u));
        reg(UC_X86_REG_ES, peek16(al * 4u + 2));
        break;
    case 0x36: // 16M free
        if (dl && !drive_.present(dl - 1u)) {
            reg(UC_X86_REG_AX, 0xffff);
            break;
        }
        if (drive_.is_cd(dl ? dl - 1u : drive_.current())) { // a CD, by which programs know it
            reg(UC_X86_REG_AX, 1);
            reg(UC_X86_REG_BX, 0);
            reg(UC_X86_REG_CX, 2048);
            reg(UC_X86_REG_DX, 0xffff);
            break;
        }
        reg(UC_X86_REG_AX, 8);
        reg(UC_X86_REG_BX, 4096);
        reg(UC_X86_REG_CX, 512);
        reg(UC_X86_REG_DX, 8192);
        break;
    case 0x3b:
        drive_.change_directory(read_string(ds_dx));
        success();
        break;
    case 0x3c:
    case 0x5b: {
        const auto name = read_string(ds_dx);
        reg(UC_X86_REG_AX,
            std::uint16_t(new_handle(drive_.create(name, function == 0x5b), name, 2)));
        success();
        break;
    }
    case 0x3d: {
        const auto name = read_string(ds_dx);
        reg(UC_X86_REG_AX, std::uint16_t(new_handle(drive_.open(name, al), name, al & 7)));
        if (program_.ends_with("DATA.EXE") && drive_.resolve(name) == "JF2Z.DAT")
            prepare_simulator();
        else if (drive_.resolve(name) == "JFCON.DAT")
            prepare_first_simulator();
        success();
        break;
    }
    case 0x3e:
        if (auto &entry = handle(bx); entry.device)
            entry.open = bx < 5;
        else
            close_handle(entry);
        success();
        break;
    case 0x3f: {
        auto &entry = handle(bx);
        if (entry.device && bx == 0 && cx) { // the keyboard, a line at a time
            while (typed_ready_.empty()) {
                std::uint8_t c = 0;
                if (!read_key(c))
                    return;
                if (c == 13) {
                    typed_ready_ = std::exchange(typed_, {}) + "\r\n";
                    console(13);
                    console(10);
                } else if (c == 8 && !typed_.empty()) {
                    typed_.pop_back();
                    for (const char echo : {'\b', ' ', '\b'})
                        console(std::uint8_t(echo));
                } else if (c >= 32 && typed_.size() < 126) {
                    typed_ += char(c);
                    console(c);
                }
            }
            const auto part = typed_ready_.substr(0, cx);
            typed_ready_.erase(0, part.size());
            write(ds_dx, std::span(reinterpret_cast<const std::uint8_t *>(part.data()), part.size()));
            reg(UC_X86_REG_AX, std::uint16_t(part.size()));
            success();
            break;
        }
        if (entry.device) {
            reg(UC_X86_REG_AX, 0);
            success();
            break;
        }
        const auto data = read_handle(entry, cx);
        // Offsets wrap inside the segment, as in the real kernel's copies.
        const std::size_t first = std::min<std::size_t>(data.size(), 0x10000u - dx);
        write(ds_dx, std::span(data).first(first));
        write(linear(reg(UC_X86_REG_DS), 0), std::span(data).subspan(first));
        reg(UC_X86_REG_AX, std::uint16_t(data.size()));
        success();
        break;
    }
    case 0x40: {
        auto &entry = handle(bx);
        const auto data = read(ds_dx, cx);
        if (entry.device) {
            for (auto c : data)
                console(c);
        } else if (!cx) {
            if (::ftruncate(entry.fd, ::lseek(entry.fd, 0, SEEK_CUR)))
                throw DosError(5, "truncate failed");
        } else if (::write(entry.fd, data.data(), data.size()) != ssize_t(data.size()))
            throw DosError(5, "write failed");
        reg(UC_X86_REG_AX, cx);
        success();
        break;
    }
    case 0x41:
        drive_.remove(read_string(ds_dx));
        success();
        break;
    case 0x42: {
        auto &entry = handle(bx);
        off_t position = 0;
        if (!entry.device) {
            const auto offset = std::int32_t((std::uint32_t(cx) << 16) | dx);
            if (al > 2)
                throw DosError(1, "invalid seek");
            position = ::lseek(entry.fd, al ? off_t(offset) : off_t(std::uint32_t(offset)),
                               al == 0   ? SEEK_SET
                               : al == 1 ? SEEK_CUR
                                         : SEEK_END);
            if (position < 0)
                throw DosError(25, "seek failed");
        }
        reg(UC_X86_REG_AX, std::uint16_t(position));
        reg(UC_X86_REG_DX, std::uint16_t(position >> 16));
        success();
        break;
    }
    case 0x43:
        drive_.stat(read_string(ds_dx));
        if (al == 0)
            reg(UC_X86_REG_CX, 0x20);
        success();
        break;
    case 0x44: {
        if (al == 0) {
            const bool device = handle(bx).device;
            reg(UC_X86_REG_DX, device ? 0x80d3 : 0x0002);
            reg(UC_X86_REG_AX, reg(UC_X86_REG_DX));
        } else if (al == 6 || al == 7)
            reg8(UC_X86_REG_AL, 0xff);
        else if (al == 8)
            reg(UC_X86_REG_AX, 1);
        else if (al == 9 || al == 0x0a)
            reg(UC_X86_REG_DX, 0);
        else if (al != 1)
            throw DosError(1, "unsupported IOCTL");
        success();
        break;
    }
    case 0x45: {
        auto &entry = handle(bx);
        const auto copy = entry;
        const int fd = copy.device ? -1 : ::dup(copy.fd);
        const auto number = new_handle(fd, copy.name, copy.access);
        handles_[number].device = copy.device;
        reg(UC_X86_REG_AX, std::uint16_t(number));
        success();
        break;
    }
    case 0x47:
    {
        const auto directory = drive_.directory(dl ? dl - 1u : drive_.current()) + '\0';
        write(linear(reg(UC_X86_REG_DS), reg(UC_X86_REG_SI)),
              std::span(reinterpret_cast<const std::uint8_t *>(directory.data()), directory.size()));
        success();
    }
        break;
    case 0x48: {
        std::uint16_t largest = 0;
        const auto segment = allocate(bx, psp_, largest);
        if (!segment) {
            reg(UC_X86_REG_BX, largest);
            throw DosError(8, "out of memory");
        }
        reg(UC_X86_REG_AX, segment);
        success();
        break;
    }
    case 0x49:
        release(reg(UC_X86_REG_ES));
        success();
        break;
    case 0x4a: {
        std::uint16_t largest = 0;
        if (!resize(reg(UC_X86_REG_ES), bx, largest)) {
            reg(UC_X86_REG_BX, largest);
            throw DosError(8, "out of memory");
        }
        success();
        break;
    }
    case 0x4b: {
        const auto name = read_string(ds_dx);
        const auto block = linear(reg(UC_X86_REG_ES), bx);
        if (al == 3) {
            load_overlay(name, peek16(block), peek16(block + 2));
            success();
            break;
        }
        if (al != 0)
            throw DosError(1, "unsupported EXEC mode");
        if (!skip_.first.empty() && drive_.resolve(name) == skip_.first) {
            skip_.first.clear();
            return_code_ = skip_.second;
            success();
            break;
        }
        const auto environment = peek16(block);
        const auto tail = linear(peek16(block + 4), peek16(block + 2));
        std::string arguments;
        for (unsigned i = 0; i < peek8(tail); ++i)
            arguments += char(peek8(tail + 1 + i));
        const bool in_dpmi = dpmi_ && dpmi_->client && dpmi_->psp == psp_;
        execute(name, arguments,
                environment ? environment
                : in_dpmi   ? dpmi_->environment
                            : peek16(psp_ * 16u + 0x2c));
        break;
    }
    case 0x4c:
        terminate(al, 0);
        break;
    case 0x4d:
        reg(UC_X86_REG_AX, std::exchange(return_code_, 0));
        success();
        break;
    case 0x4e:
    {
        const auto pattern = read_string(ds_dx);
        if (cx == 8) { // only the label of the disk
            const unsigned drive = drive_.drive_of(pattern);
            if (!drive_.is_cd(drive))
                throw DosError(18, "no label");
            search_ = {{drive_.label(drive), 8, 0, 0, 0}};
            if (search_[0].name.size() > 8)
                search_[0].name.insert(8, ".");
        } else {
            search_ = drive_.list(pattern);
            if (!(cx & 0x10))
                std::erase_if(search_, [](const DirEntry &e) { return e.attributes & 0x10; });
        }
    }
        find_next();
        success();
        break;
    case 0x4f:
        find_next();
        success();
        break;
    case 0x50:
        psp_ = bx;
        break;
    case 0x51:
    case 0x62:
        reg(UC_X86_REG_BX, psp_);
        break;
    case 0x52: {
        // Of DOS's own tables only the chain of memory blocks exists, whose start is in
        // front of the list. FFFFh in the list itself ends every other chain at once.
        // Written for each call, so that it is also there after loading an older savestate.
        const auto lists = linear(lists_segment, lists_offset);
        poke16(lists - 2, arena);
        write(lists, std::vector<std::uint8_t>(0x40, 0xff));
        reg(UC_X86_REG_ES, lists_segment);
        reg(UC_X86_REG_BX, lists_offset);
        break;
    }
    case 0x67: // DOS 3.3+ set handle count. The runtime asks for 20.
        if (bx < 20 || bx > 255)
            throw DosError(4, "too many open files");
        poke16(psp_ * 16u + 0x32, bx);
        success();
        break;
    case 0x54:
        reg8(UC_X86_REG_AL, 0);
        break;
    case 0x6c: { // DOS 4's way to open or create, as Watcom's C library does it
        const auto name = read_string(linear(reg(UC_X86_REG_DS), reg(UC_X86_REG_SI)));
        const bool there = drive_.exists(name);
        const unsigned wanted = there ? dl & 0xf : dl >> 4;
        if (!wanted)
            throw DosError(there ? 80 : 2, there ? "file exists" : "file not found: " + name);
        const bool open = there && wanted == 1;
        const unsigned access = open ? bx & 7 : 2;
        const int fd = open ? drive_.open(name, access) : drive_.create(name, false);
        reg(UC_X86_REG_AX, std::uint16_t(new_handle(fd, name, access)));
        reg(UC_X86_REG_CX, open ? 1 : there ? 3 : 2);
        success();
        break;
    }
    case 0x56:
        drive_.rename(read_string(ds_dx),
                      read_string(linear(reg(UC_X86_REG_ES), reg(UC_X86_REG_DI))));
        success();
        break;
    case 0x57:
        if (al == 0) {
            const auto entry = drive_.stat(handle(bx).name);
            reg(UC_X86_REG_CX, entry.time);
            reg(UC_X86_REG_DX, entry.date);
        }
        success();
        break;
    case 0x58:
        if (al == 0)
            reg(UC_X86_REG_AX, allocation_strategy_);
        else if (al == 1)
            allocation_strategy_ = std::uint8_t(bx);
        else
            throw DosError(1, "no upper memory");
        success();
        break;
    default:
        log_once("unhandled DOS service");
        throw DosError(1, "unsupported function");
    }
}

} // namespace jf2
