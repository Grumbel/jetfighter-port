// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "scene_capture.hpp"
#include "machine.hpp"
#include "simulator.hpp"
#include "world_state.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

// docs/model_format.md, "A running flight", describes the variables and code
// addresses. Comments give them for JetFighter II v1.05wp, Simulator has those
// of the running program.

namespace jf2 {
namespace {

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
    Impl(Machine &m, const bool &record, const std::optional<int> &time, const bool &turns)
        : machine(m), record_original(record), flight_time(time), head_turns(turns) {}

    Machine &machine;
    const bool &record_original;
    const std::optional<int> &flight_time;
    const bool &head_turns;
    std::uint32_t base = 0; // the variables, 0: nothing is watched
    // Of the running program, with its segments under short names.
    const Simulator *sim = &Simulator::of(Game::jetfighter2);
    int vars = 0, renderer = 0, view = 0, data = 0, raster = 0, terrain = 0, stack = 0;
    void use(const Simulator &simulator) {
        sim = &simulator;
        vars = sim->vars;
        renderer = sim->renderer;
        view = sim->view;
        data = sim->data;
        raster = sim->raster;
        terrain = sim->terrain;
        stack = sim->stack;
    }
    unsigned low(unsigned offset) const { return sim->low(offset); }
    bool first_game() const { return sim->game == Game::jetfighter1; }
    Scene next;
    // The game draws in turn to pages 0000, 4000 and 8000 and may be done with
    // the next picture while the one before is still on display.
    std::array<Scene, 8> scenes; // by page
    std::uint64_t count = 0;
    Rows camera{}, precise{};
    std::array<double, 3> original_scale{1, 1, 1}; // of the view matrix
    enum class Source { other, terrain, object } source = Source::other;
    bool precise_known = false, in_sky = false, drawing = false, time_set = false;
    std::vector<std::string> problems;
    std::optional<WorldState> world;         // of this picture, from its first use on
    std::vector<WorldState::Object> objects; // of next.parts, if it is recorded
    std::vector<Scene::Part> drawn;          // by the original, if it is recorded

    // ---- memory --------------------------------------------------------
    std::uint32_t address(int segment, unsigned offset) const {
        return base + std::uint32_t((segment - vars) * 16 + int(offset));
    }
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
        const auto &code = sim->code;
        on(sim->math, code.view_angles, &Impl::on_view_angles);
        on(sim->frame_code, code.begin, &Impl::on_begin);
        on(sim->frame_code, code.sky, &Impl::on_sky);
        on(sim->frame_code, code.sky_end, &Impl::on_sky_end);
        if (code.stars) {
            on(sim->frame_code, code.stars, &Impl::on_stars);
            on(sim->frame_code, code.stars_end, &Impl::on_stars_end);
        }
        on(renderer, code.terrain_end, &Impl::on_terrain_end);
        on(sim->frame_code, code.ground_end, &Impl::on_ground_end);
        on(renderer, code.solids, &Impl::on_solids);
        on(renderer, code.terrain, &Impl::on_terrain);
        on(renderer, code.solid, &Impl::on_solid);
        on(renderer, code.flat, &Impl::on_flat);
        on(renderer, code.specks, &Impl::on_speckles);
        for (const unsigned drawn : {code.speck_polygon, code.speck_small, code.speck_medium})
            on(renderer, drawn, &Impl::on_original_speckle);
        for (const unsigned end : code.object_ends)
            on(renderer, end, &Impl::on_object_end);
        for (const unsigned entry :
             {code.polygon, code.lines[0], code.lines[1], code.scaled_point, code.large_point,
              code.medium_point, code.small_point, code.disc, code.dot})
            on(renderer, entry, &Impl::on_primitive);
        if (code.burst) {
            on(sim->frame_code, code.burst_corner, &Impl::on_burst_corner);
            on(sim->frame_code, code.burst, &Impl::on_burst);
        }
        // The world is complete; head-up display and panel follow.
        for (const unsigned end : code.ends)
            on(sim->frame_code, end, &Impl::on_end);
        on(sim->math, code.glass_frame, &Impl::on_glass_frame);
        on(sim->math, code.glass_frame_end, &Impl::on_glass_frame_end);
    }

    // Before a flight's first picture; the game follows its clock from there.
    void set_time() {
        if (time_set || !flight_time)
            return;
        time_set = true;
        const auto seconds = std::uint32_t(*flight_time) * 60;
        machine.poke16(address(vars, sim->time), std::uint16_t(seconds));
        machine.poke16(address(vars, sim->time + 2), std::uint16_t(seconds >> 16));
    }

