// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cockpit.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>

namespace jf2::cockpit {
namespace {
constexpr double pi = std::numbers::pi;

// Of a pixel of the original's picture, whose view has its middle at column 160 and
// row 88.
constexpr double tan_column = 128.0 / 168 / 160, tan_row = 128.0 / 252 / 88;

struct Color {
    int r, g, b;
};
constexpr Color gray(int v) { return {v, v, v + 2}; }
constexpr Color board_color = gray(84), housing = gray(20), edge = gray(70), key_color = gray(112),
                lip = gray(140), dark = gray(26), wall_color = gray(62), console_color = gray(50),
                metal = gray(150), cushion{70, 74, 56}, red{190, 40, 34}, yellow{214, 190, 40},
                black = gray(10);

// Metres. The width is that of the sills, the edges on which the canopy closes.
constexpr double sill_x = 0.475, sill_y = -0.27, floor_y = -1.0, console_y = -0.47,
                 console_x = 0.25, front_z = 0.74, back_z = -0.52, footwell_x = 0.21,
                 footwell_y = -0.43, footwell_z = 1.12, board_bottom = 205;

struct Plane {
    Vec3 point, normal;
    Vec3 at(double column, double row, double out = 0) const {
        const Vec3 ray{(160 - column) * tan_column, (88 - row) * tan_row, 1};
        return ray * (dot(point, normal) / dot(ray, normal)) + normal * out;
    }
};
// The panel leans away at its top, towards the pilot's line of sight.
const Plane panel_plane{{0, -0.17, 0.70}, {0, std::sin(0.25), -std::cos(0.25)}};
const Plane glass_plane{{0, -0.141, 0.70}, normalize({0, -0.10, -0.317})};

// The upper edge of the panel, from left to right. Its shoulders are low enough for the
// load factor on the head-up display, which the F-22 has at row 124.
constexpr double outline[][2] = {
    {24, 205},    {26, 192},    {30, 180},   {35, 168},    {42, 157.5},  {51, 147},    {61, 137},
    {71, 131},    {79, 128.8},  {90, 127.6}, {105, 127},   {121, 124.6}, {136, 123.4}, {161, 123},
    {186, 123.4}, {201, 124.6}, {217, 127},  {232, 127.6}, {243, 128.8}, {251, 131},   {261, 137},
    {271, 147},   {280, 157.5}, {287, 168},  {292, 180},   {296, 192},   {298, 205}};
// The frame of the display's glass, from its lower left corner around.
constexpr double glass_outline[][2] = {{92, 127.4}, {80, 120.5}, {80, 45},       {111, 37},
                                       {208, 37},   {239.5, 45}, {239.5, 120.5}, {227.5, 127.4}};

struct Builder {
    Mesh mesh;

