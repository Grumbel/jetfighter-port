// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vga.hpp"
#include <algorithm>
#include <stdexcept>

namespace jf2 {
namespace {

// The VGA BIOS mode 13h palette: EGA colors, a gray ramp, then 24 hues at
// three brightness and three saturation levels.
std::array<std::array<std::uint8_t, 3>, 256> default_palette() {
    std::array<std::array<std::uint8_t, 3>, 256> dac{};
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned bright = i & 8 ? 21 : 0;
        dac[i] = {std::uint8_t((i & 4 ? 42 : 0) + bright), std::uint8_t((i & 2 ? 42 : 0) + bright),
                  std::uint8_t((i & 1 ? 42 : 0) + bright)};
    }
    dac[6][1] = 21; // brown
    constexpr std::uint8_t gray[16]{0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63};
    for (unsigned i = 0; i < 16; ++i)
        dac[16 + i] = {gray[i], gray[i], gray[i]};
    constexpr std::uint8_t ramps[9][5]{
        {0, 16, 31, 47, 63}, {31, 39, 47, 55, 63}, {45, 49, 54, 58, 63},
        {0, 7, 14, 21, 28},  {14, 17, 21, 24, 28}, {20, 22, 24, 26, 28},
        {0, 4, 8, 12, 16},   {8, 10, 12, 14, 16},  {11, 12, 13, 15, 16}};
    for (unsigned group = 0; group < 9; ++group)
        for (unsigned hue = 0; hue < 24; ++hue) {
            const auto *ramp = ramps[group];
            // Blue, magenta, red, yellow, green, cyan, four steps apart.
            auto level = [&](unsigned rise) -> std::uint8_t {
                const unsigned h = (hue + 24 - rise) % 24;
                return h < 4 ? ramp[h] : h <= 12 ? ramp[4] : h < 16 ? ramp[16 - h] : ramp[0];
            };
            dac[32 + group * 24 + hue] = {level(0), level(8), level(16)};
        }
    return dac;
}

} // namespace

Vga::Vga(std::uint8_t *svga_memory)
    : own_vram_(svga_memory ? 0 : svga_memory_size),
      vram_(svga_memory ? svga_memory : own_vram_.data()) {
    set_mode(3);
}

const std::vector<Vga::SvgaMode> &Vga::svga_modes() {
    static const std::vector<SvgaMode> modes{
        {0x100, 640, 400},
        {0x101, 640, 480},
        {0x103, 800, 600},
        {0x105, 1024, 768},
        // Not from the standard. JetFighter III asks for it.
        {0x11c, 640, 350}};
    return modes;
}

bool Vga::set_svga_mode(std::uint16_t number, bool clear) {
    for (const auto &m : svga_modes())
        if (m.number == number) {
            set_mode(0x13, false);
            mode_ = svga_number;
            svga_ = {number, m.width, m.height, m.width, 0, 0, 6};
            if (clear)
                std::fill_n(vram_, svga_memory_size, 0);
            return true;
        }
    return false;
}

bool Vga::supported(std::uint8_t mode) {
    return mode <= 7 || mode == 0x0d || mode == 0x0e || mode == 0x10 || mode == 0x12 ||
           mode == 0x13;
}