    // ---- camera --------------------------------------------------------
    // The game computes the view matrix with 8 bits after the point, too
    // coarse for a steady picture. Its sines and cosines have 14.
    void on_view_angles() {
        if (machine.cpu_register(UC_X86_REG_DI) != 0x12)
            return;
        const auto value = [&](unsigned i) { return s16(vars, sim->sines + i) / 16384.0; };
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
        next.height = -s32(vars, low(0x88)) / 256.0;
    }

    // docs/cockpit.md, "Order within a picture" and "Looking around".
    void read_panel() {
        const int panned = s16(vars, sim->panned);
        next.cockpit.seen = !u8(vars, low(0xaf));
        next.cockpit.panned = panned;
        next.in_seat = next.cockpit.seen && panned == 0;
        next.cockpit.flat = sim->cockpit_kind && u8(vars, sim->cockpit_kind) == 2;
        next.cockpit.throttle = u8(vars, sim->throttle) / 100.0;
        // The player's aircraft is the first. Its matrix is that of the camera turned the
        // other way, as long as the pilot looks ahead, but not as precise.
        const unsigned record = sim->aircraft_records;
        constexpr double most = 7424; // of all seen
        next.cockpit.roll = s16(vars, record + 0x29) / most;
        next.cockpit.pitch = s16(vars, record + 0x27) / most;
        const Rows turn = rows(vars, record + 0x92, 16384);
        const auto axis = [&](std::size_t i) { return Vec3{turn[0][i], turn[1][i], turn[2][i]}; };
        const Vec3 forward = normalize(axis(2));
        const Vec3 left = normalize(cross(axis(1), forward));
        const bool ahead =
            dot(forward, next.forward) > 0.9999 && dot(left, next.right_to_left) > 0.9999;
        next.cockpit.right_to_left = ahead ? next.right_to_left : left;
        next.cockpit.forward = ahead ? next.forward : forward;
        next.cockpit.up = cross(next.cockpit.forward, next.cockpit.right_to_left);
        next.panel.fill({0, 319});
        for (unsigned i = 0; i < std::min<std::size_t>(sim->panel_rows, next.panel.size()); ++i)
            next.panel[i] = {s16(raster, sim->panel + 4 * i), s16(raster, sim->panel + 4 * i + 2)};
    }

    // ---- what the pilot feels, see docs/cockpit.md, "G-forces and shaking" ----
    struct Slot { // of the aircraft, ships and weapons
        bool used = false, wrecked = false;
        double distance = 0; // from the player, in units
    };
    std::array<Slot, 16> slots{};
    FlightState flight;
    Vec3 flown_to;      // the player's place at the last picture
    double sinking = 0; // units of 1/6 foot per second
    int rounds = 0, waiting = 0;

    void read_flight() {
        const unsigned record = sim->aircraft_records;
        const auto s32_low = [&](unsigned offset) { // low word first
            return std::int32_t(std::uint32_t(u16(vars, offset + 2)) << 16 | u16(vars, offset));
        };
        const auto place = [&](unsigned of) {
            return Vec3{s32_low(of + 0x14) / 256.0, s32_low(of + 0x18) / 256.0,
                        s32_low(of + 0x1c) / 256.0};
        };
        const auto shock = [&](double strength) {
            ++flight.shocks;
            flight.shock = strength;
        };
        const Vec3 at = place(record);
        const double way = length(at - flown_to);
        flown_to = at;
        waiting = way > 0 ? 0 : waiting + 1;
        flight.moving = waiting < 5;
        // After a crash the game starts over. No aircraft gets that far in one picture.
        const bool elsewhere = way > 500;
        flight.flight += elsewhere;

        // 289A:D1D8, as on the head-up display.
        const int shift = 2 - u8(vars, sim->step_shift), turn = s16(vars, sim->turn_load);
        const int pull = s16(vars, record + 0x56) * (1 << std::clamp(shift, 0, 2)) * 2 +
                         (std::abs(turn) > 1 ? turn : 0);
        flight.load = (u8(vars, low(0xb7)) & 2 ? -1 : 1) - (pull >> 3) / 10.0;
        flight.speed = s16(vars, record + 0x6c) / 3.0;
        flight.roll = -next.cockpit.roll;
        flight.angle_of_attack = s16(vars, record + 0x76);
        const unsigned state = u8(vars, record + 2);
        flight.burner = state & 0x08;
        const bool ground = state & 0x80;
        flight.wrecked = u8(vars, record + 1) & 0xa0;
        if (ground && !flight.ground && !elsewhere && !flight.wrecked)
            shock(std::clamp(sinking / 500, 0.15, 0.9));
        flight.ground = ground;
        sinking = -s32_low(record + 0x42);
        const int left = s16(vars, record + 0x60);
        flight.shots += left < rounds;
        rounds = left;

        for (unsigned i = 1; i < slots.size(); ++i) {
            const unsigned other = record + 512 * i;
            const Slot before = slots[i];
            Slot &now = slots[i];
            now.used = u8(vars, other) & 0x40;
            now.wrecked = now.used && u8(vars, other + 1) & 0xa0;
            if (now.used)
                now.distance = length(place(other) - at);
            constexpr double near = 40, reach = 250; // 18 and 115 metres
            if (elsewhere)
                continue;
            if (now.used && !before.used && now.distance < near)
                shock(0.35); // it has just left
            else if (before.used && !before.wrecked && (now.wrecked || !now.used) &&
                     now.distance < reach)
                shock(1 - 0.8 * now.distance / reach);
        }
        next.cockpit.flight = flight;
    }

