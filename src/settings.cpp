// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settings.hpp"
#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace jf2 {

void Settings::load(const std::filesystem::path &path) {
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line == "new_view=0" || line == "new_view=1")
            new_view = line.back() == '1';
        else if (line == "cockpit=0" || line == "cockpit=1" || line == "cockpit=2")
            cockpit = cockpit::Use(line.back() - '0');
        else if (line == "g_forces=0" || line == "g_forces=1" || line == "g_forces=2")
            g_forces = line.back() - '0';
        else if (line == "vr_g_forces=0" || line == "vr_g_forces=1" || line == "vr_g_forces=2")
            vr_g_forces = line.back() - '0';
        else if (line.starts_with("fov=")) {
            int degrees = 0;
            const char *end = line.data() + line.size();
            const auto [rest, error] = std::from_chars(line.data() + 4, end, degrees);
            if (error == std::errc{} && rest == end && degrees >= least_fov && degrees <= most_fov)
                fov = degrees;
        } else
            controls.read(line);
    }
}

void Settings::save(const std::filesystem::path &path) const {
    std::error_code error; // shows when writing
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream out(path);
    out << "new_view=" << new_view << "\ncockpit=" << int(cockpit) << "\ng_forces=" << g_forces
        << "\nvr_g_forces=" << vr_g_forces << "\nfov=" << fov << '\n'
        << controls.write();
    if (!out.flush())
        throw std::runtime_error("cannot write " + path.string());
}

} // namespace jf2
