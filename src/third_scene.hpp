// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "scene_capture.hpp"
#include "third_paint.hpp"
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace jf2 {
class Machine;
}

namespace jf2::third {

// What is around the eye in one of the simulator's pictures.
struct Picture {
    TexturedList list;
    Air air;
    Palette palette;
    std::shared_ptr<const Assets> assets; // for the textures
    // Those that the simulator changes: it draws the instruments into the texture
    // of the cockpit.
    std::map<std::uint32_t, TextureImage> live;
    // Pixels of the original's picture that belong to the world have this color,
    // which nothing else uses.
    static constexpr std::uint8_t world_color = 0x0b;
};

// SceneCapture for JetFighter III: builds a scene from the memory of the
// running simulator each time it draws, and takes its own view of the world out of
// the picture.
class Capture {
  public:
    // cd has the files of the CD.
    Capture(Machine &machine, const std::filesystem::path &cd);
    ~Capture();
    Capture(const Capture &) = delete;
    Capture &operator=(const Capture &) = delete;

    void update(); // between runs of the machine
    const Scene *shown() const;
    std::vector<std::string> take_problems();

    // For a headset: the own aircraft around the seat.
    bool head_turns = false;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2::third
