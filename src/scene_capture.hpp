// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "model_draw.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace jf2 {

class Machine;

// What the simulator drew into one picture, before projection. The eye is at
// the origin and the axes are those of the world, so the list can be drawn
// for another field of view, a turned head or two eyes.
struct Scene {
    bool valid = false; // false: a map, a menu or a briefing, no 3D view
    DrawList list;
    Vec3 right_to_left{1, 0, 0}, up{0, 1, 0}, forward{0, 0, 1};
    // Tangents of half the picture's 320x176 pixels; zooming shrinks them.
    double tan_side = 128.0 / 168, tan_up = 128.0 / 252;
    double height = 0;      // of the eye above the ground, in units
    std::uint16_t page = 0; // the display start address it was drawn for
    std::uint64_t number = 0;
    // What the original made of the same objects, with its precision, if
    // SceneCapture::record_original is set.
    DrawList original;
    struct Part {                    // one object, or one polygon of terrain
        unsigned base, list, header; // offsets in the data segment, 0: terrain, 1: specks
        Vec3 position;
        std::size_t first, original_first; // primitives in the two lists
    };
    std::vector<Part> parts;
    struct {
        unsigned objects = 0, terrain = 0, other = 0;
        double camera_error = 0; // between the precise and the used matrix
    } stats;
};

// Watches the original renderer at work in v1.05wp and rebuilds each picture
// from the same objects in the same order.
class SceneCapture {
  public:
    explicit SceneCapture(Machine &machine);
    ~SceneCapture();
    SceneCapture(const SceneCapture &) = delete;
    SceneCapture &operator=(const SceneCapture &) = delete;

    // To be called between runs of the machine: follows the simulator as it
    // starts and ends.
    void update();
    // The scene that belongs to the page on display, or null.
    const Scene *shown() const;
    // Data the decoder could not follow, since the last call.
    std::vector<std::string> take_problems();

    bool record_original = false;
    // Minutes of the day at which flights begin, instead of the game's choice.
    std::optional<int> flight_time;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2
