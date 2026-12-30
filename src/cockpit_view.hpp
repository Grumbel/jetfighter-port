// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "cockpit.hpp"
#include "gl_view.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace jf2 {

// Draws the model of the cockpit with OpenGL 3.3 core or OpenGL ES 2.0, over what is
// there and with a depth buffer of its own.
class CockpitView {
  public:
    CockpitView(GlLoader loader, bool gles);
    ~CockpitView();
    CockpitView(const CockpitView &) = delete;
    CockpitView &operator=(const CockpitView &) = delete;

    static constexpr int columns = 320, rows = 200;
    // The game's picture, from which the instruments take their places, in XRGB8888.
    void picture(std::span<const std::uint32_t> pixels);

    struct Look {
        cockpit::Panel panel = cockpit::Panel::round;
        double roll = 0, pitch = 0, throttle = 0; // as cockpit::stick_place() has them
        bool seat = false;                        // it can hide what is behind the pilot
        std::array<float, 3> ambient{1, 1, 1};    // light from all around
        Vec3 sun;                                 // towards it, as long as it is strong
    };
    // From a place in the seat's space, which the matrix takes to clip space.
    void draw(int x, int y, int width, int height, const Mat4 &view_projection, const Vec3 &eye,
              const Look &look);

  private:
    struct Gl;
    std::unique_ptr<Gl> gl_;
};

} // namespace jf2
