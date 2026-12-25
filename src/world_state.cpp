// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "world_state.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <utility>

// docs/model_format.md, "The world in memory". Comments give the addresses of
// JetFighter II v1.05wp, Simulator has those of the running program.

namespace jf2 {
namespace {

constexpr double near_cell = 16384, far_cell = 65536; // of the object maps
constexpr int near_tile = 65536, far_tile = 1 << 20;  // of the terrain
constexpr unsigned groups = 4, aircraft_size = 0x200, small_size = 0x20, slots = 16;
constexpr int reach = 2; // cells in each direction, the most the game looks at

int floor_div(double a, double b) { return int(std::floor(a / b)); }

} // namespace

WorldState::WorldState(std::vector<std::uint8_t> memory, std::uint32_t variables,
                       const Simulator &simulator)
    : sim_(simulator), vars(sim_.vars), view(sim_.view), data(sim_.data), map(sim_.terrain),
      memory_(std::move(memory)), variables_(variables) {
    const std::uint32_t at = address(data, 0);
    if (std::size_t(at) + 0x10000 > memory_.size())
        throw std::out_of_range("the simulator's data segment");
    std::copy_n(memory_.begin() + at, 0x10000, segment_.data());
    const auto high_first = [&](unsigned o) {
        return std::int32_t(std::uint32_t(u16(vars, o)) << 16 | u16(vars, o + 2)) / 256.0;
    };
    cell_ = {u16(vars, sim_.low(0x80)), u16(vars, sim_.low(0x82))};
    eye_x_ = cell_[0] * near_cell - high_first(sim_.low(0x84));
    eye_z_ = cell_[1] * near_cell - high_first(sim_.low(0x8c));
    height_ = -high_first(sim_.low(0x88));
    zoom_ = std::max<int>(u16(vars, sim_.low(0x7e)), 1) / 128.0;
    raw_distance_ = u8(vars, sim_.low(0xb4));
}

std::uint32_t WorldState::address(int segment, unsigned offset) const {
    return std::uint32_t(std::int64_t(variables_) + (segment - vars) * 16 + (offset & 0xffff));
}
std::uint8_t WorldState::u8(int segment, unsigned offset) const {
    const std::uint32_t at = address(segment, offset);
    return at < memory_.size() ? memory_[at] : 0;
}
std::uint16_t WorldState::u16(int segment, unsigned offset) const {
    return std::uint16_t(u8(segment, offset) | u8(segment, offset + 1) << 8);
}
std::int16_t WorldState::s16(int segment, unsigned offset) const {
    return std::int16_t(u16(segment, offset));
}
std::uint32_t WorldState::u32(int segment, unsigned offset) const {
    return u16(segment, offset) | std::uint32_t(u16(segment, offset + 2)) << 16;
}

// ---- terrain, 145C:20FC ------------------------------------------------

std::vector<WorldState::Polygon> WorldState::terrain() const {
    std::vector<Polygon> out;
    const double height = height_ * (raw_distance_ ? 1 : 1 / zoom_);
    const int near_x = floor_div(eye_x_, near_tile), near_z = floor_div(eye_z_, near_tile);
    const int far_x = floor_div(eye_x_, far_tile), far_z = floor_div(eye_z_, far_tile);
    // The offsets of tiles, by distance: the nearest 9, 25 and 49. The game
    // takes some of them, by height and by where the eye looks.
    const auto offset = [&](unsigned i, unsigned k) {
        return int(std::int8_t(u8(map, 0x16c4 + 2 * i + k)));
    };
    const bool near_drawn = height < 0x70000, far_drawn = height > 0x3f8;
    const unsigned near_count = height >= 0x7000 ? 25 : 9;
    std::vector<std::uint16_t> covered;
    if (near_drawn && far_drawn)
        // Named by the place within a region of 32 tiles, as the far tiles do.
        for (unsigned i = 0; i < near_count; ++i)
            covered.push_back(std::uint16_t((((near_x & 31) + offset(i, 0)) & 0xff) |
                                            (((near_z & 31) + offset(i, 1)) & 0xff) << 8));
    if (far_drawn)
        for (unsigned i = 0; i < (height >= 0x5300 ? 49u : 25u); ++i)
            tile(false, far_x + offset(i, 0), far_z + offset(i, 1), i, covered, near_drawn, out);
    if (near_drawn)
        for (unsigned i = 0; i < near_count; ++i)
            tile(true, near_x + offset(i, 0), near_z + offset(i, 1), i, covered, false, out);
    return out;
}

void WorldState::tile(bool near, int column, int row, unsigned index,
                      const std::vector<std::uint16_t> &covered, bool skip_covered,
                      std::vector<Polygon> &out) const {
    const int size = near ? near_tile : far_tile, unit = near ? 16 : 256;
    unsigned table = 0x22f0, stride = 16;
    int x = column, z = row;
    if (near) { // 4 by 4 regions, of which some have a table of 32 by 32
        if (column < 0 || row < 0 || column >= 128 || row >= 128)
            return;
        table = u16(map, 0x22d0 + 2 * unsigned(column >> 5) + 8 * unsigned(row >> 5));
        if (table == 0 || table == 0xffff)
            return;
        stride = 32;
        x &= 31;
        z &= 31;
    } else if (column < 0 || row < 0 || column >= 16 || row >= 16)
        return;
    const int start = s16(map, table + 2 * (unsigned(z) * stride + unsigned(x)));
    if (start <= 0)
        return;
    unsigned at = table + unsigned(start);
    const Vec3 origin{double(column) * size - eye_x_, 0, double(row) * size - eye_z_};
    const double height = height_ * (raw_distance_ ? 1 : 1 / zoom_);

    // The word before the list is the place of a simpler one, 145C:25E2.
    bool simple = false;
    if (near && index == 4)
        simple = u8(view, sim_.simple_tile);
    else if (near && height <= 0xc80) {
        const unsigned step = std::min(unsigned(std::max(height, 0.0)) >> 8, 0x11u);
        const double limit = u16(map, 0x16a0 + 2 * step) * 256.0 * (raw_distance_ ? 1 : 1 / zoom_);
        simple = std::abs(origin.x + size / 2) > limit || std::abs(origin.z + size / 2) > limit;
    }
    const unsigned simpler = u16(map, at);
    at += 2;
    if (simpler == 0xffff)
        return;
    if (simple)
        at = simpler;

    const bool first = sim_.game == Game::jetfighter1;
    // Polygons, each with conditions, 145C:270F. The limit stops bad data.
    for (unsigned n = 0; n < 1000; ++n) {
        unsigned word = u16(map, at);
        at += 2;
        if (word >> 8 == 0xff)
            return;
        Polygon polygon;
        polygon.color = first ? 1 : u8(data, 0x1361); // water
        if (word & 0x4000) {
            if (!(word & 0x8000) && word & 0xff)
                polygon.color = first ? 6 : u8(data, 0x1327);
            // The nearer tiles that show the same.
            const int tiles = s16(map, at);
            at += 2;
            if (tiles > 0) {
                polygon.covered = skip_covered;
                for (int i = 0; i < tiles && polygon.covered; ++i)
                    polygon.covered = std::ranges::count(covered, u16(map, at + 2 * unsigned(i)));
                at += 2 * unsigned(tiles);
            }
        }
        // Not to be seen, and none of the rest, from below a height.
        if (word & 0x8000 && height < 65536 && (word & 0x3fff) * 4 > height && !polygon.covered)
            return;
        unsigned count = word;
        if (word & 0xc000) {
            count = u16(map, at);
            at += 2;
        }
        if (count < 3 || count > 18)
            return;
        for (unsigned i = 0; i < count; ++i, at += 4)
            polygon.vertices.push_back({origin.x + double(s16(map, at)) * unit, -height_,
                                        origin.z + double(s16(map, at + 2)) * unit});
        out.push_back(std::move(polygon));
    }
}

// ---- objects -----------------------------------------------------------

// The order of the original: cells from the outside in, so that nothing can
// hide what is drawn after it, and by distance within one.
WorldState::Object WorldState::object_at(double x, double z, double y, double cell) const {
    Object o;
    o.position = {x - eye_x_, y, z - eye_z_};
    o.distance = length(o.position);
    o.rank = std::uint64_t(std::abs(floor_div(x, cell) - floor_div(eye_x_, cell))) +
             std::uint64_t(std::abs(floor_div(z, cell) - floor_div(eye_z_, cell)));
    return o;
}

// The maps of the loaded tiles, 3738:8801. Offsets count from the map's table.
void WorldState::placed_objects(unsigned number, bool ground, std::vector<Object> &out) const {
    const int cells = ground ? 8 : 32;
    const double size = ground ? far_cell : near_cell, unit = ground ? 4 : 1;
    const int eye_x = floor_div(eye_x_, size), eye_z = floor_div(eye_z_, size);
    const Segment &s = segment_;
    for (unsigned group = 0; group < groups; ++group) {
        const unsigned g = sim_.groups + 16 * group;
        if (!s.u16(g) || s.u16(g) == 0xffff)
            continue;
        const unsigned table = s.u16(g + 4) + 0x40 * number;
        const int first_x = s.u8(g + 8) * cells, first_z = s.u8(g + 9) * cells;
        for (int row = std::max(eye_z - reach - first_z, 0);
             row <= std::min(eye_z + reach - first_z, cells - 1); ++row) {
            const unsigned at = table + s.u16(table + 2 * unsigned(row));
            const int bytes = s.s16(at);
            if (bytes <= 0 || bytes > 64)
                continue;
            for (unsigned i = 0; i < unsigned(bytes); i += 2) {
                const int column = s.u16(at + 2 + i);
                if (std::abs(first_x + column - eye_x) > reach)
                    continue;
                unsigned entry = table + s.u16(at + 2 + unsigned(bytes) + i);
                for (unsigned n = 0; s.u8(entry) != 0xff && n < 256; ++n, entry += 6) {
                    const unsigned flags = s.u8(entry);
                    const double quarter = size / 4;
                    // The quarter decides the place in the order, even if the
                    // object lies somewhat outside.
                    const double corner_x = (first_x + column) * size + (3 - (flags & 3)) * quarter;
                    const double corner_z =
                        (first_z + row) * size + (3 - (flags >> 2 & 3)) * quarter;
                    Object o = object_at(corner_x, corner_z, -height_, quarter);
                    o.position.x += s.u16(entry + 2) * unit;
                    o.position.z += s.u16(entry + 4) * unit;
                    o.distance = length(o.position);
                    o.kind = Object::fixed;
                    o.number = s.u8(entry + 1);
                    o.group = flags & 0x40 ? 4 : group;
                    o.entry = s.u16(sim_.groups + 16 * o.group) + 4 * o.number;
                    o.ground = ground;
                    out.push_back(o);
                }
            }
        }
    }
}

// Aircraft, ships and weapons, 3738:8BC2 and 145C:430C.
void WorldState::moving_objects(std::vector<Object> &out) const {
    const unsigned types = segment_.u16(sim_.groups + 16 * 4);
    const auto add = [&](Object::Kind kind, unsigned slot, unsigned record, unsigned type) {
        const double x = u32(vars, record + 0x14) / 256.0, z = u32(vars, record + 0x1c) / 256.0;
        const double y = std::int32_t(u32(vars, record + 0x18)) / 256.0;
        Object o = object_at(x, z, y - height_, near_cell / 4);
        o.kind = kind;
        o.number = slot;
        o.group = 4;
        o.entry = types + 4 * type;
        const auto beyond = [&](double at, int cell) {
            return std::abs(floor_div(at, near_cell) - cell) > reach;
        };
        if (beyond(x, cell_[0]) || beyond(z, cell_[1])) {
            // From afar only what flies.
            if (kind != Object::aircraft || !(u8(vars, record) & 4) ||
                (u8(vars, record + 0x62) & 0xf0) == 0x10)
                return;
        }
        out.push_back(o);
    };
    for (unsigned i = 0; i < slots; ++i) {
        const unsigned record = sim_.aircraft_records + aircraft_size * i;
        if (u8(vars, record) & 0x40)
            add(Object::aircraft, i, record, i);
    }
    for (unsigned i = 0; i < slots; ++i) {
        const unsigned record = sim_.small_records + small_size * i;
        if (u8(vars, record) & 0x40)
            add(Object::small, i, record, u16(vars, record + 2));
    }
}

std::vector<WorldState::Object> WorldState::objects(bool ground) const {
    std::vector<Object> out;
    // 3738:835B and 145C:3681
    const int mode = std::int8_t(u8(vars, sim_.low(0xd3)));
    const bool placed = mode > 0 || (mode == 0 && height_ < 0x80000);
    if (ground) {
        // 3738:0C86 is not understood; both words are 4000 in all flights seen.
        if (!placed || height_ >= 0x80000 || u16(vars, sim_.ground_steps) != 0x4000 ||
            u16(vars, sim_.ground_steps + 2) != 0x4000)
            return out;
        for (const unsigned number : {0u, 1u}) {
            std::vector<Object> part;
            placed_objects(number, true, part);
            std::ranges::stable_sort(
                part, [](const Object &a, const Object &b) { return a.rank > b.rank; });
            out.insert(out.end(), part.begin(), part.end());
        }
        return out;
    }
    if (height_ >= 0x180000)
        return out;
    if (placed)
        placed_objects(2, false, out);
    moving_objects(out);
    std::ranges::stable_sort(out, [](const Object &a, const Object &b) {
        return a.rank != b.rank ? a.rank > b.rank : a.distance > b.distance;
    });
    return out;
}

// 145C:0263: the player's aircraft around the seat. False: not to be seen.
bool WorldState::own_aircraft(Drawing &drawing, unsigned &list, unsigned other_list) const {
    const Segment &s = segment_;
    const unsigned type = u8(vars, drawing.record + 0x62);
    const int turned = s16(vars, sim_.turned), panned = s16(vars, sim_.panned);
    const bool to_the_side = turned >= 0x3840 || turned <= 0x960;
    const bool ahead =
        (type & 0xf0) != 0x30 && (!to_the_side || (panned >= -0x180 && panned < 0x180));
    if (!ahead || aircraft_around_seat) {
        drawing.from_seat = true;
        const bool first = sim_.game == Game::jetfighter1;
        drawing.seat = type == (first ? 0x18 : 0x10) ? Vec3{0, 0xe8, 0x800}
                       : type == 0x13 && !first      ? Vec3{0, 0x1a0, 0x670}
                       : (type & 0xf0) == 0x30       ? Vec3{0, 1, -43}
                                                     : Vec3{0, 0x110, 0x560};
        return true;
    }
    if (list == other_list)
        return true;
    list = other_list;
    const unsigned detail = u8(data, sim_.low(0xb1));
    if (u8(data, 0x226) || detail >= 3 || (detail && height_ <= 32))
        return true;
    // Its first level would be the closest one; go on to the next.
    const int first = s.s16(list);
    if (first == -1)
        return false;
    if (first < 0)
        list += 4;
    else if (first & 0x4000)
        list += 6;
    else {
        if (s.u16(list + 2) == 0xffff)
            return false;
        list += s.u16(list + 2);
    }
    return true;
}

bool WorldState::prepare(const Object &object, Drawing &drawing) {
    Segment &s = segment_;
    drawing = {};
    unsigned routine = s.u16(object.entry);
    if (routine == 0xffff || (routine == 0 && height_ > (object.ground ? 0x3800 : 0x4000)))
        return false;
    unsigned base = s.u16(object.entry + 2), list = base, other_list = base;
    unsigned kind = 0, building = 0; // of the city
    if (routine & 0x8000) {
        const unsigned t = s.u16(sim_.groups + 16 * object.group + 2) + (routine & 0x7fff);
        routine = s.u16(t);
        base = s.u16(t + 2);
        list = s.u16(t + 4);
        other_list = s.u16(t + 6);
    } else if (!object.ground && routine & 0x7000 && sim_.game == Game::jetfighter2) {
        // 37F3: the number of a building instead of a routine.
        const unsigned number = routine & 0x7ff;
        kind = routine & 0x4000 ? 1 : routine & 0x2000 ? 2 : 3;
        building = kind == 1   ? 0x69bc + 0x34 * number
                   : kind == 2 ? 0x6f3c + 0x1c * number
                               : 0x6d98 + 0x2a * number;
    }
    drawing.base = std::uint16_t(base);
    drawing.file_base = s.u16(sim_.groups + 16 * object.group + 6);
    if (object.group == 4)
        drawing.file_base = 0;
    drawing.record = (sim_.aircraft_records + (object.number << 9)) & 0xffff;
    const unsigned record = drawing.record;
    const bool small = object.kind == Object::small;

    if (kind) { // 0194, 01DA, 0223
        const unsigned size = s.u16(building);
        building += 2;
        const auto threshold = [&](unsigned at, unsigned value) {
            s.put16(at, std::uint16_t(value | 0x4000));
        };
        if (kind == 1) {
            threshold(list + 6, unsigned(std::max<int>(std::int16_t(size), 0x78)));
            threshold(list + 12, 3 * size);
            threshold(list + 18, 9 * size);
        } else if (kind == 2) {
            threshold(list, size);
            threshold(list + 6, 2 * size);
            threshold(list + 12, 4 * size);
            threshold(list + 18, 7 * size);
        }
    } else {
        switch (routine) {
        case 0x00:
        case 0x03:
            break;
        case 0x09: // only from high up
            if (height_ <= 40 * 256)
                return false;
            break;
        case 0x0c:
        case 0x0f:
            drawing.flat = true;
            if (height_ > (routine == 0x0c ? 0x10000 : 0x5000))
                return false;
            break;
        case 0x12: // 00B5
            if (record != sim_.aircraft_records && !(u8(vars, record) & 0x40))
                return false;
            break;
        case 0x15: { // 00DD: by the time since it was hit
            const int state = s16(vars, record + 0x4c);
            const auto &levels = sim_.hit_levels;
            list = state < 0    ? levels[0]
                   : state == 0 ? levels[1]
                   : state < 3  ? levels[2]
                   : state < 5  ? levels[3]
                                : levels[4];
            other_list = list;
            break;
        }
        case 0x18: { // 0133
            const int state = s16(vars, record + 0x4c);
            if (state > 0)
                drawing.gear_bits = 1;
            const auto &levels = sim_.geared_hit_levels;
            list = state < 0    ? levels[0]
                   : state == 0 ? levels[u8(vars, record + 0x7c) & 15 ? 1 : 2]
                   : state < 3  ? levels[3]
                   : state < 5  ? levels[4]
                                : levels[5];
            other_list = list;
            break;
        }
        case 0x06:
            break;
        default:
            return false;
        }
        if (routine == 0x06 || routine >= 0x12) { // 0246
            if (small)
                return false;
            if (!u8(data, sim_.low(0xaf)) && object.kind == Object::aircraft &&
                object.number << 9 == u16(data, sim_.low(0x9e)) &&
                !own_aircraft(drawing, list, other_list))
                return false;
        }
    }

    // The level of detail, 145C:03BC and 5135. In a zoomed view the game
    // counts things as nearer than they are.
    const bool first = sim_.game == Game::jetfighter1;
    const double sixteenth = object.distance / 16;
    const double distance =
        raw_distance_ ? sixteenth : sixteenth * zoom_ * (drawing.flat || first ? 1 : 2);
    drawing.detail_distance = distance;
    unsigned at = list;
    bool found = false;
    if (drawing.flat) {
        for (unsigned n = 0; n < 16 && !found; ++n) {
            const int threshold = s.s16(at);
            at += 2;
            if (threshold == -1)
                return false;
            if (threshold >= 0) {
                if (threshold <= sixteenth) {
                    const unsigned next = s.u16(at);
                    if (next == 0 || next == 0xffff)
                        return false;
                    at = base + next;
                    continue;
                }
                at += 2;
            }
            drawing.header = std::uint16_t(base + s.u16(at));
            drawing.stream = std::uint16_t(at + 2);
            found = true;
        }
    } else {
        unsigned word = 0;
        for (unsigned n = 0; n < 16 && !found; ++n) {
            word = s.u16(at);
            at += 2;
            if (word == 0xffff)
                return false;
            if (!(word & 0x8000)) {
                if ((word & 0x3fff) <= distance) {
                    if (word & 0x4000)
                        at += 4;
                    else if (s.u16(at) == 0xffff)
                        return false;
                    else
                        at = base + s.u16(at);
                    continue;
                }
                if (!(word & 0x4000))
                    at += 2;
                word = s.u16(at);
                at += 2;
                if (word == 0xffff)
                    return false;
            }
            found = true;
        }
        // Solid models among the large areas have levels that stand in for
        // the near map's; bit 13 tells the two apart.
        if (object.ground ? !(word & 0x2000) && zoom_ >= 1 : bool(word & 0x2000))
            return false;
        drawing.header = std::uint16_t(base + (word & sim_.header_mask));
        drawing.stream = std::uint16_t(at);
    }
    if (!found)
        return false;

    if (sim_.game == Game::jetfighter1) // has no window patterns
        return true;
    // 3F51: the game's own scale for the place, which shifts window patterns.
    const double far =
        std::max({std::abs(object.position.x), std::abs(object.position.z), height_});
    const unsigned scale = u8(view, 0x8e5c + std::min(unsigned(far / 8192), 0xefu)) & 15;
    const auto place = [&](double relative, double eye, int cell) {
        return unsigned(int(std::floor(relative + eye - cell * near_cell + 0.5)) >> scale) & 0xffff;
    };
    drawing.place_x = place(object.position.x, eye_x_, cell_[0]);
    drawing.place_z = place(object.position.z, eye_z_, cell_[1]);
    if (kind) {
        s.put16(0x1160, std::uint16_t(building)); // the windows look there
        shape_building(s, kind, building, base, drawing.header);
    }
    return true;
}

} // namespace jf2
