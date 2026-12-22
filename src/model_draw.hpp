// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "model_data.hpp"
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <vector>

namespace jf2 {

// World space is right-handed: x to the left of a viewer who looks along z,
// y up. One unit is one step of a map position.
struct Vec3 {
    double x = 0, y = 0, z = 0;
    Vec3 operator+(const Vec3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
};
inline double dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3 &a, const Vec3 &b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length(const Vec3 &a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(const Vec3 &a) {
    const double l = length(a);
    return l > 0 ? a * (1 / l) : a;
}

// The original draws its dots 1x1, 2x1 or 2x2 pixels large in a 320x176 view.
// As the side of a square of the same area:
inline constexpr double small_dot = 1, medium_dot = std::numbers::sqrt2, large_dot = 2;

struct Primitive {
    enum Kind : std::uint8_t { polygon, line, point, disc } kind = polygon;
    std::uint8_t color = 0;  // palette index
    std::uint16_t count = 0; // vertices, from first on
    std::uint32_t first = 0;
    float size = 1;    // point: side in pixels of a 320x176 view; disc: radius in units
    bool hazy = false; // fades into the horizon, see GlView::haze
};

// Back to front: the format has no depth, each model sorts itself for the
// eye position it is decoded for.
struct DrawList {
    std::vector<Vec3> vertices;
    std::vector<Primitive> primitives;
    void clear() {
        vertices.clear();
        primitives.clear();
    }
};

// What a model's drawing program asks about the outside world.
struct ModelView {
    Vec3 eye; // relative to the model's origin
    // What to compare with the thresholds of levels and distance bands.
    // Negative: as in an unzoomed view, an eighth of the eye's distance for
    // solid objects and a sixteenth for those on the ground.
    double detail_distance = -1;
    Vec3 sunlight{0.5, -0.7, 0.5}; // the direction it travels in
    // The direction in which buildings throw their shadows, down; zero: none.
    Vec3 shadow{0, 0, 0};
    // An aircraft's own shadow: the light that throws it, the world's up, and
    // how high the origin is above the ground. Negative: no shadow.
    Vec3 aircraft_shadow{0, -1, 0}, up{0, 1, 0};
    double altitude = -1;
    std::uint16_t brightness = 0xffff; // of the sky, 0: night
    bool night = false;                // runway lights
    // Which windows of a building are lit in the dark, GameModels::window_lights, and
    // the building's position on the map, which varies them.
    std::span<const std::uint8_t> window_lights;
    unsigned place_x = 0, place_z = 0;
    unsigned gear = 0;  // 0 .. 6, position of gear and flaps
    unsigned frame = 0; // animation counter, 18.2 per second
    int age = -1;       // of an explosion, up to 128; negative: take frame
    // Moving parts of aircraft, in degrees.
    double gear_angle = 0, sweep_angle = 0, hook_angle = 0;
    bool canopy_closed = true, engine_out = false, outside = false;
};

struct DecodeResult {
    int lod = -1;                      // the level that was drawn
    std::vector<std::string> problems; // data the decoder could not follow
};

int select_lod(const Model &model, double detail_distance); // -1: too far away
double detail_distance(const Model &model, const ModelView &view);
std::string lod_info(const Segment &segment, const Model &model, unsigned lod);

// Appends the model to list, moved by position. lod -1 selects by distance;
// a forced level also makes its distance bands act as if just in range.
DecodeResult decode_model(const Segment &segment, const Model &model, const ModelView &view,
                          int lod, const Vec3 &position, DrawList &list);

} // namespace jf2
