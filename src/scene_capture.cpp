// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "scene_capture.hpp"
#include "machine.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <unicorn/unicorn.h>

// docs/model_format.md, "A running flight", describes the variables and code
// addresses. All are for v1.05wp; the segments keep their distances wherever
// DOS loads the program.

namespace jf2 {
namespace {

// Segments relative to the simulator's variables at 7B7E.
constexpr int vars = 0x7b7e;
constexpr std::uint32_t at(int segment, unsigned offset) { // relative to vars
    return std::uint32_t((segment - vars) * 16 + int(offset));
}
constexpr int renderer = 0x145c, frame_code = 0x3738, math = 0x289a, sky_code = 0x471f,
              view = 0x4acf, data = 0x5538, raster = 0x6538, terrain = 0x6a31, stack = 0x7b79;

using Row = std::array<double, 3>;
using Rows = std::array<Row, 3>;

Vec3 vec(const Row &r) { return {r[0], r[1], r[2]}; }
Vec3 times(const Rows &m, const Vec3 &v) {
    return {dot(vec(m[0]), v), dot(vec(m[1]), v), dot(vec(m[2]), v)};
}
Vec3 transposed_times(const Rows &m, const Vec3 &v) {
    return vec(m[0]) * v.x + vec(m[1]) * v.y + vec(m[2]) * v.z;
}

constexpr unsigned speck_part = 1; // stands for the specks in Scene::parts

// The scales the original puts into its view matrix, in 1/256.
constexpr double scale_x = 168, scale_y = 252, scale_z = 128;

} // namespace

struct SceneCapture::Impl {
    Impl(Machine &m, const bool &record, const std::optional<int> &time)
        : machine(m), record_original(record), flight_time(time) {}

    Machine &machine;
    const bool &record_original;
    const std::optional<int> &flight_time;
    std::uint32_t base = 0; // the variables, 0: nothing is watched
    Scene next;
    // The game draws in turn to pages 0000, 4000 and 8000 and may be done with
    // the next picture while the one before is still on display.
    std::array<Scene, 4> scenes;
    std::uint64_t count = 0;
    Rows camera{}, precise{};
    std::array<double, 3> original_scale{1, 1, 1}; // of the view matrix
    enum class Source { other, terrain, object } source = Source::other;
    bool precise_known = false, in_sky = false, drawing = false, time_set = false;
    std::vector<std::string> problems;

    // ---- memory --------------------------------------------------------
    std::uint32_t address(int segment, unsigned offset) const { return base + at(segment, offset); }
    std::vector<std::uint8_t> bytes(int segment, unsigned offset, std::size_t size) const {
        return machine.read(address(segment, offset), size);
    }
    std::uint8_t u8(int segment, unsigned offset) const { return bytes(segment, offset, 1)[0]; }
    std::uint16_t u16(int segment, unsigned offset) const {
        const auto b = bytes(segment, offset, 2);
        return std::uint16_t(b[0] | b[1] << 8);
    }
    std::int16_t s16(int segment, unsigned offset) const {
        return std::int16_t(u16(segment, offset));
    }
    // 32 bits as the game keeps them, high word first.
    std::int32_t s32(int segment, unsigned offset) const {
        return std::int32_t(std::uint32_t(u16(segment, offset)) << 16 | u16(segment, offset + 2));
    }
    Rows rows(int segment, unsigned offset, double scale) const {
        Rows m;
        for (unsigned i = 0; i < 9; ++i)
            m[i / 3][i % 3] = s16(segment, offset + 2 * i) / scale;
        return m;
    }

