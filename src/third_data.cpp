// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "third_data.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <stdexcept>

namespace jf2::third {
namespace {

// Reads that end in an exception where the file does.
class Bytes {
  public:
    explicit Bytes(std::span<const std::uint8_t> data) : data_(data) {}
    std::uint8_t u8(std::size_t at) const {
        if (at >= data_.size())
            throw std::out_of_range("an offset is beyond the end of the file");
        return data_[at];
    }
    std::uint16_t u16(std::size_t at) const { return std::uint16_t(u8(at) | u8(at + 1) << 8); }
    int s16(std::size_t at) const { return std::int16_t(u16(at)); }
    std::uint32_t u32(std::size_t at) const { return u16(at) | std::uint32_t(u16(at + 2)) << 16; }
    std::span<const std::uint8_t> part(std::size_t at, std::size_t size) const {
        if (at > data_.size() || size > data_.size() - at)
            throw std::out_of_range("an offset is beyond the end of the file");
        return data_.subspan(at, size);
    }
    std::string text(std::size_t &at) const {
        std::string s;
        while (const char c = char(u8(at++)))
            s += c;
        return s;
    }

  private:
    std::span<const std::uint8_t> data_;
};

constexpr std::uint32_t list_end = 0xffffffff;

struct Point {
    double x = 0, y = 0, z = 0;    // in the model's fractions of a unit
    double nx = 0, ny = 0, nz = 0; // 0: that of the polygon
    bool hidden = false;
};

// Turns two coordinates as the original's matrices do.
void turn(double &a, double &b, double angle) {
    const double c = std::cos(angle), s = std::sin(angle), was = a;
    a = was * c + b * s;
    b = b * c - was * s;
}

class ModelDecoder {
  public:
    ModelDecoder(const Bytes &file, const Model &model, const Pose &pose, Mesh &mesh)
        : file_(file), model_(model), base_(model.base), pose_(pose), mesh_(mesh),
          unit_(1.0 / double(1 << model.scale)) {}

    void load(const ModelLevel &level) {
        points_ = table(level.vertices);
        for (const Point &p : points_)
            mesh_.radius = std::max(mesh_.radius, std::hypot(p.x, p.y, p.z) * unit_);
        resting_ = points_;
        if (level.movements)
            move(level);
    }

    void run(std::uint32_t list, unsigned depth = 0) {
        if (depth > 16)
            throw std::runtime_error("lists are nested too deeply");
        for (std::size_t at = base_ + list;; at += 4) {
            const std::uint32_t entry = file_.u32(at);
            if (entry == list_end)
                return;
            const std::size_t code = base_ + entry;
            const std::uint32_t operation = file_.u32(code);
            if (operation & 0x4000) {
                const std::uint32_t last = file_.u32(code + 4);
                const unsigned index = operation & 0x3fff;
                const std::uint32_t version =
                    std::min(pose_.choice ? pose_.choice(index) : 0, last);
                run(file_.u32(code + 8 + 4 * std::size_t(version)), depth + 1);
            } else if (operation & 0x8000) {
                // The original stops at the first that is to be seen.
                for (std::size_t i = base_ + (operation & 0x7fff); file_.u32(i) != list_end;
                     i += 4) {
                    const std::size_t inner = base_ + file_.u32(i);
                    if (file_.u32(inner) == list_end)
                        break;
                    execute(file_.u32(inner), inner + 4);
                }
            } else
                execute(operation, code + 4);
        }
    }

    std::vector<std::string> problems;

  private:
    std::vector<Point> table(std::uint32_t offset) const {
        const std::size_t at = base_ + offset;
        std::vector<Point> points(file_.u16(at));
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto value = [&](unsigned k) {
                return double(file_.s16(at + 2 + 16 * i + 2 * std::size_t(k)));
            };
            points[i] = {value(1),          value(2),          value(3),
                         value(4) / 0x4000, value(5) / 0x4000, value(6) / 0x4000};
        }
        return points;
    }

