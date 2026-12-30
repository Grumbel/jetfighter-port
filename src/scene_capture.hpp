// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "gl_view.hpp"
#include "model_draw.hpp"
#include "pilot_motion.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace jf2 {

class Machine;
namespace third {
struct Picture;
}

// What there is around the eye in one of the simulator's pictures, before
// projection. The eye is at the origin and the axes are those of the world. It
// holds what lies in all directions, so the list can be drawn for another field
// of view, a turned head or two eyes.
struct Scene {
    bool valid = false; // false: a map, a menu or a briefing, no 3D view
    // Of JetFighter III, which has this in place of list and haze.
    std::shared_ptr<const third::Picture> third;
    DrawList list;
    Vec3 right_to_left{1, 0, 0}, up{0, 1, 0}, forward{0, 0, 1};
    // Tangents of half the picture's 320 pixels and rows; zooming shrinks them.
    double tan_side = 128.0 / 168, tan_up = 128.0 / 252;
    int rows = 176; // of the original's picture, 180 in JetFighter I
    // Of the ground, towards palette color 6F. The original has it in bands of
    // color below the horizon; terrain on top of them, such as water, has none.
    std::vector<HazeBand> haze;
    // Where the instrument panel is in the original's picture: from panel_top on
    // the first and last column of each row, all of them in the rows after that.
    // Everything else over the world belongs to the head-up display, of which
    // Vga::Layer::glass_frame marks the frame.
    static constexpr int panel_top = 0x77;
    std::array<std::array<int, 2>, 61> panel{};
    bool in_seat = false;   // looking ahead from the pilot's seat
    // From the pilot's seat, wherever the pilot looks: what the model of the cockpit needs
    // to know, see cockpit.hpp.
    struct {
        bool seen = false;
        Vec3 right_to_left{1, 0, 0}, up{0, 1, 0}, forward{0, 0, 1}; // of the aircraft
        int panned = 0;    // columns by which panel and display are too far right
        bool flat = false; // the panel of the F-22 and F-23
        double throttle = 0, roll = 0, pitch = 0; // left and nose down: up to 1
        FlightState flight;
    } cockpit;
    std::optional<Vec3> light; // towards the sun or the moon
    double height = 0;         // of the eye above the ground, in units
    std::uint16_t page = 0; // the display start address it was drawn for
    std::uint64_t number = 0;
    // What the original made of the same objects, with its precision, if
    // SceneCapture::record_original is set.
    DrawList original;
    struct Part {                    // one object, or one polygon of terrain
        unsigned base, list, header; // offsets in the data segment, 0: terrain, 1: specks
        Vec3 position;
        std::size_t first, end; // primitives in the list
        // Those in original. The same twice: the original left it out.
        std::size_t original_first = 0, original_end = 0;
        double distance = 0;  // as the original took it
        bool covered = false; // terrain replaced by finer tiles, nothing in the list
    };
    std::vector<Part> parts;
    // What the original drew without a counterpart above.
    std::vector<Part> unknown;
    struct {
        unsigned objects = 0, terrain = 0, other = 0;
        double camera_error = 0; // between the precise and the used matrix
    } stats;
};

// Builds a scene for each picture of v1.05wp or JetFighter I from the state of the simulator,
// see WorldState. Watches the original renderer at work for the moment to do
// so, for the camera, and for smoke, tracers and the like.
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
    // For a headset: the own aircraft around the seat, see WorldState, and sun and
    // moon round from every side.
    bool head_turns = false;
    // Minutes of the day at which flights begin, instead of the game's choice.
    std::optional<int> flight_time;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2
