// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The pitch ladder of JetFighter III's head-up display (19319), without the
// original's roundings: that turns it with a matrix of 8 bits and puts the ends of
// each dash on whole pixels, so that the dashes of a rung point in different directions.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace jf2::third {

struct HudLadder {
    using Point = std::array<double, 2>;
    struct Line {
        Point from, to;
    };

    std::array<std::array<double, 3>, 3> view{}; // rows: right, up, ahead, with their scales
    double zoom = 0;                             // pixels per tangent
    Point middle{};                              // where the view points to
    Point offset{};                              // sideways, to the velocity vector
    Point low{}, high{};                         // of the part of the picture it may use

    static constexpr double unit = 0x4000;

    // With the heading left out. Angles are in radians.
    static std::array<std::array<double, 3>, 3> matrix(double pitch, double roll,
                                                       const std::array<double, 3> &scales) {
        const double sp = std::sin(pitch), cp = std::cos(pitch), sr = std::sin(roll),
                     cr = std::cos(roll);
        std::array<std::array<double, 3>, 3> m{
            {{cr, -cp * sr, -sp * sr}, {sr, cp * cr, sp * cr}, {0, -sp, cp}}};
        for (std::size_t i = 0; i < 3; ++i)
            for (double &value : m[i])
                value *= scales[i];
        return m;
    }

    // The part of the way from the middle to the velocity vector that is along the
    // horizon. up is the direction of the ladder on the screen.
    static Point sideways(const Point &way, const Point &up) {
        const double square = up[0] * up[0] + up[1] * up[1];
        if (square <= 0)
            return {};
        const double along = (way[0] * up[0] + way[1] * up[1]) / square;
        return {way[0] - up[0] * along, way[1] - up[1] * along};
    }

    std::optional<Point> project(double x, double y, double z) const {
        const auto row = [&](std::size_t i) {
            return view[i][0] * x + view[i][1] * y + view[i][2] * z;
        };
        const double right = row(0), up = row(1), ahead = row(2);
        if (ahead <= 0 || std::abs(right) >= 4 * ahead || std::abs(up) >= 4 * ahead)
            return {};
        return Point{middle[0] + offset[0] + zoom * right / ahead,
                     middle[1] + offset[1] - zoom * up / ahead};
    }
    std::optional<Point> project(double x, double degrees) const {
        const double angle = degrees * std::numbers::pi / 180;
        return project(x, -std::sin(angle) * unit, std::cos(angle) * unit);
    }

    // All lines of the rung at so many degrees, below the horizon if positive.
    std::vector<Line> rung(int degrees) const {
        constexpr double inner = 768;
        const double outer = degrees ? 1664 : 2304;
        const int hook = degrees > 0 ? -1 : 1; // towards the horizon, but down at it
        std::vector<Line> lines;
        for (const double side : {-1.0, 1.0}) {
            const auto from = project(side * outer, degrees), to = project(side * inner, degrees),
                       end = project(side * outer, degrees + hook);
            if (from && to) {
                // Dashes and the gaps between them are as 256 to 224.
                constexpr int dashes = 4;
                constexpr double dash = 256, gap = 224, all = dashes * dash + (dashes - 1) * gap;
                if (degrees > 0)
                    for (int i = 0; i < dashes; ++i) {
                        const double at = i * (dash + gap);
                        add(lines, between(*from, *to, at / all),
                            between(*from, *to, (at + dash) / all));
                    }
                else
                    add(lines, *from, *to);
            }
            if (from && end)
                add(lines, *from, *end);
        }
        return lines;
    }

  private:
    static Point between(const Point &a, const Point &b, double t) {
        return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
    }
    // Cuts the line off at the borders, which leaves its direction alone.
    void add(std::vector<Line> &lines, const Point &a, const Point &b) const {
        double begin = 0, end = 1;
        for (std::size_t i = 0; i < 2; ++i) {
            const double way = b[i] - a[i];
            if (way == 0) {
                if (a[i] < low[i] || a[i] > high[i])
                    return;
                continue;
            }
            const double s = (low[i] - a[i]) / way, t = (high[i] - a[i]) / way;
            begin = std::max(begin, std::min(s, t));
            end = std::min(end, std::max(s, t));
        }
        if (begin < end)
            lines.push_back({between(a, b, begin), between(a, b, end)});
    }
};

} // namespace jf2::third
