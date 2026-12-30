// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game_search.hpp"
#include "drive.hpp"
#include <algorithm>
#include <tuple>

namespace fs = std::filesystem;
namespace jf2 {
namespace {

// A large tree must not keep the program busy.
constexpr int most_folders = 2000;

void search(const fs::path &directory, int depth, int &folders, std::vector<FoundGame> &found) {
    if (++folders > most_folders)
        return;
    if (auto title = game_title(directory); !title.empty()) {
        found.push_back({std::move(title), directory});
        return;
    }
    if (!depth)
        return;
    std::error_code error;
    for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
        if (std::error_code unknown; it->is_directory(unknown) &&
                                     !it->path().filename().string().starts_with('.'))
            search(it->path(), depth - 1, folders, found);
}

} // namespace

std::string game_title(const fs::path &directory) {
    const auto has = [&](const char *name) { return !find_file(directory, name).empty(); };
    if (has("JFFBX.DAT") || (has("CD1") && !find_file(find_file(directory, "CD1"), "JFFBX.DAT").empty()))
        return "JetFighter: Full Burn";
    if (has("JF3X.EXE"))
        return "JetFighter III";
    if (has("JF2.EXE"))
        return "JetFighter II";
    if (has("JF.EXE"))
        return "JetFighter";
    return {};
}

std::vector<FoundGame> find_games(const fs::path &directory, int depth) {
    std::vector<FoundGame> found;
    int folders = 0;
    search(directory, depth, folders, found);
    std::ranges::sort(found, {}, [](const FoundGame &game) {
        return std::tuple(game.title.ends_with("Burn"), game.title, game.directory);
    });
    return found;
}

} // namespace jf2
