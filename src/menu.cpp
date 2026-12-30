// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "menu.hpp"
#include "menu_font.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <utility>

namespace jf2 {
namespace {

using Color = std::uint32_t; // ARGB
constexpr int width = MenuPicture::width, height = MenuPicture::height;
constexpr int card_width = 780, card_left = (width - card_width) / 2;
constexpr int header_height = 58, footer_height = 46, padding = 14, margin = 28;
constexpr int shown_width = 2 * Menu::picture_width, shown_height = 2 * Menu::picture_height;

// The phosphor of a head-up display over a dark cockpit, with the amber of its warnings.
constexpr Color scrim = 0x66040a08;
constexpr Color card_top = 0xf0101b18, card_bottom = 0xf4080f0d, frame = 0xff2c5a48;
constexpr Color header_top = 0xff1b3a30, header_bottom = 0xff10241e;
constexpr Color phosphor = 0xff5cf2a4, dim_phosphor = 0xff2f8a62, amber = 0xffffb43c;
constexpr Color text_color = 0xffb9d6c8, bright_text = 0xffffffff, quiet_text = 0xff7fa192;
constexpr Color row_top = 0xff1c5a43, row_bottom = 0xff123c2d;

struct Point {
    float x, y;
};

float distance_to_line(Point p, Point a, Point b) {
    const float px = p.x - a.x, py = p.y - a.y, bx = b.x - a.x, by = b.y - a.y;
    const float along = std::clamp((px * bx + py * by) / (bx * bx + by * by), 0.0f, 1.0f);
    return std::hypot(px - bx * along, py - by * along);
}

Color faded(Color c, float part) {
    return Color(std::clamp(float(c >> 24) * part, 0.0f, 255.0f)) << 24 | (c & 0xffffff);
}

Color between(Color a, Color b, float part) {
    Color result = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const float from = float(a >> shift & 255), to = float(b >> shift & 255);
        result |= Color(std::lround(from + (to - from) * std::clamp(part, 0.0f, 1.0f))) << shift;
    }
    return result;
}

class Canvas {
  public:
    explicit Canvas(std::vector<std::uint32_t> &pixels) : pixels_(pixels) {
        pixels_.assign(std::size_t(width) * height, premultiplied(scrim));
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
    static const menu_font::Glyph &glyph(const menu_font::Font &font, char c) {
        return font.glyphs[c >= 32 && c < 127 ? c - 32 : '?' - 32];
    }
    static std::uint32_t premultiplied(Color c) {
        const std::uint32_t a = c >> 24;
        return a << 24 | (c >> 16 & 255) * a / 255 << 16 | (c >> 8 & 255) * a / 255 << 8 |
               (c & 255) * a / 255;
    }
    std::vector<std::uint32_t> &pixels_;
};

// A stealth fighter from above, flying to the right, about 60 pixels long.
void fighter(Canvas &canvas, float x, float y, Color c) {
    static constexpr std::array<Point, 13> half{{{30, 0},
                                                 {20, -3},
                                                 {12, -5},
                                                 {-7, -20},
                                                 {-14, -20},
                                                 {-12, -7},
                                                 {-17, -7},
                                                 {-24, -14},
                                                 {-29, -14},
                                                 {-27, -4},
                                                 {-22, -4},
                                                 {-22, -1},
                                                 {-25, 0}}};
    std::vector<Point> outline;
    for (const Point &p : half)
        outline.push_back({x + p.x, y + p.y});
    for (std::size_t i = half.size() - 1; i-- > 1;)
        outline.push_back({x + half[i].x, y - half[i].y});
    canvas.polygon(outline, c);
    canvas.line({x + 13, y}, {x + 20, y}, 2.5f, header_bottom); // canopy
}

void draw_header(Canvas &canvas, int top, const std::string &title) {
    canvas.bar(card_left, top, card_width, header_height, header_top, header_bottom);
    canvas.bar(card_left, top + header_height - 2, card_width, 2, phosphor);
    canvas.text(card_left + margin, top, header_height, 18, menu_font::title::FONT, title,
                bright_text);
    // The heading tape, with the fighter on its way along it.
    const int right = card_left + card_width - margin, left = right - 250;
    for (int x = left, i = 0; x <= right; x += 10, ++i) {
        const float fade = float(x - left) / float(right - left);
        const int size = i % 5 ? 5 : 11;
        canvas.bar(x, top + header_height - 6 - size, 1, size, faded(dim_phosphor, 0.2f + fade));
    }
    fighter(canvas, float(right - 34), float(top) + 25, phosphor);
    for (int i = 0; i < 90; ++i) // its trail
        canvas.bar(right - 66 - i, top + 24, 1, 2, faded(amber, 0.8f * (1 - float(i) / 90)));
}

} // namespace

void Menu::push(MenuPage page) {
    stack_.push_back(std::move(page));
    message.clear();
}

void Menu::replace(MenuPage page) {
    page.at = std::min(stack_.back().at, page.items.size() - 1);
    stack_.back() = std::move(page);
}

void Menu::pop() {
    if (open())
        stack_.pop_back();
}

void Menu::key(Key key) {
    if (!open())
        return;
    answered = std::exchange(message, {});
    MenuPage &page = stack_.back();
    const std::size_t count = page.items.size();
    if (key == Key::up)
        page.at = (page.at + count - 1) % count;
    else if (key == Key::down)
        page.at = (page.at + 1) % count;
    else if (key == Key::back)
        pop();
    else
        act(key);
}

void Menu::act(Key key) {
    // A copy, for the action may close this page.
    const MenuItem item = stack_.back().items[stack_.back().at];
    if (key == Key::clear) {
        if (item.clear)
            item.clear();
    } else if (item.change)
        item.change(key == Key::left ? -1 : 1);
    else if (item.select && key == Key::select)
        item.select();
}

Menu::Layout Menu::layout() const {
    const auto &items = stack_.back().items;
    const int count = int(items.size());
    const int row = count > 10 ? 36 : 40;
    int rows = count * row;
    if (std::ranges::any_of(items, [](const MenuItem &i) { return !i.picture.empty(); }))
        rows = std::max(rows, shown_height + 8);
    const int all = header_height + padding + rows + padding + footer_height;
    return {(height - all) / 2, row, all};
}

void Menu::point(double x, double y) {
    if (!open())
        return;
    const Layout l = layout();
    const double row = (y - l.top - header_height - padding) / l.row;
    MenuPage &page = stack_.back();
    if (x >= card_left && x < card_left + card_width && row >= 0 && row < double(page.items.size()))
        page.at = std::size_t(row);
}

void Menu::click(double x, double y) {
    if (!open())
        return;
    const Layout l = layout();
    const double row = (y - l.top - header_height - padding) / l.row;
    if (x < card_left || x >= card_left + card_width || row < 0 ||
        row >= double(stack_.back().items.size()))
        return;
    point(x, y);
    key(Key::select);
}

// All that is seen, to notice a change. A page keeps its pictures.
std::string Menu::contents() const {
    const MenuPage &page = stack_.back();
    std::string all = page.title + '\n' + message + '\n' + help + '\n' + std::to_string(page.at);
    for (const MenuItem &item : page.items)
        all += '\n' + item.text + '\n' + (item.value ? item.value() : "");
    return all;
}

std::shared_ptr<const MenuPicture> Menu::draw() {
    if (!open())
        return nullptr;
    std::string now = contents();
    if (picture_ && now == shown_)
        return picture_;
    shown_ = std::move(now);

    auto result = std::make_shared<MenuPicture>();
    Canvas canvas(result->pixels);
    const MenuPage &page = stack_.back();
    const Layout l = layout();
    canvas.bar(card_left, l.top, card_width, l.height, card_top, card_bottom);
    canvas.brackets(card_left - 1, l.top - 1, card_width + 2, l.height + 2, 1, 1, frame);
    for (const int y : {l.top - 1, l.top + l.height})
        canvas.bar(card_left - 1, y, card_width + 2, 1, frame);
    for (const int x : {card_left - 1, card_left + card_width})
        canvas.bar(x, l.top, 1, l.height, frame);
    canvas.brackets(card_left - 8, l.top - 8, card_width + 16, l.height + 16, 26, 2, phosphor);
    draw_header(canvas, l.top, page.title);

    const bool pictures =
        std::ranges::any_of(page.items, [](const MenuItem &i) { return !i.picture.empty(); });
    const int list = l.top + header_height + padding;
    const int right = card_left + card_width - margin - (pictures ? shown_width + 28 : 0);
    const auto &font = menu_font::body::FONT;
    for (std::size_t i = 0; i < page.items.size(); ++i) {
        const MenuItem &item = page.items[i];
        const int y = list + int(i) * l.row;
        const bool at = i == page.at;
        if (at) {
            const int x = card_left + 12, w = right + 14 - x;
            canvas.bar(x, y + 2, w, l.row - 4, row_top, row_bottom);
            canvas.brackets(x, y + 2, w, l.row - 4, 9, 2, phosphor);
        }
        canvas.text(card_left + margin, y, l.row, 15, font, item.text,
                    at ? bright_text : text_color);
        if (item.value) {
            const std::string value = item.value();
            int x = right - Canvas::text_width(font, value);
            const float middle = float(y) + float(l.row) / 2;
            const Color arrow = at ? amber : dim_phosphor;
            if (item.change) {
                x -= 20;
                for (const auto [tip, way] :
                     {std::pair(float(right) - 2, 1.0f), std::pair(float(x) - 16, -1.0f)}) {
                    canvas.line({tip, middle}, {tip - 5 * way, middle - 6}, 2, arrow);
                    canvas.line({tip, middle}, {tip - 5 * way, middle + 6}, 2, arrow);
                }
            }
            canvas.text(x, y, l.row, 15, font, value, at ? amber : quiet_text);
        }
        if (at && !item.picture.empty()) {
            const int x = card_left + card_width - margin - shown_width;
            canvas.picture(x, list + 4, item.picture);
            canvas.brackets(x - 5, list - 1, shown_width + 10, shown_height + 10, 16, 2, phosphor);
        }
    }

    const int footer = l.top + l.height - footer_height;
    canvas.bar(card_left + margin, footer, card_width - 2 * margin, 1, frame);
    canvas.text(card_left + margin, footer, footer_height, 15, font,
                message.empty() ? help : message, message.empty() ? quiet_text : amber);
    return picture_ = std::move(result);
}

} // namespace jf2
