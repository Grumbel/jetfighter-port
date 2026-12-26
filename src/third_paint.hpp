// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "textured_view.hpp"
#include "third_data.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace jf2::third {

using Rgb = std::array<std::uint8_t, 3>;
using Palette = std::array<Rgb, 256>;

// All that JetFighter III draws the world with, from its CD.
class Assets {
  public:
    // directory has the simulator, SIMDATA and the terrain.
    explicit Assets(const std::filesystem::path &directory);

    Models models;
    std::vector<Texture> land, things; // of terrain and of models
    std::vector<std::uint8_t> land_ids;
    Palette palette{};

    // The model of a type of object on the terrain, or null.
    const Model *object(int type, int variant) const;
    // A quarter of the terrain, see tile_path. Null where there is none, which is
    // the open sea. The last ones are kept.
    std::shared_ptr<const Tile> tile(int x, int z, bool fine);

    // For TexturedList::Batch::texture.
    static constexpr std::uint32_t land_texture = 0x10000, thing_texture = 0x20000,
                                   glow_texture = 0x40000, live_texture = 0x80000;
    TextureImage image(std::uint32_t texture, const Palette &palette) const;
    static TextureImage image(const Texture &texture, std::uint32_t number, const Palette &palette);

  private:
    std::filesystem::path directory_;
    struct Kept {
        int x, z;
        bool fine;
        std::shared_ptr<const Tile> tile;
    };
    std::vector<Kept> kept_;
};

// What there is where the CD has no terrain.
Tile open_sea();

// A file below a directory, by names in any case. Empty if there is none.
std::filesystem::path find_below(const std::filesystem::path &directory, std::string_view path);

// Where something stands. Its axes are the rows of the original's matrices.
struct Placement {
    Vec3 position; // from the eye, with the axes of the world
    Vec3 right{1, 0, 0}, up{0, 1, 0}, forward{0, 0, 1};
    Vec3 out(const Vec3 &v) const {
        return Vec3{dot(v, right), dot(v, up), dot(v, forward)} + position;
    }
    Vec3 turned(const Vec3 &v) const { return {dot(v, right), dot(v, up), dot(v, forward)}; }
};
// By a heading in units of a full_circle, clockwise from north.
Placement upright(const Vec3 &position, double heading);

// Puts decoded triangles into lists, in the light and color they have there.
class Painter {
  public:
    explicit Painter(const Palette &palette);
    Palette palette;
    // What a picture keeps of its brightness at the end of the shade table.
    double dark_picture = 0.5;
    Rgb reflection{216, 222, 230}; // of the sky in glass
    Vec3 sunlight{0, -0.98, 0.17}; // the direction it travels in
    double flame = 0;              // of the engines, 0 to 1

    void mesh(const Mesh &mesh, const Placement &where, std::uint32_t textures,
              TexturedList &list) const;
    // The other sides of closed surfaces in one color, for an eye inside of them.
    static void lining(const Mesh &mesh, const Placement &where, const Rgb &color,
                       TexturedList &list);
    // What the mesh keeps the sunlight from, on a plane through ground.
    void shadow(const Mesh &mesh, const Placement &where, const Vec3 &ground, const Vec3 &normal,
                TexturedList &list) const;
    // A tile of terrain, whose x is stretched by the cosine of the latitude.
    void land(const Tile &tile, const Vec3 &position, double stretch, TexturedList &list) const;

  private:
    std::array<std::uint8_t, 4> color(const Triangle &t, double light) const;
};

} // namespace jf2::third
