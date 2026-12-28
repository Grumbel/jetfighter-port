// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "textured_view.hpp"
#include <array>
#include <cstdint>
#include <string_view>

namespace jf2::third {

// Clean military fighter-HUD vector stroke font (MIL-STD-1787 style) on a
// 0..4 (X) by 0..6 (Y, top to bottom) grid. Each stroke polyline is encoded as
// pairs of nibbles (x*2, y*2) in 0..8 x 0..12, separated by 0xff, terminated
// by 0xfe, so glyphs scale to arbitrary display and VR resolutions without
// bitmap pixelation.
inline bool emit_hud_glyph(Overlay &out, char raw_ch, float x, float y, float w, float h,
                           const std::array<std::uint8_t, 4> &color, float weight = 0.85f) {
    // Coords encoded as 2-char pairs in "0".."8" (X in 0..4 half-steps) and
    // "0".."c" (Y in 0..6 half-steps); space starts a new polyline.
    auto glyph = [](unsigned char c) -> std::string_view {
        if (c >= 'a' && c <= 'z')
            c = static_cast<unsigned char>(c - 'a' + 'A');
        switch (c) {
        case ' ':
            return "";
        case '0': // Slashed zero, matching JF3's 640x480 HUD font
            return "2060828a6c2c0a0220 1a72";
        case '1':
            return "22404c 1c7c";
        case '2':
            return "03206082840c8c";
        case '3':
            return "02206082846646 66888a6c2c0a";
        case '4':
            return "6c600888";
        case '5':
            return "80000565878a6c2c0a";
        case '6':
            return "716020020a2c6c8a876505";
        case '7':
            return "00803c";
        case '8':
            return "260402206082846626080a2c6c8a8866";
        case '9':
            return "1b2c6c8a82602002052686";
        case 'A':
        case '$':
        case '@':
            return "0c0440848c 0888";
        case 'B':
            return "0c006082846606 66888a6c0c";
        case 'C':
            return "826020020a2c6c8a";
        case 'D':
            return "0c005083895c0c";
        case 'E':
            return "80000c8c 0666";
        case 'F':
            return "80000c 0666";
        case 'G':
        case '&':
            return "826020020a2c6c8a8656";
        case 'H':
            return "000c 808c 0686";
        case 'I':
            return "2060 404c 2c6c";
        case 'J':
            return "2080 606a4c2c0a";
        case 'K':
            return "000c 8007 358c";
        case 'L':
            return "000c8c";
        case 'M':
            return "0c0046808c";
        case 'N':
            return "0c008c80";
        case 'O':
            return "2060828a6c2c0a0220";
        case 'P':
            return "0c006082856707";
        case 'Q':
            return "2060828a6c2c0a0220 588c";
        case 'R':
            return "0c006082856707 478c";
        case 'S':
            return "82602002042666888a6c2c0a";
        case 'T':
            return "0080 404c";
        case 'U':
            return "000a2c6c8a80";
        case 'V':
            return "004c80";
        case 'W':
            return "001c467c80";
        case 'X':
            return "008c 800c";
        case 'Y':
            return "004680 464c";
        case 'Z':
            return "00800c8c";
        case '.':
            return "3b5b5c3c3b";
        case ',':
            return "4a4c2d";
        case ':':
            return "4344 494a";
        case ';':
            return "4344 494b2c";
        case '-':
            return "1676";
        case '+':
            return "1676 4349";
        case '=':
            return "1474 1878";
        case '/':
            return "1c70";
        case '\\':
            return "107c";
        case '%':
            return "0c80 1131331311 59797b5b59";
        case '\'':
            return "4044";
        case '"': // Degree symbol in JF3's HUD/MFD fonts (e.g. S 34°23' 46.2)
            return "4062442240";
        case '(':
            return "6033396c";
        case ')':
            return "2053592c";
        case '[':
        case '{':
            return "60202c6c";
        case ']':
        case '}':
            return "20606c2c";
        case '<':
            return "72167a";
        case '>':
            return "12761a";
        case '!':
            return "4048 4b4c";
        case '?':
            return "03206082844749 4b4c";
        case '*':
            return "424a 1478 7418";
        case '_':
        case 0x7f:
            return "0c8c";
        case '|':
            return "404c";
        case '#': // Downward chevron in JF3 HUD font
            return "054a85";
        case '^':
        case '~': // Upward chevron in JF3 HUD font
            return "064186";
        case '`':
            return "3053";
        default:
            return {};
        }
    };

    const unsigned char uc = static_cast<unsigned char>(raw_ch);
    if (uc == ' ')
        return true;
    const std::string_view strokes = glyph(uc);
    if (strokes.empty())
        return false;

    const auto coord = [](char c) -> float {
        if (c >= '0' && c <= '9')
            return float(c - '0');
        return float(10 + (c - 'a'));
    };

    std::size_t i = 0;
    while (i < strokes.size()) {
        while (i < strokes.size() && strokes[i] == ' ')
            ++i;
        bool has_prev = false;
        float px = 0, py = 0;
        while (i + 1 < strokes.size() && strokes[i] != ' ') {
            const float gx = x + (coord(strokes[i]) / 8.0f) * w;
            const float gy = y + (coord(strokes[i + 1]) / 12.0f) * h;
            if (has_prev)
                out.lines.push_back({px, py, gx, gy, color, weight});
            px = gx;
            py = gy;
            has_prev = true;
            i += 2;
        }
        if (has_prev && i >= 2 && (i == 2 || strokes[i - 3] == ' '))
            out.lines.push_back({px, py, px, py, color, weight});
    }
    return true;
}

} // namespace jf2::third