void Vga::set_mode(std::uint8_t mode, bool clear) {
    if (!supported(mode))
        throw std::runtime_error("unsupported video mode");
    mode_ = mode;
    svga_ = {};
    if (clear)
        for (auto &plane : planes_)
            plane.fill(0);
    seq_.fill(0);
    gc_.fill(0);
    crtc_.fill(0);
    attr_.fill(0);
    latch_.fill(0);
    seq_[2] = 15;
    seq_[4] = mode == 0x13 ? 0x0e : planar_mode() ? 6 : 2;
    gc_[5] = mode == 0x13 ? 0x40 : 0;
    gc_[6] = planar_mode() || mode == 0x13 ? 5 : 0x0e;
    gc_[7] = 15;
    gc_[8] = 255;
    crtc_[0x07] = 0x1f;
    crtc_[0x09] = 0x40;
    crtc_[0x13] = mode == 0x0d || mode <= 1 || cga_mode() ? 20 : 40;
    crtc_[0x18] = 255;
    attr_[0x12] = 15;
    attr_data_ = false;
    dac_mask_ = 255;
    if (mode == 0x13) {
        dac_ = default_palette();
        for (unsigned i = 0; i < 16; ++i)
            attr_[i] = i;
        return;
    }
    const bool low = mode == 0x0d || mode == 0x0e || cga_mode();
    for (unsigned i = 0; i < 64; ++i) {
        // 200-line modes use the 16-color CGA set, with bit 4 as intensity.
        const unsigned intensity = i & 16 ? 21 : 0;
        if (low)
            dac_[i] = {std::uint8_t((i & 4 ? 42 : 0) + intensity),
                       std::uint8_t((i & 2 ? 42 : 0) + intensity),
                       std::uint8_t((i & 1 ? 42 : 0) + intensity)};
        else
            dac_[i] = {std::uint8_t((i & 4 ? 42 : 0) + (i & 32 ? 21 : 0)),
                       std::uint8_t((i & 2 ? 42 : 0) + (i & 16 ? 21 : 0)),
                       std::uint8_t((i & 1 ? 42 : 0) + (i & 8 ? 21 : 0))};
        if (low && (i & 0x17) == 6)
            dac_[i][1] = 21;
    }
    for (unsigned i = 0; i < 16; ++i)
        attr_[i] = low ? (i & 7) | (i & 8 ? 16 : 0) : i == 6 ? 20 : i < 8 ? i : i + 48;
    cga_color_ = mode == 6 ? 0x3f : 0x30;
}

int Vga::width() const {
    if (svga())
        return int(svga_.width);
    return mode_ <= 1 || mode_ == 4 || mode_ == 5 || mode_ == 0x0d || mode_ == 0x13 ? 320 : 640;
}
int Vga::height() const {
    if (svga())
        return int(svga_.height);
    return text_mode() ? 400 : mode_ == 0x12 ? 480 : mode_ == 0x10 ? 350 : 200;
}
unsigned Vga::cell_height() const {
    return text_mode() || mode_ == 0x12 ? 16 : mode_ == 0x10 ? 14 : 8;
}
unsigned Vga::page_size() const {
    return mode_ <= 1      ? 2048
           : text_mode()   ? 4096
           : cga_mode()    ? 16384
           : mode_ == 0x0d ? 8192
           : mode_ == 0x0e ? 16384
           : mode_ == 0x10 ? 32768
                           : 65536;
}

bool Vga::handles_port(std::uint16_t port) const {
    return (port >= 0x3c0 && port <= 0x3cf) || (port >= 0x3d4 && port <= 0x3da);
}

std::uint8_t Vga::in(std::uint16_t port, std::uint64_t now_us) {
    switch (port) {
    case 0x3c0:
        return attr_index_;
    case 0x3c1:
        return attr_[attr_index_ & 31];
    case 0x3c4:
        return seq_index_;
    case 0x3c5:
        return seq_[seq_index_];
    case 0x3c6:
        return dac_mask_;
    case 0x3c7:
        return 3;
    case 0x3c8:
        return dac_write_;
    case 0x3c9: {
        const auto value = dac_[dac_read_][dac_component_];
        if (++dac_component_ == 3) {
            dac_component_ = 0;
            ++dac_read_;
        }
        return value;
    }
    case 0x3cc:
        return misc_;
    case 0x3ce:
        return gc_index_;
    case 0x3cf:
        return gc_[gc_index_];
    case 0x3d4:
        return crtc_index_;
    case 0x3d5:
        return crtc_[crtc_index_];
    case 0x3d9:
        return cga_color_;
    case 0x3da: {
        attr_data_ = false;
        // 449 lines of 31.8 us; 400 are displayed and retrace is at 412.
        const unsigned phase = now_us % frame_us;
        const unsigned line = phase * 449 / frame_us;
        const bool hblank = (phase * 449ull % frame_us) > frame_us * 4ull / 5;
        return (line >= 400 || hblank ? 1 : 0) | (line >= 412 && line < 420 ? 8 : 0);
    }
    default:
        return 255;
    }
}

unsigned Vga::status_stays_us(std::uint64_t now_us, std::uint8_t bits) {
    if (bits & ~8)
        return 0; // Each line changes the others.
    const unsigned phase = now_us % frame_us;
    for (const unsigned line : {412u, 420u}) // The first microsecond of it.
        if (const unsigned begin = (line * frame_us + 448) / 449; phase < begin)
            return begin - phase - 1;
    return frame_us - phase - 1; // The next frame may be the end of what is known.
}

