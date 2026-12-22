// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "machine.hpp"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace jf2 {
namespace {
constexpr std::uint32_t text_base = 0xb8000;
std::uint8_t bcd(unsigned value) { return std::uint8_t(value / 10 * 16 + value % 10); }
} // namespace

// ---------------------------------------------------------------- video

void Machine::set_video_mode(std::uint8_t mode) {
    const std::uint8_t number = mode & 0x7f;
    if (!Vga::supported(number)) {
        // A real BIOS leaves the mode alone, which is how games probe SVGA.
        log_once("unsupported video mode ignored");
        return;
    }
    const bool clear = !(mode & 0x80);
    vga_.set_mode(number, clear);
    if (clear) {
        std::vector<std::uint8_t> blank(32768, 0);
        if (vga_.text_mode())
            for (std::size_t i = 0; i < blank.size(); i += 2) {
                blank[i] = ' ';
                blank[i + 1] = 7;
            }
        write(text_base, blank);
    }
    poke8(0x449, number);
    poke16(0x44a, std::uint16_t(vga_.columns()));
    poke16(0x44c, std::uint16_t(vga_.page_size()));
    poke16(0x44e, 0);
    for (unsigned page = 0; page < 8; ++page)
        poke16(0x450 + page * 2, 0);
    poke16(0x460, 0x0607);
    poke8(0x462, 0);
    poke16(0x463, 0x3d4);
    poke8(0x466, vga_.cga_color());
    poke8(0x484, std::uint8_t(vga_.height() / vga_.cell_height() - 1));
    poke16(0x485, std::uint16_t(vga_.cell_height()));
    poke8(0x487, 0x60);
    poke8(0x488, 0xf9);
    poke8(0x489, 0x11);
    poke8(0x48a, 8);
    const std::uint16_t fonts[]{0x5000, 0x6000, 0x7000};
    const unsigned cell = vga_.cell_height();
    poke16(0x43 * 4, cell == 8 ? 0xfa6e : fonts[cell == 14 ? 1 : 2]);
    poke16(0x43 * 4 + 2, 0xf000);
}

void Machine::set_cursor(unsigned column, unsigned row, unsigned page) {
    poke8(0x450 + (page & 7) * 2, std::uint8_t(column));
    poke8(0x451 + (page & 7) * 2, std::uint8_t(row));
}

void Machine::put_character(std::uint8_t character, std::optional<std::uint8_t> attribute,
                            unsigned column, unsigned row, unsigned page) {
    if (vga_.text_mode()) {
        const auto at =
            text_base + ((page * vga_.page_size() + (row * vga_.columns() + column) * 2) & 0x7fff);
        poke8(at, character);
        if (attribute)
            poke8(at + 1, *attribute);
        return;
    }
    const unsigned height = vga_.cell_height();
    const auto glyph = vga_.glyph(character);
    const std::uint8_t color = attribute.value_or(7);
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < 8; ++x) {
            const bool ink = glyph[y * 8 / height] & (0x80 >> x);
            const unsigned px = column * 8 + x, py = row * height + y;
            if (!vga_.cga_mode()) {
                // Bit 7 means XOR in the planar modes and is a color in 13h.
                if (vga_.mode() != 0x13 && (color & 0x80)) {
                    if (ink)
                        vga_.plot(px, py, color, page);
                } else
                    vga_.plot(px, py, ink ? color : 0, page);
                continue;
            }
            const unsigned bits = vga_.mode() == 6 ? 1 : 2, per_byte = 8 / bits;
            if (px >= unsigned(vga_.width()) || py >= 200)
                continue;
            const auto at = text_base + (py & 1) * 0x2000 + py / 2 * 80 + px / per_byte;
            const unsigned shift = (per_byte - 1 - px % per_byte) * bits, mask = (1 << bits) - 1;
            const unsigned value = ink ? color & mask : 0;
            const auto old = peek8(at);
            poke8(at, std::uint8_t(color & 0x80 ? old ^ (value << shift)
                                                : (old & ~(mask << shift)) | (value << shift)));
        }
}

