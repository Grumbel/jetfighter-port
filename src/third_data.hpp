// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "drive.hpp"
#include "model_draw.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

// The files of JetFighter III, see docs/jetfighter3_formats.md. Its world has x to
// the east, y up and z to the north, so it is left-handed; everything here keeps
// that. TexturedView mirrors it.
namespace jf2::third {

// Of the world and of all distances.
inline constexpr double metres_per_unit = 0.3429; // 9/8 feet
inline constexpr int full_circle = 0x7080;        // in the units of angles

struct Texture {
    int size = 0; // of both sides, a power of two; 0: there is none
    std::vector<std::uint8_t> pixels;
};
// By their number in models and terrain, which starts at 1: [0] is always empty.
std::vector<Texture> read_textures(std::span<const std::uint8_t> file);

// ---- models ----

struct Corner {
    float x = 0, y = 0, z = 0;    // in units
    float nx = 0, ny = 0, nz = 0; // away from the surface
    float u = 0, v = 0;           // in pixels of the texture
};

// A triangle, whose corners go clockwise around for one who sees it. A polygon
// that can be seen from both sides comes twice.
struct Triangle {
    enum Kind : std::uint8_t {
        flat,     // of one color
        textured, // with a picture
        glow,     // a picture that brightens what is behind, texels 0 to 4
        glass,    // brightens what is behind where the sun is reflected
    } kind = flat;
    enum Light : std::uint8_t {
        none,
        one,    // for all of it, by the normal of the polygon
        smooth, // by the normals of the corners, with highlights
        flame,  // the first corner is lit, the others are dark
    } light = none;
    bool holes = false; // texels 0 are open
    bool decal = false; // painted onto what lies in the same plane
    std::uint8_t color = 0;
    // Out of the light and in it. Of a flat one these are colors, with a scale of
    // the palette between them, which are used instead of color. Of a picture they
    // are columns of the shade table: 0 bright, 255 dark.
    std::uint8_t dark = 0, lit = 0;
    std::uint16_t texture = 0;
    std::array<Corner, 3> corners;
};

struct Lamp { // a light or a dot
    Vec3 position;
    double radius = 0; // units, 0: one pixel
    std::uint8_t color = 0;
};
struct Line {
    Vec3 from, to;
    std::uint8_t color = 0;
};

struct Mesh {
    std::vector<Triangle> triangles;
    std::vector<Line> lines;
    std::vector<Lamp> lamps;
    double radius = 0;        // around the origin
    std::size_t repeated = 0; // corners that follow themselves, few in a sound file
};

// How a model's moving parts stand. Moving objects have their own state,
// fixed ones share one.
struct Pose {
    // Which of several versions of a part is drawn.
    std::function<unsigned(unsigned index)> choice;
    // Angles in units of a full_circle, or distances. Negative angles hide a part.
    std::function<int(unsigned index)> position;
    // Seen from the seat, without what would be in the way there.
    bool inside = false;
    bool nose = false; // but with the nose of the aircraft
};

struct ModelLevel {
    std::uint32_t distance = 0; // up to which it is used, see Models::level_for
    std::uint32_t list = 0, vertices = 0, originals = 0, movements = 0;
};

struct Model {
    std::uint32_t base = 0; // in the file; 0: there is none
    std::string name, long_name;
    unsigned id = 0;     // as in the header
    bool wide = false;   // in a newer format, see Models::Models
    bool moving = false; // has a direction of its own
    unsigned scale = 0;  // vertices are in 1/2^scale units
    unsigned size = 0;
    std::vector<ModelLevel> levels; // nearest first
    ModelLevel seat;                // what is left of it in a view ahead without the cockpit
};

class Models {
  public:
    Models() = default;
    // The program has the names.
    Models(std::vector<std::uint8_t> file, std::span<const std::uint8_t> program);
    const std::vector<Model> &all() const { return models_; }
    static constexpr unsigned seat = ~0u; // in place of the number of a level
    Mesh decode(const Model &model, unsigned level, const Pose &pose,
                std::vector<std::string> *problems = nullptr) const;

  private:
    std::vector<std::uint8_t> file_;
    std::vector<Model> models_;
};

// ---- terrain ----

// What one file has, half a degree square. Heights and places are in units.
struct Tile {
    static constexpr double size = 0x28000; // of half a degree
    static constexpr int cells = 10;        // on a side
    struct Object {
        double x = 0, y = 0, z = 0; // from the south-west corner
        int type = 0, variant = 0;
        std::uint16_t heading = 0; // by full_circle
        bool general = false;      // type is in the simulator's table of objects
        struct Box {               // type 0x42 procedural building
            float half_x = 0, half_z = 0, height = 0;
            std::uint8_t style = 0; // index into JF3X.EXE's facade table (0..10)
        };
        std::optional<Box> box;
    };
    std::vector<Triangle> triangles; // texture numbers are those of JF3X12A.DAT
    std::vector<Object> objects;
};
// Builds the 4-wall + roof mesh (and corner roof lights) for a type 0x42 box.
Mesh build_box(const Tile::Object::Box &box);
// ids is JF3X01A.DAT. textures says how large each is; one that it lacks has 128
// pixels on a side.
Tile read_tile(std::span<const std::uint8_t> file, std::span<const std::uint8_t> ids,
               std::span<const Texture> textures);
// Full Burn has its terrain compressed, by implode() of PKWARE's library after "JF-3"
// and the size. Other files stay as they are.
std::vector<std::uint8_t> unpack_tile(std::vector<std::uint8_t> file);
// The name on the CD of the quarter with this south-west corner, in half degrees
// to the east of Greenwich, or of 360 degrees west, and from the south pole.
std::string tile_path(int x, int z, bool fine);

} // namespace jf2::third