    // The model has a canopy and the pilot's helmet, a ball, around the eye.
    void clear_view_ahead(std::size_t begin, const Vec3 &forward) {
        auto &all = next.list.primitives;
        const auto hides = [&](const Primitive &p) {
            const auto v = next.list.vertices.begin() + p.first;
            return p.kind == Primitive::disc ||
                   std::any_of(v, v + p.count, [&](const Vec3 &a) { return dot(a, forward) > 0; });
        };
        all.erase(std::remove_if(all.begin() + std::ptrdiff_t(begin), all.end(), hides), all.end());
    }

    // ---- picture -------------------------------------------------------
    void on_begin() {
        set_time();
        next.list.clear();
        next.original.clear();
        next.parts.clear();
        next.unknown.clear();
        world.reset();
        drawn.clear();
        objects.clear();
        next.stats = {};
        next.valid = false;
        next.light.reset();
        drawing = true;
        source = Source::other;
        read_camera();
    }
    void on_end() {
        machine.vga().drawing(Vga::Layer::other);
        in_sky = false;
        if (!drawing)
            return;
        drawing = false;
        if (record_original)
            match_original();
        next.number = ++count;
        next.page = u16(raster, sim->page);
        next.rows = sim->rows;
        read_panel();
        read_flight();
        // JetFighter II has its pages 4000 apart, JetFighter I 2000.
        std::swap(scenes[next.page >> 13], next);
    }
    // The lines around the head-up display, in between its symbols.
    void on_stars() { in_sky = drawing; }
    void on_stars_end() { in_sky = false; }
    void on_glass_frame() { machine.vga().drawing(Vga::Layer::glass_frame); }
    void on_glass_frame_end() { machine.vga().drawing(Vga::Layer::other); }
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
    // Closes the hole that the rings leave straight above or below.
    void lid(double tangent, unsigned color) {
        std::array<Vec3, sky_sides> v;
        for (int i = 0; i < sky_sides; ++i) {
            const double a = 2 * std::numbers::pi * i / sky_sides;
            v[std::size_t(i)] = Vec3{std::sin(a), tangent, std::cos(a)} * sky_distance;
        }
        add(Primitive::polygon, color, v);
    }
    // 471F:1167. Bands of color above (sky) or below the horizon (ground).
    void bands(bool sky) {
        const bool graded = u8(stack, sky ? 0x445a : 0x445b);
        const unsigned first = sky ? 0x40 : 0x60;
        const double scale = u16(view, sky ? 0x368 : 0x36a) / 256.0, sign = sky ? 1 : -1;
        const double horizon = s16(vars, low(0x88)) / 4.0;
        constexpr double top = 40; // up to here rings, then a lid
        const unsigned table = u16(sim->sky_code, sky ? 0x11ad : 0x11a2);
        double previous = sign * top;
        const auto fill = [&](double edge, unsigned color) {
            if (previous == sign * top)
                lid(previous, color);
            ring(std::min(previous, edge), std::max(previous, edge), color);
            previous = edge;
        };
        if (!graded || table < 0xa00 || table > 0xc00)
            return fill(horizon / 8192, first + (sky ? 0x15 : 5));
        for (unsigned i = 0; i < 16; ++i) {
            const int elevation = s16(sim->sky_code, table + 4 * i);
            if (elevation < 0)
                break;
            const unsigned color = u16(sim->sky_code, table + 4 * i + 2) & 0xff;
            // 65 is the bare ground, 6F the horizon, evenly mixed between.
            if (!sky)
                next.haze.push_back({previous, std::clamp((int(color) - 5) / 10.0, 0.0, 1.0)});
            fill((sign * elevation * scale + horizon) / 8192, first + color);
            if (!elevation)
                break;
        }
    }
    Vec3 sky_vector(int segment, unsigned offset) const {
        return normalize({double(s16(segment, offset)), double(s16(segment, offset + 2)),
                          double(s16(segment, offset + 4))});
    }
    // 471F:1B42: sun and moon are balls of a size in pixels.
    void body(unsigned offset, unsigned color, double size) {
        const Vec3 center = sky_vector(sim->sky_code, offset) * sky_distance;
        if (!next.light)
            next.light = normalize(center);
        Vec3 side = next.right_to_left, up = next.up;
        double radius = size / 160 * sky_distance;
        if (head_turns) {
            // The lenses of a headset undo the perspective, so there it is a
            // circle in the sky, facing the eye, whatever the game's camera does.
            radius *= Scene{}.tan_side;
            side = normalize(cross(
                std::abs(center.y) < 0.9 * sky_distance ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, center));
            up = normalize(cross(center, side));
        } else {
            // A circle in the picture wherever it is, not one in the sky, which
            // perspective would stretch towards the edges.
            const double depth = dot(center, next.forward);
            if (depth <= 0)
                return;
            radius *= next.tan_side * depth / sky_distance;
        }
        std::array<Vec3, 32> rim;
        for (std::size_t i = 0; i < rim.size(); ++i) {
            const double t = 2 * std::numbers::pi * double(i) / double(rim.size());
            rim[i] = center + (side * std::cos(t) + up * std::sin(t)) * radius;
        }
        add(Primitive::polygon, color, rim);
    }
    void on_sky() {
        if (!drawing)
            return;
        in_sky = true;
        // The panel is refreshed before this.
        machine.vga().drawing(Vga::Layer::world);
    }
    void on_sky_end() {
        if (!in_sky)
            return;
        in_sky = false;
        // The map has no sky and is left to the original picture.
        next.valid = !u8(vars, low(0xb5));
        if (first_game())
            plain_sky();
        else
            bands(true);
        if (u8(stack, sim->night_sky) == 0 && u8(view, sim->sky_visible))
            for (unsigned i = 0; i < 200; ++i) {
                const unsigned star = sim->stars + 6 * i;
                if (!s16(view, star) && !s16(view, star + 2) && !s16(view, star + 4))
                    break;
                const Vec3 v[] = {sky_vector(view, star) * sky_distance};
                add(Primitive::point, 3, v);
            }
        next.haze.clear();
        if (first_game()) {
            sun_or_moon();
            plain_ground();
            return;
        }
        const double grown = std::max<double>(u16(sim->sky_code, 0xa72), 0xb000) / 65536;
        body(0x1966, 0x30, 0xf * grown);
        body(0x1972, 0x8f, 0xb * grown);
        bands(false);
    }

