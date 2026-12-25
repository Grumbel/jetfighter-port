// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model_draw.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>
#include <span>

// Native version of the simulator's model interpreter (code segment 145C of
// v1.05wp, routine 0364 for solid and 50F0 for ground objects). Comments
// give the address of the original code. docs/model_format.md describes the
// data, docs/jetfighter1.md the differences in JetFighter I, whose addresses
// begin with 12A6.

namespace jf2 {
namespace {

using u16 = std::uint16_t;
using s16 = std::int16_t;

class Decoder {
  public:
    Decoder(const Segment &segment, const Model &model, const ModelView &view, double distance,
            const Vec3 &position, DrawList &list, DecodeResult &result)
        : s_(segment), model_(model), view_(view), distance_(distance), position_(position),
          list_(list), result_(result) {}

    void draw(const Lod &lod) {
        header_ = lod.header;
        if (model_.flat) {
            vertex_size_ = 4;
            raw_ = header_ + 6;
            transform(s_.u8(header_), 0);
            polygon_list(lod.stream);
            return;
        }
        // 051F-0573: the low bits of +6 scale the vertices down.
        scale_ = std::ldexp(1.0, -(s_.u8(header_ + 6) & 15));
        const unsigned flags = s_.u8(header_ + 7);
        vertex_size_ = flags & 2 ? 4 : 6;
        raw_ = header_ + 10;
        const unsigned count = s_.u8(header_ + 8);
        transform(count, 0);
        if (flags & 8)
            vertex_runs(raw_ + count * vertex_size_, count);
        unsigned stream = lod.stream;
        // An offset to the joints of a moving aircraft may come first (0A6C).
        const unsigned first = s_.u16(stream);
        if (!(first & 0x8000) && (first & 0x3000) == 0x3000)
            stream += 2;
        draw_stream(stream);
    }

  private:
    // ---- vertices ----------------------------------------------------------
    Vec3 raw(unsigned offset) const {
        if (const auto it = moved_.find(offset); it != moved_.end())
            return it->second;
        if (vertex_size_ == 4) {
            const unsigned at = raw_ + offset / 6 * 4;
            return {double(s_.s16(at)), 0, double(s_.s16(at + 2))};
        }
        const unsigned at = raw_ + offset;
        return {double(s_.s16(at)), double(s_.s16(at + 2)), double(s_.s16(at + 4))};
    }
    void transform(unsigned count, unsigned first) {
        for (unsigned i = first; i < first + count && i < pool_.size(); ++i)
            pool_[i] = raw(6 * i) * scale_;
    }
    // Vertex references are byte offsets into a pool of 6-byte vertices.
    Vec3 &at(unsigned reference, unsigned next = 0) {
        const unsigned index = reference / 6 + next;
        if (reference % 6 || index >= pool_.size()) {
            problem("vertex reference", reference);
            return pool_.back();
        }
        return pool_[index];
    }

    // 0FF4-1335: rows of points between corners.
    void vertex_runs(unsigned from, unsigned count) {
        unsigned out = count, resume = count;
        const auto put = [&](const Vec3 &v) {
            if (out < pool_.size())
                pool_[out] = v;
        };
        const auto corner = [&] {
            const Vec3 v{double(s_.s16(from)), double(s_.s16(from + 2)), double(s_.s16(from + 4))};
            from += 6;
            return v * scale_;
        };
        for (unsigned guard = 0; guard < 32; ++guard) {
            int left = std::int8_t(s_.u8(from));
            from += 2;
            if (left < 0)
                return;
            Vec3 previous = corner();
            put(previous);
            int step = 2;
            out += unsigned(step);
            for (;;) {
                do {
                    const Vec3 next = corner();
                    const int parts = s_.s16(from);
                    from += 2;
                    for (int i = 1; i < parts; ++i, out += unsigned(step))
                        put(previous + (next - previous) * (double(i) / parts));
                    put(next);
                    out += unsigned(step);
                    previous = next;
                } while (--left > 0);
                if (step < 0)
                    break;
                // The way back fills the slots in between.
                step = -2;
                resume = out;
                const unsigned back = s_.u16(from);
                from += 2;
                if (!back)
                    break;
                out -= back & 0x8000 ? 1 : 3;
                left = std::int8_t(back & 0xff);
            }
            if (s_.s16(from) <= 0)
                return;
            out = resume;
        }
    }

    // 8D10: a ball's radius in screen pixels is its size by the distance in
    // the original's view space, where x is scaled by 168/256 and depth by
    // 128/256. The screen shows 160 x/z.
    double ball(unsigned size) const { return size * scale_ * 256 / (160.0 * 168); }

    // ---- output ------------------------------------------------------------
    void emit(Primitive::Kind kind, unsigned color, std::span<const Vec3> vertices,
              double size = 1) {
        // The largest model draws some hundred; more comes from damaged data.
        if (list_.primitives.size() - first_primitive_ > 20000) {
            if (!failed_)
                problem("too much to draw", cursor_);
            failed_ = true;
            return;
        }
        Primitive p;
        p.kind = kind;
        p.color = std::uint8_t(color);
        p.count = u16(vertices.size());
        p.first = std::uint32_t(list_.vertices.size());
        p.size = float(size);
        for (const Vec3 &v : vertices)
            list_.vertices.push_back(v + position_);
        list_.primitives.push_back(p);
    }
    void quad(unsigned color, const Vec3 &a, const Vec3 &b, const Vec3 &c, const Vec3 &d) {
        const Vec3 v[] = {a, b, c, d};
        emit(Primitive::polygon, color, v);
    }
    void line(unsigned color, const Vec3 &a, const Vec3 &b) {
        const Vec3 v[] = {a, b};
        emit(Primitive::line, color, v);
    }
    void point(unsigned color, const Vec3 &a, double size) {
        emit(Primitive::point, color, {&a, 1}, size);
    }
    // 9E3D: light dots grow with the distance alone.
    void dot_at(unsigned color, const Vec3 &a) {
        const double d = length(a - view_.eye);
        point(color, a, d < 0x180 ? large_dot : d < 0x2c0 ? medium_dot : small_dot);
    }
    double point_size() const { // 9F90
        return distance_ <= 0x30 ? large_dot : distance_ <= 0x50 ? medium_dot : small_dot;
    }

    void problem(const char *what, unsigned value) {
        if (result_.problems.size() > 8)
            return;
        char text[96];
        std::snprintf(text, sizeof text, "%s %s %04X at %04X", model_.name.c_str(), what, value,
                      cursor_);
        result_.problems.push_back(text);
    }