    // Parts hinge on each other: later entries come first and may move
    // what earlier ones take along.
    void move(const ModelLevel &level) {
        const std::size_t first = base_ + level.movements;
        std::size_t entry = first;
        while (file_.u16(entry) != 0xffff)
            entry += 32;
        // Vertices that move, as seen from their hinge.
        const std::size_t originals = base_ + level.originals;
        while (entry > first) {
            entry -= 32;
            const int position = pose_.position ? pose_.position(file_.u16(entry)) : 0;
            const unsigned kind = file_.u16(entry + 8), axis = file_.u8(entry + 10);
            const bool gone = kind < 2 && position < 0;
            const double hinge[] = {double(file_.s16(entry + 26)), double(file_.s16(entry + 28)),
                                    double(file_.s16(entry + 30))};
            const auto apply = [&](double &x, double &y, double &z) {
                const double angle = position * 2 * std::numbers::pi / full_circle;
                if (kind == 2)
                    (axis == 1 ? x : axis == 2 ? y : z) += position;
                else if (kind == 3) {
                    const double factor = 1 + position / double(0x1000);
                    if (axis != 1)
                        x *= factor;
                    if (axis != 2)
                        y *= factor;
                    if (axis == 1 || axis == 2)
                        z *= factor;
                } else if (axis == 1)
                    turn(y, z, angle);
                else if (axis == 2)
                    turn(x, z, angle);
                else
                    turn(x, y, angle);
            };
            for (std::size_t at = first + file_.u32(entry + 4);; at += model_.wide ? 8 : 4) {
                const std::uint32_t source = model_.wide ? file_.u32(at) : file_.u16(at);
                if (source == (model_.wide ? list_end : 0xffff))
                    break;
                const std::uint32_t target = model_.wide ? file_.u32(at + 4) : file_.u16(at + 2),
                                    fresh = model_.wide ? 0x80000000 : 0x8000;
                const std::size_t index = (target & (fresh - 1)) / 16;
                if (index >= points_.size()) {
                    problems.push_back(model_.name + ": a part moves vertices that are not there");
                    break;
                }
                Point &p = points_[index];
                if (target & fresh) {
                    const std::size_t from = originals + source;
                    p.x = file_.s16(from + 2);
                    p.y = file_.s16(from + 4);
                    p.z = file_.s16(from + 6);
                    p.nx = file_.s16(from + 8) / double(0x4000);
                    p.ny = file_.s16(from + 10) / double(0x4000);
                    p.nz = file_.s16(from + 12) / double(0x4000);
                }
                p.hidden = p.hidden || (gone && kind == 1);
                if (gone)
                    continue;
                apply(p.x, p.y, p.z);
                p.x += hinge[0];
                p.y += hinge[1];
                p.z += hinge[2];
                if (kind < 2)
                    apply(p.nx, p.ny, p.nz);
            }
        }
    }

    void execute(std::uint32_t operation, std::size_t at) {
        switch (operation) {
        case 0x00: // nothing
        case 0x38:
        case 0x04:
        case 0x1c: // smoke
        case 0x2c: // the shadow
        case 0x34: // of an engine, in effect more smoke
            break;
        case 0x08:
        case 0x4c: // lights
            for (; file_.u32(at) < 0x80000000; at += 12)
                if (const Point *p = point(file_.u32(at)))
                    mesh_.lamps.push_back({place(*p), std::max(0, file_.s16(at + 4)) * unit_,
                                           std::uint8_t(file_.u32(at + 8))});
            break;
        case 0x14:
        case 0x18:
            for (; file_.u32(at) < 0x80000000; at += 12) {
                const Point *a = point(file_.u32(at)), *b = point(file_.u32(at + 4));
                if (a && b && !a->hidden && !b->hidden)
                    mesh_.lines.push_back({place(*a), place(*b), std::uint8_t(file_.u32(at + 8))});
            }
            break;
        case 0x20:
            polygon(at);
            break;
        case 0x24:
            for (; file_.u32(at) != list_end; at += 4)
                polygon(base_ + file_.u32(at));
            break;
        default: {
            char text[80];
            std::snprintf(text, sizeof text, ": instruction %X is unknown", operation);
            problems.push_back(model_.name + text);
        }
        }
    }

    const Point *point(std::uint32_t offset) {
        if (offset / 16 < points_.size() && offset % 16 == 0)
            return &points_[offset / 16];
        problems.push_back(model_.name + ": a vertex is not there");
        return nullptr;
    }
    Vec3 place(const Point &p) const { return {p.x * unit_, p.y * unit_, p.z * unit_}; }