    void install() {
        const auto on = [&](int segment, unsigned offset, void (Impl::*handler)()) {
            const auto installed = base;
            machine.watch(address(segment, offset), [this, handler, installed] {
                // Another program may run at these addresses by now.
                if (machine.simulator_data() == installed)
                    (this->*handler)();
            });
        };
        on(math, 0x153d, &Impl::on_view_angles);
        on(frame_code, 0x0652, &Impl::on_begin);
        on(frame_code, 0x069c, &Impl::on_sky);
        on(frame_code, 0x06a1, &Impl::on_sky_end);
        on(renderer, 0x31ad, &Impl::on_terrain_end);
        on(renderer, 0x27b8, &Impl::on_terrain);
        // Past the point where city buildings get their shapes.
        on(renderer, 0x04a9, &Impl::on_solid);
        on(renderer, 0x5184, &Impl::on_flat);
        on(renderer, 0x1dd8, &Impl::on_speckles);
        for (const unsigned drawn : {0x1f82u, 0x20a6u, 0x20b5u})
            on(renderer, drawn, &Impl::on_original_speckle);
        on(renderer, 0x1f95, &Impl::on_object_end);
        for (const unsigned end : {0x33d9u, 0x3638u, 0x3899u})
            on(renderer, end, &Impl::on_object_end);
        // Not 9F8B, which computes a place in the picture and draws nothing.
        for (const unsigned entry :
             {0xad45u, 0xa09bu, 0xa1c1u, 0x9f90u, 0x9f96u, 0x9f9bu, 0x9fb4u, 0x9efau, 0x9e3du})
            on(renderer, entry, &Impl::on_primitive);
        // The world is complete; head-up display and panel follow.
        on(frame_code, 0x079d, &Impl::on_end);
        on(frame_code, 0x07c3, &Impl::on_end);
        on(frame_code, 0x07df, &Impl::on_end);
    }

    // Before a flight's first picture; the game follows its clock from there.
    void set_time() {
        if (time_set || !flight_time)
            return;
        time_set = true;
        const auto seconds = std::uint32_t(*flight_time) * 60;
        machine.poke16(address(vars, 0x2ff4), std::uint16_t(seconds));
        machine.poke16(address(vars, 0x2ff6), std::uint16_t(seconds >> 16));
    }

    // ---- camera --------------------------------------------------------
    // The game computes the view matrix with 8 bits after the point, too
    // coarse for a steady picture. Its sines and cosines have 14.
    void on_view_angles() {
        if (machine.cpu_register(UC_X86_REG_DI) != 0x12)
            return;
        const auto value = [&](unsigned i) { return s16(vars, 0x2f20 + i) / 16384.0; };
        const auto reg = [&](int id) { return std::int16_t(machine.cpu_register(id)) / 16384.0; };
        const double sp = value(0), cp = reg(UC_X86_REG_BP), sy = value(4), cy = value(6),
                     sr = reg(UC_X86_REG_AX), cr = reg(UC_X86_REG_DX);
        precise = {Row{sy * sp * sr + cy * cr, -cp * sr, sy * cr - cy * sp * sr},
                   Row{cy * sr - sy * sp * cr, cp * cr, cy * sp * cr + sy * sr},
                   Row{-sy * cp, -sp, cy * cp}};
        precise_known = true;
    }
    static double difference(const Rows &a, const Rows &b) {
        double most = 0;
        for (unsigned i = 0; i < 9; ++i)
            most = std::max(most, std::abs(a[i / 3][i % 3] - b[i / 3][i % 3]));
        return most;
    }
    void read_camera() {
        Rows used = rows(vars, 0x12, 256);
        std::array<double, 3> scales{};
        for (unsigned i = 0; i < 3; ++i) {
            scales[i] = std::max(length(vec(used[i])), 1e-3);
            for (double &v : used[i])
                v /= scales[i];
        }
        // Zooming changes the scales. Unzoomed they are known precisely.
        next.tan_side = scales[2] / scales[0];
        next.tan_up = scales[2] / scales[1];
        if (std::abs(next.tan_side * scale_x / scale_z - 1) < 0.03) {
            next.tan_side = scale_z / scale_x;
            next.tan_up = scale_z / scale_y;
        }
        original_scale = scales;
        next.stats.camera_error = precise_known ? difference(precise, used) : 1;
        camera = next.stats.camera_error < 0.03 ? precise : used;
        // Make up for the rounding.
        const Vec3 f = normalize(vec(camera[2]));
        const Vec3 l = normalize(cross(vec(camera[1]), f)), u = cross(f, l);
        camera = {Row{l.x, l.y, l.z}, Row{u.x, u.y, u.z}, Row{f.x, f.y, f.z}};
        next.right_to_left = l;
        next.up = u;
        next.forward = f;
        next.height = -s32(vars, 0x88) / 256.0;
    }