    // JetFighter I, 12A6:9343: one color each for sky and ground, that of the sky
    // by the time of day.
    void plain_sky() {
        const double horizon = s16(vars, low(0x88)) / 4.0 / 8192;
        lid(40, u8(stack, sim->night_sky));
        ring(horizon, 40, u8(stack, sim->night_sky));
    }
    void plain_ground() {
        const double horizon = s16(vars, low(0x88)) / 4.0 / 8192;
        const unsigned color = u8(stack, sim->night_sky + 2);
        lid(-40, color);
        ring(-40, horizon, color);
    }
    // 12A6:9A23: the sun, or the moon with a piece in the color of the sky. Each
    // time of the day has two directions, for the two parts.
    void sun_or_moon() {
        constexpr unsigned directions = 0x992a;
        const auto [place, moon] = [&]() -> std::pair<unsigned, bool> {
            const std::uint32_t time = seconds();
            constexpr std::uint32_t hour = 3600;
            return time < 2 * hour              ? std::pair{2u, true}
                   : time < 6 * hour            ? std::pair{3u, true}
                   : time < 6 * hour + hour / 2 ? std::pair{0u, false}
                   : time < 65536               ? std::pair{1u, false}
                   : time < 21 * hour           ? std::pair{3u, false}
                   : time < 22 * hour           ? std::pair{0u, true}
                                                : std::pair{1u, true};
        }();
        body(directions + 12 * place, moon ? 15 : 14, 8);
        if (moon)
            body(directions + 12 * place + 6, u8(stack, sim->night_sky), 9);
    }

    // ---- the world -----------------------------------------------------
    // Terrain and what lies on it, once the original has drawn its own.
    void on_ground_end() {
        if (!drawing || world)
            return;
        world.emplace(machine.read(0, 0xa0000), base, *sim);
        world->aircraft_around_seat = head_turns;
        for (const auto &polygon : world->terrain()) {
            const std::size_t first = next.list.primitives.size();
            if (!polygon.covered) {
                add(Primitive::polygon, polygon.color, polygon.vertices);
                next.list.primitives.back().hazy = true;
                ++next.stats.terrain;
            }
            if (record_original) {
                objects.emplace_back();
                next.parts.push_back({0, 0, polygon.color, middle(polygon.vertices), first,
                                      next.list.primitives.size()});
                next.parts.back().covered = polygon.covered;
            }
        }
        for (const auto &object : world->ground_objects())
            draw(object);
    }
    // Everything that stands or flies. Smoke and the like comes before or after,
    // as the game decides.
    void on_solids() {
        if (!drawing)
            return;
        on_ground_end();
        for (const auto &object : world->solid_objects())
            draw(object);
    }