    void polygon(std::size_t at) {
        const std::uint32_t flags = file_.u32(at + 12);
        const unsigned count = file_.u16(at + 0x32);
        if (count < 3 || count > 64) {
            problems.push_back(model_.name + ": a polygon has no corners");
            return;
        }
        if (pose_.inside) {
            const unsigned where = file_.u16(at + 10);
            if (where & 0x20 ? !pose_.nose : where & 2)
                return;
        }
        std::vector<std::size_t> index(count);
        for (unsigned i = 0; i < count; ++i) {
            const Point *p = point(model_.wide ? file_.u32(at + 0x34 + 4 * std::size_t(i))
                                               : file_.u16(at + 0x34 + 2 * std::size_t(i)));
            if (!p || p->hidden)
                return;
            index[i] = std::size_t(p - points_.data());
            if (i && index[i] == index[i - 1])
                ++mesh_.repeated;
        }
        // The area is that of all corners, as three of them may be on one line.
        const auto normal_of = [&](const std::vector<Point> &points) {
            Vec3 sum;
            for (unsigned i = 0; i < count; ++i) {
                const Point &a = points[index[i]], &b = points[index[(i + 1) % count]];
                sum = sum + cross({a.x, a.y, a.z}, {b.x, b.y, b.z});
            }
            return normalize(sum);
        };
        const Vec3 normal = normal_of(points_);
        // Corners go around either way. The file's normal is that of the resting
        // model and points to those who see the front.
        const Vec3 given{double(file_.s16(at + 4)), double(file_.s16(at + 6)),
                         double(file_.s16(at + 8))};
        const bool reversed = dot(given, normal_of(resting_)) < 0;

        const auto side = [&](bool back) {
            Triangle t;
            const bool smooth = flags & (back ? 0x1000u : 0x80u);
            const bool shaded = flags & (back ? 0x1800u : 0xc0u);
            const bool textured = flags & (back ? 0x2000u : 0x100u);
            const std::size_t more = back ? 1 : 0;
            t.color = file_.u8(at + (back ? 0x1b : 0x18));
            t.light = smooth ? Triangle::smooth : shaded ? Triangle::one : Triangle::none;
            t.dark = file_.u8(at + 0x1e + 2 * more);
            t.lit = file_.u8(at + 0x1f + 2 * more);
            t.decal = flags & 0x10000;
            if (textured) {
                t.kind = Triangle::textured;
                t.texture = file_.u16(at + 0x22 + 2 * more);
                t.dark = 0xf0;
                t.lit = 0;
                t.holes = t.decal || file_.u8(at + 0x26 + more);
            }
            if (smooth && !textured && flags & 0x40000)
                t.kind = Triangle::glass;
            if (!back && t.light == Triangle::none) {
                if (flags & 0x2000000) {
                    t.kind = Triangle::flat;
                    t.light = Triangle::flame;
                    t.dark = file_.u8(at + 0x1e);
                    t.lit = file_.u8(at + 0x1f);
                } else if (flags & 0x1000000 && textured)
                    t.kind = Triangle::glow;
            }
            const bool forward = reversed == back;
            // On the side that is seen.
            const Vec3 facing = normal * (forward ? 1.0 : -1.0);
            std::vector<Corner> corners(count);
            for (unsigned i = 0; i < count; ++i) {
                const Point &p = points_[index[i]];
                Corner &c = corners[i];
                c.x = float(p.x * unit_);
                c.y = float(p.y * unit_);
                c.z = float(p.z * unit_);
                Vec3 n = t.light == Triangle::smooth ? Vec3{p.nx, p.ny, p.nz} : facing;
                if (dot(n, n) < 0.01)
                    n = facing;
                else if (back && t.light == Triangle::smooth)
                    n = n * -1;
                n = normalize(n);
                c.nx = float(n.x);
                c.ny = float(n.y);
                c.nz = float(n.z);
                if (textured) {
                    // Only the low half of a wide one counts, whatever its sign.
                    const std::size_t each = model_.wide ? 4 : 2,
                                      uv = at + 0x34 +
                                           each * (count * (back ? 3 : 1) + 2 * std::size_t(i));
                    c.u = float(file_.s16(uv));
                    c.v = float(file_.s16(uv + each));
                }
            }
            for (unsigned i = 2; i < count; ++i) {
                // Counterclockwise by the cross product in a left-handed
                // system is clockwise to the eye.
                t.corners = {corners[0], corners[i - 1], corners[i]};
                if (!forward)
                    std::swap(t.corners[1], t.corners[2]);
                mesh_.triangles.push_back(t);
            }
        };
        side(false);
        if (flags & 0x10) { // the front from everywhere
            const std::size_t first = mesh_.triangles.size() - (count - 2);
            for (unsigned i = 0; i < count - 2; ++i) {
                Triangle t = mesh_.triangles[first + i];
                std::swap(t.corners[1], t.corners[2]);
                mesh_.triangles.push_back(t);
            }
        } else if (flags & 0x20)
            side(true);
    }