    // ---- tests; true means turned away -------------------------------------
    bool away_from_eye(const Vec3 &a, const Vec3 &b, const Vec3 &c) const { // 1BCF
        return dot(cross(b - a, c - a), a - view_.eye) >= 0;
    }
    bool behind_plane(unsigned plane) const { // 1B7F, a point in units and a normal
        const Vec3 p{double(s_.s16(plane)), double(s_.s16(plane + 2)), double(s_.s16(plane + 4))};
        const Vec3 n{double(s_.s16(plane + 6)), double(s_.s16(plane + 8)),
                     double(s_.s16(plane + 10))};
        return dot(p - view_.eye, n) >= 0;
    }
    bool behind_axis(unsigned flags, unsigned vertex) const { // 1C78
        const Vec3 v = raw(vertex) * scale_;
        const unsigned axis = flags >> 10 & 3;
        const bool beyond = axis == 1   ? view_.eye.y >= v.y
                            : axis == 2 ? view_.eye.x >= v.x
                                        : view_.eye.z >= v.z;
        return beyond == bool(flags & 0x1000);
    }
    // 1B68: the flag word after a polygon's vertices says how to test it.
    bool turned_away(unsigned flags, unsigned after_flags, const Vec3 &a, const Vec3 &b,
                     const Vec3 &c) const {
        if (flags & 0x0c00)
            return behind_axis(flags, s_.u16(after_flags - 4) & 0x3fff);
        if (flags & 0x3000)
            return behind_plane(model_.base + s_.u16(after_flags + 2));
        return away_from_eye(a, b, c);
    }

    // 5BF6-5EE9: a color between two shades of a ramp.
    unsigned shade(unsigned normal_at, unsigned shades, unsigned vertices, bool back) const {
        Vec3 n{double(s_.s16(normal_at)), double(s_.s16(normal_at + 2)),
               double(s_.s16(normal_at + 4))};
        const Vec3 a = raw(s_.u16(vertices)) * scale_, b = raw(s_.u16(vertices + 2)) * scale_;
        // 5F75: files leave the normal zero, the game fills it in.
        if (n.x == 0 && n.y == 0 && n.z == 0)
            n = cross(b - a, raw(s_.u16(vertices + 4) & 0x3fff) * scale_ - a);
        n = normalize(n);
        if (back)
            n = n * -1;
        const Vec3 light = normalize(view_.sunlight);
        const double base = s_.u16(shades), full = s_.u8(shades + 2);
        double color = base;
        const double facing = dot(light, n);
        if (facing < 0) {
            const double diffuse = -facing;
            const Vec3 view = normalize((a + b) * 0.5 - view_.eye);
            const Vec3 reflected = light - n * (2 * facing);
            const double shine = std::max(0.0, -dot(reflected, view));
            const double mix = std::min(0.5, diffuse * 8);
            color = std::round(base + (full - base) * (diffuse + (shine - diffuse) * mix));
        }
        if (color > 0x1a) // 5EC6
            color = std::max(0x1b + 0.0, color - ((0x100 - (view_.brightness >> 8)) >> 5));
        return unsigned(std::clamp(color, 0.0, 255.0));
    }

    // 6CF5 and 6E77: moves the corners of the roof that are the outline of the
    // shadow along the light to the ground, into the vertices from 8 or 12 on.
    // The polygons that need them follow, one set for each quadrant the light
    // can come from (6C7D, 6DD2). Without sun all four are skipped.
    void building_shadow(unsigned &p, bool tall) {
        static constexpr std::uint8_t low_corners[4][3] = {
            {0, 4, 7}, {4, 7, 5}, {7, 5, 0}, {5, 0, 4}};
        static constexpr std::uint8_t tall_corners[4][5] = {
            {0, 6, 7, 11, 9}, {7, 11, 9, 8, 0}, {11, 9, 8, 0, 6}, {8, 0, 6, 7, 11}};
        const unsigned size = tall ? 0x38 : 0x1c;
        const Vec3 &light = view_.shadow;
        if (light.y >= 0) {
            p += 4 * size;
            return;
        }
        const unsigned quadrant = light.x < 0 ? (light.z < 0 ? 0 : 1) : (light.z < 0 ? 3 : 2);
        const auto corner = [&](unsigned i) -> Vec3 {
            return at(0, tall ? tall_corners[quadrant][i] : low_corners[quadrant][i]);
        };
        const Vec3 first = corner(0), move = light * (-first.y / light.y);
        for (unsigned i = 0; i < (tall ? 5u : 3u); ++i)
            at(0, (tall ? 12 : 8) + i) = corner(i) + move;
        p += quadrant * size;
    }

    // 60E0: polygons between the aircraft's vertices, brought to the level of
    // its origin and then moved along the light to the ground. Each has the
    // altitude it is left out above, and with it all that follow.
    void aircraft_shadow(unsigned &p) {
        const double fall = -dot(view_.aircraft_shadow, view_.up);
        const bool drawn = view_.altitude >= 0 && fall > 0;
        const Vec3 move = drawn ? view_.aircraft_shadow * (view_.altitude / fall) : Vec3{};
        std::array<Vec3, 64> v;
        for (unsigned guard = 0; guard < 64; ++guard) {
            const int limit = s_.s16(p);
            p += 2;
            if (limit < 0 || !drawn || view_.altitude > limit)
                return;
            const unsigned count = s_.u16(p), any_side = s_.u16(p + 2);
            p += 4;
            if (count < 3 || count > v.size()) {
                problem("shadow", count);
                return;
            }
            for (unsigned i = 0; i < count; ++i, p += 2) {
                const Vec3 &a = at(s_.u16(p));
                v[i] = a - view_.up * dot(a, view_.up) + move;
            }
            if (any_side || dot(cross(v[1] - v[0], v[2] - v[0]), view_.up) >= 0)
                emit(Primitive::polygon, 0, {v.data(), count});
        }
    }

    // ---- draw stream, 1335-1664 --------------------------------------------
    void draw_stream(unsigned at_) {
        unsigned p = at_;
        for (unsigned guard = 0; guard < 4000; ++guard) {
            cursor_ = u16(p);
            const unsigned word = s_.u16(p);
            p += 2;
            if (word == 0xffff)
                return;
            if (word & 0x8000) {
                if (!lists(word, p))
                    return;
                continue;
            }
            if (word & 0x1000) { // 1368
                std::vector<u16> order;
                sort_parts(p + 2, order, 0);
                for (const u16 entry : order) {
                    if (entry == 0xffff)
                        return;
                    if (!(entry & 0x8000)) {
                        problem("part", entry);
                        return;
                    }
                    if (!lists(entry, p))
                        return;
                }
                return;
            }
            // 1491: a dividing plane. The far side's branch leads to the
            // near side's.
            const unsigned flags = s_.u16(p);
            p += 2;
            bool away = false;
            if ((flags & 0xfc00) == 0xfc00) { // a jump
            } else if (flags & 0x0c00) {
                away = behind_axis(flags, word);
            } else if (flags & 0x2000) {
                away = behind_plane(p);
                p += 12;
            } else {
                away = away_from_eye(at(word), at(s_.u16(p)), at(s_.u16(p + 2)));
                p += 4;
            }
            p = model_.base + s_.u16(p + (away ? 2 : 0));
        }
        problem("endless stream", at_);
    }

    // 15B8: one polygon list, or a list of them. False ends the object.
    bool lists(unsigned word, unsigned &p) {
        const auto target = [&](unsigned w, unsigned &cursor) -> unsigned {
            if (!(w & 0x1000))
                return model_.base + (w & 0xfff);
            const unsigned offset = s_.u16(cursor);
            cursor += 2;
            return model_.file_base + offset;
        };
        if (word & 0x2000) {
            polygon_list(target(word, p));
            return false;
        }
        unsigned entry = target(word, p);
        for (unsigned guard = 0; guard < 400; ++guard) {
            const unsigned w = s_.u16(entry);
            entry += 2;
            if (w == 0xffff)
                break;
            polygon_list(target(w, entry));
            if (w & 0x8000)
                break;
        }
        return !(word & 0x4000);
    }

