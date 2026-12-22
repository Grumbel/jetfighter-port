// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace jf2 {

// XT scan code set 1. Extended keys carry 0xe0 in the high byte.
std::optional<std::uint16_t> key_by_name(std::string_view name);

// BIOS INT 09h translation of make codes into INT 16h key words.
struct Shifts {
    bool shift = false, ctrl = false, alt = false, caps = false, num = false;
};
// Zero means that the key does not produce a BIOS keystroke.
std::uint16_t bios_key(std::uint8_t scan, bool extended, const Shifts &shifts);

} // namespace jf2