    void draw(const WorldState::Object &object) {
        WorldState::Drawing how;
        if (!world->prepare(object, how))
            return;
        const Segment &segment = world->segment();
        Model model;
        model.name = "object";
        model.flat = how.flat;
        model.base = how.base;
        model.file_base = how.file_base;
        model.lods = {{0, how.header, how.stream}};
        model.game = sim->game;

        const unsigned record = how.record;
        Vec3 position = object.position;
        Rows turn{Row{1, 0, 0}, Row{0, 1, 0}, Row{0, 0, 1}};
        const bool turns = !how.flat && segment.u8(how.header + 7) & 1;
        if (turns) {
            turn = rows(vars, record + 0x92, 16384);
            // 09C8: parts of the player's own aircraft seen from its seat are
            // placed relative to the eye.
            if (how.from_seat)
                position =
                    times(turn, how.seat * -std::ldexp(1.0, -(segment.u8(how.header + 6) & 15)));
        }

        const bool lit = !first_game(); // JetFighter I knows no light
        const auto window_lights = lit && segment.u16(0x1136) < 0xd000
                                       ? bytes(renderer, 0x8b7c, window_lights_size)
                                       : std::vector<std::uint8_t>{};
        ModelView look;
        look.eye = transposed_times(turn, position * -1);
        look.detail_distance = how.detail_distance;
        Vec3 shadow{0, -1, 0}; // straight below
        if (lit) {
            look.sunlight =
                transposed_times(turn, {double(segment.s16(0x1128)), double(segment.s16(0x1126)),
                                        double(segment.s16(0x1124))});
            // The moon lights but throws no shadows (6CF5).
            shadow = {double(segment.s16(0x1134)), double(segment.s16(0x1132)),
                      double(segment.s16(0x1130))};
            if (segment.u16(0x1128) == segment.u16(0x112e))
                look.shadow = transposed_times(turn, shadow);
            look.brightness = segment.u16(0x1136);
            look.window_lights = window_lights;
            look.night = lights_on();
        }
        if (turns && throws_shadow(record)) {
            look.aircraft_shadow = transposed_times(turn, shadow);
            look.up = transposed_times(turn, {0, 1, 0});
            look.altitude =
                std::max(0.0, position.y + next.height - shadow_level(record).value_or(0));
        }
        look.place_x = how.place_x;
        look.place_z = how.place_z;
        const unsigned gear = u8(vars, record + 0x7c) | how.gear_bits;
        look.gear = gear & 15;
        look.gear_angle = std::min((gear & 0x70) << 6, 0x1c20u) / 80.0;
        look.sweep_angle = s16(vars, sim->sweep) / 80.0;
        look.hook_angle = std::min((u8(vars, sim->hook) & 0x7f) * 1024u, 0xe10u) / 80.0;
        look.canopy_closed = (gear & 0x70) < 0x60;
        look.engine_out = u8(vars, record + 2) & 8;
        look.outside = u8(vars, low(0xaf));
        look.frame = sim->animation ? u16(stack, sim->animation) : 0;
        const int age = s16(vars, sim->small_records + (object.number << 5) + 4) >> 2;
        look.age = age < 0 ? 0xff : age; // 574C: burnt out

        DrawList &list = next.list;
        const std::size_t first = list.vertices.size(), begin = list.primitives.size();
        const auto result = decode_model(segment, model, look, 0, {}, list);
        for (const std::string &p : result.problems)
            if (problems.size() < 100)
                problems.push_back(p);
        for (std::size_t i = first; i < list.vertices.size(); ++i)
            list.vertices[i] = times(turn, list.vertices[i]) + position;
        if (how.from_seat && head_turns)
            clear_view_ahead(begin, times(turn, {0, 0, 1}));
        // 03A0: distance bleaches colors by up to four steps.
        if (lit && segment.u8(0x10da) & 0x10) {
            const unsigned haze = std::min(unsigned(how.detail_distance) >> 9, 4u);
            for (std::size_t i = begin; i < list.primitives.size(); ++i)
                list.primitives[i].color = std::uint8_t(list.primitives[i].color + haze);
        }
        ++next.stats.objects;
        if (record_original) {
            objects.push_back(object);
            next.parts.push_back(
                {model.base, how.stream, how.header, position, begin, list.primitives.size()});
        }
    }