void Vga::out(std::uint16_t port, std::uint8_t value) {
    switch (port) {
    case 0x3c0:
        if (attr_data_)
            attr_[attr_index_ & 31] = value;
        else
            attr_index_ = value & 63;
        attr_data_ = !attr_data_;
        break;
    case 0x3c2:
        misc_ = value;
        break;
    case 0x3c4:
        seq_index_ = value;
        break;
    case 0x3c5:
        seq_[seq_index_] = value;
        break;
    case 0x3c6:
        dac_mask_ = value;
        break;
    case 0x3c7:
        dac_read_ = value;
        dac_component_ = 0;
        break;
    case 0x3c8:
        dac_write_ = value;
        dac_component_ = 0;
        break;
    case 0x3c9:
        dac_[dac_write_][dac_component_] = value & (svga_.dac_bits == 8 ? 255 : 63);
        if (++dac_component_ == 3) {
            dac_component_ = 0;
            ++dac_write_;
        }
        break;
    case 0x3ce:
        gc_index_ = value;
        break;
    case 0x3cf:
        gc_[gc_index_] = value;
        break;
    case 0x3d4:
        crtc_index_ = value;
        break;
    case 0x3d5:
        crtc_[crtc_index_] = value;
        break;
    case 0x3d9:
        cga_color_ = value;
        break;
    default:
        break;
    }
}

std::uint8_t Vga::read(std::uint16_t offset) {
    if (svga())
        return vram_[(svga_.bank * 65536 + offset) % svga_memory_size];
    // Chained pixels are stored packed (plane = low bits, address = rest), so
    // chained and unchained views share one scanout formula.
    if (chain4())
        return planes_[offset & 3][offset >> 2];
    for (unsigned p = 0; p < 4; ++p)
        latch_[p] = planes_[p][offset];
    for (unsigned i = 0; i < 2; ++i)
        mark_latch_[i] = pixel_marks_[i][offset];
    if (!(gc_[5] & 8))
        return latch_[gc_[4] & 3];
    std::uint8_t result = 255;
    for (unsigned p = 0; p < 4; ++p)
        if (gc_[7] & (1 << p))
            result &= latch_[p] ^ (gc_[2] & (1 << p) ? 0 : 255);
    return result;
}

void Vga::write(std::uint16_t offset, std::uint8_t value) {
    if (svga()) {
        vram_[(svga_.bank * 65536 + offset) % svga_memory_size] = value;
        return;
    }
    if (chain4()) {
        if (seq_[2] & (1 << (offset & 3)))
            planes_[offset & 3][offset >> 2] = value, marks_[offset & 3][offset >> 2] = layer_;
        return;
    }
    const unsigned mode = gc_[5] & 3, rotate = gc_[3] & 7;
    const std::uint8_t rotated = (value >> rotate) | (value << ((8 - rotate) & 7));
    if (seq_[2] & 15) {
        if (mode == 1) // copies pixels, with what they belong to
            for (unsigned i = 0; i < 2; ++i)
                pixel_marks_[i][offset] = mark_latch_[i];
        else
            mark_pixels(offset, mode == 3 ? gc_[8] & rotated : gc_[8]);
    }
    for (unsigned p = 0; p < 4; ++p) {
        if (!(seq_[2] & (1 << p)))
            continue;
        auto &target = planes_[p][offset];
        marks_[p][offset] = layer_;
        if (mode == 1) {
            target = latch_[p];
            continue;
        }
        const std::uint8_t set = gc_[0] & (1 << p) ? 255 : 0;
        std::uint8_t source = mode == 2                          ? (value & (1 << p) ? 255 : 0)
                              : mode == 3 || (gc_[1] & (1 << p)) ? set
                                                                 : rotated;
        const std::uint8_t mask = mode == 3 ? gc_[8] & rotated : gc_[8];
        switch ((gc_[3] >> 3) & 3) {
        case 1:
            source &= latch_[p];
            break;
        case 2:
            source |= latch_[p];
            break;
        case 3:
            source ^= latch_[p];
            break;
        }
        target = (source & mask) | (latch_[p] & ~mask);
    }
}