    void corner(const Vec3 &p, const Vec3 &n, Color c, double column = -1, double row = -1) {
        // It gets darker towards the feet.
        const double shade = std::clamp(1 + (p.y + 0.42) * 1.1, 0.4, 1.0);
        const auto level = [&](int v) { return std::uint8_t(std::clamp(v * shade, 0.0, 255.0)); };
        mesh.push_back({float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z),
                        level(c.r), level(c.g), level(c.b), std::uint8_t(column < 0 ? 255 : 0),
                        float(column), float(row)});
    }
    void triangle(const Vec3 &a, const Vec3 &b, const Vec3 &c, Color color) {
        const Vec3 n = cross(b - a, c - a);
        if (length(n) < 1e-9)
            return;
        for (const Vec3 &p : {a, b, c})
            corner(p, normalize(n), color);
    }
    // Corners in turn.
    void quad(const Vec3 &a, const Vec3 &b, const Vec3 &c, const Vec3 &d, Color color) {
        triangle(a, b, c, color);
        triangle(a, c, d, color);
    }
    // The first four around one end, the others around the opposite one.
    void block(const std::array<Vec3, 8> &p, Color color) {
        quad(p[0], p[1], p[2], p[3], color);
        quad(p[4], p[5], p[6], p[7], color);
        for (std::size_t i = 0; i < 4; ++i)
            quad(p[i], p[(i + 1) % 4], p[4 + (i + 1) % 4], p[4 + i], color);
    }
    void box(const Vec3 &a, const Vec3 &b, Color color) {
        block({Vec3{a.x, a.y, a.z},
               {b.x, a.y, a.z},
               {b.x, a.y, b.z},
               {a.x, a.y, b.z},
               {a.x, b.y, a.z},
               {b.x, b.y, a.z},
               {b.x, b.y, b.z},
               {a.x, b.y, b.z}},
              color);
    }
    // Rings of as many points, one behind the other.
    void skin(std::span<const Vec3> a, std::span<const Vec3> b, Color color) {
        for (std::size_t i = 0; i + 1 < a.size(); ++i)
            quad(a[i], a[i + 1], b[i + 1], b[i], color);
    }
    void tube(std::span<const Vec3> path, double radius, Color color, unsigned sides = 8) {
        std::vector<std::array<Vec3, 2>> before, now; // place and normal
        Vec3 side{};
        for (std::size_t i = 0; i < path.size(); ++i) {
            const Vec3 along =
                normalize(path[std::min(i + 1, path.size() - 1)] - path[i ? i - 1 : 0]);
            if (!i)
                side = std::abs(along.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
            side = normalize(side - along * dot(side, along));
            const Vec3 other = cross(along, side);
            now.clear();
            for (unsigned k = 0; k <= sides; ++k) {
                const double t = 2 * pi * k / sides;
                const Vec3 n = side * std::cos(t) + other * std::sin(t);
                now.push_back({path[i] + n * radius, n});
            }
            for (unsigned k = 0; i && k < sides; ++k) {
                const auto &a = before[k], &b = before[k + 1], &c = now[k + 1], &d = now[k];
                for (const auto *p : {&a, &b, &c, &a, &c, &d})
                    corner((*p)[0], (*p)[1], color);
            }
            std::swap(before, now);
        }
    }
    // A button, a knob or a stick, with its end closed.
    void cylinder(const Vec3 &from, const Vec3 &to, double radius, double end_radius, Color color,
                  unsigned sides = 12) {
        const Vec3 along = normalize(to - from);
        const Vec3 side =
            normalize(cross(std::abs(along.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, along));
        const Vec3 other = cross(along, side);
        const auto rim = [&](unsigned k) {
            const double t = 2 * pi * k / sides;
            return side * std::cos(t) + other * std::sin(t);
        };
        for (unsigned k = 0; k < sides; ++k) {
            const Vec3 n = rim(k), m = rim(k + 1);
            const Vec3 a = from + n * radius, b = from + m * radius, c = to + m * end_radius,
                       d = to + n * end_radius;
            corner(a, n, color), corner(b, m, color), corner(c, m, color);
            corner(a, n, color), corner(c, m, color), corner(d, n, color);
            corner(to, along, color), corner(d, along, color), corner(c, along, color);
        }
    }

    // ---- on the panel, in columns and rows of the game's picture ----
    struct Area {
        double left, top, right, bottom;
        Area grown(double by) const { return {left - by, top - by, right + by, bottom + by}; }
    };
    void slab(const Area &a, double from, double to, Color color) {
        block({on_panel(a.left, a.top, from), on_panel(a.right, a.top, from),
               on_panel(a.right, a.bottom, from), on_panel(a.left, a.bottom, from),
               on_panel(a.left, a.top, to), on_panel(a.right, a.top, to),
               on_panel(a.right, a.bottom, to), on_panel(a.left, a.bottom, to)},
              color);
    }
    void picture(const Area &a, double out) {
        const Vec3 n = panel_plane.normal;
        const auto at = [&](double column, double row) {
            corner(on_panel(column, row, out), n, gray(255), column, row);
        };
        at(a.left, a.top), at(a.right, a.top), at(a.right, a.bottom);
        at(a.left, a.top), at(a.right, a.bottom), at(a.left, a.bottom);
    }
    void rim(const Area &a, double width, double from, double to, Color color) {
        const Area o = a.grown(width);
        slab({o.left, o.top, o.right, a.top}, from, to, color);
        slab({o.left, a.bottom, o.right, o.bottom}, from, to, color);
        slab({o.left, a.top, a.left, a.bottom}, from, to, color);
        slab({a.right, a.top, o.right, a.bottom}, from, to, color);
    }
    // A screen behind a frame.
    void screen(const Area &a, double out = 0.002) {
        rim(a, 1, 0, out + 0.005, edge);
        picture(a, out);
    }
    // Something to press, with what the game writes on it.
    void key(const Area &a) {
        slab(a.grown(0.7), 0, 0.004, edge);
        slab(a, 0.004, 0.0085, housing);
        picture(a, 0.0087);
    }
    void button(double column, double row, double out = 0.008, double size = 1.7) {
        slab({column - size, row - size * 0.85, column + size, row + size * 0.85}, out, out + 0.005,
             key_color);
    }
    void knob(double column, double row, double radius, double height, Color color) {
        cylinder(on_panel(column, row), on_panel(column, row, height), radius, radius * 0.85,
                 color);
    }
    void dial(double column, double row, double columns, double rows, double dome) {
        constexpr unsigned sides = 32;
        const auto at = [&](unsigned k, double part, double out) {
            const double t = 2 * pi * k / sides;
            const double x = column + columns * part * std::cos(t),
                         y = row + rows * part * std::sin(t);
            return std::pair{on_panel(x, y, out), std::array{x, y}};
        };
        const auto shown = [&](const std::pair<Vec3, std::array<double, 2>> &p) {
            corner(p.first, panel_plane.normal, gray(255), p.second[0], p.second[1]);
        };
        std::vector<Vec3> ring;
        for (unsigned k = 0; k <= sides; ++k)
            ring.push_back(at(k, 1.12, 0.003).first);
        tube(ring, 0.0045, edge);
        constexpr unsigned steps = 4;
        const auto height = [&](unsigned step) {
            const double part = double(step) / steps;
            return 0.002 + dome * std::sqrt(std::max(0.0, 1 - part * part));
        };
        for (unsigned step = 0; step < steps; ++step)
            for (unsigned k = 0; k < sides; ++k) {
                const auto a = at(k, double(step) / steps, height(step)),
                           b = at(k + 1, double(step) / steps, height(step)),
                           c = at(k + 1, double(step + 1) / steps, height(step + 1)),
                           d = at(k, double(step + 1) / steps, height(step + 1));
                shown(a), shown(b), shown(c);
                shown(a), shown(c), shown(d);
            }
    }
    // A display with buttons around it.
    void display(const Area &outer, const Area &inner, std::span<const double> columns, double top,
                 double bottom, std::span<const double> rows, double left, double right) {
        slab(outer, 0, 0.008, housing);
        rim(outer, 0.8, 0, 0.0095, edge);
        rim(inner, 0.6, 0.008, 0.0105, gray(44));
        picture(inner, 0.0083);
        for (const double column : columns)
            button(column, top), button(column, bottom);
        for (const double row : rows)
            button(left, row), button(right, row);
        for (const double column : {left, right})
            cylinder(on_panel(column, bottom + 0.6, 0.008), on_panel(column, bottom + 0.6, 0.016),
                     0.005, 0.0042, key_color);
    }
    void screw(double column, double row) {
        cylinder(on_panel(column, row), on_panel(column, row, 0.0015), 0.0035, 0.003, metal, 8);
    }
};

std::vector<Vec3> edge_of_panel() {
    std::vector<Vec3> out;
    for (const auto &p : outline)
        out.push_back(on_panel(p[0], p[1]));
    return out;
}

void front(Builder &b) {
    const std::vector<Vec3> rim = edge_of_panel();
    const Vec3 middle = on_panel(161, 180);
    for (std::size_t i = 0; i + 1 < rim.size(); ++i)
        b.triangle(middle, rim[i], rim[i + 1], board_color);
    b.triangle(middle, rim.back(), rim.front(), board_color);

    // The glare shield: towards the pilot, over the panel, and down to the nose. What is
    // behind it stays below the line of sight over its edge.
    std::vector<Vec3> visor, crest, end;
    for (const Vec3 &p : rim) {
        visor.push_back(p * 0.95);
        crest.push_back({p.x * 1.07, p.y * 1.07 - 0.006, p.z * 1.07});
        end.push_back({p.x * 1.2, p.y * 1.65 - 0.02, p.z * 1.65});
    }
    b.skin(visor, rim, dark);
    b.skin(visor, crest, dark);
    b.skin(crest, end, gray(34));
    b.tube(visor, 0.0075, lip);
    // Its lower edge, and the way from there to the footwell.
    b.quad(rim.front(), rim.back(), {-0.44, footwell_y, front_z}, {0.44, footwell_y, front_z},
           dark);

    // The head-up display: what throws the picture, and the frame of its glass.
    const auto over = [](double x, double z, double below) {
        return Vec3{x, -0.205 * z - below, z};
    };
    // It begins behind the edge of the shield, which would cover the panel's upper row.
    b.block({over(0.15, 0.72, 0), over(-0.15, 0.72, 0), over(-0.15, 0.72, 0.012),
             over(0.15, 0.72, 0.012), over(0.13, 0.95, 0), over(-0.13, 0.95, 0),
             over(-0.13, 0.95, 0.05), over(0.13, 0.95, 0.05)},
            dark);
    std::vector<Vec3> frame;
    for (const auto &p : glass_outline)
        frame.push_back(glass_plane.at(p[0], p[1]));
    b.tube(frame, 0.0032, gray(120), 6);
}

// The aircraft's nose, up to the sills, and its sides.
void nose(Builder &b) {
    struct Section {
        double z, x, y;
    };
    constexpr Section sections[] = {{back_z, sill_x, sill_y}, {front_z, sill_x, sill_y},
                                    {1.05, 0.42, -0.31},      {1.5, 0.31, -0.38},
                                    {2.1, 0.17, -0.49},       {2.8, 0.02, -0.66}};
    std::vector<Vec3> before;
    for (const Section &s : sections) {
        // The upper side, only ahead of the cockpit, and the flank.
        std::vector<Vec3> now;
        for (int k = -6; k <= 6; ++k) {
            const double t = k / 6.0;
            now.push_back({s.x * t, s.y + (1 - t * t) * s.x * 0.05, s.z});
        }
        if (s.z > front_z)
            b.skin(before, now, gray(30));
        std::swap(before, now);
    }
    for (std::size_t i = 0; i + 1 < std::size(sections); ++i)
        for (const double side : {1.0, -1.0}) {
            const auto flank = [&](const Section &s, double out, double down) {
                return Vec3{side * (s.x + out), s.y - down, s.z};
            };
            const Section &a = sections[i], &c = sections[i + 1];
            constexpr double steps[][2] = {{0, 0}, {0.09, 0.12}, {0.12, 0.35}, {0.05, 0.7}};
            for (std::size_t k = 0; k + 1 < std::size(steps); ++k)
                b.quad(flank(a, steps[k][0], steps[k][1]), flank(c, steps[k][0], steps[k][1]),
                       flank(c, steps[k + 1][0], steps[k + 1][1]),
                       flank(a, steps[k + 1][0], steps[k + 1][1]), gray(96));
        }
}

void tub(Builder &b) {
    b.quad({sill_x, floor_y, back_z}, {-sill_x, floor_y, back_z}, {-sill_x, floor_y, footwell_z},
           {sill_x, floor_y, footwell_z}, dark);
    b.quad({sill_x, floor_y, back_z}, {-sill_x, floor_y, back_z}, {-sill_x, sill_y, back_z},
           {sill_x, sill_y, back_z}, wall_color);
    // Behind the seat, up to where the game's own model goes on.
    b.quad({sill_x, sill_y, back_z}, {-sill_x, sill_y, back_z}, {-0.36, sill_y - 0.02, -1.0},
           {0.36, sill_y - 0.02, -1.0}, dark);
    // Around the feet.
    b.quad({footwell_x, sill_y, front_z}, {-footwell_x, sill_y, front_z},
           {-footwell_x, footwell_y, front_z}, {footwell_x, footwell_y, front_z}, dark);
    b.quad({footwell_x, footwell_y, front_z}, {-footwell_x, footwell_y, front_z},
           {-footwell_x, footwell_y, footwell_z}, {footwell_x, footwell_y, footwell_z}, dark);
    b.quad({footwell_x, footwell_y, footwell_z}, {-footwell_x, footwell_y, footwell_z},
           {-footwell_x, floor_y, footwell_z}, {footwell_x, floor_y, footwell_z}, dark);
    for (const double side : {1.0, -1.0}) {
        const double wall = side * sill_x, inner = side * console_x, foot = side * footwell_x;
        b.quad({wall, sill_y, back_z}, {wall, sill_y, front_z}, {wall, floor_y, front_z},
               {wall, floor_y, back_z}, wall_color);
        b.quad({wall, sill_y, front_z}, {foot, sill_y, front_z}, {foot, floor_y, front_z},
               {wall, floor_y, front_z}, dark);
        b.quad({foot, footwell_y, front_z}, {foot, footwell_y, footwell_z},
               {foot, floor_y, footwell_z}, {foot, floor_y, front_z}, dark);
        const Vec3 sill[] = {{wall, sill_y, back_z},
                             {wall, sill_y, 0},
                             {wall, sill_y, front_z},
                             {side * 0.42, -0.312, 1.05},
                             {side * 0.31, -0.388, 1.5}};
        b.tube(sill, 0.016, gray(100));
        // Ribs and a stowage box on the wall.
        for (const double z : {-0.3, -0.05, 0.2, 0.45})
            b.box({wall, console_y, z}, {wall - side * 0.012, sill_y - 0.016, z + 0.018}, edge);
        // The console, whose top slopes a little towards the pilot.
        const double low = console_y - 0.015;
        b.quad({wall, console_y, back_z}, {wall, console_y, front_z}, {inner, low, front_z},
               {inner, low, back_z}, console_color);
        b.quad({inner, low, back_z}, {inner, low, front_z}, {inner, floor_y, front_z},
               {inner, floor_y, back_z}, wall_color);
        const Vec3 rail[] = {{inner, low, back_z}, {inner, low, front_z}};
        b.tube(rail, 0.006, edge, 6);
        // A pedal.
        const double near = side * 0.055, far = side * 0.165;
        b.block({Vec3{near, -0.94, 0.86},
                 {far, -0.94, 0.86},
                 {far, -0.74, 0.96},
                 {near, -0.74, 0.96},
                 {near, -0.95, 0.88},
                 {far, -0.95, 0.88},
                 {far, -0.75, 0.98},
                 {near, -0.75, 0.98}},
                metal);
        b.box({side * 0.10, -0.9, 0.93}, {side * 0.12, -0.84, footwell_z}, edge);
    }

    // Between the knees.
    const Vec3 a = on_panel(134, board_bottom), c = on_panel(188, board_bottom);
    b.block({Vec3{a.x, a.y, a.z},
             {c.x, c.y, c.z},
             {c.x, c.y, front_z},
             {a.x, a.y, front_z},
             {0.075, floor_y, 0.52},
             {-0.075, floor_y, 0.52},
             {-0.075, floor_y, front_z},
             {0.075, floor_y, front_z}},
            console_color);
}

// Small things on the consoles. x counts from the inner edge outwards.
void controls(Builder &b, double side) {
    const auto at = [&](double x, double z, double up) {
        return Vec3{side * (console_x + x), console_y - 0.015 + x * 0.067 + up, z};
    };
    const auto plate = [&](double x0, double x1, double z0, double z1, double up, Color color) {
        b.block({at(x0, z0, 0), at(x1, z0, 0), at(x1, z1, 0), at(x0, z1, 0), at(x0, z0, up),
                 at(x1, z0, up), at(x1, z1, up), at(x0, z1, up)},
                color);
    };
    const auto knob = [&](double x, double z, double radius, Color color) {
        b.cylinder(at(x, z, 0.004), at(x, z, 0.022), radius, radius * 0.85, color);
        plate(x - 0.0015, x + 0.0015, z, z + radius * 0.8, 0.0235, gray(220));
    };
    const auto toggle = [&](double x, double z, double lean, Color color) {
        b.cylinder(at(x, z, 0.004), at(x, z, 0.009), 0.006, 0.006, metal, 8);
        b.cylinder(at(x, z, 0.008), at(x, z + lean, 0.03), 0.0022, 0.0034, color, 6);
    };
    const bool left = side > 0;
    // Each panel between two others: five along the side, the throttle has the front.
    constexpr double ends[][2] = {{-0.44, -0.31}, {-0.30, -0.17}, {-0.16, -0.03},
                                  {-0.02, 0.09},  {0.48, 0.60},   {0.61, 0.70}};
    for (const auto &e : ends)
        plate(0.018, 0.205, e[0], e[1], 0.004, housing);
    for (const auto &e : ends)
        for (const double x : {0.026, 0.197})
            for (const double z : {e[0] + 0.008, e[1] - 0.008})
                b.cylinder(at(x, z, 0.004), at(x, z, 0.0055), 0.0035, 0.003, metal, 6);
    for (const double x : {0.055, 0.11, 0.165}) {
        knob(x, 0.035, 0.014, key_color);
        toggle(x, -0.07, 0.008, metal);
        toggle(x, -0.12, -0.008, metal);
        knob(x, -0.235, left ? 0.011 : 0.017, left ? gray(170) : key_color);
        toggle(x, -0.375, 0.008, metal);
    }
    for (const double x : {0.045, 0.075, 0.105, 0.135, 0.165}) {
        plate(x, x + 0.018, 0.50, 0.52, 0.010, key_color);
        plate(x, x + 0.018, 0.54, 0.56, 0.010, x < 0.05 ? yellow : key_color);
    }
    for (const double x : {0.06, 0.12})
        plate(x, x + 0.04, 0.64, 0.665, 0.011, left ? red : key_color);
    if (left) {
        // Around the throttle.
        plate(0.045, 0.175, 0.11, 0.46, 0.028, housing);
        for (const double x : {0.08, 0.14})
            plate(x - 0.004, x + 0.004, 0.13, 0.44, 0.0285, black);
        for (const double x : {0.188, 0.205})
            toggle(x, 0.2, 0.008, red);
        return;
    }
    // A keyboard with its display and a hand controller on the other side.
    plate(0.03, 0.195, 0.11, 0.29, 0.012, edge);
    plate(0.045, 0.18, 0.235, 0.28, 0.0125, black);
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 5; ++column) {
            const double x = 0.045 + 0.028 * column, z = 0.122 + 0.027 * row;
            plate(x, x + 0.02, z, z + 0.019, 0.018, key_color);
        }
    plate(0.03, 0.195, 0.31, 0.46, 0.004, housing);
    for (const double x : {0.065, 0.112, 0.16})
        knob(x, 0.42, 0.015, key_color), toggle(x, 0.345, 0.008, metal);
}

void canopy(Builder &b) {
    const auto bow = [&](double foot, double top, double lean, double radius, Color color) {
        std::vector<Vec3> path;
        for (int k = 0; k <= 24; ++k) {
            const double t = pi * k / 24;
            // Rounder than an ellipse at the shoulders.
            const double c = std::cos(t), s = std::sin(t);
            const double x = std::copysign(std::pow(std::abs(c), 0.8), c);
            path.push_back({sill_x * x, sill_y + (top - sill_y) * std::pow(s, 0.85),
                            foot - lean * std::pow(s, 0.85)});
        }
        b.tube(path, radius, color, 10);
    };
    bow(0.44, 0.47, 0.22, 0.013, gray(46));
    bow(back_z, 0.50, 0.06, 0.022, gray(46));
    // The handle that throws it off.
    std::vector<Vec3> handle;
    for (int k = 0; k <= 8; ++k)
        handle.push_back(
            {sill_x - 0.022 - 0.022 * std::sin(pi * k / 8), sill_y - 0.05, 0.36 + 0.14 * k / 8});
    for (std::size_t k = 0; k + 1 < handle.size(); ++k)
        b.tube({handle.data() + k, 2}, 0.008, k % 2 ? black : yellow);
}
} // namespace

Vec3 on_panel(double column, double row, double out) { return panel_plane.at(column, row, out); }

Mesh hull() {
    Builder b;
    front(b);
    nose(b);
    tub(b);
    controls(b, 1);
    controls(b, -1);
    canopy(b);
    return std::move(b.mesh);
}

Mesh instruments(Panel panel) {
    Builder b;
    if (panel == Panel::round) {
        for (const double shift : {0.0, 122.2}) {
            const double columns[] = {83.3 + shift, 91.5 + shift, 99.5 + shift, 107.5 + shift,
                                      115.5 + shift};
            constexpr double rows[] = {137.3, 144.3, 151.3, 158.3, 165.2};
            b.display({72 + shift, 129.5, 127 + shift, 173.5},
                      {78 + shift, 134.5, 121 + shift, 167.5}, columns, 131.7, 170.5, rows,
                      74.7 + shift, 124 + shift);
        }
        constexpr double columns[] = {144.5, 152.5, 160.5, 168.5, 176.5};
        constexpr double rows[] = {162.7, 169.7, 176.6, 183.6, 190.6};
        b.display({132, 153.5, 190, 199.5}, {138, 159, 183, 194.5}, columns, 156.2, 197, rows, 135,
                  186.3);
        b.screen({138, 126.7, 183, 149.5});
        b.key({130, 128.5, 136, 143.5});
        b.key({185, 128.5, 191.5, 143.5});
        b.key({57.5, 147, 69.7, 158.8});
        b.key({59.2, 161.3, 70, 173.6});
        b.key({31.8, 179, 61, 187.6});
        b.key({62.7, 179, 95, 187.6});
        b.key({31.8, 189.4, 61, 198});
        b.key({62.7, 189.4, 95, 198});
        b.screen({100, 176, 128, 199});
        b.dial(206.5, 187.4, 11.6, 11.6, 0.012); // the artificial horizon, a ball
        b.dial(236.6, 187.4, 13, 12.2, 0);
        b.key({254.3, 154.8, 273.8, 163.9});
        b.key({254.3, 165, 273.8, 174});
        b.key({254.3, 175, 273.8, 184});
        b.screen({256, 188, 289, 199});
        for (const double column : {54.0, 268.0})
            b.screw(column, 151);
    } else {
        b.slab({91.7, 137.5, 230, 188.4}, 0, 0.008, housing);
        b.rim({91.7, 137.5, 230, 188.4}, 0.8, 0, 0.0095, edge);
        b.picture({92.5, 138.5, 229, 144.5}, 0.0083);
        for (int i = 0; i < 3; ++i) {
            const double left = 92.7 + 46 * i;
            const Builder::Area inner{left, 146.4, left + 44.5, 181};
            b.rim(inner, 0.7, 0.008, 0.0115, edge);
            b.picture(inner, 0.0083);
            for (int k = 0; k < 6; ++k)
                b.button(left + 3.5 + 7.5 * k, 185);
        }
        b.key({75, 140, 89.8, 157});
        b.key({231.7, 140, 246.8, 148.7});
        b.key({232.3, 151, 247.2, 160.7});
        b.key({67.8, 158.9, 87.6, 168});
        b.key({62.5, 170, 79.8, 176.8});
        b.key({49, 178, 79.8, 185.8});
        b.screen({48, 188, 79.8, 199});
        b.screen({82.5, 169.8, 87.3, 197});
        b.key({95.2, 190.2, 125, 198.8});
        b.key({126.6, 190.2, 157.3, 198.8});
        b.key({160, 189, 171, 199});
        b.key({173.7, 190.2, 194.7, 198.8});
        b.key({196.6, 190.2, 218, 198.8});
        b.key({219.3, 191, 230.5, 197});
        b.dial(246.8, 174.4, 12, 11.2, 0.012);
        b.screen({231.5, 189.7, 265, 195.8});
        b.key({263, 166.5, 267, 172});
        b.key({263, 174, 267, 179});
        b.key({263, 181, 271, 185});
        // The original's panel is narrower. Here there is room for a vent on each side.
        for (const double column : {40.0, 282.0})
            for (int k = 0; k < 4; ++k)
                b.knob(column, 188, 0.021 - 0.005 * k, 0.004 + 0.001 * k, k % 2 ? edge : housing);
        for (const double column : {57.0, 264.0})
            b.screw(column, 158);
    }
    for (const double column : {33.0, 289.0})
        b.screw(column, 202);
    return std::move(b.mesh);
}

Mesh seat() {
    Builder b;
    const auto pad = [&](const Vec3 &low, const Vec3 &high, double half, double thick,
                         Color color) {
        // From the lower to the upper end of its front, with the edges taken off.
        const Vec3 up = normalize(high - low), out = normalize(cross({1, 0, 0}, up));
        const auto at = [&](const Vec3 &p, double x, double depth) {
            return p + Vec3{x, 0, 0} - out * depth;
        };
        const Vec3 l = low + up * 0.02, h = high - up * 0.02;
        const std::array<Vec3, 4> front{at(l, half - 0.02, 0), at(l, 0.02 - half, 0),
                                        at(h, 0.02 - half, 0), at(h, half - 0.02, 0)};
        const std::array<Vec3, 4> middle{at(low, half, 0.02), at(low, -half, 0.02),
                                         at(high, -half, 0.02), at(high, half, 0.02)};
        const std::array<Vec3, 4> back{at(low, half, thick), at(low, -half, thick),
                                       at(high, -half, thick), at(high, half, thick)};
        b.quad(front[0], front[1], front[2], front[3], color);
        b.quad(back[0], back[1], back[2], back[3], color);
        for (std::size_t i = 0; i < 4; ++i) {
            const std::size_t k = (i + 1) % 4;
            b.quad(front[i], front[k], middle[k], middle[i], color);
            b.quad(middle[i], middle[k], back[k], back[i], color);
        }
    };
    pad({0, -0.11, -0.20}, {0, 0.06, -0.21}, 0.09, 0.12, dark);
    pad({0, -0.70, -0.10}, {0, -0.13, -0.19}, 0.215, 0.10, cushion);
    pad({0, -0.66, 0.34}, {0, -0.72, -0.10}, 0.215, 0.08, cushion);
    for (const double side : {1.0, -1.0}) {
        b.box({side * 0.22, floor_y, -0.36}, {side * 0.24, -0.60, 0.33}, wall_color);
        b.box({side * 0.15, -0.70, -0.44}, {side * 0.19, 0.02, -0.33}, edge); // its rails
        // Straps, and the handles between and beside the knees.
        const Vec3 strap[] = {{side * 0.06, -0.135, -0.18},
                              {side * 0.085, -0.42, -0.135},
                              {side * 0.12, -0.69, -0.09},
                              {side * 0.10, -0.695, 0.0}};
        for (int k = 0; k < 3; ++k) {
            const Vec3 half{0.02, 0, 0};
            b.quad(strap[k] - half, strap[k] + half, strap[k + 1] + half, strap[k + 1] - half,
                   gray(100));
        }
    }
    const Vec3 handle[] = {
        {0.05, -0.69, 0.345}, {0.04, -0.60, 0.36}, {-0.04, -0.60, 0.36}, {-0.05, -0.69, 0.345}};
    for (int k = 0; k < 3; ++k)
        b.tube({handle + k, 2}, 0.009, k == 1 ? black : yellow);
    return std::move(b.mesh);
}

namespace {
constexpr double stick_z = 0.42, stick_base = -0.93;
}

Mesh stick() {
    Builder b;
    b.box({0.055, floor_y, stick_z - 0.055}, {-0.055, stick_base - 0.02, stick_z + 0.055}, edge);
    b.cylinder({0, stick_base - 0.02, stick_z}, {0, stick_base + 0.05, stick_z}, 0.05, 0.02, black);
    b.cylinder({0, stick_base, stick_z}, {0, -0.62, stick_z - 0.02}, 0.012, 0.012, metal);
    // The grip leans forward, with its trigger ahead and buttons on its head.
    b.cylinder({0, -0.64, stick_z - 0.02}, {0, -0.61, stick_z - 0.02}, 0.028, 0.024, black);
    b.cylinder({0, -0.61, stick_z - 0.02}, {0, -0.50, stick_z - 0.005}, 0.019, 0.022, black);
    b.block({Vec3{0.027, -0.51, stick_z - 0.035},
             {-0.027, -0.51, stick_z - 0.035},
             {-0.027, -0.51, stick_z + 0.03},
             {0.027, -0.51, stick_z + 0.03},
             {0.024, -0.462, stick_z - 0.02},
             {-0.024, -0.462, stick_z - 0.02},
             {-0.024, -0.468, stick_z + 0.03},
             {0.024, -0.468, stick_z + 0.03}},
            black);
    b.cylinder({0.011, -0.466, stick_z}, {0.011, -0.455, stick_z}, 0.007, 0.006, red);
    b.cylinder({-0.011, -0.466, stick_z + 0.01}, {-0.011, -0.452, stick_z + 0.01}, 0.006, 0.007,
               key_color);
    b.box({0.005, -0.56, stick_z + 0.015}, {-0.005, -0.525, stick_z + 0.034}, red);
    return std::move(b.mesh);
}

Mesh throttle() {
    Builder b;
    // Two levers side by side, for as many engines.
    for (const double x : {console_x + 0.08, console_x + 0.14}) {
        b.box({x - 0.004, console_y - 0.02, 0.15}, {x + 0.004, console_y + 0.075, 0.17}, metal);
        b.box({x - 0.026, console_y + 0.07, 0.13}, {x + 0.026, console_y + 0.105, 0.195}, black);
        b.cylinder({x, console_y + 0.105, 0.165}, {x, console_y + 0.112, 0.165}, 0.009, 0.008,
                   key_color);
    }
    b.cylinder({console_x + 0.052, console_y + 0.088, 0.17},
               {console_x + 0.044, console_y + 0.088, 0.17}, 0.007, 0.006, red);
    return std::move(b.mesh);
}

Mesh glass() {
    Builder b;
    const auto at = [&](std::size_t i) {
        return glass_plane.at(glass_outline[i][0], glass_outline[i][1]);
    };
    for (std::size_t i = 2; i < std::size(glass_outline); ++i)
        b.triangle(at(0), at(i - 1), at(i), {120, 200, 150});
    return std::move(b.mesh);
}

Mat4 stick_place(double roll, double pitch) {
    // It turns about its foot. For these small angles leaning will do.
    constexpr double most = 0.2;
    const double x = std::clamp(roll, -1.0, 1.0) * most, z = std::clamp(pitch, -1.0, 1.0) * most;
    return {1,
            0,
            0,
            0,
            float(x),
            1,
            float(z),
            0,
            0,
            0,
            1,
            0,
            float(-x * stick_base),
            0,
            float(-z * stick_base),
            1};
}

Mat4 throttle_place(double part) {
    const double z = 0.24 * std::clamp(part, 0.0, 1.0);
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, float(z), 1};
}

} // namespace jf2::cockpit
