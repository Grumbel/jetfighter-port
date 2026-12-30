// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "menu_canvas.hpp"
#include <utility>

namespace jf2::menu_canvas {
namespace {

const auto &small = menu_font::small::FONT;
constexpr int chip_gap = 3;
constexpr Color plate = 0xff1d2a26, rim = 0xff6d8a7e, white = 0xffe8f4ee;

struct Piece {
    bool token = false;
    std::string text; // of a token without its braces
};
using Word = std::vector<Piece>;

// At spaces, but not at those in tokens.
std::vector<Word> words(const std::string &text) {
    std::vector<Word> all;
    Word word;
    bool token = false;
    for (const char c : text) {
        if (!token && c == ' ') {
            if (!word.empty())
                all.push_back(std::exchange(word, {}));
        } else if (!token && c == '{') {
            token = true;
            word.push_back({true, {}});
        } else if (token && c == '}' && word.back().text != "key:")
            token = false;
        else {
            if (word.empty() || word.back().token != token)
                word.push_back({token, {}});
            word.back().text += c;
        }
    }
    if (!word.empty())
        all.push_back(std::move(word));
    return all;
}

bool is_face(const std::string &name) {
    return name.size() == 1 && std::string("abxy").find(name) != std::string::npos;
}
bool is_round(const std::string &name) {
    return is_face(name) || name == "lstick" || name == "rstick" || name == "up" ||
           name == "down" || name == "left" || name == "right" || name == "dpad";
}
// What is written on the others.
std::string caption(const std::string &token, bool playstation) {
    const std::string name = token.substr(4);
    if (token.starts_with("key:"))
        return name;
    const std::pair<const char *, std::pair<const char *, const char *>> captions[]{
        {"ls", {"LS", "L3"}},       {"rs", {"RS", "R3"}},         {"lb", {"LB", "L1"}},
        {"rb", {"RB", "R1"}},       {"lt", {"LT", "L2"}},         {"rt", {"RT", "R2"}},
        {"back", {"Back", "Back"}}, {"start", {"Start", "Start"}}};
    for (const auto &[of, texts] : captions)
        if (name == of)
            return playstation ? texts.second : texts.first;
    return name;
}

int token_width(const std::string &token) {
    if (token == "gap")
        return 24;
    if (token.starts_with("pad:") && is_round(token.substr(4)))
        return Canvas::chip_height;
    return std::max(Canvas::text_width(small, caption(token, false)) + 12, Canvas::chip_height + 4);
}

int word_width(const menu_font::Font &font, const Word &word) {
    int width = 0;
    for (std::size_t i = 0; i < word.size(); ++i)
        width += !word[i].token ? Canvas::text_width(font, word[i].text)
                                : token_width(word[i].text) + (i + 1 < word.size() ? chip_gap : 0);
    return width;
}

} // namespace

int Canvas::flow_width(const menu_font::Font &font, const std::string &text) {
    int width = 0;
    const int space = text_width(font, " ");
    for (const Word &word : words(text))
        width += (width ? space : 0) + word_width(font, word);
    return width;
}

int Canvas::flow(int x, int y, int room, int line, const menu_font::Font &font,
                 const std::string &text, Color color, const std::string &faces) {
    const int space = text_width(font, " "), capitals = font.size * 11 / 16;
    int lines = 1, at = 0;
    for (const Word &word : words(text)) {
        const int width = word_width(font, word);
        if (at && at + space + width > room) {
            ++lines;
            at = 0;
        } else if (at)
            at += space;
        int left = x + at;
        const int top = y + (lines - 1) * line;
        if (color)
            for (const Piece &piece : word) {
                if (piece.token) {
                    chip(left, top + (line - chip_height) / 2, piece.text, faces);
                    left += token_width(piece.text) + chip_gap;
                } else {
                    this->text(left, top, line, capitals, font, piece.text, color);
                    left += text_width(font, piece.text);
                }
            }
        at += width;
    }
    return lines;
}

void Canvas::ring(Point middle, float radius, float thickness, Color c) {
    const int reach = int(radius + thickness) + 1;
    for (int y = int(middle.y) - reach; y <= int(middle.y) + reach; ++y)
        for (int x = int(middle.x) - reach; x <= int(middle.x) + reach; ++x) {
            const float away =
                std::hypot(float(x) + 0.5f - middle.x, float(y) + 0.5f - middle.y) - radius;
            // Without a thickness it is a disc.
            const float cover = thickness > 0 ? thickness / 2 - std::abs(away) : -away;
            blend(x, y, faded(c, std::clamp(cover + 0.5f, 0.0f, 1.0f)));
        }
}

void Canvas::chip(int x, int y, const std::string &token, const std::string &faces) {
    if (token == "gap")
        return;
    constexpr int h = chip_height;
    const bool key = token.starts_with("key:"), playstation = faces.starts_with("c");
    const std::string name = token.substr(4);
    const Point middle{float(x) + h / 2.0f, float(y) + h / 2.0f};
    if (!key && is_face(name)) {
        const std::size_t index = std::string("abxy").find(name);
        const char face = index < faces.size() ? faces[index] : char(name[0] - 'a' + 'A');
        const Color color = face == 'A' || face == 't'   ? 0xff4fd06a
                            : face == 'B' || face == 'o' ? 0xffff6a5e
                            : face == 'X' || face == 'c' ? 0xff62a8ff
                            : face == 'Y'                ? 0xffffc83c
                                                         : 0xffe88fd0;
        ring(middle, h / 2.0f, 0, plate);
        ring(middle, h / 2.0f - 1, 1.5f, color);
        const float m = 4;
        const Point p = middle;
        if (face == 'c') {
            line({p.x - m, p.y - m}, {p.x + m, p.y + m}, 2, color);
            line({p.x - m, p.y + m}, {p.x + m, p.y - m}, 2, color);
        } else if (face == 'o')
            ring(p, 4.5f, 2, color);
        else if (face == 's' || face == 't') {
            const std::vector<Point> corners =
                face == 's' ? std::vector<Point>{{p.x - m, p.y - m},
                                                 {p.x + m, p.y - m},
                                                 {p.x + m, p.y + m},
                                                 {p.x - m, p.y + m}}
                            : std::vector<Point>{
                                  {p.x, p.y - 5}, {p.x + 5, p.y + 3.5f}, {p.x - 5, p.y + 3.5f}};
            for (std::size_t i = 0; i < corners.size(); ++i)
                line(corners[i], corners[(i + 1) % corners.size()], 2, color);
        } else {
            const std::string letter(1, face);
            text(x + (h - text_width(small, letter)) / 2 + 1, y, h, 11, small, letter, color);
        }
        return;
    }
    if (!key && (name == "lstick" || name == "rstick")) {
        ring(middle, h / 2.0f - 1, 0, plate);
        ring(middle, h / 2.0f - 2, 1.5f, rim);
        const std::string letter(1, name[0] == 'l' ? 'L' : 'R');
        text(x + (h - text_width(small, letter)) / 2 + 1, y, h, 11, small, letter, white);
        for (const auto &[dx, dy] : {std::pair(1.0f, 0.0f), std::pair(-1.0f, 0.0f),
                                     std::pair(0.0f, 1.0f), std::pair(0.0f, -1.0f)}) {
            const Point tip{middle.x + dx * 10, middle.y + dy * 10},
                base{middle.x + dx * 7.5f, middle.y + dy * 7.5f};
            const Point triangle[]{tip,
                                   {base.x + dy * 2.5f, base.y + dx * 2.5f},
                                   {base.x - dy * 2.5f, base.y - dx * 2.5f}};
            polygon(triangle, amber);
        }
        return;
    }
    if (!key && is_round(name)) { // the directional pad
        const Color one = 0xff51675e;
        bar(x + 7, y + 1, 6, 18, one);
        bar(x + 1, y + 7, 18, 6, one);
        const bool all = name == "dpad";
        if (all || name == "up")
            bar(x + 7, y + 1, 6, 6, amber);
        if (all || name == "down")
            bar(x + 7, y + 13, 6, 6, amber);
        if (all || name == "left")
            bar(x + 1, y + 7, 6, 6, amber);
        if (all || name == "right")
            bar(x + 13, y + 7, 6, 6, amber);
        return;
    }
    // A cap with cut corners.
    const int w = token_width(token);
    const Color back = key ? 0xffb9d6c8 : plate, edge = key ? 0xffe8f4ee : rim;
    bar(x + 1, y, w - 2, h, edge);
    bar(x, y + 1, w, h - 2, edge);
    bar(x + 1, y + 1, w - 2, h - (key ? 4 : 2), back);
    if (key)
        bar(x + 1, y + h - 3, w - 2, 2, 0xff6d8a7e); // its front
    const std::string label = caption(token, playstation);
    text(x + (w - text_width(small, label)) / 2, y - (key ? 1 : 0), h, 11, small, label,
         key ? 0xff0d1a15 : white);
}

} // namespace jf2::menu_canvas