void Vga::mark_pixels(std::uint16_t offset, std::uint8_t mask) {
    for (unsigned i = 0; i < 2; ++i) {
        auto &marks = pixel_marks_[i][offset];
        marks = std::uint8_t(marks & ~mask) | (unsigned(layer_) == i + 1 ? mask : 0);
    }
}

void Vga::plot(unsigned x, unsigned y, std::uint8_t color, unsigned page) {
    if (x >= unsigned(width()) || y >= unsigned(height()))
        return;
    if (svga()) {
        vram_[(y * svga_.pitch + x) % svga_memory_size] = color;
        return;
    }
    if (mode_ == 0x13) {
        const unsigned offset = y * 320 + x;
        planes_[offset & 3][offset >> 2] = color;
    } else if (planar_mode()) {
        const unsigned offset = (page * page_size() + y * crtc_[0x13] * 2 + x / 8) & 0xffff;
        const std::uint8_t bit = 0x80 >> (x & 7);
        for (unsigned p = 0; p < 4; ++p) {
            const bool on = color & (1 << p);
            if (color & 0x80)
                planes_[p][offset] ^= on ? bit : 0;
            else
                planes_[p][offset] = (planes_[p][offset] & ~bit) | (on ? bit : 0);
        }
    }
}

unsigned Vga::pixel(unsigned x, unsigned y, unsigned page) const {
    if (x >= unsigned(width()) || y >= unsigned(height()))
        return 0;
    if (svga())
        return vram_[(y * svga_.pitch + x) % svga_memory_size];
    if (mode_ == 0x13) {
        const unsigned offset = y * 320 + x;
        return planes_[offset & 3][offset >> 2];
    }
    const unsigned offset = (page * page_size() + y * crtc_[0x13] * 2 + x / 8) & 0xffff;
    unsigned color = 0;
    for (unsigned p = 0; p < 4; ++p)
        color |= ((planes_[p][offset] >> (7 - (x & 7))) & 1) << p;
    return color;
}

void Vga::start_address(std::uint16_t start) {
    crtc_[0x0c] = start >> 8;
    crtc_[0x0d] = start;
}
void Vga::dac(std::uint8_t index, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    const unsigned mask = svga_.dac_bits == 8 ? 255 : 63;
    dac_[index] = {std::uint8_t(r & mask), std::uint8_t(g & mask), std::uint8_t(b & mask)};
}
void Vga::glyph(unsigned character, std::span<const std::uint8_t, 8> rows) {
    std::copy(rows.begin(), rows.end(), font_.at(character).begin());
}

std::uint32_t Vga::rgb(unsigned index) const {
    const auto &c = dac_[index & dac_mask_];
    auto expand = [this](unsigned v) { return svga_.dac_bits == 8 ? v : (v << 2) | (v >> 4); };
    return 0xff000000u | (expand(c[0]) << 16) | (expand(c[1]) << 8) | expand(c[2]);
}

std::vector<Vga::Layer> Vga::layers() const {
    std::vector<Layer> out(std::size_t(width()) * std::size_t(height()));
    if (mode_ == 0x0d) {
        const unsigned pan = attr_[0x13] & 7;
        for (unsigned y = 0; y < 200; ++y)
            for (unsigned x = 0; x < 320; ++x) {
                const unsigned at = start_address() + y * crtc_[0x13] * 2 + (x + pan) / 8;
                const unsigned bit = 0x80u >> ((x + pan) & 7);
                for (unsigned i = 0; i < 2; ++i)
                    if (pixel_marks_[i][at & 0xffff] & bit)
                        out[y * 320 + x] = Layer(i + 1);
            }
        return out;
    }
    if (mode_ != 0x13)
        return out;
    const unsigned pan = (attr_[0x13] >> 1) & 3;
    for (unsigned y = 0; y < 200; ++y) {
        const unsigned row = start_address() + y * crtc_[0x13] * 2;
        for (unsigned x = 0; x < 320; ++x)
            out[y * 320 + x] = marks_[(x + pan) & 3][(row + (x + pan) / 4) & 0xffff];
    }
    return out;
}

unsigned Vga::dac_index(unsigned color) const {
    if (mode_ == 0x13 || svga())
        return color;
    unsigned index = attr_[color & 15] & 63;
    if (attr_[0x10] & 0x80)
        index = (index & 15) | ((attr_[0x14] & 3) << 4);
    return index | (attr_[0x14] & 12) << 4;
}

