// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <vector>

namespace jf2 {

// JF3.CFG as the installer writes it.
std::vector<std::uint8_t> third_game_settings();

} // namespace jf2