void Machine::scroll(bool down) {
    const unsigned lines = reg8(UC_X86_REG_AL), fill = reg8(UC_X86_REG_BH);
    const unsigned left = reg8(UC_X86_REG_CL), top = reg8(UC_X86_REG_CH);
    const unsigned height = vga_.cell_height(), rows = unsigned(vga_.height()) / height;
    const unsigned right = std::min<unsigned>(reg8(UC_X86_REG_DL), vga_.columns() - 1);
    const unsigned bottom = std::min(unsigned(reg8(UC_X86_REG_DH)), rows - 1);
    if (left > right || top > bottom)
        return;
    const unsigned span = bottom - top + 1, count = !lines || lines > span ? span : lines;
    if (vga_.text_mode()) {
        const unsigned base = peek16(0x44e), stride = vga_.columns() * 2;
        for (unsigned i = 0; i < span; ++i) {
            const unsigned row = down ? bottom - i : top + i;
            for (unsigned column = left; column <= right; ++column) {
                const auto at = text_base + ((base + row * stride + column * 2) & 0x7fff);
                std::uint16_t cell = std::uint16_t(' ' | (fill << 8));
                if (i + count < span)
                    cell = peek16(down ? at - count * stride : at + count * stride);
                poke16(at, cell);
            }
        }
        return;
    }
    if (vga_.cga_mode()) {
        const unsigned width = vga_.mode() == 6 ? 1 : 2;
        for (unsigned i = 0; i < span * 8; ++i) {
            const unsigned y = down ? bottom * 8 + 7 - i : top * 8 + i;
            for (unsigned x = left * width; x < (right + 1) * width; ++x) {
                auto address = [&](unsigned line) {
                    return text_base + (line & 1) * 0x2000 + line / 2 * 80 + x;
                };
                poke8(address(y), i + count * 8 < span * 8
                                      ? peek8(address(down ? y - count * 8 : y + count * 8))
                                      : std::uint8_t(fill));
            }
        }
        return;
    }
    const unsigned page = peek8(0x462);
    for (unsigned i = 0; i < span * height; ++i) {
        const unsigned y = down ? (bottom + 1) * height - 1 - i : top * height + i;
        for (unsigned x = left * 8; x < (right + 1) * 8; ++x) {
            const unsigned from = down ? y - count * height : y + count * height;
            const unsigned color =
                i + count * height < span * height ? vga_.pixel(x, from, page) : fill;
            vga_.plot(x, y, std::uint8_t(vga_.mode() == 0x13 ? color : color & 15), page);
        }
    }
}

void Machine::teletype(std::uint8_t character, std::uint8_t color) {
    const unsigned page = peek8(0x462) & 7;
    unsigned column = peek8(0x450 + page * 2), row = peek8(0x451 + page * 2);
    const unsigned rows = unsigned(vga_.height()) / vga_.cell_height();
    switch (character) {
    case 7:
        break;
    case 8:
        column -= column ? 1 : 0;
        break;
    case 10:
        ++row;
        break;
    case 13:
        column = 0;
        break;
    default:
        put_character(character,
                      vga_.text_mode() ? std::nullopt : std::optional<std::uint8_t>(color), column,
                      row, page);
        if (++column >= vga_.columns()) {
            column = 0;
            ++row;
        }
    }
    if (row >= rows) {
        const std::uint16_t saved[]{reg(UC_X86_REG_AX), reg(UC_X86_REG_BX), reg(UC_X86_REG_CX),
                                    reg(UC_X86_REG_DX)};
        reg8(UC_X86_REG_AL, 1);
        reg8(UC_X86_REG_BH, vga_.text_mode() ? 7 : 0);
        reg(UC_X86_REG_CX, 0);
        reg8(UC_X86_REG_DH, std::uint8_t(rows - 1));
        reg8(UC_X86_REG_DL, std::uint8_t(vga_.columns() - 1));
        scroll(false);
        reg(UC_X86_REG_AX, saved[0]);
        reg(UC_X86_REG_BX, saved[1]);
        reg(UC_X86_REG_CX, saved[2]);
        reg(UC_X86_REG_DX, saved[3]);
        row = rows - 1;
    }
    set_cursor(column, row, page);
}

