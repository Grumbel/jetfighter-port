// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <filesystem>
#include <string>

namespace jf2::third {

struct ViewerOptions {
    std::filesystem::path directory; // with the files of the CD
    std::string model, tile, obj, screenshot;
    int level = 0, width = 960, height = 720;
    double yaw = 35, pitch = 20, distance = 0;
    unsigned pose = 0;
    bool wireframe = false, stereo = false, list = false, check = false;
};
int view(const ViewerOptions &options);

} // namespace jf2::third
