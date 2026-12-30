// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace jf2 {

// VGA registers, planar and chained graphics memory, and scanout. CGA modes
// and text modes display guest RAM at B8000, which the caller hands to
// pixels(). Time is supplied by the caller so retrace polling is exact.
class Vga {
  public:
    // The memory for the VESA modes may be given, zeroed and with svga_memory_size bytes.
    explicit Vga(std::uint8_t *svga_memory = nullptr);
    void set_mode(std::uint8_t mode, bool clear = true);

    // VESA modes with 256 colors. Their memory is linear; a 64K bank of it
    // shows at A0000, and all of it in the linear frame buffer.
    struct SvgaMode {
        std::uint16_t number, width, height;
    };
    static const std::vector<SvgaMode> &svga_modes();
    static constexpr std::size_t svga_memory_size = 4 << 20;
    static constexpr std::uint8_t svga_number = 0x6a; // what mode() is then
    bool set_svga_mode(std::uint16_t number, bool clear = true);
    bool svga() const { return svga_.number != 0; }
    struct SvgaState {
        std::uint16_t number = 0;
        unsigned width = 0, height = 0, pitch = 0, start = 0; // in bytes
        unsigned bank = 0;
        unsigned dac_bits = 6;
        template <class Io> void state(Io &io) {
            io(number, width, height, pitch, start, bank, dac_bits);
        }
    };
    SvgaState &svga_state() { return svga_; }
    std::span<std::uint8_t> svga_memory() { return {vram_, svga_memory_size}; }

    static bool supported(std::uint8_t mode);
    std::uint8_t mode() const { return mode_; }
    bool text_mode() const { return mode_ <= 3 || mode_ == 7; }
    bool cga_mode() const { return mode_ >= 4 && mode_ <= 6; }
    bool planar_mode() const { return mode_ >= 0x0d && mode_ <= 0x12; }
    int width() const;
    int height() const;
    unsigned columns() const { return mode_ <= 1 ? 40 : unsigned(width()) / 8; }
    unsigned cell_height() const;
    unsigned page_size() const;

    // For how long the status (port 3DAh) keeps these bits, at least.
    static unsigned status_stays_us(std::uint64_t now_us, std::uint8_t bits);
    bool handles_port(std::uint16_t port) const;
    std::uint8_t in(std::uint16_t port, std::uint64_t now_us);
    void out(std::uint16_t port, std::uint8_t value);

    // A0000 window.
    std::uint8_t read(std::uint16_t offset);
    void write(std::uint16_t offset, std::uint8_t value);

    // Color 0-15 in planar modes, 0-255 in mode 13h. Coordinates outside the
    // screen are ignored. Bit 7 of a planar color requests XOR.
    void plot(unsigned x, unsigned y, std::uint8_t color, unsigned page = 0);
    unsigned pixel(unsigned x, unsigned y, unsigned page = 0) const;

    void start_address(std::uint16_t start);
    std::uint16_t start_address() const { return std::uint16_t(crtc_[0x0c] << 8 | crtc_[0x0d]); }

    // What writes to graphics memory are remembered as belonging to: the 3D
    // view, the frame of the head-up display's glass, or anything else. A pixel
    // keeps its mark until it is written again.
    enum class Layer : std::uint8_t { other, world, glass_frame };
    void drawing(Layer layer) { layer_ = layer; }
    // For each pixel of a picture in mode 13h or 0Dh: what drew it last.
    std::vector<Layer> layers() const;
    // The colors of a picture as they are in memory; only where a pixel is a byte.
    std::vector<std::uint8_t> indices() const;
    void attribute(unsigned index, std::uint8_t value) { attr_[index & 31] = value; }
    std::uint8_t attribute(unsigned index) const { return attr_[index & 31]; }
    void dac(std::uint8_t index, std::uint8_t r, std::uint8_t g, std::uint8_t b);
    std::array<std::uint8_t, 3> dac(std::uint8_t index) const { return dac_[index]; }
    // Of the DAC's colors, the one a pixel of this value shows.
    unsigned dac_index(unsigned color) const;
    void cga_color(std::uint8_t value) { cga_color_ = value; }
    std::uint8_t cga_color() const { return cga_color_; }
    void glyph(unsigned character, std::span<const std::uint8_t, 8> rows);
    std::span<const std::uint8_t, 8> glyph(unsigned character) const {
        return font_[character & 255];
    }

    // ARGB8888. text is the 32K at B8000.
    std::vector<std::uint32_t> pixels(std::span<const std::uint8_t> text) const;

    static constexpr unsigned frame_us = 14286; // 70 Hz

    // But for the memory of the VESA modes.
    template <class Io> void state(Io &io) {
        io(mode_, svga_, planes_, marks_, pixel_marks_, mark_latch_, layer_, latch_, seq_, gc_,
           crtc_, attr_, dac_, font_, seq_index_, gc_index_, crtc_index_, attr_index_, dac_read_,
           dac_write_, dac_component_, dac_mask_, misc_, cga_color_, attr_data_);
    }

  private:
    std::uint32_t rgb(unsigned index) const;
    unsigned line_compare() const;
    bool chain4() const { return seq_[4] & 8; }
    std::uint8_t mode_ = 3;
    SvgaState svga_;
    std::vector<std::uint8_t> own_vram_;
    std::uint8_t *vram_;
    std::array<std::array<std::uint8_t, 65536>, 4> planes_{};
    // A layer for each byte in mode 13h. In planar modes the bits of a pixel are in
    // four bytes of one address, so there it is a plane of bits for each layer
    // but Layer::other.
    std::array<std::array<Layer, 65536>, 4> marks_{};
    std::array<std::array<std::uint8_t, 65536>, 2> pixel_marks_{};
    std::array<std::uint8_t, 2> mark_latch_{};
    void mark_pixels(std::uint16_t offset, std::uint8_t mask);
    Layer layer_ = Layer::other;
    std::array<std::uint8_t, 4> latch_{};
    std::array<std::uint8_t, 256> seq_{}, gc_{}, crtc_{};
    std::array<std::uint8_t, 32> attr_{};
    std::array<std::array<std::uint8_t, 3>, 256> dac_{};
    std::array<std::array<std::uint8_t, 8>, 256> font_{};
    std::uint8_t seq_index_ = 0, gc_index_ = 0, crtc_index_ = 0, attr_index_ = 0;
    std::uint8_t dac_read_ = 0, dac_write_ = 0, dac_component_ = 0, dac_mask_ = 255;
    std::uint8_t misc_ = 0x63, cga_color_ = 0x30;
    bool attr_data_ = false;
};

} // namespace jf2
