// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "third_paint.hpp"
#include "drive.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <numbers>
#include <stdexcept>

namespace jf2::third {
namespace {
std::vector<std::uint8_t> read_file(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> data(std::istreambuf_iterator<char>(in), {});
    if (!in)
        throw std::runtime_error("cannot read " + path.string());
    return data;
}
std::vector<std::uint8_t> need(const std::filesystem::path &directory, const char *name) {
    const auto path = find_below(directory, name);
    if (path.empty())
        throw std::runtime_error(std::string(name) + " is missing in " + directory.string());
    return read_file(path);
}
std::vector<std::uint8_t> simulator_in(const std::filesystem::path &directory) {
    // That of Full Burn has another name.
    return need(directory, find_file(directory, "JFFBX.DAT").empty() ? "JF3X.EXE" : "JFFBX.DAT");
}
constexpr std::size_t kept_tiles = 160;
constexpr std::uint8_t shadow_strength = 0x80;
} // namespace

std::filesystem::path find_below(const std::filesystem::path &directory, std::string_view path) {
    std::filesystem::path at = directory;
    while (!path.empty() && !at.empty()) {
        const std::size_t slash = path.find('/');
        at = find_file(at, path.substr(0, slash));
        path = slash == path.npos ? std::string_view{} : path.substr(slash + 1);
    }
    return at;
}

Assets::Assets(const std::filesystem::path &directory)
    : models(need(directory, "SIMDATA/JF3X06.DAT"), simulator_in(directory)),
      land(read_textures(need(directory, "SIMDATA/JF3X12A.DAT"))),
      things(read_textures(need(directory, "SIMDATA/JF3X13.DAT"))),
      land_ids(need(directory, "SIMDATA/JF3X01A.DAT")), directory_(directory) {
    const auto colors = need(directory, "SIMDATA/JF3X03.DAT");
    if (colors.size() < 768)
        throw std::runtime_error("SIMDATA/JF3X03.DAT is no palette");
    for (std::size_t i = 0; i < 768; ++i)
        palette[i / 3][i % 3] = std::uint8_t(colors[i] << 2 | colors[i] >> 4);
}

const Model *Assets::object(int type, int variant) const {
    // The versions of a type, such as a ruin, follow each other.
    const Model *last = nullptr;
    for (const Model &model : models.all())
        if (int(model.id) == type && model.base) {
            last = &model;
            if (variant-- <= 0)
                break;
        }
    return last;
}

Tile open_sea() {
    Tile tile;
    constexpr int squares = 10, size = 128;
    constexpr double step = Tile::size / squares;
    for (int z = 0; z < squares; ++z)
        for (int x = 0; x < squares; ++x) {
            const auto corner = [&](int dx, int dz) {
                Corner c;
                c.x = float((x + dx) * step);
                c.z = float((z + dz) * step);
                c.ny = 1;
                c.u = float(dx * size);
                c.v = float(dz * size);
                return c;
            };
            Triangle t;
            t.kind = Triangle::textured;
            t.texture = 1;
            t.corners = {corner(0, 0), corner(0, 1), corner(1, 1)};
            tile.triangles.push_back(t);
            t.corners = {corner(0, 0), corner(1, 1), corner(1, 0)};
            tile.triangles.push_back(t);
        }
    return tile;
}

std::shared_ptr<const Tile> Assets::tile(int x, int z, bool fine) {
    for (std::size_t i = 0; i < kept_.size(); ++i)
        if (kept_[i].x == x && kept_[i].z == z && kept_[i].fine == fine) {
            std::rotate(kept_.begin(), kept_.begin() + std::ptrdiff_t(i),
                        kept_.begin() + std::ptrdiff_t(i) + 1);
            return kept_.front().tile;
        }
    std::shared_ptr<const Tile> tile;
    if (const auto path = find_below(directory_, tile_path(x, z, fine)); !path.empty())
        tile = std::make_shared<Tile>(read_tile(unpack_tile(read_file(path)), land_ids, land));
    if (kept_.size() >= kept_tiles)
        kept_.pop_back();
    kept_.insert(kept_.begin(), {x, z, fine, tile});
    return tile;
}

TextureImage Assets::image(std::uint32_t number, const Palette &colors) const {
    const auto &set = number & land_texture ? land : things;
    const std::size_t index = number & 0xffff;
    return index < set.size() ? image(set[index], number, colors) : TextureImage{};
}

TextureImage Assets::image(const Texture &texture, std::uint32_t number, const Palette &colors) {
    TextureImage image;
    if (!texture.size)
        return image;
    image.size = texture.size;
    image.repeats = !(number & land_texture);
    image.pixels.reserve(texture.pixels.size() * 4);
    if (number & glow_texture) {
        for (const std::uint8_t pixel : texture.pixels)
            for (const int v : {66, 70, 70, pixel ? 50 : 0})
                image.pixels.push_back(std::uint8_t(v));
        return image;
    }
    // Holes take the average color, which smoothing mixes into their edges.
    std::array<std::uint64_t, 3> sum{};
    std::uint64_t filled = 1;
    for (const std::uint8_t pixel : texture.pixels)
        if (pixel) {
            ++filled;
            for (std::size_t k = 0; k < 3; ++k)
                sum[k] += colors[pixel][k];
        }
    for (const std::uint8_t pixel : texture.pixels) {
        for (std::size_t k = 0; k < 3; ++k)
            image.pixels.push_back(pixel ? colors[pixel][k] : std::uint8_t(sum[k] / filled));
        image.pixels.push_back(pixel ? 255 : 0);
    }
    return image;
}

Placement upright(const Vec3 &position, double heading) {
    const double angle = heading * 2 * std::numbers::pi / full_circle;
    Placement p;
    p.position = position;
    p.right = {std::cos(angle), 0, std::sin(angle)};
    p.forward = {-std::sin(angle), 0, std::cos(angle)};
    return p;
}

Painter::Painter(const Palette &colors) : palette(colors) {}

std::array<std::uint8_t, 4> Painter::color(const Triangle &t, double light) const {
    light = std::clamp(light, 0.0, 1.0);
    const double shade = t.dark + (int(t.lit) - int(t.dark)) * light;
    const auto plain = [&](unsigned index) { return palette[std::min(index, 255u)]; };
    switch (t.kind) {
    case Triangle::glow:
        return {255, 255, 255, 255};
    case Triangle::glass: {
        // The original looks up a table of haze, which starts with a quarter
        // of nothing.
        const double amount = std::clamp((shade * 0.625 - 48) / 110, 0.08, 0.9);
        return {reflection[0], reflection[1], reflection[2], std::uint8_t(amount * 255)};
    }
    case Triangle::textured: {
        const double kept = t.light == Triangle::none ? 1 : 1 - shade / 255 * (1 - dark_picture);
        const auto v = std::uint8_t(255 * kept);
        return {v, v, v, 255};
    }
    case Triangle::flat:
        break;
    }
    if (t.light == Triangle::none) {
        const Rgb c = plain(t.color);
        return {c[0], c[1], c[2], 255};
    }
    // Between two steps of the scale there is more than the original can show.
    const unsigned low = unsigned(shade);
    const Rgb a = plain(low), b = plain(low + 1);
    const double part = shade - low;
    std::array<std::uint8_t, 4> c{0, 0, 0, 255};
    for (std::size_t k = 0; k < 3; ++k)
        c[k] = std::uint8_t(a[k] + (b[k] - a[k]) * part + 0.5);
    return c;
}

void Painter::mesh(const Mesh &mesh, const Placement &where, std::uint32_t textures,
                   TexturedList &list) const {
    const auto vertex = [&](const Vec3 &v, const Corner *c,
                            const std::array<std::uint8_t, 4> &rgba) {
        // The world is mirrored here, once and for all.
        return TexturedVertex{float(-v.x), float(v.y), float(v.z), c ? c->u : 0, c ? c->v : 0,
                              rgba[0],     rgba[1],    rgba[2],    rgba[3]};
    };
    TexturedList::Batch batch;
    std::vector<TexturedVertex> *to = nullptr;
    for (const Triangle &t : mesh.triangles) {
        TexturedList::Batch wanted;
        const bool clear = t.kind == Triangle::glow || t.kind == Triangle::glass;
        wanted.layer = clear     ? TexturedList::glow
                       : t.decal ? TexturedList::decal
                       : t.holes ? TexturedList::holes
                                 : TexturedList::solid;
        wanted.texture = t.kind == Triangle::flat || t.kind == Triangle::glass ? 0
                         : clear ? textures | Assets::glow_texture | t.texture
                                 : textures | t.texture;
        if (!to || wanted != batch) {
            batch = wanted;
            to = &list.triangles[batch];
        }
        for (std::size_t i = 0; i < 3; ++i) {
            const Corner &c = t.corners[i];
            const Vec3 place = where.out({c.x, c.y, c.z});
            double light = 1;
            if (t.light == Triangle::flame)
                light = i == 0 ? flame : 0;
            else if (t.light != Triangle::none) {
                const Vec3 normal = where.turned({c.nx, c.ny, c.nz});
                const double facing = std::max(-dot(normal, sunlight), 0.0);
                if (t.light == Triangle::one)
                    light = 2 * facing;
                else {
                    // Half of it is a highlight, where the sun is reflected into the eye.
                    const Vec3 mirrored = sunlight + normal * (2 * facing);
                    const double shine =
                        facing > 0 ? std::max(-dot(mirrored, normalize(place)), 0.0) : 0;
                    light = (facing + shine) / 2;
                }
            }
            to->push_back(vertex(place, &c, color(t, light)));
        }
    }
    const auto plain = [&](std::uint8_t index) {
        const Rgb &c = palette[index];
        return std::array<std::uint8_t, 4>{c[0], c[1], c[2], 255};
    };
    for (const Line &line : mesh.lines)
        for (const Vec3 &end : {line.from, line.to})
            list.lines.push_back(vertex(where.out(end), nullptr, plain(line.color)));
    for (const Lamp &lamp : mesh.lamps) {
        list.points.push_back(vertex(where.out(lamp.position), nullptr, plain(lamp.color)));
        list.points.back().u = float(lamp.radius);
    }
}

void Painter::lining(const Mesh &mesh, const Placement &where, const Rgb &color,
                     TexturedList &list) {
    auto &to = list.triangles[{}];
    for (const Triangle &t : mesh.triangles) {
        if (t.holes || t.decal || t.kind == Triangle::glow || t.kind == Triangle::glass)
            continue;
        for (const std::size_t i : {0, 2, 1}) {
            const Vec3 place = where.out({t.corners[i].x, t.corners[i].y, t.corners[i].z});
            to.push_back({float(-place.x), float(place.y), float(place.z), 0, 0, color[0], color[1],
                          color[2], 255});
        }
    }
}

void Painter::shadow(const Mesh &mesh, const Placement &where, const Vec3 &ground,
                     const Vec3 &normal, TexturedList &list) const {
    const double steep = dot(sunlight, normal);
    if (steep > -0.05) // the sun is too low, or on the other side
        return;
    auto &to = list.triangles[{TexturedList::shadow, 0}];
    for (const Triangle &t : mesh.triangles) {
        if (t.decal || t.kind == Triangle::glow || t.light == Triangle::flame)
            continue;
        std::array<TexturedVertex, 3> corners{};
        for (std::size_t i = 0; i < 3; ++i) {
            const Vec3 at = where.out({t.corners[i].x, t.corners[i].y, t.corners[i].z});
            const Vec3 on = at + sunlight * (dot(ground - at, normal) / steep);
            corners[i] = {float(-on.x), float(on.y), float(on.z), 0, 0, 0, 0, 0, shadow_strength};
        }
        for (const std::size_t i : {0, 1, 2, 0, 2, 1})
            to.push_back(corners[i]);
    }
}
void Painter::land(const Tile &tile, const Vec3 &position, double stretch,
                   TexturedList &list) const {
    TexturedList::Batch batch;
    std::vector<TexturedVertex> *to = nullptr;
    for (const Triangle &t : tile.triangles) {
        const TexturedList::Batch wanted{t.decal ? TexturedList::decal : TexturedList::solid,
                                         Assets::land_texture | t.texture};
        if (!to || wanted != batch) {
            batch = wanted;
            to = &list.triangles[batch];
        }
        for (const Corner &c : t.corners) {
            // The simulator does this when it loads a tile, with this light from the west.
            const double shade =
                std::clamp(626.0 + 242 * c.nx - 589 * c.ny - 8 * c.nz, 0.0, 255.0) / 255;
            const auto v = std::uint8_t(255 * (1 - shade * (1 - dark_picture)));
            to->push_back({float(-(position.x + c.x * stretch)), float(position.y + c.y),
                           float(position.z + c.z), c.u, c.v, v, v, v, 255});
        }
    }
}

} // namespace jf2::third