    // ---- picture -------------------------------------------------------
    void on_begin() {
        set_time();
        next.list.clear();
        next.original.clear();
        next.parts.clear();
        next.stats = {};
        next.valid = false;
        drawing = true;
        source = Source::other;
        read_camera();
    }
    void on_end() {
        machine.vga().drawing_world(false);
        in_sky = false;
        if (!drawing)
            return;
        drawing = false;
        next.number = ++count;
        next.page = u16(raster, 0x30dc);
        std::swap(scenes[next.page >> 14], next);
    }
    void add(Primitive::Kind kind, unsigned color, std::span<const Vec3> vertices,
             double size = 1) {
        add(next.list, kind, color, vertices, size);
    }
    static void add(DrawList &list, Primitive::Kind kind, unsigned color,
                    std::span<const Vec3> vertices, double size) {
        Primitive p;
        p.kind = kind;
        p.color = std::uint8_t(color);
        p.count = std::uint16_t(vertices.size());
        p.first = std::uint32_t(list.vertices.size());
        p.size = float(size);
        list.vertices.insert(list.vertices.end(), vertices.begin(), vertices.end());
        list.primitives.push_back(p);
    }

    // ---- sky -----------------------------------------------------------
    static constexpr double sky_distance = 3e6;
    static constexpr int sky_sides = 180;
    void ring(double low, double high, unsigned color) { // tangents of the elevation
        for (int i = 0; i < sky_sides; ++i) {
            const auto corner = [&](int k, double tangent) {
                const double a = 2 * std::numbers::pi * k / sky_sides;
                return Vec3{std::sin(a), tangent, std::cos(a)} * sky_distance;
            };
            const Vec3 v[] = {corner(i, low), corner(i + 1, low), corner(i + 1, high),
                              corner(i, high)};
            add(Primitive::polygon, color, v);
        }
    }
    // 471F:1167. Bands of color above (sky) or below the horizon (ground).
    void bands(bool sky) {
        const bool graded = u8(stack, sky ? 0x445a : 0x445b);
        const unsigned first = sky ? 0x40 : 0x60;
        const double scale = u16(view, sky ? 0x368 : 0x36a) / 256.0, sign = sky ? 1 : -1;
        const double horizon = s16(vars, 0x88) / 4.0;
        constexpr double top = 40; // a steep cone closes the sphere
        const unsigned table = u16(sky_code, sky ? 0x11ad : 0x11a2);
        double previous = sign * top;
        const auto fill = [&](double edge, unsigned color) {
            ring(std::min(previous, edge), std::max(previous, edge), color);
            previous = edge;
        };
        if (!graded || table < 0xa00 || table > 0xc00)
            return fill(horizon / 8192, first + (sky ? 0x15 : 5));
        for (unsigned i = 0; i < 16; ++i) {
            const int elevation = s16(sky_code, table + 4 * i);
            if (elevation < 0)
                break;
            fill((sign * elevation * scale + horizon) / 8192,
                 first + (u16(sky_code, table + 4 * i + 2) & 0xff));
            if (!elevation)
                break;
        }
    }
    Vec3 sky_vector(int segment, unsigned offset) const {
        return normalize({double(s16(segment, offset)), double(s16(segment, offset + 2)),
                          double(s16(segment, offset + 4))});
    }
    // 471F:1B42: sun and moon are balls of a size in pixels.
    void body(unsigned offset, unsigned color, int size) {
        const double grown = std::max<double>(u16(sky_code, 0xa72), 0xb000) / 65536;
        const double tangent = size * grown / 160 * next.tan_side;
        const Vec3 center = sky_vector(sky_code, offset) * sky_distance;
        // A circle in the picture wherever it is, not one in the sky, which
        // perspective would stretch towards the edges.
        const double depth = dot(center, next.forward);
        if (depth <= 0)
            return;
        const double radius = tangent * depth;
        std::array<Vec3, 32> rim;
        for (std::size_t i = 0; i < rim.size(); ++i) {
            const double t = 2 * std::numbers::pi * double(i) / double(rim.size());
            rim[i] = center + (next.right_to_left * std::cos(t) + next.up * std::sin(t)) * radius;
        }
        add(Primitive::polygon, color, rim);
    }
    void on_sky() {
        if (!drawing)
            return;
        in_sky = true;
        // The panel is refreshed before this.
        machine.vga().drawing_world(true);
    }
    void on_sky_end() {
        if (!in_sky)
            return;
        in_sky = false;
        // The map has no sky and is left to the original picture.
        next.valid = !u8(vars, 0xb5);
        bands(true);
        if (u8(stack, 0x2c8a) == 0 && u8(view, 0xb88))
            for (unsigned i = 0; i < 200; ++i) {
                const unsigned star = 0x8e06 + 6 * i;
                if (!s16(view, star) && !s16(view, star + 2) && !s16(view, star + 4))
                    break;
                const Vec3 v[] = {sky_vector(view, star) * sky_distance};
                add(Primitive::point, 3, v);
            }
        body(0x1966, 0x30, 0xf);
        body(0x1972, 0x8f, 0xb);
        bands(false);
    }