void Machine::int10_palette() {
    const auto bl = reg8(UC_X86_REG_BL), bh = reg8(UC_X86_REG_BH);
    const auto bx = reg(UC_X86_REG_BX), cx = reg(UC_X86_REG_CX);
    const auto table = linear(reg(UC_X86_REG_ES), reg(UC_X86_REG_DX));
    switch (reg8(UC_X86_REG_AL)) {
    case 0x00:
        vga_.attribute(bl, bh);
        break;
    case 0x01:
        vga_.attribute(0x11, bh);
        break;
    case 0x02:
        for (unsigned i = 0; i < 17; ++i)
            vga_.attribute(i == 16 ? 0x11 : i, peek8(table + i));
        break;
    case 0x03: // blink or intensity
        break;
    case 0x07:
        reg8(UC_X86_REG_BH, vga_.attribute(bl));
        break;
    case 0x08:
        reg8(UC_X86_REG_BH, vga_.attribute(0x11));
        break;
    case 0x09:
        for (unsigned i = 0; i < 17; ++i)
            poke8(table + i, vga_.attribute(i == 16 ? 0x11 : i));
        break;
    case 0x10:
        vga_.dac(bl, reg8(UC_X86_REG_DH), reg8(UC_X86_REG_CH), reg8(UC_X86_REG_CL));
        break;
    case 0x12:
        for (unsigned i = 0; i < cx && bx + i < 256; ++i)
            vga_.dac(std::uint8_t(bx + i), peek8(table + i * 3), peek8(table + i * 3 + 1),
                     peek8(table + i * 3 + 2));
        break;
    case 0x13:
        if (bl == 0)
            vga_.attribute(0x10, (vga_.attribute(0x10) & 0x7f) | (bh << 7));
        else
            vga_.attribute(0x14, bh);
        break;
    case 0x15: {
        const auto c = vga_.dac(bl);
        reg8(UC_X86_REG_DH, c[0]);
        reg8(UC_X86_REG_CH, c[1]);
        reg8(UC_X86_REG_CL, c[2]);
        break;
    }
    case 0x17:
        for (unsigned i = 0; i < cx && bx + i < 256; ++i)
            for (unsigned j = 0; j < 3; ++j)
                poke8(table + i * 3 + j, vga_.dac(std::uint8_t(bx + i))[j]);
        break;
    case 0x1a:
        reg(UC_X86_REG_BX, 0);
        break;
    case 0x1b:
        for (unsigned i = 0; i < cx && bx + i < 256; ++i) {
            const auto c = vga_.dac(std::uint8_t(bx + i));
            const auto gray = std::uint8_t((c[0] * 30 + c[1] * 59 + c[2] * 11) / 100);
            vga_.dac(std::uint8_t(bx + i), gray, gray, gray);
        }
        break;
    default:
        log_once("unhandled palette service");
    }
}

void Machine::int10_font() {
    if (reg8(UC_X86_REG_AL) != 0x30) {
        log_once("unhandled font service");
        return;
    }
    constexpr std::uint16_t fonts[]{0x4000, 0, 0x6000, 0xfa6e, 0x4000, 0x6000, 0x7000, 0x7000};
    const auto which = reg8(UC_X86_REG_BH);
    if (which < 2) {
        const unsigned vector = which ? 0x43 : 0x1f;
        reg(UC_X86_REG_BP, peek16(vector * 4));
        reg(UC_X86_REG_ES, peek16(vector * 4 + 2));
    } else {
        reg(UC_X86_REG_BP, fonts[which & 7]);
        reg(UC_X86_REG_ES, 0xf000);
    }
    reg(UC_X86_REG_CX, peek16(0x485));
    reg8(UC_X86_REG_DL, peek8(0x484));
}

