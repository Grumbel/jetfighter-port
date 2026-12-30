// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "controls.hpp"
#include "menu.hpp"

namespace jf2 {

// What the boxes around the menu say: the controls, for a gamepad or the keyboard, and
// how the game is played. room tells which boxes there are.
std::array<HelpBox, 3> menu_help(const Controls &controls, bool pad, const MenuRoom &room);

} // namespace jf2
