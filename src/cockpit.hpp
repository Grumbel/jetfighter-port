// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "gl_view.hpp"
#include "model_draw.hpp"
#include <cstdint>
#include <vector>

// A model of the cockpit of the first two games, which only have a picture of its
// instrument panel. One serves both games and all aircraft. Its instruments show the
// places of that picture, so they are always what the game has just drawn. Everything
// is in the seat's space, see vr_math.hpp.
namespace jf2::cockpit {

// How the game arranges the instruments: as in the F-14, F-16 and F-18, around a high
// display in the middle, or as in the F-22 and F-23, with three displays side by side.
enum class Panel { round, flat };

struct Vertex {
    float x, y, z, normal_x, normal_y, normal_z;
    std::uint8_t r, g, b, a; // a 0: shines by itself, with the colors of the picture
    // Of the game's picture. With a 255 they are for the grain of the panel's sheet.
    // Elsewhere both are negative, and a row of -2 is for something glossy.
    float column, row;
};
// Where to use it in place of the picture.
enum class Use { never, headset, always };

using Mesh = std::vector<Vertex>; // triangles

Mesh hull(); // all that is fixed but for the next two
Mesh instruments(Panel panel);
Mesh seat();
Mesh stick();
Mesh throttle();
Mesh glass(); // of the head-up display

// Where the moving parts go. Left and forward are positive, from -1 to 1. The throttle is
// open by a part from 0 to 1.
Mat4 stick_place(double roll, double pitch);
Mat4 throttle_place(double part);

// Where a place of the game's picture is on the panel. From the seat it is seen in the
// same direction as in the original. Out of the panel by some metres.
Vec3 on_panel(double column, double row, double out = 0);

} // namespace jf2::cockpit