void Machine::int10() {
    const auto al = reg8(UC_X86_REG_AL), bh = reg8(UC_X86_REG_BH), bl = reg8(UC_X86_REG_BL);
    const unsigned page = bh & 7;
    switch (reg8(UC_X86_REG_AH)) {
    case 0x00:
        set_video_mode(al);
        break;
    case 0x01:
        poke16(0x460, reg(UC_X86_REG_CX));
        break;
    case 0x02:
        set_cursor(reg8(UC_X86_REG_DL), reg8(UC_X86_REG_DH), page);
        break;
    case 0x03:
        reg(UC_X86_REG_CX, peek16(0x460));
        reg(UC_X86_REG_DX, peek16(0x450 + page * 2));
        break;
    case 0x05: {
        const unsigned start = (al & 7) * vga_.page_size();
        poke8(0x462, al & 7);
        poke16(0x44e, std::uint16_t(start));
        vga_.start_address(std::uint16_t(vga_.text_mode() ? start / 2 : start));
        break;
    }
    case 0x06:
        scroll(false);
        break;
    case 0x07:
        scroll(true);
        break;
    case 0x08: {
        const auto cursor = peek16(0x450 + page * 2);
        reg(UC_X86_REG_AX, vga_.text_mode()
                               ? peek16(text_base + page * vga_.page_size() +
                                        ((cursor >> 8) * vga_.columns() + (cursor & 255)) * 2)
                               : 0);
        break;
    }
    case 0x09:
    case 0x0a: {
        const bool with_attribute = reg8(UC_X86_REG_AH) == 9 || !vga_.text_mode();
        unsigned column = peek8(0x450 + page * 2), row = peek8(0x451 + page * 2);
        const unsigned rows = unsigned(vga_.height()) / vga_.cell_height();
        for (unsigned i = 0; i < reg(UC_X86_REG_CX) && row < rows; ++i) {
            put_character(al, with_attribute ? std::optional(bl) : std::nullopt, column, row, page);
            if (++column >= vga_.columns()) {
                column = 0;
                ++row;
            }
        }
        break;
    }
    case 0x0b: {
        auto color = vga_.cga_color();
        color = bh ? (color & ~0x20) | (bl & 1 ? 0x20 : 0) : (color & 0x20) | (bl & 0x1f);
        vga_.cga_color(color);
        poke8(0x466, color);
        break;
    }
    case 0x0c:
        vga_.plot(reg(UC_X86_REG_CX), reg(UC_X86_REG_DX), al, page);
        break;
    case 0x0d:
        reg8(UC_X86_REG_AL, std::uint8_t(vga_.pixel(reg(UC_X86_REG_CX), reg(UC_X86_REG_DX), page)));
        break;
    case 0x0e:
        teletype(al, bl);
        break;
    case 0x0f:
        reg8(UC_X86_REG_AL, vga_.mode());
        reg8(UC_X86_REG_AH, std::uint8_t(vga_.columns()));
        reg8(UC_X86_REG_BH, peek8(0x462));
        break;
    case 0x10:
        int10_palette();
        break;
    case 0x11:
        int10_font();
        break;
    case 0x12:
        if (bl == 0x10) {
            reg(UC_X86_REG_BX, 0x0003); // color, 256K
            reg(UC_X86_REG_CX, 0x0009);
        } else if (bl >= 0x30 && bl <= 0x36)
            reg8(UC_X86_REG_AL, 0x12);
        break;
    case 0x13: {
        const auto text = linear(reg(UC_X86_REG_ES), reg(UC_X86_REG_BP));
        const auto old = peek16(0x450 + page * 2);
        set_cursor(reg8(UC_X86_REG_DL), reg8(UC_X86_REG_DH), page);
        const unsigned step = al & 2 ? 2 : 1;
        for (unsigned i = 0; i < reg(UC_X86_REG_CX); ++i) {
            const auto c = peek8(text + i * step);
            const auto color = al & 2 ? peek8(text + i * step + 1) : bl;
            const unsigned column = peek8(0x450 + page * 2), row = peek8(0x451 + page * 2);
            if (vga_.text_mode() && c != 7 && c != 8 && c != 10 && c != 13)
                put_character(c, color, column, row, page);
            teletype(c, color);
        }
        if (!(al & 1))
            poke16(0x450 + page * 2, old);
        break;
    }
    case 0x1a:
        if (al == 0) {
            reg8(UC_X86_REG_AL, 0x1a);
            reg(UC_X86_REG_BX, 0x0008); // VGA with a color display
        }
        break;
    case 0x4f: // VESA
    case 0x6f: // Video-7
    case 0xfe:
    case 0xff:
        break;
    default:
        log_once("unhandled video service");
    }
}

// ---------------------------------------------------------------- the rest

