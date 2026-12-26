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

// Draws textured lists with OpenGL 3.3 core. Like GlView, it can draw one list
// to several targets.
class TexturedView {
  public:
    explicit TexturedView(GlLoader loader);
    ~TexturedView();
    TexturedView(const TexturedView &) = delete;
    TexturedView &operator=(const TexturedView &) = delete;

    // Where textures come from when they are first used.
    using Source = std::function<TextureImage(std::uint32_t texture)>;
    void textures(Source source);                                   // forgets the old ones
    void replace(std::uint32_t texture, const TextureImage &image); // one that changes
    // pieces have places of their own. One that was here before is not sent again.
    using Pieces = std::vector<std::shared_ptr<const TexturedList>>;
    void upload(const TexturedList &list, const Pieces &pieces = {});
    struct Options {
        bool wireframe = false;
        bool smooth = true; // textures; otherwise their pixels are to be seen
    };
    void draw(int x, int y, int width, int height, const Mat4 &projection, const Mat4 &view,
              const Air &air, const Options &options, std::span<const Mat4> places = {});

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2
