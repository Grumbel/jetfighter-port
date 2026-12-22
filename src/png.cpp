// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "png.hpp"
#include <algorithm>
#include <stdexcept>
#include <string_view>

namespace {
void put_u32(std::vector<std::uint8_t> &out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}
std::uint32_t crc32(std::span<const std::uint8_t> data) {
    std::uint32_t crc = 0xffffffff;
    for (auto byte : data) {
        crc ^= byte;
        for (int i = 0; i < 8; ++i)
            crc = crc & 1 ? (crc >> 1) ^ 0xedb88320 : crc >> 1;
    }
    return ~crc;
}
void put_chunk(std::vector<std::uint8_t> &out, std::string_view type,
               std::span<const std::uint8_t> data) {
    put_u32(out, static_cast<std::uint32_t>(data.size()));
    const auto start = out.size();
    out.insert(out.end(), type.begin(), type.end());
    out.insert(out.end(), data.begin(), data.end());
    put_u32(out, crc32(std::span(out).subspan(start)));
}
std::vector<std::uint8_t> zlib_stored(std::span<const std::uint8_t> data) {
    std::vector<std::uint8_t> out{0x78, 0x01};
    std::uint32_t a = 1, b = 0;
    for (auto byte : data) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    std::size_t at = 0;
    do {
        const auto size = std::min<std::size_t>(data.size() - at, 65535);
        out.push_back(at + size == data.size());
        out.push_back(size & 255);
        out.push_back(size >> 8);
        out.push_back(~size & 255);
        out.push_back((~size >> 8) & 255);
        out.insert(out.end(), data.begin() + at, data.begin() + at + size);
        at += size;
    } while (at < data.size());
    put_u32(out, (b << 16) | a);
    return out;
}
} // namespace

namespace jf2 {
std::vector<std::uint8_t> encode_png(unsigned width, unsigned height,
                                     std::span<const std::uint32_t> pixels) {
    if (!width || !height || pixels.size() != std::size_t(width) * height)
        throw std::runtime_error("invalid PNG dimensions");
    std::vector<std::uint8_t> raw;
    raw.reserve((std::size_t(width) * 3 + 1) * height);
    for (unsigned y = 0; y < height; ++y) {
        raw.push_back(0);
        for (auto pixel : pixels.subspan(std::size_t(y) * width, width))
            for (int shift : {16, 8, 0})
                raw.push_back(std::uint8_t(pixel >> shift));
    }
    std::vector<std::uint8_t> out{0x89, 'P', 'N', 'G', 13, 10, 26, 10}, header;
    put_u32(header, width);
    put_u32(header, height);
    header.insert(header.end(), {8, 2, 0, 0, 0});
    put_chunk(out, "IHDR", header);
    put_chunk(out, "IDAT", zlib_stored(raw));
    put_chunk(out, "IEND", {});
    return out;
}
} // namespace jf2