    // ---- what the original draws ---------------------------------------
    // It only matters for tests, except that smoke and the like have to be told
    // from the rest.
    void begin_original(Source from, unsigned model, unsigned stream, unsigned header,
                        const Vec3 &position) {
        end_original();
        source = from;
        if (record_original) {
            Scene::Part part{model, stream, header, position, 0, 0};
            part.original_first = next.original.primitives.size();
            drawn.push_back(part);
        }
    }
    void end_original() {
        if (record_original && source != Source::other && !drawn.empty())
            drawn.back().original_end = next.original.primitives.size();
        source = Source::other;
    }
    void on_terrain_end() { end_original(); }
    void on_object_end() { end_original(); }

    // 145C:27B8 is about to transform a polygon: SI at its vertices, CX with
    // their number. Near tiles count in 16 units, far ones in 256.
    void on_terrain() {
        if (!drawing)
            return;
        Vec3 position;
        if (record_original) {
            const bool near = u8(terrain, 0x1690);
            const double unit = near ? 16 : 256;
            const auto origin = [&](unsigned whole, unsigned place) {
                const std::uint32_t eye =
                    u16(terrain, place) | std::uint32_t(u16(terrain, place + 2)) << 16;
                const std::uint32_t rest = (0u - eye) << (near ? 4 : 0) & 0xffff;
                return s16(terrain, whole) + rest / 65536.0;
            };
            const unsigned number = machine.cpu_register(UC_X86_REG_CX) & 0xff;
            const auto raw = machine.read(std::uint32_t(machine.cpu_register(UC_X86_REG_DS)) * 16 +
                                              machine.cpu_register(UC_X86_REG_SI),
                                          number * 4);
            const auto word = [&](unsigned k) {
                return double(std::int16_t(raw[2 * k] | raw[2 * k + 1] << 8));
            };
            std::vector<Vec3> v;
            for (unsigned i = 0; i < number; ++i)
                v.push_back({(word(2 * i) + origin(0x1675, 0x1622)) * unit, -next.height,
                             (word(2 * i + 1) + origin(0x1679, 0x162a)) * unit});
            position = middle(v);
        }
        begin_original(Source::terrain, 0, 0, u8(terrain, low(0xb2)), position);
    }
    void on_solid() { on_object(false, u16(data, 0x0216), u16(data, 0x0218)); }
    void on_flat() {
        on_object(true, machine.cpu_register(UC_X86_REG_DI), machine.cpu_register(UC_X86_REG_SI));
    }
    void on_object(bool flat, unsigned header, unsigned stream) {
        if (!drawing)
            return;
        Vec3 position;
        if (record_original) {
            const double scale = std::ldexp(1.0, u8(data, 0x21e) & 15);
            const auto wide = [&](unsigned o) { return s32(data, o) / 256.0; };
            position = {wide(low(0x84)) + wide(0x206) * scale,
                        wide(low(0x88)) + wide(0x20a) * scale,
                        wide(low(0x8c)) + wide(0x20e) * scale};
            if (flat)
                position = {s16(data, low(0x96)) + s16(data, 0x200) * scale, wide(low(0x88)),
                            s16(data, low(0x98)) + s16(data, 0x204) * scale};
        }
        begin_original(Source::object, u16(data, sim->base), stream, header, position);
        if (record_original)
            drawn.back().distance = 16 * std::ldexp(double(u16(data, 0x21c)), u8(data, 0x21e) & 15);
    }
    static Vec3 middle(const std::vector<Vec3> &vertices) {
        Vec3 sum;
        for (const Vec3 &v : vertices)
            sum = sum + v;
        return sum * (1.0 / double(std::max<std::size_t>(vertices.size(), 1)));
    }
    // Finds for each thing the original drew the same in the scene.
    void match_original() {
        const std::size_t count_all = next.parts.size();
        for (const Scene::Part &o : drawn) {
            std::size_t best = count_all;
            // It places terrain by the aircraft and all else by the camera, which
            // are some units apart in fast flight.
            double nearest = o.base > 1 ? 4 + length(o.position) / 512 : 64;
            for (std::size_t i = 0; i < count_all; ++i) {
                const Scene::Part &p = next.parts[i];
                if (p.base != o.base || p.original_end || (!o.base && p.header != o.header))
                    continue;
                // The original rounds places to its scale for the distance.
                const double d = length(p.position - o.position);
                if (d < nearest) {
                    best = i;
                    nearest = d;
                }
            }
            if (best == count_all) {
                next.unknown.push_back(o);
                continue;
            }
            // The original knows the distance only from some pictures ago. Draw
            // the thing again with that to compare the same level and colors.
            if (o.base > 1) {
                WorldState::Object object = objects[best];
                object.distance = o.distance;
                const std::size_t before = next.parts.size();
                draw(object);
                if (next.parts.size() > before) {
                    next.parts[best] = next.parts.back();
                    next.parts.pop_back();
                    objects.pop_back();
                }
            }
            next.parts[best].original_first = o.original_first;
            next.parts[best].original_end = o.original_end;
        }
    }
    // 60E0-61BB: whether an aircraft or weapon shows its shadow. The distances
    // depend on the detail setting.
    // The level an aircraft's shadow falls on (60E5): the ground, or the deck of the
    // carrier while it is above that.
    std::optional<double> shadow_level(unsigned record) const {
        const unsigned place = u8(vars, record + 4) & 0xc0;
        if (place == 0xc0)
            return s16(vars, record + 0x4e);
        return place ? std::nullopt : std::optional(0.0);
    }
    bool throws_shadow(unsigned record) const {
        const auto level = shadow_level(record);
        const double height = next.height - level.value_or(0);
        if (!level || height < 0 || height > 4096)
            return false;
        const unsigned detail = u8(data, low(0xb1));
        if (u8(data, low(0xaf)) || detail >= 3)
            return true;
        // The player's own, from its seat.
        if (record == sim->aircraft_records + u16(data, low(0x9e)))
            return detail && height <= 32;
        const unsigned type = u8(vars, record + 0x62);
        const bool large = first_game() ? type == 0x14 : bool(u8(vars, record) & 4);
        return type == 0x30 || height <= 256 || large || (detail > 1 && height <= 2560);
    }
    std::uint32_t seconds() const { // of the day
        return u16(vars, sim->time) | std::uint32_t(u16(vars, sim->time + 2)) << 16;
    }
    bool lights_on() const { // 22:00 to 6:00
        return seconds() >= 79200 || seconds() < 21600;
    }

