// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <filesystem>

namespace jf2 {

// For starts without a game on the command line: looks for games in the current
// directory, else next to the program. A single one is taken at once, several are
// shown in a window. Without any, the window says so. Empty if nothing was chosen.
std::filesystem::path choose_game(bool fullscreen);

} // namespace jf2
