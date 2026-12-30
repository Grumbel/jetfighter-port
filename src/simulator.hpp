// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <array>
#include <cstdint>

namespace jf2 {

enum class Game : std::uint8_t {
    jetfighter2, // v1.05wp
    jetfighter1, // The Adventure, with its EGA program EDATA.EXE
};

// Where a flight program keeps what the port looks at. JetFighter II's grew
// out of JetFighter I's, so most tables, variables and routines are in both,
// at other addresses. docs/model_format.md describes them by the addresses of
// JetFighter II, docs/jetfighter1.md what is different in JetFighter I.
struct Simulator {
    Game game;

    // Segments, as if DOS loaded the program at the lowest place. They keep
    // their distances wherever it does.
    int vars, renderer, frame_code, math, sky_code, view, data, raster, terrain, stack;

    // Tells the build: bytes at an offset in the renderer.
    unsigned signature_at;
    std::array<std::uint8_t, 4> signature;

    // ---- code to watch, see SceneCapture ----
    struct {
        unsigned view_angles, glass_frame, glass_frame_end; // in math
        // in frame_code
        unsigned begin, sky, sky_end, stars, stars_end, ground_end; // stars 0: within sky
        std::array<unsigned, 3> ends;
        // A corner of a piece of smoke, chaff or fire, and the piece. 0: they are drawn
        // like everything else.
        unsigned burst_corner, burst;
        // in renderer
        unsigned terrain_end, solids, terrain, solid, flat, specks;
        unsigned speck_polygon, speck_small, speck_medium;
        std::array<unsigned, 4> object_ends;
        unsigned polygon;
        std::array<unsigned, 2> lines;
        unsigned scaled_point, large_point, medium_point, small_point, disc, dot;
    } code;

    // The variables from 7E to E4 of JetFighter II, with the eye and the color,
    // lie together in both games. The renderer copies them to its data, view and
    // terrain segments, to the same offsets.
    int low_shift;
    unsigned low(unsigned offset) const { return unsigned(int(offset) + low_shift); }

    // ---- in vars ----
    unsigned aircraft_records, small_records;
    unsigned ground_steps, sweep, briefed, menu_shown, hook, turned, sines, panned, time;
    unsigned throttle;     // in percent, a byte
    unsigned cockpit_kind; // 2: with another panel. 0: there is only one
    unsigned step_shift;   // a byte: the lower, the smaller the steps of a turn
    unsigned turn_load;    // what a turn adds to the load

    // ---- in data ----
    unsigned base;   // of the model being drawn
    unsigned groups; // of types
    // Levels of an aircraft by the time since it was hit: never, once it is
    // gone, and in three steps between.
    std::array<unsigned, 5> hit_levels;
    // The same of one with a gear to be seen, and the one with the gear down.
    std::array<unsigned, 6> geared_hit_levels;
    unsigned header_mask; // for the offset in the first word of a level

    // ---- in view ----
    unsigned speck_count, speck_close, speck_reach, speck_shapes;
    unsigned simple_tile, sky_visible, stars;

    // ---- in stack ----
    unsigned night_sky; // 0: stars are out
    unsigned animation; // a counter, 0: there is none

    // ---- the picture ----
    int rows; // of the 3D view, from the top of the picture
    unsigned video_mode;
    // In raster: the display start address it is drawn for, and the first and last
    // column of the panel in each row from Scene::panel_top on.
    unsigned page, panel, panel_rows;
    int color_shift; // in raster, -1: none

    static const Simulator &of(Game game);
};

} // namespace jf2