    // ---- terrain -------------------------------------------------------
    // 145C:27B8 is about to transform a polygon: SI at its vertices, CX with
    // their number. Near tiles count in 16 units, far ones in 256.
    void on_terrain() {
        if (!drawing)
            return;
        source = Source::terrain;
        const bool near = u8(terrain, 0x1690);
        const double unit = near ? 16 : 256;
        const unsigned number = machine.cpu_register(UC_X86_REG_CX) & 0xff;
        if (number < 3 || number > 18)
            return;
        const auto origin = [&](unsigned whole, unsigned position) {
            const std::uint32_t eye =
                u16(terrain, position) | std::uint32_t(u16(terrain, position + 2)) << 16;
            const std::uint32_t rest = (0u - eye) << (near ? 4 : 0) & 0xffff;
            return s16(terrain, whole) + rest / 65536.0;
        };
        const double x = origin(0x1675, 0x1622), z = origin(0x1679, 0x162a);
        const auto raw = machine.read(std::uint32_t(machine.cpu_register(UC_X86_REG_DS)) * 16 +
                                          machine.cpu_register(UC_X86_REG_SI),
                                      number * 4);
        std::array<Vec3, 18> v;
        for (unsigned i = 0; i < number; ++i) {
            const auto word = [&](unsigned k) {
                return double(std::int16_t(raw[4 * i + 2 * k] | raw[4 * i + 2 * k + 1] << 8));
            };
            v[i] = {(word(0) + x) * unit, -next.height, (word(1) + z) * unit};
        }
        if (record_original)
            next.parts.push_back(
                {0, 0, 0, v[0], next.list.primitives.size(), next.original.primitives.size()});
        add(Primitive::polygon, u8(terrain, 0xb2), {v.data(), number});
        ++next.stats.terrain;
    }
    void on_terrain_end() { source = Source::other; }

    // ---- objects -------------------------------------------------------
    void on_object_end() { source = Source::other; }
    void on_solid() { object(false, u16(data, 0x0216), u16(data, 0x0218)); }
    void on_flat() {
        object(true, machine.cpu_register(UC_X86_REG_DI), machine.cpu_register(UC_X86_REG_SI));
    }