    const Bytes &file_;
    const Model &model_;
    const std::size_t base_;
    const Pose &pose_;
    Mesh &mesh_;
    const double unit_;
    std::vector<Point> points_, resting_;
};

} // namespace

std::vector<Texture> read_textures(std::span<const std::uint8_t> data) {
    const Bytes file(data);
    std::vector<Texture> textures(1);
    // The first texture that is there follows the directory.
    std::size_t first = 0;
    while (!file.u32(first))
        first += 8;
    const std::size_t count = file.u32(first) / 8;
    for (std::size_t i = 0; i < count; ++i) {
        Texture &texture = textures.emplace_back();
        const std::size_t at = file.u32(8 * i);
        if (!at)
            continue;
        const int size = int(file.u16(at + 12)) + 1;
        if (size < 2 || size > 1024 || size & (size - 1))
            throw std::runtime_error("a texture has an impossible size");
        texture.size = size;
        for (int row = 0; row < size; ++row) {
            const auto pixels =
                file.part(at + file.u32(at + 16 + 4 * std::size_t(row)), std::size_t(size));
            texture.pixels.insert(texture.pixels.end(), pixels.begin(), pixels.end());
        }
    }
    return textures;
}

Models::Models(std::vector<std::uint8_t> data, std::span<const std::uint8_t> program)
    : file_(std::move(data)) {
    static constexpr char first[] = "F14\0F-14"; // the first model in the table of names
    const auto found = std::search(program.begin(), program.end(), first, first + sizeof first);
    if (found == program.end() || found - program.begin() < 16)
        throw std::runtime_error("the simulator has no table of models");
    const Bytes names(program), file(file_);
    const std::size_t first_name = std::size_t(found - program.begin()) - 16;
    std::size_t count = 0;
    for (std::size_t at = first_name; names.u32(at) != list_end; ++count) {
        at += 16;
        names.text(at);
        names.text(at);
    }
    // The first model follows the directory, which has offsets, or, in Full Burn, a
    // number before each of them.
    bool numbered = false;
    for (std::size_t i = 0; i < count; ++i)
        numbered = numbered || file.u32(8 * i + 4) == 8 * count;
    std::size_t at = first_name;
    for (std::size_t i = 0; i < count; ++i) {
        Model &model = models_.emplace_back();
        model.id = names.u32(at);
        at += 16;
        model.name = names.text(at);
        model.long_name = names.text(at);
        const std::uint32_t base = file.u32(numbered ? 8 * i + 4 : 4 * i);
        if (!base)
            continue;
        model.base = base;
        model.moving = file.u32(base + 8) != 0;
        model.scale = file.u32(base + 20);
        if (model.scale > 15)
            throw std::runtime_error(model.name + " has an impossible scale");
        model.size = file.u32(base + 56);
        const auto read = [&](std::size_t level) {
            return ModelLevel{file.u32(level), file.u32(level + 8), file.u32(level + 12),
                              file.u32(level + 16), file.u32(level + 20)};
        };
        // Most models of Full Burn, but not all, have more about each level, and wider
        // numbers of vertices. The last
        // level is good for any distance.
        const std::size_t levels = base + file.u32(base + 12);
        std::size_t step = 24;
        while (step < 32) {
            std::size_t last = levels;
            while (file.u32(last) < 0x80000000 && last < levels + 16 * step)
                last += step;
            if (file.u32(last) == 0x80000000 && file.u32(last + step) == list_end)
                break;
            step += 8;
        }
        model.wide = step == 32;
        for (std::size_t level = levels; file.u32(level) != list_end; level += step)
            model.levels.push_back(read(level));
        if (model.levels.empty())
            throw std::runtime_error(model.name + " has no level of detail");
        model.seat = model.levels.front();
        if (model.moving) {
            // It moves the vertices of the nearest level, and does not say where
            // they are at rest.
            model.seat = read(base + file.u32(base + 16));
            if (!model.seat.originals)
                model.seat.originals = model.levels.front().originals;
        }
    }
}

Mesh Models::decode(const Model &model, unsigned level, const Pose &pose,
                    std::vector<std::string> *problems) const {
    Mesh mesh;
    if (model.levels.empty() || (level >= model.levels.size() && level != seat))
        return mesh;
    const ModelLevel &chosen = level == seat ? model.seat : model.levels[level];
    const Bytes file(file_);
    ModelDecoder decoder(file, model, pose, mesh);
    try {
        decoder.load(chosen);
        decoder.run(chosen.list);
    } catch (const std::exception &error) {
        decoder.problems.push_back(model.name + ": " + error.what());
    }
    if (problems)
        problems->insert(problems->end(), decoder.problems.begin(), decoder.problems.end());
    return mesh;
}

