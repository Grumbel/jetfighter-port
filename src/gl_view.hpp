// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "model_draw.hpp"
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace jf2 {

using GlProc = void (*)();
using GlLoader = GlProc (*)(const char *name);

struct HazeBand {
    double tangent, amount; // from this elevation up to the next, 0 to 1
};

using Mat4 = std::array<float, 16>; // column-major, as OpenGL takes it

// World to eye for an eye at a point, looking along forward. World and eye
// space are both right-handed; the eye looks along its negative z.
Mat4 look_along(const Vec3 &eye, const Vec3 &forward, const Vec3 &up);
// A frustum from the tangents of its four half angles, signed (left and down
// negative) as OpenXR gives them. The far plane is at infinity.
Mat4 projection(double left, double right, double down, double up, double near_plane);
Mat4 multiply(const Mat4 &a, const Mat4 &b);

// Draws display lists with OpenGL 3.3 core or OpenGL ES 2.0, whichever
// context is current. It knows nothing of windows, cameras or the game's
// memory, so one list can be drawn to several targets, one per eye.
class GlView {
  public:
    GlView(GlLoader loader, bool gles);
    ~GlView();
    GlView(const GlView &) = delete;
    GlView &operator=(const GlView &) = delete;

    void palette(const std::array<std::array<std::uint8_t, 3>, 256> &colors) { palette_ = colors; }
    void clear(int x, int y, int width, int height, std::array<float, 3> color);

    // The color of the horizon, and how far things with Primitive::hazy have
    // turned into it by the tangent of their elevation, lowest first. At most 16.
    void haze(std::array<std::uint8_t, 3> color, std::span<const HazeBand> bands);

    struct Options {
        bool wireframe = false;
        // False: painter's order, exactly as the game draws. True: a depth
        // test, with later primitives of a model slightly nearer.
        bool depth_test = false;
        float line_width = 1, point_scale = 1; // pixels per original pixel
    };
    // With the eye of the original's picture, polygons that it sees edge-on become
    // lines, which is how the game draws them. OpenGL would leave them out.
    void upload(const DrawList &list, bool wireframe, const Vec3 *eye = nullptr);
    // Draws what was uploaded into a rectangle of the current framebuffer.
    void draw(int x, int y, int width, int height, const Mat4 &view_projection,
              const Options &options);

    // A picture over what was drawn, in XRGB8888. Where hole is not 0, what
    // is below stays visible. The picture's corners are at -1 and 1 on the x and
    // y axes; place takes them to clip space.
    void draw_picture(int x, int y, int width, int height, std::span<const std::uint32_t> pixels,
                      std::span<const std::uint8_t> hole, int columns, int rows,
                      const Mat4 &place = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});

    // Takes a picture for draw_overlay(), ARGB with premultiplied alpha. It keeps some.
    static constexpr std::size_t overlays = 4;
    void upload_overlay(std::span<const std::uint32_t> pixels, int columns, int rows,
                        std::size_t which = 0);
    // Draws it over what is there, without steps. The picture is so many times smaller
    // than the place it is drawn to and in its middle; around it, its edges go on.
    void draw_overlay(int x, int y, int width, int height, float across, float down,
                      const Mat4 &place = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                      std::size_t which = 0);

    // The rectangle's pixels, top row first.
    std::vector<std::uint32_t> read_pixels(int width, int height);

  private:
    struct Gl;
    struct Vertex {
        float x, y, z, size;
        std::uint8_t r, g, b, a;
        float order;
    };
    struct Batch {
        unsigned mode;
        int first, count;
    };
    void draw_corners();
    void add(unsigned mode, std::span<const Vertex> vertices);
    unsigned link(const char *vertex, const char *fragment,
                  std::span<const char *const> attributes);
    Gl *gl_;
    bool gles_;
    unsigned program_ = 0, buffer_ = 0, array_ = 0;
    unsigned picture_program_ = 0, texture_ = 0, corners_ = 0;
    unsigned overlay_program_ = 0;
    std::array<unsigned, overlays> overlay_{};
    std::vector<std::uint8_t> texels_;
    int u_matrix_ = -1, u_point_ = -1, u_bias_ = -1, u_haze_ = -1, u_haze_color_ = -1;
    int u_place_ = -1, u_overlay_place_ = -1, u_overlay_extent_ = -1;
    std::array<float, 32> haze_{};
    std::array<float, 3> haze_color_{};
    std::array<std::array<std::uint8_t, 3>, 256> palette_{};
    std::vector<Vertex> vertices_;
    std::vector<Batch> batches_;
};

} // namespace jf2