    void object(bool flat, unsigned header, std::uint16_t stream) {
        if (!drawing)
            return;
        source = Source::object;
        ++next.stats.objects;
        Segment segment;
        const auto memory = bytes(data, 0, 0x10000);
        std::copy(memory.begin(), memory.end(), segment.data());

        Model model;
        model.name = "object";
        model.flat = flat;
        model.base = segment.u16(0x1066);
        model.file_base = segment.u16(0x1068);
        model.lods = {{0, std::uint16_t(header), stream}};

        const double scale = std::ldexp(1.0, segment.u8(0x21e) & 15);
        const auto wide = [&](unsigned o) {
            return std::int32_t(std::uint32_t(segment.u16(o)) << 16 | segment.u16(o + 2)) / 256.0;
        };
        Vec3 position{wide(0x84) + wide(0x206) * scale, wide(0x88) + wide(0x20a) * scale,
                      wide(0x8c) + wide(0x20e) * scale};
        if (flat)
            position = {segment.s16(0x96) + segment.s16(0x200) * scale, wide(0x88),
                        segment.s16(0x98) + segment.s16(0x204) * scale};

        const unsigned record = segment.u16(0xa4);
        Rows turn{Row{1, 0, 0}, Row{0, 1, 0}, Row{0, 0, 1}};
        const bool turns = !flat && segment.u8(header + 7) & 1;
        if (turns) {
            turn = rows(vars, record + 0x92, 16384);
            // 09C8: parts of the player's own aircraft seen from its seat are
            // placed relative to the eye.
            if (segment.u8(0x10c8) & 1) {
                const Vec3 seat{0, double(segment.s16(0x10ac)), double(segment.s16(0x10ae))};
                const double shrink = std::ldexp(1.0, -(segment.u8(header + 6) & 15));
                position = times(turn, seat * -shrink);
            }
        }

        const auto window_lights = segment.u16(0x1136) < 0xd000
                                       ? bytes(renderer, 0x8b7c, window_lights_size)
                                       : std::vector<std::uint8_t>{};
        ModelView look;
        look.eye = transposed_times(turn, position * -1);
        look.detail_distance = flat ? 0 : 1;
        // 0380 and 50FB: doubled for solid objects, scaled by the zoom.
        const double distance = segment.u16(0x21c) * scale;
        look.detail_distance =
            segment.u8(0xb4) ? distance : distance * segment.u16(0x7e) / (flat ? 128 : 64);
        look.sunlight =
            transposed_times(turn, {double(segment.s16(0x1128)), double(segment.s16(0x1126)),
                                    double(segment.s16(0x1124))});
        // The moon lights but throws no shadows (6CF5).
        if (segment.u16(0x1128) == segment.u16(0x112e))
            look.shadow =
                transposed_times(turn, {double(segment.s16(0x1134)), double(segment.s16(0x1132)),
                                        double(segment.s16(0x1130))});
        if (turns && throws_shadow(record)) {
            look.aircraft_shadow =
                transposed_times(turn, {double(segment.s16(0x1134)), double(segment.s16(0x1132)),
                                        double(segment.s16(0x1130))});
            look.up = transposed_times(turn, {0, 1, 0});
            look.altitude = std::max(0.0, position.y + next.height);
        }
        look.night = lights_on();
        look.brightness = segment.u16(0x1136);
        look.window_lights = window_lights;
        look.place_x = segment.u16(0x200);
        look.place_z = segment.u16(0x204);
        const unsigned gear = u8(vars, record + 0x7c);
        look.gear = gear & 15;
        look.gear_angle = std::min((gear & 0x70) << 6, 0x1c20u) / 80.0;
        look.sweep_angle = s16(vars, 0x2bdc) / 80.0;
        look.hook_angle = std::min((u8(vars, 0x2d7e) & 0x7f) * 1024u, 0xe10u) / 80.0;
        look.canopy_closed = (gear & 0x70) < 0x60;
        look.engine_out = u8(vars, record + 2) & 8;
        look.outside = u8(vars, 0xaf);
        look.frame = u16(stack, 0x2c86);
        const int age = s16(vars, 0x2510 + (segment.u16(0xaa) << 5) + 4) >> 2;
        look.age = age < 0 ? 0xff : age; // 574C: burnt out

        if (record_original)
            next.parts.push_back({model.base, segment.u16(0x218), header, position,
                                  next.list.primitives.size(), next.original.primitives.size()});
        DrawList &list = next.list;
        const std::size_t first = list.vertices.size(), begin = list.primitives.size();
        const auto result = decode_model(segment, model, look, 0, {}, list);
        for (const std::string &p : result.problems)
            if (problems.size() < 100)
                problems.push_back(p);
        for (std::size_t i = first; i < list.vertices.size(); ++i)
            list.vertices[i] = times(turn, list.vertices[i]) + position;
        // 03A0: distance bleaches colors by up to four steps.
        if (segment.u8(0x10da) & 0x10) {
            const unsigned haze = u8(raster, 0x316c);
            for (std::size_t i = begin; i < list.primitives.size(); ++i)
                list.primitives[i].color = std::uint8_t(list.primitives[i].color + haze);
        }
    }
    // 60E0-61BB: whether an aircraft or weapon shows its shadow. The distances
    // depend on the detail setting.
    bool throws_shadow(unsigned record) const {
        if (u8(vars, record + 4) & 0xc0 || next.height > 4096)
            return false;
        const unsigned detail = u8(data, 0xb1);
        if (u8(data, 0xaf) || detail >= 3)
            return true;
        if (u16(data, 0xac) == u16(data, 0x9e)) // the player's own, from its seat
            return detail && next.height <= 32;
        return u8(vars, record + 0x62) == 0x30 || next.height <= 256 || u8(vars, record) & 4 ||
               (detail > 1 && next.height <= 2560);
    }
    bool lights_on() const { // 22:00 to 6:00
        const std::uint32_t time = u16(vars, 0x2ff4) | std::uint32_t(u16(vars, 0x2ff6)) << 16;
        return time >= 79200 || time < 21600;
    }

