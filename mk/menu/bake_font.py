#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prints a font of src/menu_font.hpp: ASCII 32..126 of a font file as coverage.

  bake_font.py NAMESPACE SIZE FiraSans-Regular.ttf | clang-format

Needs Pillow."""
import sys
from PIL import Image, ImageDraw, ImageFont

name, size, path = sys.argv[1], int(sys.argv[2]), sys.argv[3]
font = ImageFont.truetype(path, size)
ascent, descent = font.getmetrics()
glyphs, bitmap = [], []
for code in range(32, 127):
    text = chr(code)
    picture = Image.new("L", (4 * size, 4 * size))
    ImageDraw.Draw(picture).text((size, size), text, font=font, fill=255)
    box = picture.getbbox()
    advance = round(font.getlength(text))
    if not box:
        glyphs.append((len(bitmap), 0, 0, 0, 0, advance))
        continue
    left, top, right, bottom = box
    glyphs.append((len(bitmap), right - left, bottom - top, left - size, top - size, advance))
    bitmap += picture.crop(box).tobytes()
print(f"namespace {name} {{")
print("inline constexpr Glyph GLYPHS[95] = {")
print(",".join("{%d,%d,%d,%d,%d,%d}" % g for g in glyphs) + "};")
print(f"inline constexpr std::uint8_t BITMAP[{len(bitmap)}] = {{")
print(",".join(map(str, bitmap)) + "};")
print(f"inline constexpr Font FONT = {{{size}, {ascent}, {ascent + descent}, GLYPHS, BITMAP}};")
print(f"}} // namespace {name}")
