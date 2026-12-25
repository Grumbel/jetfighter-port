// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace jf2 {

// JFCON.DAT with the port's joystick calibrated and switched on. The file as
// shipped has it off and holds the limits of a machine without one. Empty if
// the file is not JetFighter I's.
std::vector<std::uint8_t> calibrated_joystick(std::span<const std::uint8_t> file);

} // namespace jf2
