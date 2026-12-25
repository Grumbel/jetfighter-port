// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jetfighter1.hpp"
#include "machine.hpp"

namespace jf2 {

// docs/jetfighter1.md, "JFCON.DAT". Words.
std::vector<std::uint8_t> calibrated_joystick(std::span<const std::uint8_t> file) {
    constexpr std::size_t size = 64;
    if (file.size() != size)
        return {};
    std::vector<std::uint8_t> data(file.begin(), file.end());
    const auto word = [&](std::size_t index, unsigned value) {
        data[2 * index] = std::uint8_t(value);
        data[2 * index + 1] = std::uint8_t(value >> 8);
    };
    constexpr unsigned center = Joystick::center, reach = Joystick::reach;
    for (const unsigned axis : {0u, 1u}) {
        word(2 * axis, center - reach);
        word(2 * axis + 1, center + reach);
        word(8 + axis, center);
    }
    for (const unsigned side : {4u, 5u, 6u, 7u})
        word(side, 0x7f00 / reach); // from the center to full deflection
    word(13, 1);                    // has been saved
    word(14, 1);                    // on
    return data;
}

} // namespace jf2