unsigned Vga::line_compare() const {
    // It restarts scanout at address 0. 200-line modes are scanned twice, so the
    // register counts doubled lines there.
    return (crtc_[0x18] | (crtc_[7] & 0x10 ? 0x100 : 0) | (crtc_[9] & 0x40 ? 0x200 : 0)) /
           (height() == 200 ? 2 : 1);
}

std::vector<std::uint8_t> Vga::indices() const {
    const unsigned w = unsigned(width()), h = unsigned(height());
    std::vector<std::uint8_t> out(std::size_t(w) * h);
    const unsigned compare = line_compare();
    for (unsigned y = 0; y < h; ++y) {
        const auto to = out.begin() + std::ptrdiff_t(std::size_t(y) * w);
        if (svga()) {
            for (unsigned x = 0; x < w; ++x)
                to[x] = vram_[(svga_.start + y * svga_.pitch + x) % svga_memory_size];
        } else if (mode_ == 0x13) {
            const bool split = y > compare;
            const unsigned base = split ? 0 : start_address(), line = split ? y - compare - 1 : y;
            const unsigned row = base + line * crtc_[0x13] * 2,
                           pan = split ? 0 : (attr_[0x13] >> 1) & 3;
            for (unsigned x = 0; x < w; ++x)
                to[x] = planes_[(x + pan) & 3][(row + (x + pan) / 4) & 0xffff];
        }
    }
    return out;
}

std::vector<std::uint32_t> Vga::pixels(std::span<const std::uint8_t> text) const {
    if (text.size() < 32768)
        throw std::runtime_error("text memory is 32K");
    const unsigned w = width(), h = height();
    std::vector<std::uint32_t> out(std::size_t(w) * h);
    std::array<std::uint32_t, 256> palette;
    for (unsigned i = 0; i < 256; ++i)
        palette[i] = rgb(dac_index(i));
    if (svga() || mode_ == 0x13) {
        const auto colors = indices();
        std::transform(colors.begin(), colors.end(), out.begin(),
                       [&](std::uint8_t color) { return palette[color]; });
        return out;
    }
    const unsigned start = (unsigned(crtc_[0x0c]) << 8) | crtc_[0x0d];
    if (text_mode()) {
        const unsigned cols = columns();
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                const unsigned cell = ((start + y / 16 * cols + x / 8) * 2) & 0x7ffe;
                const bool ink = font_[text[cell]][y % 16 / 2] & (0x80 >> (x & 7));
                const auto attribute = text[cell + 1];
                out[y * w + x] = palette[ink ? attribute & 15 : (attribute >> 4) & 7];
            }
        return out;
    }
    if (cga_mode()) {
        // Palette 0: green/red/brown. Palette 1: cyan/magenta/white.
        const unsigned bright = cga_color_ & 0x10 ? 8 : 0, set = cga_color_ & 0x20 ? 1 : 0;
        const unsigned background = cga_color_ & 15;
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                const unsigned row = (y & 1) * 0x2000 + y / 2 * 80;
                unsigned color;
                if (mode_ == 6)
                    color = (text[row + x / 8] >> (7 - (x & 7))) & 1 ? background : 0;
                else {
                    const unsigned v = (text[row + x / 4] >> (6 - (x & 3) * 2)) & 3;
                    color = v ? v * 2 + set + bright : background;
                }
                out[y * w + x] = palette[color];
            }
        return out;
    }
    const unsigned compare = line_compare();
    for (unsigned y = 0; y < h; ++y) {
        const bool split = y > compare;
        const unsigned base = split ? 0 : start, line = split ? y - compare - 1 : y;
        const unsigned row = base + line * crtc_[0x13] * 2, pan = split ? 0 : attr_[0x13] & 7;
        for (unsigned x = 0; x < w; ++x) {
            const unsigned offset = (row + (x + pan) / 8) & 0xffff, shift = 7 - ((x + pan) & 7);
            unsigned color = 0;
            for (unsigned p = 0; p < 4; ++p)
                color |= ((planes_[p][offset] >> shift) & 1) << p;
            out[y * w + x] = palette[color & attr_[0x12] & 15];
        }
    }
    return out;
}

} // namespace jf2
