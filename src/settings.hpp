// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "cockpit.hpp"
#include "controls.hpp"
#include <filesystem>

namespace jf2 {

// What the menu of the port changes and keeps for the next start.
struct Settings {
    bool new_view = true; // draw the 3D view with OpenGL, and not show the original's
    cockpit::Use cockpit = cockpit::Use::headset;
    // Of the head in that cockpit: 0 none, 1 normal, 2 strong. On a headset half as strong,
    // and off at first, where it can make sick.
    int g_forces = 1, vr_g_forces = 0;
    // Of the window with that cockpit, in degrees across a shape of 16:9.
    static constexpr int least_fov = 60, most_fov = 120;
    int fov = 90;
    Controls controls;

    // As lines of "key=value". What a file does not have, or has wrong, stays as it is.
    void load(const std::filesystem::path &path);
    void save(const std::filesystem::path &path) const; // throws a runtime_error
};

} // namespace jf2
