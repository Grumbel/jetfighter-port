// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "menu.hpp"
#include "menu_font.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// What Menu draws with.
namespace jf2::menu_canvas {

using Color = std::uint32_t; // ARGB
inline constexpr int shown_width = 2 * Menu::picture_width, shown_height = 2 * Menu::picture_height;

// The phosphor of a head-up display over a dark cockpit, with the amber of its warnings.
inline constexpr Color scrim = 0x66040a08; // over the game
inline constexpr Color card_top = 0xf0101b18, card_bottom = 0xf4080f0d, frame = 0xff2c5a48;
inline constexpr Color header_top = 0xff1b3a30, header_bottom = 0xff10241e;
inline constexpr Color phosphor = 0xff5cf2a4, dim_phosphor = 0xff2f8a62, amber = 0xffffb43c;
inline constexpr Color text_color = 0xffb9d6c8, bright_text = 0xffffffff, quiet_text = 0xff7fa192;
inline constexpr Color row_top = 0xff1c5a43, row_bottom = 0xff123c2d;

struct Point {
    float x, y;
};

inline float distance_to_line(Point p, Point a, Point b) {
    const float px = p.x - a.x, py = p.y - a.y, bx = b.x - a.x, by = b.y - a.y;
    const float along = std::clamp((px * bx + py * by) / (bx * bx + by * by), 0.0f, 1.0f);
    return std::hypot(px - bx * along, py - by * along);
}

inline Color faded(Color c, float part) {
    return Color(std::clamp(float(c >> 24) * part, 0.0f, 255.0f)) << 24 | (c & 0xffffff);
}

inline Color between(Color a, Color b, float part) {
    Color result = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const float from = float(a >> shift & 255), to = float(b >> shift & 255);
        result |= Color(std::lround(from + (to - from) * std::clamp(part, 0.0f, 1.0f))) << shift;
    }
    return result;
}

class Canvas {
  public:
    Canvas(std::vector<std::uint32_t> &pixels, int width, int height, Color background)
        : pixels_(pixels), width(width), height(height) {
        pixels_.assign(std::size_t(width) * std::size_t(height), premultiplied(background));
    }