    // 1392-140D: parts of an aircraft, each {normal, point, parent, two
    // children}, walked from back to front.
    void sort_parts(unsigned node, std::vector<u16> &order, unsigned depth) {
        if (depth > 32 || order.size() > 200) {
            problem("part tree", node);
            return;
        }
        const Vec3 n{double(s_.s16(node)), double(s_.s16(node + 2)), double(s_.s16(node + 4))};
        const Vec3 at_{double(s_.s16(node + 6)), double(s_.s16(node + 8)),
                       double(s_.s16(node + 10))};
        const bool front = dot(view_.eye - at_ * scale_, n) >= 0;
        for (const unsigned child : {front ? 0x10u : 0x0eu, front ? 0x0eu : 0x10u}) {
            const unsigned at_child = model_.base + (s_.u16(node + child) & 0x7fff);
            const u16 word = s_.u16(at_child);
            if (word & 0x1000 && word != 0xffff)
                sort_parts(at_child + 2, order, depth + 1);
            else
                order.push_back(word);
        }
    }

    // ---- polygon lists, 1759-1803 and 528B-531F ------------------------------
    void polygon_list(unsigned p) {
        keep_going_ = false;
        for (unsigned guard = 0; guard < 2000; ++guard) {
            cursor_ = u16(p);
            unsigned word = s_.u16(p);
            p += 2;
            if (!(word & 0x8000)) {
                if (word != 0x7fff) { // a distance band
                    if (word & 1) {
                        problem("band", word);
                        return;
                    }
                    const unsigned next = s_.u16(p);
                    p += 2;
                    if (model_.flat) {
                        if (word >= distance_) {
                            if (next >> 8 != 0xff)
                                p += 2;
                        } else {
                            if (next & 0x8000 || next < distance_)
                                return;
                            p = s_.u16(p);
                            continue;
                        }
                    } else if (word >= distance_) {
                        if (!(next & 0x8000))
                            return;
                    } else if (next & 0x8000 || next < distance_)
                        return;
                }
                const int count = s_.s16(p);
                p += 2;
                if (count > 0) {
                    const unsigned offset = s_.u16(p);
                    p += 2;
                    transform(unsigned(count), offset / vertex_size_);
                }
                word = s_.u16(p);
                p += 2;
            } else if (word == 0xffff)
                return;
            const bool last = word & 0x4000;
            // A polygon that is turned away hides the rest of its list.
            if (!operation(word & 0x3fff, p) && !keep_going_ && !model_.flat)
                return;
            if (last || failed_)
                return;
        }
        problem("endless list", p);
    }

    // 12A6:15F2: as turned_away, but what a plane's flags refer to follows them
    // at once.
    bool early_away(unsigned flags, unsigned &p, std::span<const Vec3> v) const {
        if (flags & 0x0c00)
            return behind_axis(flags, s_.u16(p - 4) & 0x3fff);
        if (flags & 0x3000) {
            p += 2;
            return behind_plane(model_.base + s_.u16(p - 2));
        }
        return away_from_eye(v[0], v[1], v[2]);
    }
    // 12A6:5309 and 53BF: the flags have the color in their low byte, that of the
    // back comes last. False: nothing to see.
    bool early_color(unsigned &p, std::span<const Vec3> v, unsigned &color) const {
        const unsigned flags = s_.u16(p);
        p += 2;
        color = flags & 0xff;
        if (flags & 0x8000)
            return true;
        const bool away = early_away(flags, p, v);
        if (!(flags & 0x4000))
            return !away;
        if (away)
            color = s_.u16(p) & 0xff;
        p += 2;
        return true;
    }

    // The words after a polygon's vertices: flags, then what color to use.
    bool finish_polygon(unsigned &p, unsigned references, std::span<const Vec3> v) { // 5B0B
        if (first_game_) {
            unsigned color = 0;
            const bool seen = early_color(p, v, color);
            if (seen)
                emit(Primitive::polygon, color, v);
            return seen;
        }
        const unsigned flags = s_.u16(p);
        p += 2;
        const bool lit = flags & 0x40, two_sided = flags & 0x4000;
        unsigned color;
        if (flags & 0x8000) {
            if (lit) {
                color = shade(p, p + 6, references, false);
                p += 10;
            } else {
                color = s_.u16(p);
                p += 2;
            }
        } else if (!turned_away(flags, p, v[0], v[1], v[2])) {
            if (lit) {
                color = shade(p, p + 6, references, false);
                p += two_sided ? 14 : 10;
            } else {
                color = s_.u16(p);
                p += two_sided || (!(flags & 0x0c00) && flags & 0x3000) ? 4 : 2;
            }
        } else if (two_sided) {
            if (lit) {
                color = shade(p, p + 10, references, true);
                p += 14;
            } else {
                color = s_.u16(p + 2);
                p += 4;
            }
        } else {
            p += lit ? 10 : (!(flags & 0x0c00) && flags & 0x3000) ? 4 : 2;
            return false;
        }
        emit(Primitive::polygon, color & 0xff, v);
        return true;
    }

