// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace jf2 {
// Encodes XRGB8888 pixels as an uncompressed RGB PNG.
std::vector<std::uint8_t> encode_png(unsigned width, unsigned height,
                                     std::span<const std::uint32_t> pixels);
} // namespace jf2