std::string tile_path(int x, int z, bool fine) {
    // Directories and files are named after their south-west corners, in five and
    // in one degrees.
    x = (x % 720 + 720) % 720;
    const int east = x / 2 < 180 ? x / 2 : x / 2 - 360, north = z / 2 - 90;
    const auto name = [](int e, int n) {
        std::string text = std::string(e < 0 ? "W000" : "E000") + (n < 0 ? "S00" : "N00");
        e = std::abs(e);
        n = std::min(std::abs(n), 99);
        text[1] = char('0' + e / 100);
        text[2] = char('0' + e / 10 % 10);
        text[3] = char('0' + e % 10);
        text[5] = char('0' + n / 10);
        text[6] = char('0' + n % 10);
        return text;
    };
    const char quarter = char((fine ? 'A' : '1') + (x & 1) + 2 * (z & 1));
    const auto down = [](int v) { return (v >= 0 ? v : v - 4) / 5 * 5; };
    return name(down(east), down(north)) + '/' + name(east, north) + quarter + ".TER";
}

namespace {
// One of the codes of implode(), which are canonical and come with inverted bits.
class ImplodeCode {
  public:
    // Pairs of a length and how often it follows, less one.
    explicit ImplodeCode(std::span<const std::uint8_t> packed) {
        std::vector<std::uint8_t> lengths;
        for (const std::uint8_t p : packed)
            lengths.insert(lengths.end(), (p >> 4) + 1u, p & 15);
        for (const std::uint8_t length : lengths)
            ++counts_[length];
        for (std::size_t length = 1; length < counts_.size(); ++length)
            for (std::size_t i = 0; i < lengths.size(); ++i)
                if (lengths[i] == length)
                    symbols_.push_back(std::uint8_t(i));
    }
    template <typename Bit> unsigned read(const Bit &bit) const {
        unsigned code = 0, first = 0, index = 0;
        for (std::size_t length = 1; length < counts_.size(); ++length) {
            code |= bit() ^ 1u;
            const unsigned count = counts_[length];
            if (code < first + count)
                return symbols_[index + code - first];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        throw std::runtime_error("compressed terrain has an impossible code");
    }

  private:
    std::array<unsigned, 9> counts_{};
    std::vector<std::uint8_t> symbols_;
};
} // namespace

std::vector<std::uint8_t> unpack_tile(std::vector<std::uint8_t> file) {
    static constexpr std::uint8_t magic[]{'J', 'F', '-', '3'};
    if (file.size() < 10 || !std::equal(std::begin(magic), std::end(magic), file.begin()))
        return file;
    const Bytes in(file);
    const std::size_t size = in.u32(4);
    const unsigned low_bits = in.u8(9);
    // Its letters are plain bytes in all files.
    if (size > 0x1000000 || in.u8(8) != 0 || low_bits < 4 || low_bits > 6)
        throw std::runtime_error("terrain is compressed in an unknown way");
    static constexpr std::uint8_t length_code[]{2, 35, 36, 53, 38, 23},
        distance_code[]{2, 20, 53, 230, 247, 151, 248};
    static const ImplodeCode lengths(length_code), distances(distance_code);
    static constexpr std::array<std::uint16_t, 16> base{3,  2,  4,  5,  6,  7,  8,   9,
                                                        10, 12, 16, 24, 40, 72, 136, 264};
    constexpr unsigned end = 519;

    std::size_t at = 8 * 10;
    const auto bit = [&] {
        const unsigned value = (in.u8(at / 8) >> (at % 8)) & 1u;
        ++at;
        return value;
    };
    const auto bits = [&](unsigned count) {
        unsigned value = 0;
        for (unsigned i = 0; i < count; ++i)
            value |= bit() << i;
        return value;
    };
    std::vector<std::uint8_t> out;
    out.reserve(size);
    for (;;) {
        if (!bit()) {
            out.push_back(std::uint8_t(bits(8)));
        } else {
            const unsigned symbol = lengths.read(bit),
                           length = base[symbol] + bits(symbol < 8 ? 0 : symbol - 7);
            if (length == end)
                break;
            const unsigned low = length == 2 ? 2 : low_bits;
            const std::size_t high = distances.read(bit), back = (high << low) + bits(low) + 1;
            if (back > out.size())
                throw std::runtime_error("compressed terrain refers to nothing");
            for (unsigned i = 0; i < length; ++i)
                out.push_back(out[out.size() - back]);
        }
        if (out.size() > size)
            break;
    }
    if (out.size() != size)
        throw std::runtime_error("compressed terrain has a wrong size");
    return out;
}

Tile read_tile(std::span<const std::uint8_t> data, std::span<const std::uint8_t> id_table,
               std::span<const Texture> textures) {
    const Bytes whole(data), file(whole.part(4, data.size() - 4)), ids(id_table);
    Tile tile;
    constexpr double cell_size = Tile::size / Tile::cells, height_unit = 64;
    const auto number = [&](std::uint16_t id) {
        const std::size_t at = 2 * std::size_t(id);
        return at + 1 < id_table.size() ? ids.u16(at) : std::uint16_t(0);
    };
    const auto size_of = [&](std::uint16_t texture) {
        return texture < textures.size() && textures[texture].size ? textures[texture].size : 128;
    };
    const auto polygon = [&](std::uint16_t texture, bool decal, std::span<const Corner> corners) {
        if (!texture || corners.size() < 3)
            return;
        Triangle t;
        t.kind = Triangle::textured;
        t.texture = texture;
        t.holes = t.decal = decal;
        for (std::size_t i = 2; i < corners.size(); ++i) {
            t.corners = {corners[0], corners[i - 1], corners[i]};
            const auto at = [&](std::size_t k) {
                return Vec3{t.corners[k].x, t.corners[k].y, t.corners[k].z};
            };
            Vec3 normal = normalize(cross(at(1) - at(0), at(2) - at(0)));
            if (normal.y < 0) { // the ground is seen from above
                std::swap(t.corners[1], t.corners[2]);
                normal = normal * -1;
            }
            for (Corner &c : t.corners) {
                if (c.ny > 0) // it has that of the relief
                    continue;
                c.nx = float(normal.x);
                c.ny = float(normal.y);
                c.nz = float(normal.z);
            }
            tile.triangles.push_back(t);
        }
    };

    // All heights of the tile by row, as cells share their edges.
    const std::size_t some_cell = file.u32(16);
    const std::size_t across = std::clamp<std::size_t>(file.u32(some_cell + 4), 1, 64),
                      side = across * Tile::cells + 1;
    std::vector<double> heights(side * side);
    for (std::size_t z = 0; z < side; ++z)
        for (std::size_t x = 0; x < side; ++x) {
            const std::size_t column = std::min<std::size_t>(x / across, Tile::cells - 1),
                              row = std::min<std::size_t>(z / across, Tile::cells - 1);
            const std::size_t at = file.u32(16 + 4 * (row * Tile::cells + column));
            const std::size_t corner = (z - row * across) * (across + 1) + (x - column * across);
            heights[z * side + x] = file.s16(at + 0x44 + 10 * corner) * height_unit;
        }
    const auto slope = [&](double x, double z) {
        const double step = Tile::size / double(side - 1);
        const auto column = std::size_t(x / step + 0.5), row = std::size_t(z / step + 0.5);
        const std::size_t west = column ? column - 1 : 0, east = std::min(column + 1, side - 1),
                          south = row ? row - 1 : 0, north = std::min(row + 1, side - 1);
        return normalize({(heights[row * side + west] - heights[row * side + east]) /
                              (double(east - west) * step),
                          1,
                          (heights[south * side + column] - heights[north * side + column]) /
                              (double(north - south) * step)});
    };

    for (int cell = 0; cell < Tile::cells * Tile::cells; ++cell) {
        const std::size_t at = file.u32(16 + 4 * std::size_t(cell));
        const double west = cell % Tile::cells * cell_size, south = cell / Tile::cells * cell_size;
        const unsigned columns = file.u32(at + 4), rows = file.u32(at + 8);
        if (!columns || !rows || columns > 64 || rows > 64)
            throw std::runtime_error("a cell of terrain has an impossible size");
        const double wide = cell_size / columns, deep = cell_size / rows;
        const auto record = [&](unsigned column, unsigned row) {
            return at + 0x44 + 10 * std::size_t(row * (columns + 1) + column);
        };
        for (unsigned row = 0; row < rows; ++row)
            for (unsigned column = 0; column < columns; ++column) {
                const std::size_t quad = record(column, row);
                // South-west, south-east, north-east, north-west.
                std::array<Corner, 4> corners;
                for (unsigned i = 0; i < 4; ++i) {
                    const unsigned c = column + (i == 1 || i == 2), r = row + (i >= 2);
                    corners[i].x = float(west + c * wide);
                    corners[i].y = float(file.s16(record(c, r)) * height_unit);
                    corners[i].z = float(south + r * deep);
                    const Vec3 normal = slope(corners[i].x, corners[i].z);
                    corners[i].nx = float(normal.x);
                    corners[i].ny = float(normal.y);
                    corners[i].nz = float(normal.z);
                }
                const std::uint16_t id = file.u16(quad + 2);
                if (id & 0x4000) {
                    // A straight coast through the quad, water on one side.
                    const std::size_t split = at + 0x3c + file.u32(at + 0x3c) + 32 * (id & 0x3fffu);
                    const std::uint16_t texture = file.u16(split) & 0x7fff;
                    const unsigned shape = (file.u16(split + 18) - 1u) % 12;
                    // Which corners are on the first side.
                    static constexpr std::array<const char *, 12> kept{
                        "3", "2", "1", "0", "23", "30", "012", "301", "230", "123", "01", "12"};
                    const double size = size_of(texture);
                    const auto end = [&](unsigned i) {
                        Corner c;
                        c.x = float(west + file.u16(split + 2 + 4 * i));
                        c.z = float(south + file.u16(split + 4 + 4 * i));
                        c.u = float(file.u16(split + 10 + 4 * i) * size / wide);
                        c.v = float(file.u16(split + 12 + 4 * i) * size / deep);
                        return c;
                    };
                    for (unsigned i = 0; i < 4; ++i) {
                        corners[i].u = float(i == 1 || i == 2 ? size : 0);
                        corners[i].v = float(i >= 2 ? size : 0);
                    }
                    const auto part = [&](unsigned which, const Corner &a, const Corner &b,
                                          std::uint16_t with) {
                        std::vector<Corner> outline;
                        for (const char *c = kept[which]; *c; ++c)
                            outline.push_back(corners[std::size_t(*c - '0')]);
                        outline.push_back(a);
                        outline.push_back(b);
                        polygon(with, false, outline);
                    };
                    part(shape, end(0), end(1), texture);
                    part((shape + 6) % 12, end(1), end(0), 1);
                    continue;
                }
                const std::uint16_t texture = number(id), second = number(file.u16(quad + 4));
                const unsigned way = file.u16(quad + 8);
                const auto draw = [&](std::uint16_t with, bool decal) {
                    // Half a pixel stays away from the picture's edge.
                    const double low = 0, high = size_of(with) - 1;
                    for (unsigned i = 0; i < 4; ++i) {
                        double u = i == 1 || i == 2, v = i >= 2;
                        if (way & 1)
                            u = 1 - u;
                        if (way & 2)
                            v = 1 - v;
                        if (way & 8) {
                            u = i >= 2;
                            v = !(i == 1 || i == 2);
                        } else if (way & 4) {
                            const double was = u;
                            u = 1 - v;
                            v = was;
                        }
                        corners[i].u = float(low + 0.5 + u * (high - low));
                        corners[i].v = float(low + 0.5 + v * (high - low));
                    }
                    polygon(with, decal, corners);
                };
                draw(texture, false);
                if (file.u16(quad + 4))
                    draw(second, true);
            }
        for (std::size_t o = at + 0x38 + file.u32(at + 0x38); file.s16(o) != -1; o += file.u16(o)) {
            if (file.s16(o) < 16)
                throw std::runtime_error("an object on the terrain has no size");
            Tile::Object object;
            object.type = file.u16(o + 6);
            object.general = file.u16(o + 8) & 2;
            object.variant = file.u8(o + 13);
            object.x = west + file.s16(o + 20);
            object.z = south + file.s16(o + 22);
            object.y = file.s16(o + 24);
            object.heading = file.u16(o + 26);
            if (object.type == 0x42 && file.u16(o) >= 0x2c) {
                const int h = file.s16(o + 0x26), hz = file.s16(o + 0x28), hx = file.s16(o + 0x2a);
                if (h > 0 && hz > 0 && hx > 0) {
                    const unsigned style = file.u16(o + 0x0a);
                    object.box =
                        Tile::Object::Box{float(hz / 16.0), float(hx / 16.0), float(h / 16.0),
                                          std::uint8_t(style < 11 ? style : 0)};
                }
            }
            tile.objects.push_back(object);
        }
    }
    return tile;
}

Mesh build_box(const Tile::Object::Box &box) {
    // Table at 0xC26B8 in JF3X.EXE (11 facade styles, textures 14..24 in JF3X13.DAT).
    struct Facade {
        std::uint16_t texture;
        int h_step, w_step, v_step, u_step, u0, v0, u_mid;
    };
    static constexpr std::array<Facade, 11> facades{{
        {14, 576, 280, 8, 8, 1, 8, 64},
        {15, 576, 280, 10, 10, 1, 21, 64},
        {16, 576, 280, 8, 6, 1, 33, 64},
        {17, 576, 280, 8, 8, 1, 8, 64},
        {18, 576, 280, 15, 8, 1, 9, 64},
        {19, 576, 280, 8, 6, 1, 6, 64},
        {20, 576, 280, 8, 8, 1, 8, 64},
        {21, 576, 280, 10, 5, 1, 18, 64},
        {22, 576, 280, 8, 8, 1, 8, 64},
        {23, 576, 280, 8, 8, 1, 8, 64},
        {24, 576, 280, 8, 8, 1, 8, 64},
    }};
    const Facade &f = facades[box.style < facades.size() ? box.style : 0];
    const float hx = box.half_x, hz = box.half_z, h = box.height;
    const int raw_h = int(h * 16.0f + 0.5f), raw_x = int(hx * 16.0f + 0.5f),
              raw_z = int(hz * 16.0f + 0.5f);
    const float v_bot = float((raw_h / f.h_step) * f.v_step + f.v0);
    const float mid = float(f.u_mid / 2);
    const float ux = float((raw_x / (2 * f.w_step)) * f.u_step + f.u0);
    const float uz = float((raw_z / (2 * f.w_step)) * f.u_step + f.u0);

    Mesh mesh;
    mesh.radius = std::sqrt(hx * hx + hz * hz + h * h);
    const auto quad = [&](const std::array<Vec3, 4> &p, const Vec3 &n,
                          const std::array<std::array<float, 2>, 4> &uv, bool textured) {
        Triangle t;
        t.kind = textured ? Triangle::textured : Triangle::flat;
        t.light = textured ? Triangle::one : Triangle::none;
        t.texture = textured ? f.texture : 0;
        t.color = textured ? 36 : 32;
        t.dark = textured ? 0xf0 : 0;
        t.lit = 0;
        std::array<Corner, 4> c{};
        for (std::size_t i = 0; i < 4; ++i) {
            c[i] = {float(p[i].x), float(p[i].y), float(p[i].z), float(n.x),
                    float(n.y),    float(n.z),    uv[i][0],      uv[i][1]};
        }
        t.corners = {c[0], c[1], c[2]};
        mesh.triangles.push_back(t);
        t.corners = {c[0], c[2], c[3]};
        mesh.triangles.push_back(t);
    };
    // Four textured walls (matching template 0x270604 in JF3X.EXE).
    quad({{{hx, 0, -hz}, {-hx, 0, -hz}, {-hx, h, -hz}, {hx, h, -hz}}}, {0, 0, -1},
         {{{mid - ux, v_bot}, {mid + ux, v_bot}, {mid + ux, 0}, {mid - ux, 0}}}, true);
    quad({{{hx, 0, hz}, {hx, 0, -hz}, {hx, h, -hz}, {hx, h, hz}}}, {1, 0, 0},
         {{{mid - uz, v_bot}, {mid + uz, v_bot}, {mid + uz, 0}, {mid - uz, 0}}}, true);
    quad({{{-hx, 0, hz}, {hx, 0, hz}, {hx, h, hz}, {-hx, h, hz}}}, {0, 0, 1},
         {{{mid + ux, v_bot}, {mid - ux, v_bot}, {mid - ux, 0}, {mid + ux, 0}}}, true);
    quad({{{-hx, 0, -hz}, {-hx, 0, hz}, {-hx, h, hz}, {-hx, h, -hz}}}, {-1, 0, 0},
         {{{mid + uz, v_bot}, {mid - uz, v_bot}, {mid - uz, 0}, {mid + uz, 0}}}, true);
    // Flat gray roof (color 32).
    quad({{{-hx, h, -hz}, {-hx, h, hz}, {hx, h, hz}, {hx, h, -hz}}}, {0, 1, 0}, {}, false);
    // Four red warning lamps on the roof corners (0x4c instruction at 0x270604+0x46e).
    for (const Vec3 &corner :
         {Vec3{-hx, h, -hz}, Vec3{-hx, h, hz}, Vec3{hx, h, hz}, Vec3{hx, h, -hz}})
        mesh.lamps.push_back({corner, 0, 0xd3});
    return mesh;
}

} // namespace jf2::third