    // ---- specks on the ground, 145C:1D12 -------------------------------
    // A field of dots and small triangles that repeats every 2048 units gives
    // a feeling of speed. The table for the height, at BX, holds x, z and a
    // kind for each: 1 and 2 dots of that size, -2, -4 and -6 triangles.
    void on_speckles() {
        if (!drawing)
            return;
        source = Source::object;
        if (record_original)
            next.parts.push_back({speck_part,
                                  0,
                                  0,
                                  {},
                                  next.list.primitives.size(),
                                  next.original.primitives.size()});
        // The nearest corner of the field, relative to the eye in whole units.
        const auto corner = [&](unsigned whole, unsigned exact) {
            return s16(view, whole) + (u16(vars, exact + 2) & 0xff) / 256.0;
        };
        const double x = corner(0x468, 0x84), z = corner(0x470, 0x8c);
        const unsigned table = machine.cpu_register(UC_X86_REG_BX) & 0xffff;
        const unsigned count = u8(view, 0x8dc8), reach = u8(view, 0x8dca);
        // Close to the ground the shapes are kept in 1/8 unit.
        const bool close = u8(view, 0x8dc9);
        const auto entries = bytes(view, table, 6 * count);
        const auto shapes = bytes(view, 0x96be, 6 * 12);
        const auto word = [](const std::vector<std::uint8_t> &b, std::size_t i) {
            return int(std::int16_t(b[i] | b[i + 1] << 8));
        };
        const std::size_t ground = next.list.primitives.size();
        for (std::size_t i = 0; i < entries.size(); i += 6) {
            const Vec3 at{x + word(entries, i), -next.height, z + word(entries, i + 2)};
            // 1FAD, in whole units.
            const double ax = std::abs(std::floor(at.x)), az = std::abs(std::floor(at.z));
            if (std::max(ax, az) + std::floor(std::min(ax, az) / 2) >= reach * 1024.0)
                continue;
            const unsigned color = speck_color(at, ground);
            const int kind = word(entries, i + 4);
            if (kind >= 0) {
                const Vec3 v[] = {at};
                add(Primitive::point, color, v, kind == 2 ? medium_dot : small_dot);
            } else if (kind >= -6) {
                const std::size_t shape = std::size_t(-kind / 2 - 1) * 24 + (close ? 12 : 0);
                std::array<Vec3, 3> v;
                for (std::size_t k = 0; k < 3; ++k)
                    v[k] = at + Vec3{double(word(shapes, shape + 4 * k)), 0,
                                     double(word(shapes, shape + 4 * k + 2))} *
                                    (close ? 0.125 : 1.0);
                add(Primitive::polygon, color, v);
            }
        }
    }
    // 20CE reads the pixel below: light specks on water, dark ones elsewhere.
    unsigned speck_color(const Vec3 &at, std::size_t end) const {
        const DrawList &list = next.list;
        for (std::size_t i = end; i-- > 0;) {
            const Primitive &p = list.primitives[i];
            const Vec3 *v = &list.vertices[p.first];
            if (p.kind != Primitive::polygon || std::abs(v[0].y - at.y) > 0.01)
                continue;
            bool inside = false;
            for (unsigned a = 0, b = p.count - 1u; a < p.count; b = a++)
                if ((v[a].z > at.z) != (v[b].z > at.z) &&
                    at.x < v[a].x + (v[b].x - v[a].x) * (at.z - v[a].z) / (v[b].z - v[a].z))
                    inside = !inside;
            if (inside)
                return p.color == 0x9f ? 0x24 : 0xba;
        }
        return 0xba;
    }
    // For comparison: the pixels the original chose.
    void on_original_speckle() {
        if (!drawing || !record_original)
            return;
        // Back through the game's own rounded matrix.
        const Rows m = rows(vars, 0x12, 256);
        const Vec3 a = vec(m[0]), b = vec(m[1]), c = vec(m[2]);
        const double determinant = dot(cross(a, b), c);
        if (determinant == 0)
            return;
        const auto pixel = [&](double column, double row) {
            const double x = (159.5 - column) / 160, y = (87.5 - row) / 88;
            return (cross(b, c) * x + cross(c, a) * y + cross(a, b)) * (1000 / determinant);
        };
        const unsigned color = u8(view, 0xb2);
        const unsigned entry = std::uint32_t(machine.cpu_register(UC_X86_REG_CS)) * 16 +
                               machine.cpu_register(UC_X86_REG_IP) - address(renderer, 0);
        if (entry == 0x1f82) {
            std::array<Vec3, 3> v;
            for (unsigned i = 0; i < 3; ++i)
                v[i] = pixel(s16(view, 0x29a + 4 * i), s16(view, 0x29c + 4 * i));
            add(next.original, Primitive::polygon, color, v, 1);
        } else {
            const Vec3 v[] = {pixel(double(machine.cpu_register(UC_X86_REG_AX) & 0xffff),
                                    double(machine.cpu_register(UC_X86_REG_BX) & 0xffff))};
            add(next.original, Primitive::point, color, v,
                entry == 0x20b5 ? medium_dot : small_dot);
        }
    }

