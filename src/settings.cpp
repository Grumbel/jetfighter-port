// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settings.hpp"
#include <fstream>
#include <stdexcept>
#include <string>

namespace jf2 {

void Settings::load(const std::filesystem::path &path) {
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line == "new_view=0" || line == "new_view=1")
            new_view = line.back() == '1';
        else
            controls.read(line);
    }
}

void Settings::save(const std::filesystem::path &path) const {
    std::error_code error; // shows when writing
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream out(path);
    out << "new_view=" << new_view << '\n' << controls.write();
    if (!out.flush())
        throw std::runtime_error("cannot write " + path.string());
}

} // namespace jf2
