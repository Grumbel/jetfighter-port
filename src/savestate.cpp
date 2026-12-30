// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "savestate.hpp"
#include "machine.hpp"
#include "state_io.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <unistd.h>
#include <zlib.h>

namespace fs = std::filesystem;
namespace jf2 {

// ---------------------------------------------------------------- the machine

namespace {
constexpr std::uint32_t real_memory = 0x110000; // as in machine.cpp
constexpr std::uint32_t graphics = 0xa0000, graphics_end = 0xb0000;
constexpr std::uint32_t page = 4096;
using Page = std::array<std::uint8_t, page>;
constexpr Page empty{};

void cpu_state(StateIo &io, uc_engine *uc) {
    uc_state s;
    uc_save(uc, &s);
    io(s.r, s.base, s.debug, s.result, s.carries, s.other_flags, s.stack_mask, s.eip, s.gdt,
       s.gdt_limit, s.ldt, s.ldt_limit, s.top, s.real, s.integer, s.selector, s.control, s.status,
       s.exact, s.empty, s.small);
    if (io.loading())
        uc_restore(uc, &s);
}
} // namespace

// Only the pages with something in them. Those that change go through the CPU, which
// may have translated what was there.
void Machine::memory_state(StateIo &io, std::uint32_t size) {
    uc_engine *const uc = dpmi_ ? dpmi_->uc : uc_;
    for (std::uint32_t at = 0; at < size; at += page) {
        if (at >= graphics && at < graphics_end)
            continue; // is that of the VGA
        bool used = std::memcmp(memory_ + at, empty.data(), page) != 0;
        io(used);
        if (!io.loading()) {
            if (used)
                io.bytes(memory_ + at, page);
            continue;
        }
        Page data{};
        if (used)
            io(data);
        if (std::memcmp(memory_ + at, data.data(), page))
            check(uc_mem_write(uc, at, data.data(), page));
    }
    if (!dpmi_)
        return;
    const auto video = vga_.svga_memory();
    for (std::size_t at = 0; at < video.size(); at += page) {
        bool used = std::memcmp(&video[at], empty.data(), page) != 0;
        io(used);
        if (used)
            io.bytes(&video[at], page);
        else if (io.loading())
            std::memset(&video[at], 0, page);
    }
}

void Machine::remove_protected_cpu() {
    // The next program in protected mode expects to find nothing.
    for (std::uint32_t at = real_memory; at < Dpmi::memory_end; at += page)
        if (std::memcmp(memory_ + at, empty.data(), page))
            check(uc_mem_write(dpmi_->uc, at, empty.data(), page));
    std::ranges::fill(vga_.svga_memory(), 0);
    cd_check_.reset();
    uc_close(dpmi_->uc);
    dpmi_.reset();
}

void Machine::handle_state(StateIo &io) {
    auto number = std::uint32_t(handles_.size());
    io(number);
    if (io.loading()) {
        if (number > 255)
            throw std::runtime_error("the savestate is damaged");
        for (Handle &entry : handles_)
            close_handle(entry);
        handles_.assign(number, {});
    }
    for (Handle &entry : handles_) {
        const bool file = entry.fd >= 0;
        std::int64_t position = file ? ::lseek(entry.fd, 0, SEEK_CUR) : 0;
        bool open = entry.open;
        io(entry.device, open, entry.owner, entry.access, entry.name, entry.cd, position);
        if (!io.loading())
            continue;
        entry.open = open;
        if (!open || entry.device)
            continue;
        if (!entry.cd.empty())
            for (unsigned drive = 3; drive_.is_cd(drive); ++drive)
                if (drive_.label(drive) == entry.cd)
                    entry.name[0] = char('A' + drive);
        try {
            entry.fd = entry.access && !drive_.exists(entry.name)
                           ? drive_.create(entry.name, false)
                           : drive_.open(entry.name, entry.access);
        } catch (const DosError &) {
            throw std::runtime_error("the file " + entry.name + " of the savestate is gone");
        }
        ::lseek(entry.fd, off_t(position), SEEK_SET);
    }
}

void Machine::state(StateIo &io) {
    bool with_protected = bool(dpmi_), with_blaster = bool(blaster_);
    io(with_blaster, with_protected);
    if (with_blaster != bool(blaster_))
        throw std::runtime_error("the savestate is from another game");
    if (io.loading()) {
        clear_watches();
        if (with_protected && !dpmi_)
            create_protected_cpu();
        else if (!with_protected && dpmi_)
            remove_protected_cpu();
    }
    memory_state(io, dpmi_ ? Dpmi::memory_end : real_memory);
    cpu_state(io, uc_);
    if (dpmi_) {
        cpu_state(io, dpmi_->uc);
        dpmi_->state(io);
    }
    vga_.state(io);
    pit_.state(io);
    opl_.state(io);
    if (blaster_)
        blaster_->state(io);
    drive_.state(io);
    handle_state(io);

    auto start = std::int64_t(config_.start_time);
    io(start);
    config_.start_time = std::time_t(start);
    io(digital_, speaker_, mouse_, mouse_asked_, guest_cursor_);
    io(clock_, cycle_fraction_);
    io(test_registers_, pic_mask_, pic_service_, pic_reads_service_);
    io(scancodes_, keyboard_data_, keyboard_full_, keyboard_next_);
    io(joystick_reads_, simulator_data_, game_, nudge_x_, nudge_y_, extended_);
    io(parents_, program_, psp_, dta_segment_, dta_offset_, return_code_, skip_);
    io(pending_scan_, line_active_, typed_, typed_ready_, allocation_strategy_, search_);
    io(exited_, exit_code_);
    if (io.loading()) {
        // The speed of this computer may be another one.
        cycle_fraction_ %= config_.cycles_per_ms * 1000ull;
        cycles_ = budget_ = 0;
        idle_ = false;
        failure_.clear();
        joystick = {};
    }
}

std::vector<std::uint8_t> Machine::snapshot() {
    StateIo io;
    state(io);
    return io.take();
}

void Machine::restore(std::vector<std::uint8_t> data) {
    auto before = snapshot();
    try {
        StateIo io(std::move(data));
        state(io);
        io.finish();
    } catch (...) {
        StateIo io(std::move(before));
        state(io);
        throw;
    }
}

// ---------------------------------------------------------------- files

namespace {
constexpr std::array<char, 8> magic{'J', 'F', '1', '2', '3', 'S', 'A', 'V'};
// To be increased when anything above, or a member state() anywhere, changes.
constexpr std::uint32_t version = 1;
constexpr std::uint32_t largest = 256 << 20;

struct Header {
    std::array<char, 8> mark = magic;
    std::uint32_t version = jf2::version, game = 0;
    std::int64_t time = 0;
    std::uint32_t size = 0, packed = 0, checksum = 0; // of the state
    std::vector<std::uint32_t> picture;
    void state(StateIo &io) {
        io(mark, version, game, time, size, packed, checksum);
        for (std::uint32_t &pixel : picture)
            io(pixel);
    }
};
constexpr std::size_t header_size = 36 + 4 * SaveInfo::width * SaveInfo::height;

std::uint32_t crc(std::span<const std::uint8_t> data) {
    return std::uint32_t(crc32(0, data.data(), uInt(data.size())));
}

Header read_header(std::istream &in) {
    std::vector<std::uint8_t> bytes(header_size);
    Header h;
    h.picture.resize(std::size_t(SaveInfo::width) * SaveInfo::height);
    if (!in.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(bytes.size())))
        throw std::runtime_error("not a savestate");
    StateIo io(std::move(bytes));
    h.state(io);
    io.finish();
    if (h.mark != magic)
        throw std::runtime_error("not a savestate");
    if (h.version != version)
        throw std::runtime_error("the savestate is from another version of the port");
    return h;
}
} // namespace