    // v, v, v | 8000
    unsigned read_vertices(unsigned &p, std::array<Vec3, 64> &v) {
        unsigned count = 0;
        for (;;) {
            const unsigned reference = s_.u16(p);
            p += 2;
            if (count < v.size())
                v[count++] = at(reference & 0x7fff);
            if ((reference & 0x8000 && count > 2) || count == v.size())
                return count;
        }
    }
    // Pairs of vertices, the last one marked, moved by offset.
    void lines(unsigned color, unsigned &p, const Vec3 &offset) {
        for (unsigned guard = 0; guard < 200; ++guard) {
            const unsigned a = s_.u16(p), b = s_.u16(p + 2);
            p += 4;
            line(color, at(a) - offset, at(b & 0x7fff) - offset);
            if (b & 0x8000)
                return;
        }
    }
    // Rows of boxes: v0-v3 one side, v1-v3 the pitch, v2-v3 the other side.
    void boxes(unsigned color, unsigned &p, int near_limit, int small_limit) { // 9BB1
        const unsigned v = s_.u16(p);
        const int rows = s_.s16(p + 2);
        p += 4;
        const Vec3 f = at(v) - at(v, 3), w = at(v, 1) - at(v, 3), h = at(v, 2) - at(v, 3);
        for (int row = 0; row < std::max(rows, 1); ++row) {
            const int columns = std::max<int>(s_.s16(p), 1);
            p += 2;
            for (int i = 0; i < columns; ++i) {
                const Vec3 q = at(v, unsigned(3 + row)) + w * (i / 2.0);
                if (near_limit >= distance_)
                    quad(color, q, q + f, q + h + f, q + h);
                else
                    point(color, q, small_limit < distance_ ? small_dot : large_dot);
            }
        }
    }
    // 8857: windows in rows and columns, one if its bit is set in the pattern
    // and in the word for the darkness.
    void lit_windows(unsigned p, bool second, bool points) {
        const auto &lights = view_.window_lights;
        const unsigned number = s_.u16(p + 4);
        if (view_.brightness >= 0xd000 || !details_ || !(s_.u16(details_ + 0x10) & 2) ||
            number > 4 || lights.size() < window_lights_size)
            return;
        const auto count = [&](unsigned i) {
            const unsigned value = own_windows_ ? windows_[i] : s_.u16(details_ + 0x28 - 2 * i);
            return int(std::int8_t(value & 0xff));
        };
        const int rows = std::max(count(second ? 1 : 0), 1), columns = std::max(count(2) - 1, 2);
        const unsigned v = s_.u16(p + 2);
        const Vec3 a = at(v), b = at(v, 1) - a, c = at(v, 2) - a;
        const Vec3 down = points ? b : at(v, 3) - a, along = points ? c : at(v, 4) - a;
        const auto word = [&](unsigned offset) -> unsigned {
            return offset + 1 < lights.size() ? lights[offset] | lights[offset + 1] << 8 : 0;
        };
        const auto bit = [](unsigned of, unsigned i) { return of >> (15 - (i & 15)) & 1; };
        const unsigned night = view_.brightness ? 0x10000 - view_.brightness : 0xffff;
        const unsigned dark = word(window_patterns_size + (night >> 12) * 2);
        // 8B68 and, for distant points, 8B72: where each of five patterns is.
        static constexpr std::uint8_t places[2][5] = {{0, 0, 0, 0, 0x80}, {0, 0, 0, 0x40, 0xc0}};
        const bool far = points && distance_ >= 0xa0, large = distance_ < 0x78;
        const unsigned pattern = places[far][number] + (view_.place_z & 3) * 2;
        const unsigned color = s_.u16(p) + (points && large);
        for (int row = 0; row < rows; ++row)
            for (int i = 0; i < columns; ++i) {
                // The first row changes to the pattern's second half one later.
                const unsigned half = unsigned(row || !i ? i : i - 1) / 16;
                const unsigned lit = word(pattern + unsigned(row) * 2 + half * 32);
                if (!bit(dark, unsigned(i)) || !bit(lit, unsigned(i) + (view_.place_x & 3)))
                    continue;
                const Vec3 o = a + down * row + along * i;
                if (points) {
                    point(color & 0xff, o, large ? large_dot : small_dot);
                    continue;
                }
                const Vec3 window[] = {o, o + b, o + c, o + c - b};
                emit(Primitive::polygon, color & 0xff, window);
            }
    }
    // Runway stripes: every other one from one end, the rest from the other.
    void stripes(unsigned color, unsigned &p) { // 993F
        const unsigned v = s_.u16(p);
        const int count = std::max<int>(s_.s16(p + 2), 1);
        p += 4;
        const Vec3 f = at(v) - at(v, 2), w = at(v, 1) - at(v, 2);
        const Vec3 a = at(v, 2), b = at(v, 3), a2 = a - w * 0.5 + f, b2 = b - w * 0.5 + f;
        for (int i = 0; i < count; ++i) {
            const Vec3 k = w * (i / 2.0);
            quad(color, a + k, a + k + f, b + k + f, b + k);
        }
        for (int i = 0; i < count; ++i) {
            const Vec3 k = w * (i / 2.0);
            quad(color, a2 - k, a2 - k - f, b2 - k - f, b2 - k);
        }
    }
    // The visible side of a pyramid, by the direction of its base's diagonal.
    bool far_diagonal(unsigned a, unsigned b) const { // 7796
        const Vec3 d = raw(a) - raw(b & 0x7fff);
        const Vec3 c = raw(a) * scale_ - view_.eye;
        return (d.x * c.x + d.z * c.z < 0) == bool(b & 0x8000);
    }
    bool light_faces_eye(unsigned p) const { // 940C
        Vec3 along = raw(s_.u16(p + 2)) - raw(s_.u16(p));
        Vec3 to_eye = view_.eye - raw(s_.u16(p)) * scale_;
        along.y = to_eye.y = 0;
        const double c = dot(normalize(along), normalize(to_eye));
        if (c >= 0 && !(s_.u16(p + 6) & 0xff))
            return false;
        const double tenths = std::acos(std::min(1.0, std::abs(c))) * 1800 / 3.14159265358979;
        return tenths <= s_.s16(p + 4);
    }

    bool operation(unsigned op, unsigned &p);
    std::optional<bool> early_operation(unsigned op, unsigned &p);
    void wings(unsigned reference, bool tail);
    void aircraft_vertices(unsigned v);
    void structure_vertices(unsigned op);
    void swing_vertices(unsigned v);