void Machine::int15() {
    switch (reg8(UC_X86_REG_AH)) {
    case 0x84: {
        if (!joystick.connected) {
            for (int id : {UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX})
                reg(id, 0);
            break;
        }
        if (reg(UC_X86_REG_DX) == 0)
            reg8(UC_X86_REG_AL, std::uint8_t(0xc0 | (joystick.buttons[0] ? 0 : 0x10) |
                                             (joystick.buttons[1] ? 0 : 0x20)));
        else {
            reg(UC_X86_REG_AX, std::uint16_t((joystick.x + 1) * 128));
            reg(UC_X86_REG_BX, std::uint16_t((joystick.y + 1) * 128));
            reg(UC_X86_REG_CX, 0);
            reg(UC_X86_REG_DX, 0);
        }
        break;
    }
    case 0x86: { // Wait CX:DX microseconds.
        cycles_ += ((std::uint64_t(reg(UC_X86_REG_CX)) << 16) | reg(UC_X86_REG_DX)) *
                   config_.cycles_per_ms / 1000;
        break;
    }
    case 0x88:
        reg(UC_X86_REG_AX, 0);
        break;
    default:
        reg8(UC_X86_REG_AH, 0x86);
        frame_flag(flag_carry, true);
        return;
    }
    frame_flag(flag_carry, false);
}

std::uint16_t Machine::bios_key_pending() const {
    const auto head = peek16(0x41a);
    return head == peek16(0x41c) ? 0 : peek16(0x400 + head);
}
std::uint16_t Machine::take_bios_key() {
    const auto key = bios_key_pending();
    if (key) {
        const auto next = std::uint16_t(peek16(0x41a) + 2);
        poke16(0x41a, next >= peek16(0x482) ? peek16(0x480) : next);
    }
    return key;
}

void Machine::int16() {
    const auto function = reg8(UC_X86_REG_AH);
    switch (function) {
    case 0x00:
    case 0x10:
        if (const auto key = take_bios_key())
            reg(UC_X86_REG_AX, key);
        else
            wait_and_retry();
        break;
    case 0x01:
    case 0x11: {
        const auto key = bios_key_pending();
        if (key)
            reg(UC_X86_REG_AX, key);
        frame_flag(flag_zero, !key);
        break;
    }
    case 0x02:
    case 0x12:
        reg8(UC_X86_REG_AL, peek8(0x417));
        break;
    case 0x03:
        break;
    case 0x05: {
        const auto tail = peek16(0x41c);
        std::uint16_t next = tail + 2;
        if (next >= peek16(0x482))
            next = peek16(0x480);
        const bool full = next == peek16(0x41a);
        if (!full) {
            poke16(0x400 + tail, reg(UC_X86_REG_CX));
            poke16(0x41c, next);
        }
        reg8(UC_X86_REG_AL, full);
        break;
    }
    default:
        log_once("unhandled keyboard service");
    }
}

void Machine::bios_keyboard() {
    const auto data = keyboard_data_;
    if (data == 0xe0 || data == 0xe1) {
        extended_ = true;
        return;
    }
    const bool extended = std::exchange(extended_, false), release = data & 0x80;
    const std::uint8_t scan = data & 0x7f;
    auto flags = peek8(0x417);
    unsigned held = 0, toggle = 0;
    switch (scan) {
    case 0x36:
        held = 1;
        break;
    case 0x2a:
        held = 2;
        break;
    case 0x1d:
        held = 4;
        break;
    case 0x38:
        held = 8;
        break;
    case 0x46:
        toggle = 0x10;
        break;
    case 0x45:
        toggle = 0x20;
        break;
    case 0x3a:
        toggle = 0x40;
        break;
    }
    if (held) {
        if (!(extended && held < 4)) // fake shifts around extended keys
            poke8(0x417, std::uint8_t(release ? flags & ~held : flags | held));
        return;
    }
    if (release)
        return;
    if (toggle) {
        poke8(0x417, std::uint8_t(flags ^ toggle));
        return;
    }
    const Shifts shifts{(flags & 3) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 0x40) != 0,
                        (flags & 0x20) != 0};
    const auto key = bios_key(scan, extended, shifts);
    if (!key)
        return;
    const auto tail = peek16(0x41c);
    std::uint16_t next = tail + 2;
    if (next >= peek16(0x482))
        next = peek16(0x480);
    if (next == peek16(0x41a))
        return; // buffer full
    poke16(0x400 + tail, key);
    poke16(0x41c, next);
}

void Machine::bios_timer() {
    std::uint32_t ticks = peek16(0x46c) | (std::uint32_t(peek16(0x46e)) << 16);
    if (++ticks >= 0x1800b0) {
        ticks = 0;
        poke8(0x470, 1);
    }
    poke16(0x46c, std::uint16_t(ticks));
    poke16(0x46e, std::uint16_t(ticks >> 16));
}