    // ---- everything else, 145C:9E3D-AD45 -------------------------------
    // Smoke, tracers and the like have no list of their own. They arrive
    // here transformed to the original's view, from where they can be turned
    // back. How far away they are is lost when the game has enlarged them.
    void on_primitive() {
        if (!drawing || in_sky || (source != Source::other && !record_original))
            return;
        const unsigned entry = (std::uint32_t(machine.cpu_register(UC_X86_REG_CS)) * 16 +
                                machine.cpu_register(UC_X86_REG_IP)) -
                               address(renderer, 0);
        const int ds = int(machine.cpu_register(UC_X86_REG_DS)) - int(base / 16) + vars;
        const auto back = [&](double x, double y, double z) {
            return transposed_times(
                camera, {x / original_scale[0], y / original_scale[1], z / original_scale[2]});
        };
        const auto stored = [&](unsigned o) {
            return back(s16(ds, o), s16(ds, o + 2), s16(ds, o + 4));
        };
        const unsigned color = u8(ds, 0xb2) + u8(raster, 0x316c);
        DrawList &list = source == Source::other ? next.list : next.original;
        next.stats.other += source == Source::other;
        if (entry == 0xad45) {
            const int number = s16(ds, 0x41a);
            if (number < 3 || number > 40)
                return;
            std::vector<Vec3> v;
            for (int i = 0; i < number; ++i)
                v.push_back(stored(unsigned(0x41c + 6 * i)));
            add(list, Primitive::polygon, color, v, 1);
        } else if (entry == 0xa09b || entry == 0xa1c1) {
            const Vec3 v[] = {stored(0x282), stored(0x288)};
            add(list, Primitive::line, color, v, 1);
        } else {
            const auto reg = [&](int id) { return double(std::int16_t(machine.cpu_register(id))); };
            const double z = reg(UC_X86_REG_DX);
            const Vec3 v[] = {back(reg(UC_X86_REG_AX), reg(UC_X86_REG_BX), z)};
            if (z <= 0)
                return;
            // 9EFA has the radius in pixels in DI.
            if (entry == 0x9efa)
                add(list, Primitive::disc, color, v,
                    reg(UC_X86_REG_DI) * z / original_scale[0] / 160);
            else
                add(list, Primitive::point, color, v,
                    entry == 0x9f96   ? large_dot
                    : entry == 0x9f9b ? medium_dot
                                      : small_dot);
        }
    }
};

SceneCapture::SceneCapture(Machine &machine)
    : impl_(std::make_unique<Impl>(machine, record_original, flight_time)) {}
SceneCapture::~SceneCapture() {
    if (impl_->base)
        impl_->machine.clear_watches();
}

void SceneCapture::update() {
    Impl &s = *impl_;
    if (s.base == s.machine.simulator_data())
        return;
    if (s.base) {
        s.machine.clear_watches();
        s.machine.vga().drawing_world(false);
        s.scenes = {};
        s.drawing = s.precise_known = s.time_set = false;
    }
    s.base = s.machine.simulator_data();
    if (!s.base)
        return;
    // Only this build has the renderer at these places.
    const auto code = s.bytes(renderer, 0x0470, 4);
    if (code == std::vector<std::uint8_t>{0x25, 0xff, 0x1f, 0x8b})
        s.install();
}

const Scene *SceneCapture::shown() const {
    const Impl &s = *impl_;
    if (!s.base || s.machine.vga().mode() != 0x13)
        return nullptr;
    const auto start = s.machine.vga().start_address();
    for (const Scene &scene : s.scenes)
        if (scene.valid && scene.page == start)
            return &scene;
    return nullptr;
}

std::vector<std::string> SceneCapture::take_problems() { return std::move(impl_->problems); }

} // namespace jf2