    const Segment &s_;
    const Model &model_;
    const ModelView &view_;
    const double distance_;
    const bool first_game_ = model_.game == Game::jetfighter1;
    const Vec3 position_;
    DrawList &list_;
    DecodeResult &result_;
    unsigned header_ = 0, raw_ = 0, vertex_size_ = 6;
    double scale_ = 1;
    std::array<Vec3, 256> pool_{};
    std::map<unsigned, Vec3> moved_; // raw vertices replaced by a list
    const std::size_t first_primitive_ = list_.primitives.size();
    bool keep_going_ = false, failed_ = false;
    // Parameters of a building: which details it has and its windows. The game
    // chooses them, and the shape with them, for each city building it draws;
    // 0 in data from a file, whose only shape fits none of them.
    unsigned details_ = first_game_ ? 0 : s_.u16(0x1160);
    std::array<unsigned, 3> windows_{};
    bool own_windows_ = false;
    double cos_ = 1, sin_ = 0; // of the last part turned
    void turn_to(double degrees) {
        cos_ = std::cos(degrees * std::numbers::pi / 180);
        sin_ = std::sin(degrees * std::numbers::pi / 180);
    }
    unsigned cursor_ = 0;
};

// Reads the operation's arguments at p and leaves p behind them. False: the
// rest of the list is not drawn.
bool Decoder::operation(unsigned op, unsigned &p) {
    const auto arg = [&](unsigned i) { return unsigned(s_.u16(p + 2 * i)); };
    const auto color = [&](unsigned i) { return arg(i) & 0xff; };
    std::array<Vec3, 64> v;
    if (first_game_)
        if (const auto done = early_operation(op, p))
            return *done;
    // JetFighter I has a color where JetFighter II has a place in its table.
    const auto own_color = [&](unsigned later, unsigned early) {
        return first_game_ ? early : later;
    };
    switch (op) {
    case 0x00:
        return true;
    case 0xe4: // the same, only on a tall building: the red lights on its roof
        if (!details_ || !(s_.u16(details_ + 0x10) & 4)) {
            p += 4;
            return true;
        }
        [[fallthrough]];
    case 0x02: // point: vertex, color
        point(color(1), at(arg(0)), point_size());
        p += 4;
        return true;
    case 0x74:
        point(color(1), at(arg(0)), medium_dot);
        p += 4;
        return true;
    case 0x04: // line: two vertices, color
    case 0x60:
    case 0xb0:
        line(color(2), at(arg(0)), at(arg(1)));
        p += 6;
        return true;
    case 0x06: { // polygon: vertices, flags, color
        const unsigned references = p, count = read_vertices(p, v);
        return finish_polygon(p, references, {v.data(), count});
    }
    case 0x08:
        aircraft_shadow(p); // always the last of its list
        return true;
    case 0x0c: { // hatching between two edges
        const int count = std::min<int>(s_.s16(p), 32);
        const Vec3 a = at(arg(1)), b = at(arg(2)), c = at(arg(3)), d = at(arg(4));
        for (int i = 1; i < count; ++i) {
            const double t = double(i) / count;
            line(color(5), a + (b - a) * t, c + (d - c) * t);
        }
        p += 12;
        return true;
    }
    case 0x0e: { // side of a pyramid: color, base diagonal, tip, base
        const Vec3 tip = at(arg(3));
        const unsigned b = arg(4);
        v[0] = tip;
        if (far_diagonal(arg(1), arg(2))) {
            v[1] = at(b);
            v[2] = at(b, 2);
        } else {
            v[1] = at(b, 1);
            v[2] = at(b, 2) - at(b, 1) + at(b);
        }
        emit(Primitive::polygon, color(0), {v.data(), 3});
        p += 10;
        return true;
    }
    case 0x10: { // the same, moved by an edge
        const Vec3 d = at(arg(1), 1) - at(arg(1));
        const unsigned b = arg(5);
        v[0] = at(arg(4)) - d;
        if (far_diagonal(arg(2), arg(3))) {
            v[1] = at(b, 3);
            v[2] = at(b, 3) + at(b, 2) - at(b);
        } else {
            v[1] = at(b, 3) + at(b, 1) - at(b);
            v[2] = at(b, 3) + at(b, 2) - at(b, 1);
        }
        emit(Primitive::polygon, color(0), {v.data(), 3});
        p += 12;
        return true;
    }
    case 0x12:   // roof edge, only from less than 256 units above
    case 0x14: { // and its opposite side
        const unsigned a = arg(1);
        if (view_.eye.y > 0 && view_.eye.y <= 256) {
            if (op == 0x12)
                quad(color(0), at(a), at(a, 1), at(a, 2), at(a) - at(a, 1) + at(a, 2));
            else {
                const Vec3 e = at(a, 1) - at(a), f = at(a, 2) - at(a, 1);
                quad(color(0), at(a, 3), at(a, 3) + e, at(a, 3) + e + f, at(a, 3) + f);
            }
        }
        p += 4;
        return true;
    }
    case 0x16: // lines between successive vertices: count and color, vertex
        for (unsigned i = 0; i < std::max(arg(0) >> 8 & 0x3f, 1u); ++i)
            line(color(0), at(arg(1), 2 * i), at(arg(1), 2 * i + 1));
        p += 4;
        return true;
    case 0x18: { // the same, moved by an edge
        const Vec3 d = at(arg(1), 1) - at(arg(1));
        for (unsigned i = 0; i < std::max(arg(0) >> 8 & 0x3f, 1u); ++i)
            line(color(0), at(arg(2), 2 * i) - d, at(arg(2), 2 * i + 1) - d);
        p += 6;
        return true;
    }
    case 0xb2:   // left out in low video modes
    case 0x1a: { // lines: color, pairs
        const unsigned c = color(0);
        p += 2;
        lines(c, p, {});
        return true;
    }
    case 0xe8: { // the second color is for VGA
        const unsigned c = color(1);
        p += 4;
        lines(c, p, {});
        return true;
    }
    case 0x1c: { // lines moved by an edge
        const unsigned c = color(0);
        const Vec3 d = at(arg(1), 1) - at(arg(1));
        p += 4;
        lines(c, p, d);
        return true;
    }
    case 0x1e:   // parallelogram with a dark back: color, unused, 3 vertices
    case 0x20: { // the same from an edge: color, vertex, edge, vertex
        const bool edge = op == 0x20;
        const Vec3 d = edge ? at(arg(2)) - at(arg(2), 1) : Vec3{};
        v[0] = at(arg(edge ? 1 : 2));
        v[1] = edge ? v[0] + d : at(arg(3));
        v[3] = edge ? at(arg(3)) : Vec3{};
        v[2] = edge ? v[3] + d : at(arg(4));
        if (!edge)
            v[3] = v[2] - v[1] + v[0];
        const bool away = away_from_eye(v[0], v[1], v[2]);
        emit(Primitive::polygon, away != edge && !first_game_ ? 0xba : color(0), {v.data(), 4});
        p += edge ? 8 : 10;
        return true;
    }
    case 0x24: // quads until a negative word
        for (unsigned guard = 0; guard < 200 && !(arg(0) & 0x8000); ++guard, p += 8)
            quad(own_color(0x75, 8), at(arg(0)), at(arg(1)), at(arg(2)), at(arg(3)));
        p += 2;
        return true;
    case 0xb4:   // left out in low video modes, as B6 is
    case 0x26: { // stripes as lines: color, vertex, count
        const unsigned a = arg(1);
        const int count = std::max<int>(s_.s16(p + 4), 1);
        const Vec3 f = at(a) - at(a, 2), w = at(a, 1) - at(a, 2);
        const Vec3 b = at(a, 2) - w * 0.5 + f;
        for (int i = 0; i < count; ++i)
            line(color(0), at(a, 2) + w * (i / 2.0), at(a, 2) + w * (i / 2.0) + f);
        for (int i = 0; i < count; ++i)
            line(color(0), b - w * (i / 2.0), b - w * (i / 2.0) - f);
        p += 6;
        return true;
    }
    case 0x28:
        stripes(own_color(0x7a, 7), p);
        return true;
    case 0x40: {
        const unsigned c = color(0);
        p += 2;
        stripes(c, p);
        return true;
    }
    case 0x2a:
        boxes(own_color(0x7a, 7), p, 0x7fff, 0);
        return true;
    case 0x72: {
        const unsigned c = color(0);
        p += 2;
        boxes(c, p, 0x7fff, 0);
        return true;
    }
    case 0xde: { // boxes that become points: two distances
        const int box = s_.s16(p), large = s_.s16(p + 2);
        p += 4;
        boxes(view_.night ? 0xa0 : 0x75, p, box, large);
        return true;
    }
    case 0xb6:
    case 0x2c: { // rows of parallel lines: color, vertex, rows, counts
        const unsigned c = color(0), a = arg(1);
        const int rows = std::max<int>(s_.s16(p + 4), 1);
        p += 6;
        const Vec3 u = at(a) - at(a, 2), h = at(a, 1) - at(a, 2);
        for (int row = 0; row < rows; ++row) {
            const int count = std::max<int>(s_.s16(p), 1);
            p += 2;
            for (int i = 0; i < count; ++i) {
                const Vec3 q = at(a, unsigned(2 + row)) + u * (i / 2.0);
                line(c, q, q + h);
            }
        }
        return true;
    }
    case 0x2e: { // runway threshold: color, vertex, count
        const unsigned a = arg(1);
        const Vec3 f = (at(a, 1) - at(a, 3)) * 1.5 + at(a) - at(a, 3), h = at(a, 2) - at(a, 3);
        for (unsigned i = 0; i < std::max(arg(2) & 0xff, 1u); ++i) {
            const Vec3 q = at(a, 3 + i);
            quad(color(0), q, q + f, q + f + h, q + h);
        }
        p += 6;
        return true;
    }
    case 0x30:   // polygon: count, vertices, color; any side
    case 0x32:   // count, color; the first vertices
    case 0x34: { // count, vertex; successive vertices
        const unsigned count = std::clamp(arg(0), 3u, 64u);
        for (unsigned i = 0; i < count; ++i)
            v[i] = op == 0x30 ? at(arg(1 + i)) : op == 0x32 ? at(0, i) : at(arg(1), i);
        p += op == 0x30 ? 4 + 2 * arg(0) : 4;
        const unsigned c = op == 0x34 ? own_color(0x75, 8) : s_.u8(p - 2);
        emit(Primitive::polygon, c, {v.data(), count});
        return true;
    }
    case 0x36: // parallelogram: color, first of three vertices
    case 0x3c: {
        const unsigned a = arg(1);
        quad(color(0), at(a), at(a, 1), at(a, 2), at(a) - at(a, 1) + at(a, 2));
        p += 4;
        return true;
    }
    case 0x3e:
        p += 2;
        return true; // hides bridge parts from an eye near the ground
    case 0x42:
        return true; // ends the object for a sinking ship
    case 0x44: {     // box corners: vertex, shift
        const unsigned a = arg(0);
        const Vec3 d = (at(a, 2) - at(a, 3)) * std::ldexp(1.0, std::int8_t(arg(1) & 0xff));
        at(a, 8) = at(a, 3) - d;
        at(a, 9) = at(a, 8) + at(a, 2) - at(a, 1);
        p += 2;
        [[fallthrough]];
    }
    case 0x46: { // the four far corners of a box from four near ones
        const unsigned a = op == 0x46 ? arg(0) : s_.u16(p - 2);
        const Vec3 e = at(a) - at(a, 1), f = at(a, 2) - at(a, 1);
        at(a, 4) = at(a, 2) + e;
        at(a, 5) = at(a, 3) + e;
        at(a, 6) = at(a, 3) + f;
        at(a, 7) = at(a, 6) + e;
        p += 2;
        return true;
    }
    case 0x48: { // a taller box
        const unsigned a = arg(0);
        const Vec3 d = (at(a, 4) - at(a, 3)) * std::ldexp(1.0, std::int8_t(arg(1) & 0xff));
        at(a, 12) = at(a, 4) + d;
        at(a, 13) = at(a, 12) + at(a, 3) - at(a, 2);
        p += 2;
        [[fallthrough]];
    }
    case 0x4a: {
        const unsigned a = op == 0x4a ? arg(0) : s_.u16(p - 2);
        const Vec3 e = at(a) - at(a, 1), f = at(a, 2) - at(a, 1);
        for (unsigned i = 0; i < 4; ++i)
            at(a, 6 + i) = at(a, 2 + i) + e;
        at(a, 10) = at(a, 5) + f;
        at(a, 11) = at(a, 10) + e;
        p += 2;
        return true;
    }
    case 0xdc: {
        const unsigned a = arg(0);
        const Vec3 e = at(a) - at(a, 1), f = at(a, 2) - at(a, 1);
        at(a, 25) = at(a, 3) - at(a, 1) + at(a, 4);
        at(a, 21) = at(a, 2) + e;
        at(a, 24) = at(a, 3) + e;
        at(a, 22) = at(a, 3) + f;
        at(a, 23) = at(a, 22) + e;
        p += 2;
        return true;
    }
    case 0xe6: { // copy a shape: from, to, count
        const unsigned from = arg(0), to = arg(1);
        const Vec3 d = at(to) - at(from);
        for (unsigned i = 0; i < std::min(arg(2), 128u); ++i)
            at(to, i) = at(from, i) + d;
        p += 6;
        return true;
    }
    case 0x4c:
    case 0x5a:
    case 0x70:
    case 0x80:
        structure_vertices(op);
        return true;
    case 0x76:
    case 0x7a:
        aircraft_vertices(arg(0));
        p += 2;
        return true;
    case 0x4e: { // the visible sides of a box: two side colors, top
        const Vec3 a = at(0, 0), b = at(0, 1), c = at(0, 2), d = at(0, 3), e = a - b;
        const double ex = view_.eye.x, ez = view_.eye.z;
        const unsigned side = color(std::abs(ez) > std::abs(ex) ? 1 : 0);
        if ((ex < 0) != (ez < 0)) {
            quad(side, c, d, d + e, c + e);
            quad(color(2), a, c + e, c + e + (d + e) - a, d + e);
        } else {
            const Vec3 q = d + c - b, top = q + e;
            quad(side, a, b, q, top);
            quad(color(2), a, c + e, top, top - (c + e) + a);
        }
        p += 6;
        return true;
    }
    case 0x52:
        for (unsigned i = 0; i < 3; ++i)
            windows_[i] = s_.u16(p + 2 * i);
        details_ = 0x6ac2;
        own_windows_ = true;
        p += 6;
        return true;
    case 0x54:
        return true;
    case 0xd0: // lit windows of a building at night
    case 0xd2:
    case 0xe0: // the same from farther away, as points
    case 0xe2:
        lit_windows(p, op & 2, op >= 0xe0);
        p += 6;
        return true;
    case 0x62: // point on a surface: three vertices, flags, color
        if (!turned_away(arg(3), p + 10, at(arg(0)), at(arg(1)), at(arg(2))))
            point(color(4), at(arg(0)), point_size());
        p += 10;
        return true;
    case 0x64: { // by gear position: two sizes to skip
        const unsigned a = arg(0), b = arg(1), gear = view_.gear;
        p += 4;
        if (gear == 1)
            p += a;
        if (gear > 1 && gear <= 6)
            p += 2 * a + (gear - 1) * b;
        return true;
    }
    case 0x84:
        p += 2 + (view_.gear >= 3 && view_.gear <= 6 ? arg(0) : 0);
        return true;
    case 0x66:
        p += 2 + (view_.engine_out ? arg(0) : 0);
        return true;
    case 0x68: { // a hinged panel: shift, edge, vertex
        const Vec3 d = at(arg(2)) - at(arg(1));
        const unsigned a = arg(3);
        const double half = std::ldexp(1.0, -int(arg(0) & 0xff));
        at(a, 3) = at(a) + d;
        at(a, 4) = at(a, 1) + d * half;
        at(a, 5) = at(a, 2) + d * half;
        p += 8;
        return true;
    }
    case 0x6a: { // three copies of a five-sided shape, then a jump
        const unsigned a = arg(0), b = arg(1);
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned k = 0; k < 5; ++k)
                at(a, 30 + 5 * i + k) = at(a, 1 + k) + at(b, i) - at(a);
        p += 6 + arg(2);
        return true;
    }
    case 0x6c:
        p += view_.canopy_closed ? 2 : 0;
        return true; // one operation less
    case 0x6e: {     // polygons behind each other: table, offsets
        const unsigned table = first_game_ ? arg(0) : p + arg(0);
        p += 2;
        for (unsigned guard = 0; guard < 200; ++guard) {
            const unsigned entry = s_.u16(p);
            p += 2;
            if (entry & 0x8000)
                break;
            unsigned q = table + entry;
            const unsigned count = read_vertices(q, v);
            if (first_game_) {
                unsigned c = 0;
                if (early_color(q, v, c))
                    emit(Primitive::polygon, c, {v.data(), count});
                continue;
            }
            const unsigned flags = s_.u16(q);
            q += 2;
            unsigned c = s_.u16(q);
            if (!(flags & 0x8000) && turned_away(flags, q, v[0], v[1], v[2])) {
                if (!(flags & 0x4000))
                    continue;
                c = s_.u16(q + 2);
            }
            emit(Primitive::polygon, c & 0xff, {v.data(), count});
        }
        return true;
    }
    case 0x7c: { // ball: vertex, color, radius
        const Vec3 c = at(arg(0));
        emit(Primitive::disc, color(1), {&c, 1}, ball(arg(2)));
        p += 6;
        return true;
    }
    case 0x8e: // balls, the last one marked in its radius
        for (unsigned guard = 0; guard < 64; ++guard, p += 6) {
            const Vec3 c = at(arg(0));
            const unsigned radius = arg(2);
            emit(Primitive::disc, color(1), {&c, 1}, ball(radius & 0x7fff));
            if (radius & 0x8000)
                break;
        }
        p += 6;
        return true;
    case 0x7e:
        return true;
    case 0x86: { // skip a block when a surface is turned away
        const bool away = turned_away(arg(3), p + 8, at(arg(0)), at(arg(1)), at(arg(2)));
        p += away ? 28 : 8;
        return true;
    }
    case 0x88:
        p += 0x38 * (view_.frame & 15);
        return true; // one of 16 steps
    case 0x8a: {     // parallelogram with flags and color as in 06
        const unsigned references = p;
        for (unsigned i = 0; i < 3; ++i)
            v[i] = at(arg(i));
        v[3] = v[2] - v[1] + v[0];
        p += 6;
        return finish_polygon(p, references, {v.data(), 4});
    }
    case 0x8c: { // one of 40 steps of an explosion, by its age
        const unsigned age = view_.age < 0 ? view_.frame & 0x7f : unsigned(view_.age);
        if (age > 0x80) // burnt out: the word that follows ends the list
            return true;
        const int phase = int(age & 7) - 1;
        p += 2 + (phase <= 0 ? 0u : phase <= 2 ? 0x86u : phase <= 4 ? 0x10cu : 0x192u);
        if (age < 12)
            p += 0x26 + 8 * ((11 - age) / 2);
        if (age > 0x74)
            p += 0x56 + 8 * ((age - 0x74) / 2);
        return true;
    }
    case 0x98:
        p += 2;
        return true; // a counter at 7B79:2DCE below 6, probably the tail hook
    case 0x9a:
        return true;
    case 0xae:
        p += 2 + (view_.outside ? 0 : arg(0));
        return true; // only seen from outside views
    case 0xa2:
    case 0xa4: { // turn about the y axis: vertex, pivot, result, its mirror image
        if (op == 0xa2)
            turn_to(view_.sweep_angle);
        const Vec3 r = raw(arg(0));
        const Vec3 q = raw(arg(1)) + Vec3{cos_ * r.x + sin_ * r.z, r.y, cos_ * r.z - sin_ * r.x};
        const Vec3 one{q.x, raw(arg(2)).y, q.z}, other{-q.x, raw(arg(3)).y, q.z};
        moved_[arg(2)] = one;
        moved_[arg(3)] = other;
        p += 8;
        return true;
    }
    case 0xa6: // turn about the x axis: vertex, pivot, result
    case 0xa8:
    case 0xaa:
    case 0xac: {
        if (op == 0xa6 || op == 0xaa)
            turn_to(op == 0xa6 ? view_.gear_angle : view_.hook_angle);
        const Vec3 r = raw(arg(0));
        const Vec3 q = raw(arg(1)) + Vec3{r.x, cos_ * r.y + sin_ * r.z, cos_ * r.z - sin_ * r.y};
        const Vec3 turned{raw(arg(2)).x, q.y, q.z};
        moved_[arg(2)] = turned;
        p += 6;
        return true;
    }
    case 0xba:
        keep_going_ = true;
        return true;
    case 0xca:
        return keep_going_;
    case 0xc0: { // lights along an edge at night: color, parts, count, edge, start
        if (view_.night) {
            const int parts = std::max<int>(s_.s16(p + 2), 1), count = s_.s16(p + 4);
            const Vec3 step = (at(arg(4)) - at(arg(3))) * (1.0 / parts), start = at(arg(5));
            for (int i = 0; i < count; ++i)
                dot_at(color(0), start + step * i);
        }
        p += 12;
        return true;
    }
    case 0xc4: { // go on only within an angle of a direction
        const bool lit = light_faces_eye(p);
        p += 8;
        if (!lit)
            keep_going_ = false;
        return lit;
    }
    case 0xc6:
        p += 4;
        return true; // skips unless the runway is in use
    case 0xcc:
        p += 2;
        return true; // skips in one state of the ship
    case 0xce:       // shadow of a low, of a tall building, see building_shadow
        building_shadow(p, false);
        return true;
    case 0xd4:
        building_shadow(p, true);
        return true;
    case 0xd8: { // dots: color, vertices, negative word
        const unsigned c = color(0);
        for (p += 2; !(arg(0) & 0x8000); p += 2)
            dot_at(c, at(arg(0)));
        p += 2;
        return true;
    }
    case 0xda: { // dots moved by an edge
        const unsigned c = color(0);
        const Vec3 d = at(arg(1), 1) - at(arg(1));
        for (p += 4; !(arg(0) & 0x8000); p += 2)
            dot_at(c, at(arg(0)) - d);
        p += 2;
        return true;
    }
    default:
        problem("operation", op);
        failed_ = true;
        return false;
    }
}

// What only JetFighter I has, or has in another form. Nothing: as below.
std::optional<bool> Decoder::early_operation(unsigned op, unsigned &p) {
    const auto arg = [&](unsigned i) { return unsigned(s_.u16(p + 2 * i)); };
    switch (op) {
    case 0x52: // nothing yet
        return true;
    case 0x54: // 6C3C, 6AAB, 6BE2: more of an aircraft from its first vertices
    case 0x56:
    case 0x58:
    case 0x9c: // 745C
    case 0x9e:
    case 0xa0: {
        const unsigned a = arg(0);
        const auto v = [&](unsigned i) -> Vec3 & { return at(a, i); };
        p += 2;
        if (op == 0x54) {
            wings(a, true);
            v(100) = ((v(13) + v(14)) * 0.5 + v(10)) * 0.5;
        } else if (op == 0x56)
            wings(a, false);
        else if (op == 0x58) {
            v(5) = (v(1) + v(0)) * 0.5;
            v(6) = (v(5) + v(1)) * 0.5;
        } else
            v(110) = ((v(18) + v(19)) * 0.5 + v(16)) * 0.5;
        return true;
    }
    case 0x62: { // a point on a surface, with flags as in 06
        const Vec3 v[] = {at(arg(0)), at(arg(1)), at(arg(2))};
        unsigned color = 0;
        p += 6;
        if (early_color(p, v, color))
            point(color, v[0], point_size());
        return true;
    }
    case 0x86: { // 501C
        const Vec3 v[] = {at(arg(0)), at(arg(1)), at(arg(2))};
        const unsigned flags = arg(3);
        p += 8;
        if (early_away(flags, p, v))
            p += 18;
        return true;
    }
    case 0x88: // 4FF7: one of 16 steps
        p += 0x34 * (view_.frame & 15);
        return true;
    case 0x90: // 4FEB
        p += 0x12 * (view_.frame & 15);
        return true;
    case 0xbc: // 77FC: lights, all left out
    case 0xbe:
    case 0xc0:
        p += 12;
        return true;
    default:
        return {};
    }
}

// 6C98 and 6AD2: an aircraft's wings and tail.
void Decoder::wings(unsigned reference, bool tail) {
    const auto v = [&](unsigned i) -> Vec3 & { return at(reference, i); };
    const auto middle = [](const Vec3 &a, const Vec3 &b) { return (a + b) * 0.5; };
    if (!tail) {
        const Vec3 d = v(5) - v(3);
        v(14) = d + v(4);
        v(15) = v(7) - v(3) + v(4);
        v(10) = (v(6) - v(3) - v(4)) * -1;
        v(11) = middle(v(3), v(4)) + d * 0.25;
        v(12) = middle(v(11), v(0));
        v(13) = v(7) + (v(9) - v(7)) * 0.375;
        return;
    }
    const Vec3 d = v(5) - v(3), e = v(6) - v(1);
    v(25) = d + v(4);
    v(17) = v(3) - v(8) + v(4);
    v(23) = v(17) + d;
    v(27) = e + v(6);
    v(18) = e + v(2);
    v(28) = v(18) + e;
    v(26) = e + v(9);
    v(19) = e * 0.5 + v(7);
    v(20) = e * 0.5 + v(16);
    v(21) = middle(v(3), v(4)) + e * 2.5;
    v(22) = middle(v(21), v(0));
    v(29) = e * 0.5 + v(0);
    v(24) = middle(v(8), v(11));
}

// 90F4, 9218, 7D9F, 7EE4: vertices of particular models, spelled out as code.
void Decoder::structure_vertices(unsigned op) {
    auto &v = pool_;
    const auto mirror = [&](unsigned out, unsigned center, unsigned of) {
        v[out] = v[center] * 2 - v[of];
    };
    switch (op) {
    case 0x70:
        for (unsigned i = 0; i < 4; ++i) {
            mirror(15 + i, 4, 7 + i);
            mirror(19 + i, 3, 11 + i);
        }
        break;
    case 0x80: {
        const Vec3 o = v[0];
        v[23] = v[2] - o + v[1];
        v[24] = (v[23] + o) * 0.5;
        const Vec3 h = (v[24] - o) * 0.5, k = (v[24] - v[1]) * 0.5;
        v[25] = o - h;
        v[27] = v[1] - k;
        v[26] = v[25] - k;
        v[28] = v[27] - h;
        break;
    }
    case 0x4c: {
        v[11] = v[1] - v[2] + v[0];
        v[12] = v[11] + v[2] - v[4];
        v[13] = v[1] - v[3] + v[0];
        const Vec3 e = v[6] - v[1], f = v[9] - v[4];
        v[14] = v[0] + e;
        v[15] = v[2] + e;
        v[16] = v[11] + e;
        v[17] = v[3] + f;
        v[18] = v[12] + f;
        v[19] = v[13] + f;
        v[20] = v[5] * 3 - v[7] * 2;
        break;
    }
    case 0x5a: {
        v[5] = (v[1] + v[2]) * 0.5;
        v[6] = v[5] * 2 - v[3];
        v[7] = v[5] + (v[0] - v[5]) * 0.25;
        const Vec3 e = v[4] - v[6];
        v[8] = v[1] + e;
        v[9] = v[2] + e;
        v[10] = v[3] + e;
        v[11] = v[7] * 3 - v[0] * 2;
        break;
    }
    }
}

// 8DF1: an aircraft's fuselage, intakes and tail from its first vertices.
void Decoder::aircraft_vertices(unsigned reference) {
    const auto v = [&](unsigned i) -> Vec3 & { return at(reference, i); };
    v(22) = (v(3) + v(4)) * 0.5;
    v(23) = v(22) * 2 - v(9);
    v(24) = v(9) - v(8) + v(23);
    const Vec3 a = v(5) - v(3);
    v(25) = v(4) + a;
    v(38) = v(23) + a;
    v(39) = v(24) + a;
    v(28) = (v(38) + v(39)) * 0.5;
    const Vec3 m = (v(5) + v(25)) * 0.5;
    v(26) = (v(5) + m) * 0.5;
    v(27) = (m + v(25)) * 0.5;
    v(29) = (v(1) + v(2)) * 0.5;
    const Vec3 d = v(6) - v(7);
    v(21) = v(10) + d;
    v(30) = v(12) + d;
    v(31) = v(14) + d;
    v(32) = v(1) + d * 1.5;
    v(33) = v(2) + d * 1.5;
    v(36) = v(32) + d;
    v(37) = v(33) + d;
    v(34) = v(11) + d * 2.5;
    v(35) = v(13) + d * 2.5;
    v(110) = ((v(18) + v(19)) * 0.5 + v(16)) * 0.5;
}

} // namespace

