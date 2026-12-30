// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace jf2 {

struct FoundGame {
    std::string title;
    std::filesystem::path directory; // for the command line
};

// The game that a directory has, or an empty title.
std::string game_title(const std::filesystem::path &directory);

// Those in a directory and in the folders below it, by title. Does not look into a game.
std::vector<FoundGame> find_games(const std::filesystem::path &directory, int depth = 3);

} // namespace jf2