std::uint32_t checksum(std::span<const std::uint8_t> data, std::uint32_t before) {
    return std::uint32_t(crc32(before, data.data(), uInt(data.size())));
}

void write_savestate(const fs::path &path, std::uint32_t game, std::int64_t time,
                     std::vector<std::uint32_t> picture, std::span<const std::uint8_t> state) {
    Header h;
    h.game = game;
    h.time = time;
    h.picture = std::move(picture);
    h.picture.resize(std::size_t(SaveInfo::width) * SaveInfo::height);
    uLongf packed = compressBound(uLong(state.size()));
    std::vector<std::uint8_t> data(packed);
    if (compress2(data.data(), &packed, state.data(), uLong(state.size()), 2) != Z_OK)
        throw std::runtime_error("cannot compress the savestate");
    data.resize(packed);
    h.size = std::uint32_t(state.size());
    h.packed = std::uint32_t(packed);
    h.checksum = crc(state);
    StateIo io;
    h.state(io);
    const auto header = io.take();

    // Whatever goes wrong, the file from before stays.
    std::error_code error;
    if (path.has_parent_path())
        fs::create_directories(path.parent_path(), error);
    fs::path fresh = path;
    fresh += ".new";
    std::ofstream out(fresh, std::ios::binary);
    out.write(reinterpret_cast<const char *>(header.data()), std::streamsize(header.size()));
    out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
    out.close();
    if (out)
        fs::rename(fresh, path, error);
    if (!out || error) {
        std::error_code ignored;
        fs::remove(fresh, ignored);
        throw std::runtime_error("cannot write " + path.string());
    }
}

std::optional<SaveInfo> read_save_info(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    try {
        Header h = read_header(in);
        return SaveInfo{h.time, std::move(h.picture), ""};
    } catch (const std::exception &error) {
        return SaveInfo{0, {}, error.what()};
    }
}

std::vector<std::uint8_t> read_savestate(const fs::path &path, std::uint32_t game) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot read " + path.string());
    const Header h = read_header(in);
    if (h.game != game)
        throw std::runtime_error("the savestate is from another game");
    if (h.size > largest || h.packed > largest)
        throw std::runtime_error("the savestate is damaged");
    std::vector<std::uint8_t> packed(h.packed), state(h.size);
    uLongf size = h.size;
    if (!in.read(reinterpret_cast<char *>(packed.data()), std::streamsize(packed.size())) ||
        uncompress(state.data(), &size, packed.data(), uLong(packed.size())) != Z_OK ||
        size != h.size || crc(state) != h.checksum)
        throw std::runtime_error("the savestate is damaged");
    return state;
}

} // namespace jf2