int select_lod(const Model &model, double distance) {
    for (std::size_t i = 0; i < model.lods.size(); ++i)
        if (!model.lods[i].threshold || model.lods[i].threshold > distance)
            return int(i);
    return -1;
}

double detail_distance(const Model &model, const ModelView &view) {
    if (view.detail_distance >= 0)
        return view.detail_distance;
    return length(view.eye) / (model.flat ? 16 : 8); // 3B0F, 0389 and 50F8
}

std::string lod_info(const Segment &s, const Model &model, unsigned lod) {
    const Lod &l = model.lods.at(lod);
    char text[128];
    if (model.flat)
        std::snprintf(text, sizeof text, "below %5d  header %04X stream %04X  %3u vertices",
                      l.threshold, l.header, l.stream, s.u8(l.header));
    else
        std::snprintf(text, sizeof text,
                      "below %5d  header %04X stream %04X  %3u vertices, shift %u, flags %02X",
                      l.threshold, l.header, l.stream, s.u8(l.header + 8), s.u8(l.header + 6) & 15,
                      s.u8(l.header + 7));
    return text;
}

DecodeResult decode_model(const Segment &segment, const Model &model, const ModelView &view,
                          int lod, const Vec3 &position, DrawList &list) {
    DecodeResult result;
    double distance = detail_distance(model, view);
    if (lod < 0)
        lod = select_lod(model, distance);
    else if (lod < int(model.lods.size())) {
        // Just inside the level's own range.
        const int limit = model.lods[std::size_t(lod)].threshold;
        const int below = lod ? model.lods[std::size_t(lod) - 1].threshold : 1;
        if (limit)
            distance = std::min(distance, limit - 1.0);
        distance = std::max(distance, double(below));
    }
    if (lod < 0 || lod >= int(model.lods.size()))
        return result;
    result.lod = lod;
    Decoder(segment, model, view, distance, position, list, result)
        .draw(model.lods[std::size_t(lod)]);
    return result;
}

} // namespace jf2