    void blend(int x, int y, Color c) {
        if (x < 0 || x >= width || y < 0 || y >= height || !(c >> 24))
            return;
        std::uint32_t &below = pixels_[std::size_t(y * width + x)];
        const std::uint32_t rest = 255 - (c >> 24), above = premultiplied(c);
        std::uint32_t result = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            const std::uint32_t part =
                (above >> shift & 255) + ((below >> shift & 255) * rest + 127) / 255;
            result |= std::min(part, 255u) << shift;
        }
        below = result;
    }

    void bar(int x, int y, int w, int h, Color top, Color bottom) {
        for (int row = 0; row < h; ++row)
            for (int i = 0; i < w; ++i)
                blend(x + i, y + row, between(top, bottom, float(row) / float(std::max(h - 1, 1))));
    }
    void bar(int x, int y, int w, int h, Color c) { bar(x, y, w, h, c, c); }

    void line(Point a, Point b, float thickness, Color c) {
        const int x0 = int(std::min(a.x, b.x) - thickness) - 1,
                  x1 = int(std::max(a.x, b.x) + thickness) + 1;
        const int y0 = int(std::min(a.y, b.y) - thickness) - 1,
                  y1 = int(std::max(a.y, b.y) + thickness) + 1;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float away =
                    distance_to_line({float(x) + 0.5f, float(y) + 0.5f}, a, b) - thickness / 2;
                blend(x, y, faded(c, std::clamp(0.5f - away, 0.0f, 1.0f)));
            }
    }

    // By four samples a pixel each way.
    void polygon(std::span<const Point> corners, Color c) {
        float left = float(width), right = 0, top = float(height), bottom = 0;
        for (const Point &p : corners) {
            left = std::min(left, p.x);
            right = std::max(right, p.x);
            top = std::min(top, p.y);
            bottom = std::max(bottom, p.y);
        }
        for (int y = int(top); y <= int(bottom); ++y)
            for (int x = int(left); x <= int(right); ++x) {
                int inside = 0;
                for (int i = 0; i < 16; ++i) {
                    const float px = float(x) + (float(i % 4) + 0.5f) / 4,
                                py = float(y) + (float(i / 4) + 0.5f) / 4;
                    bool in = false;
                    for (std::size_t k = 0; k < corners.size(); ++k) {
                        const Point a = corners[k], b = corners[(k + 1) % corners.size()];
                        if ((a.y > py) != (b.y > py) &&
                            px < a.x + (py - a.y) / (b.y - a.y) * (b.x - a.x))
                            in = !in;
                    }
                    inside += in;
                }
                blend(x, y, faded(c, float(inside) / 16));
            }
    }

    void outline(int x, int y, int w, int h, Color c) {
        for (const int row : {y, y + h - 1})
            bar(x, row, w, 1, c);
        for (const int column : {x, x + w - 1})
            bar(column, y + 1, 1, h - 2, c);
    }

    // The brackets at the corners of a target.
    void brackets(int x, int y, int w, int h, int size, int thickness, Color c) {
        for (const int row : {y, y + h - thickness})
            for (const int column : {x, x + w - size})
                bar(column, row, size, thickness, c);
        for (const int column : {x, x + w - thickness})
            for (const int row : {y + thickness, y + h - size})
                bar(column, row, thickness, size - thickness, c);
    }

    static int text_width(const menu_font::Font &font, const std::string &text) {
        int w = 0;
        for (const char c : text)
            w += glyph(font, c).advance;
        return w;
    }
    // Centered in rows from y on whose capitals are that high.
    void text(int x, int y, int rows, int capitals, const menu_font::Font &font,
              const std::string &text, Color color) {
        y += (rows + capitals) / 2 - font.ascent;
        for (const char c : text) {
            const auto &g = glyph(font, c);
            for (int row = 0; row < g.h; ++row)
                for (int column = 0; column < g.w; ++column)
                    if (const auto cover =
                            font.bitmap[g.offset + std::uint32_t(row * g.w + column)])
                        blend(x + g.x_off + column, y + g.y_off + row,
                              faded(color, float(cover) / 255));
            x += g.advance;
        }
    }

    // Words and buttons from x on, in lines that are so far apart and no longer than
    // room. A token {pad:NAME} is a button, {key:LABEL} a key and {gap} a space; faces has the
    // letters of the buttons a, b, x and y, or "cost" for cross, circle, square and triangle.
    // Returns the number of lines, and draws none if color is 0.
    int flow(int x, int y, int room, int line, const menu_font::Font &font, const std::string &text,
             Color color, const std::string &faces);
    static int flow_width(const menu_font::Font &font, const std::string &text);
    static constexpr int chip_height = 20;

    // Twice its size, without steps.
    void picture(int x, int y, const std::vector<std::uint32_t> &from) {
        constexpr int w = Menu::picture_width, h = Menu::picture_height;
        const auto at = [&](int column, int row) {
            return 0xff000000 |
                   from[std::size_t(std::clamp(row, 0, h - 1) * w + std::clamp(column, 0, w - 1))];
        };
        for (int row = 0; row < shown_height; ++row)
            for (int column = 0; column < shown_width; ++column) {
                const int i = (column - 1) >> 1, k = (row - 1) >> 1;
                const float across = column & 1 ? 0.25f : 0.75f, down = row & 1 ? 0.25f : 0.75f;
                blend(x + column, y + row,
                      between(between(at(i, k), at(i + 1, k), across),
                              between(at(i, k + 1), at(i + 1, k + 1), across), down));
            }
    }

  private:
    void chip(int x, int y, const std::string &token, const std::string &faces);
    void ring(Point middle, float radius, float thickness, Color c);
    static const menu_font::Glyph &glyph(const menu_font::Font &font, char c) {
        return font.glyphs[c >= 32 && c < 127 ? c - 32 : '?' - 32];
    }
    static std::uint32_t premultiplied(Color c) {
        const std::uint32_t a = c >> 24;
        return a << 24 | (c >> 16 & 255) * a / 255 << 16 | (c >> 8 & 255) * a / 255 << 8 |
               (c & 255) * a / 255;
    }
    std::vector<std::uint32_t> &pixels_;
    int width, height;
};

} // namespace jf2::menu_canvas