void Machine::int1a() {
    switch (reg8(UC_X86_REG_AH)) {
    case 0x00:
        reg(UC_X86_REG_DX, peek16(0x46c));
        reg(UC_X86_REG_CX, peek16(0x46e));
        reg8(UC_X86_REG_AL, peek8(0x470));
        poke8(0x470, 0);
        break;
    case 0x01:
        poke16(0x46c, reg(UC_X86_REG_DX));
        poke16(0x46e, reg(UC_X86_REG_CX));
        poke8(0x470, 0);
        break;
    case 0x02:
    case 0x04: {
        const auto now = guest_time();
        if (reg8(UC_X86_REG_AH) == 2) {
            reg8(UC_X86_REG_CH, bcd(now.tm_hour));
            reg8(UC_X86_REG_CL, bcd(now.tm_min));
            reg8(UC_X86_REG_DH, bcd(now.tm_sec));
            reg8(UC_X86_REG_DL, 0);
        } else {
            reg8(UC_X86_REG_CH, bcd(now.tm_year / 100 + 19));
            reg8(UC_X86_REG_CL, bcd(now.tm_year % 100));
            reg8(UC_X86_REG_DH, bcd(now.tm_mon + 1));
            reg8(UC_X86_REG_DL, bcd(now.tm_mday));
        }
        frame_flag(flag_carry, false);
        break;
    }
    default:
        frame_flag(flag_carry, true);
    }
}

void Machine::int33() {
    const auto bx = reg(UC_X86_REG_BX), cx = reg(UC_X86_REG_CX), dx = reg(UC_X86_REG_DX);
    auto clamp = [&] {
        mouse_.x = std::clamp(mouse_.x, mouse_.min_x, mouse_.max_x);
        mouse_.y = std::clamp(mouse_.y, mouse_.min_y, mouse_.max_y);
    };
    switch (reg(UC_X86_REG_AX)) {
    case 0x00:
    case 0x21:
        mouse_ = MouseState{};
        mouse_.max_y = vga_.text_mode() ? 199 : vga_.height() - 1;
        mouse_.y = (mouse_.max_y + 1) / 2;
        reg(UC_X86_REG_AX, 0xffff);
        reg(UC_X86_REG_BX, 3);
        break;
    case 0x01:
        mouse_.visibility = std::min(0, mouse_.visibility + 1);
        break;
    case 0x02:
        --mouse_.visibility;
        break;
    case 0x03:
        reg(UC_X86_REG_BX, std::uint16_t(mouse_.buttons));
        reg(UC_X86_REG_CX, std::uint16_t(mouse_.x));
        reg(UC_X86_REG_DX, std::uint16_t(mouse_.y));
        break;
    case 0x04:
        mouse_.x = std::int16_t(cx);
        mouse_.y = std::int16_t(dx);
        clamp();
        break;
    case 0x05:
    case 0x06: {
        auto &h = mouse_.history[std::min<unsigned>(bx, 2)];
        const bool press = reg(UC_X86_REG_AX) == 5;
        reg(UC_X86_REG_AX, std::uint16_t(mouse_.buttons));
        reg(UC_X86_REG_BX, std::uint16_t(std::exchange(press ? h.presses : h.releases, 0)));
        reg(UC_X86_REG_CX, std::uint16_t(press ? h.press_x : h.release_x));
        reg(UC_X86_REG_DX, std::uint16_t(press ? h.press_y : h.release_y));
        break;
    }
    case 0x07:
    case 0x08: {
        const int a = std::int16_t(cx), b = std::int16_t(dx);
        const bool horizontal = reg(UC_X86_REG_AX) == 7;
        (horizontal ? mouse_.min_x : mouse_.min_y) = std::min(a, b);
        (horizontal ? mouse_.max_x : mouse_.max_y) = std::max(a, b);
        clamp();
        break;
    }
    case 0x0b:
        reg(UC_X86_REG_CX, std::uint16_t(std::exchange(mouse_.motion_x, 0)));
        reg(UC_X86_REG_DX, std::uint16_t(std::exchange(mouse_.motion_y, 0)));
        break;
    case 0x09:
    case 0x0a:
    case 0x0f:
    case 0x10:
    case 0x13:
    case 0x1a:
    case 0x1c:
    case 0x1d:
        break; // cursor shapes and speeds
    default:
        log_once("unhandled mouse service");
    }
}

} // namespace jf2
