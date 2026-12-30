// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "gl_view.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace jf2 {

struct TexturedVertex {
    float x, y, z;
    float u, v; // in pixels of the texture; of a point: u is its radius in units
    std::uint8_t r, g, b, a;
};

// What a view of JetFighter III is made of, in no particular order: a depth
// buffer sorts it. As in DrawList, x is to the left of a viewer who looks along z.
struct TexturedList {
    enum Layer : std::uint8_t {
        beyond, // behind everything else, without haze; mixes by its alpha
        solid,
        holes,  // open where the texture is
        decal,  // wins against what lies in the same plane, and may be open
        shadow, // mixes by its alpha, but only once with each pixel
        cloud,  // mixes by its alpha, without haze
        glow,   // mixes with what is behind by its alpha
    };
    struct Batch {
        Layer layer = solid;
        std::uint32_t texture = 0; // 0: none
        auto operator<=>(const Batch &) const = default;
    };
    // Triangles that go clockwise around for those who see them.
    std::map<Batch, std::vector<TexturedVertex>> triangles;
    std::vector<TexturedVertex> lines, points;
    void clear() {
        for (auto &[batch, vertices] : triangles)
            vertices.clear();
        lines.clear();
        points.clear();
    }
};

struct TextureImage {
    int size = 0;                     // a power of two
    std::vector<std::uint8_t> pixels; // red, green, blue, alpha
    bool repeats = true;
};

// The air: how much of a thing's color has turned into that of the horizon, by
// its distance; and the sky.
struct Air {
    static constexpr int steps = 64;
    std::array<float, steps> amount{};
    double distance = 1e9; // of the last step
    using Color = std::array<float, 3>;
    Color haze{}, ground{};      // of far things, and below where there is none
    std::array<Color, 10> sky{}; // evenly from the horizon up
    // Tangent of the elevation where the last color of the sky begins.
    double sky_tangent = 0.3;
    bool visible_sky = false;
    // What glare does to all colors: how much is left of them, and what is added.
    std::array<float, 3> kept{1, 1, 1}, added{};
};

// Native 2D overlay drawn over a view of JetFighter III (HUD, lens flare,
// target markers, and in-flight status text), in coordinates of the original's
// video mode (width x height).
struct Overlay {
    struct Polygon {
        std::vector<std::array<float, 2>> corners;
        std::array<std::uint8_t, 4> color{};
    };
    struct Rect {
        float x = 0, y = 0, w = 1, h = 1;
        std::array<std::uint8_t, 4> color{};
    };
    struct Line {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        std::array<std::uint8_t, 4> color{};
        float weight = 1.0f;
    };
    int width = 320, height = 200;
    std::vector<Polygon> polygons; // blended first (e.g. lens flare)
    std::vector<Polygon> shapes;   // filled HUD vector polygons (triangles, chevrons)
    std::vector<Rect> rects;       // opaque backgrounds and fallback glyphs
    std::vector<Line> lines;       // crisp anti-aliased vector strokes
    void clear() {
        polygons.clear();
        shapes.clear();
        rects.clear();
        lines.clear();
    }
    bool empty() const {
        return polygons.empty() && shapes.empty() && rects.empty() && lines.empty();
    }
};

// Draws textured lists with OpenGL 3.3 core. Like GlView, it can draw one list
// to several targets.
class TexturedView {
  public:
    TexturedView(GlLoader loader, bool gles); // OpenGL 3.3 or OpenGL ES 3.0
    ~TexturedView();
    TexturedView(const TexturedView &) = delete;
    TexturedView &operator=(const TexturedView &) = delete;

    // Where textures come from when they are first used.
    using Source = std::function<TextureImage(std::uint32_t texture)>;
    void textures(Source source);                                   // forgets the old ones
    void replace(std::uint32_t texture, const TextureImage &image); // one that changes
    // Composites a base texture with a native vector/text overlay into a
    // supersampled (scale x) mipmapped OpenGL texture (e.g. for cockpit MFDs).
    void composite(std::uint32_t texture, const TextureImage &base, const Overlay &overlay,
                   int scale = 4);
    // pieces have places of their own. One that was here before is not sent again.
    using Pieces = std::vector<std::shared_ptr<const TexturedList>>;
    void upload(const TexturedList &list, const Pieces &pieces = {});
    struct Options {
        bool wireframe = false;
        bool smooth = true; // textures; otherwise their pixels are to be seen
    };
    void draw(int x, int y, int width, int height, const Mat4 &projection, const Mat4 &view,
              const Air &air, const Options &options, std::span<const Mat4> places = {});
    // Draws a 2D overlay mapped onto the unit quad (-1..1, -1..1) transformed by place.
    // Pass flares_only=true to draw translucent polygons under other overlays, or false
    // to draw the crisp HUD/text rects and lines.
    void draw_overlay(int x, int y, int width, int height, const Overlay &overlay,
                      bool flares, bool hud,
                      const Mat4 &place = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                      float min_half_px = 0.0f);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2