    // ---- specks on the ground, 145C:1D12 -------------------------------
    // A field of dots and small triangles that repeats every 2048 units gives
    // a feeling of speed. The table for the height, at BX, holds x, z and a
    // kind for each: 1 and 2 dots of that size, -2, -4 and -6 triangles.
    void on_speckles() {
        if (!drawing)
            return;
        on_ground_end();
        begin_original(Source::object, speck_part, 0, 0, {});
        const std::size_t first_speck = next.list.primitives.size();
        // The nearest corner of the field, relative to the eye in whole units.
        const auto corner = [&](unsigned whole, unsigned exact) {
            return s16(view, whole) + (u16(vars, exact + 2) & 0xff) / 256.0;
        };
        const double x = corner(0x468, low(0x84)), z = corner(0x470, low(0x8c));
        const unsigned table = machine.cpu_register(UC_X86_REG_BX) & 0xffff;
        const unsigned count = u8(view, sim->speck_count), reach = u8(view, sim->speck_reach);
        // Close to the ground the shapes are kept in 1/8 unit.
        const bool close = u8(view, sim->speck_close);
        const auto entries = bytes(view, table, 6 * count);
        const auto shapes = bytes(view, sim->speck_shapes, 6 * 12);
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
        if (record_original) {
            objects.emplace_back();
            next.parts.push_back({speck_part, 0, 0, {}, first_speck, next.list.primitives.size()});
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
                return first_game() ? (p.color & 1 ? 3 : 0) : p.color == 0x9f ? 0x24 : 0xba;
        }
        return first_game() ? 0 : 0xba;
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
            const double middle = sim->rows / 2.0;
            const double x = (159.5 - column) / 160, y = (middle - 0.5 - row) / middle;
            return (cross(b, c) * x + cross(c, a) * y + cross(a, b)) * (1000 / determinant);
        };
        const unsigned color = u8(view, low(0xb2));
        const unsigned entry = std::uint32_t(machine.cpu_register(UC_X86_REG_CS)) * 16 +
                               machine.cpu_register(UC_X86_REG_IP) - address(renderer, 0);
        if (entry == sim->code.speck_polygon) {
            std::array<Vec3, 3> v;
            for (unsigned i = 0; i < 3; ++i)
                v[i] = pixel(s16(view, 0x29a + 4 * i), s16(view, 0x29c + 4 * i));
            add(next.original, Primitive::polygon, color, v, 1);
        } else {
            const Vec3 v[] = {pixel(double(machine.cpu_register(UC_X86_REG_AX) & 0xffff),
                                    double(machine.cpu_register(UC_X86_REG_BX) & 0xffff))};
            add(next.original, Primitive::point, color, v,
                entry == sim->code.speck_medium ? medium_dot : small_dot);
        }
    }

    // ---- everything else, 145C:9E3D-AD45 -------------------------------
    // JetFighter I's smoke, chaff and explosions, 3CF3:9C61. It puts them into the
    // picture itself: a line, a triangle or a ball from corners in view space, of
    // which only their places in the picture are left when it draws.
    std::vector<Vec3> burst;
    std::uint32_t frame_variable(unsigned below) const {
        return std::uint32_t(machine.cpu_register(UC_X86_REG_SS)) * 16 +
               ((machine.cpu_register(UC_X86_REG_BP) - below) & 0xffff);
    }
    void on_burst_corner() {
        if ((machine.cpu_register(UC_X86_REG_DI) & 0xffff) == 0x29a)
            burst.clear();
        if (!drawing || burst.size() >= 3)
            return;
        const auto reg = [&](int id) { return double(std::int16_t(machine.cpu_register(id))); };
        // Shifted twice to fit into 16 bits.
        const double scale = std::ldexp(1.0, 2 * (machine.read(frame_variable(0x22), 1)[0] & 15));
        burst.push_back(transposed_times(camera, {reg(UC_X86_REG_DX) / original_scale[0],
                                                  reg(UC_X86_REG_CX) / original_scale[1],
                                                  reg(UC_X86_REG_AX) / original_scale[2]}) *
                        scale);
    }
    void on_burst() {
        if (!drawing || burst.empty())
            return;
        const unsigned kind = machine.read(frame_variable(0x38), 1)[0], color = u8(data, low(0xb2));
        ++next.stats.other;
        if (kind == 3) {
            const auto radius = machine.read(frame_variable(0x46), 2);
            const double depth = length(burst[0]) > 0 ? dot(burst[0], next.forward) : 0;
            add(Primitive::disc, color, std::span(burst).first(1),
                (radius[0] | radius[1] << 8) * std::max(depth, 0.0) * next.tan_side / 160);
        } else if (kind == 0 && burst.size() >= 2)
            add(Primitive::line, color, std::span(burst).first(2));
        else if (burst.size() == 3)
            add(Primitive::polygon, color, burst);
        burst.clear();
    }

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
        const auto &code = sim->code;
        const unsigned color = u8(ds, low(0xb2)) +
                               (sim->color_shift < 0 ? 0u : u8(raster, unsigned(sim->color_shift)));
        DrawList &list = source == Source::other ? next.list : next.original;
        next.stats.other += source == Source::other;
        if (entry == code.polygon) {
            const int number = s16(ds, 0x41a);
            if (number < 3 || number > 40)
                return;
            std::vector<Vec3> v;
            for (int i = 0; i < number; ++i)
                v.push_back(stored(unsigned(0x41c + 6 * i)));
            add(list, Primitive::polygon, color, v, 1);
        } else if (entry == code.lines[0] || entry == code.lines[1]) {
            const Vec3 v[] = {stored(0x282), stored(0x288)};
            add(list, Primitive::line, color, v, 1);
        } else {
            const auto reg = [&](int id) { return double(std::int16_t(machine.cpu_register(id))); };
            const double z = reg(UC_X86_REG_DX);
            const Vec3 v[] = {back(reg(UC_X86_REG_AX), reg(UC_X86_REG_BX), z)};
            if (z <= 0)
                return;
            // 9EFA has the radius in pixels in DI.
            if (entry == code.disc)
                add(list, Primitive::disc, color, v,
                    reg(UC_X86_REG_DI) * z / original_scale[0] / 160);
            else
                add(list, Primitive::point, color, v,
                    entry == code.large_point    ? large_dot
                    : entry == code.medium_point ? medium_dot
                                                 : small_dot);
        }
    }
};

SceneCapture::SceneCapture(Machine &machine)
    : impl_(std::make_unique<Impl>(machine, record_original, flight_time, head_turns)) {}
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
        s.machine.vga().drawing(Vga::Layer::other);
        s.scenes = {};
        s.drawing = s.precise_known = s.time_set = false;
    }
    s.base = s.machine.simulator_data();
    if (!s.base)
        return;
    s.use(Simulator::of(s.machine.game()));
    // Only this build has the renderer at these places.
    const auto code = s.bytes(s.renderer, s.sim->signature_at, s.sim->signature.size());
    if (std::ranges::equal(code, s.sim->signature))
        s.install();
}

const Scene *SceneCapture::shown() const {
    const Impl &s = *impl_;
    if (!s.base || s.machine.vga().mode() != s.sim->video_mode)
        return nullptr;
    const auto start = s.machine.vga().start_address();
    for (const Scene &scene : s.scenes)
        if (scene.valid && scene.page == start)
            return &scene;
    return nullptr;
}

std::vector<std::string> SceneCapture::take_problems() { return std::move(impl_->problems); }

} // namespace jf2
