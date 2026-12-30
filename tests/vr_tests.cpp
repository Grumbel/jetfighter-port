// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cockpit.hpp"
#include "gl_view.hpp"
#include "vr_math.hpp"
#include <cstdio>
#include <numbers>

using namespace jf2;

namespace {
int failures = 0;

void near(const Vec3 &a, const Vec3 &b, const char *what) {
    if (length(a - b) < 1e-6)
        return;
    std::printf("%s: %g,%g,%g instead of %g,%g,%g\n", what, a.x, a.y, a.z, b.x, b.y, b.z);
    ++failures;
}

// Where a point of the seat's space is in an eye's picture, -1 to 1.
Vec3 seen(const EyeView &eye, const Vec3 &p) {
    const Mat4 m = multiply(projection(eye.left, eye.right, eye.down, eye.up_tangent, 0.05),
                            look_along(eye.position, eye.forward, eye.up));
    const auto row = [&](std::size_t r) {
        return m[r] * p.x + m[4 + r] * p.y + m[8 + r] * p.z + m[12 + r];
    };
    return {row(0) / row(3), row(1) / row(3), row(3)};
}

// How far along the ray from the seat a triangle is, or nothing.
double hit(const Vec3 &ray, const cockpit::Vertex *t) {
    const auto place = [](const cockpit::Vertex &v) { return Vec3{v.x, v.y, v.z}; };
    const Vec3 a = place(t[0]), ab = place(t[1]) - a, ac = place(t[2]) - a;
    const Vec3 p = cross(ray, ac);
    const double size = dot(ab, p);
    if (std::abs(size) < 1e-12)
        return 1e9;
    const Vec3 q = cross(a * -1, ab);
    const double u = dot(a * -1, p) / size, v = dot(ray, q) / size, at = dot(ac, q) / size;
    return u < 0 || v < 0 || u + v > 1 || at <= 0 ? 1e9 : at;
}

// The instruments have to be where the game's picture has them, and nothing may be
// in front of them.
void instruments(cockpit::Panel panel, const char *name) {
    const cockpit::Mesh shown = cockpit::instruments(panel);
    cockpit::Mesh all = shown;
    for (const cockpit::Mesh &part : {cockpit::hull(), cockpit::stick(), cockpit::throttle()})
        all.insert(all.end(), part.begin(), part.end());
    int hidden = 0, moved = 0, outside = 0, pictures = 0;
    for (std::size_t i = 0; i + 2 < shown.size(); i += 3) {
        const cockpit::Vertex *t = &shown[i];
        if (t->a)
            continue;
        ++pictures;
        Vec3 middle;
        for (int k = 0; k < 3; ++k) {
            const cockpit::Vertex &v = t[k];
            middle = middle + Vec3{v.x, v.y, v.z} * (1.0 / 3);
            // The original's view: 128 / 168 are 160 columns, 128 / 252 are 88 rows.
            const double column = 160 - v.x / v.z * 160 * 168 / 128,
                         row = 88 - v.y / v.z * 88 * 252 / 128;
            moved += std::hypot(column - v.column, row - v.row) > 2.5;
            outside += v.column < 0 || v.column > 320 || v.row < 119 || v.row > 200;
        }
        for (std::size_t j = 0; j + 2 < all.size(); j += 3)
            if (all[j].a && hit(middle, &all[j]) < 0.999) { // a ball may be before its case
                ++hidden;
                std::printf("%s panel: column %g, row %g is hidden at %g,%g,%g\n", name,
                            (t[0].column + t[1].column + t[2].column) / 3,
                            (t[0].row + t[1].row + t[2].row) / 3, all[j].x, all[j].y, all[j].z);
                break;
            }
    }
    if (hidden || moved || outside || !pictures) {
        std::printf("%s panel: of %d pictures %d hidden, %d corners moved, %d outside\n", name,
                    pictures, hidden, moved, outside);
        ++failures;
    }
}

// Nothing may be in front of the symbols of the head-up display either. Lowest is the load
// factor at the left.
void display() {
    const cockpit::Mesh hull = cockpit::hull();
    for (double row = 48.5; row < 125; row += 1) // the middles of pixels
        for (double column = 89.5; column <= (row < 118 ? 232 : 105); column += 1) {
            const Vec3 ray{(160 - column) / 160 * 128 / 168, (88 - row) / 88 * 128 / 252, 1};
            for (std::size_t j = 0; j + 2 < hull.size(); j += 3)
                if (hit(ray, &hull[j]) < 1e8) {
                    std::printf("column %g, row %g of the display is hidden\n", column, row);
                    ++failures;
                    return;
                }
        }
}
} // namespace

int main() {
    display();
    instruments(cockpit::Panel::round, "round");
    instruments(cockpit::Panel::flat, "flat");
    // The stick turns about its foot; to the left is positive, as is forward.
    const Mat4 leaning = cockpit::stick_place(1, -1);
    if (!(leaning[4] > 0) || !(leaning[6] < 0) || !(cockpit::throttle_place(1)[14] > 0)) {
        std::printf("stick or throttle moves the wrong way\n");
        ++failures;
    }

    constexpr double quarter = std::numbers::pi / 2;
    std::array<EyeView, 2> eyes;
    const Vec3 left{-0.032, 0, 0}, right{0.032, 0, 0}; // OpenXR: x to the right
    const Quaternion ahead;

    Seat seat;
    seat.place({left, right}, {ahead, ahead}, eyes);
    near(eyes[0].position, {0.032, 0, 0}, "left eye");
    near(eyes[1].position, {-0.032, 0, 0}, "right eye");
    near(eyes[0].forward, {0, 0, 1}, "ahead");
    near(eyes[0].up, {0, 1, 0}, "up");
    // Something near is further right for the left eye.
    const Vec3 a = seen(eyes[0], {0, 0, 1}), b = seen(eyes[1], {0, 0, 1});
    near(a, {0.032, 0, 1}, "seen by the left eye");
    near(b, {-0.032, 0, 1}, "seen by the right eye");

    const auto turned = [&](double yaw, double pitch, double roll) {
        const Quaternion q = head_turned(yaw, pitch, roll);
        seat.place({left, right}, {q, q}, eyes);
    };
    turned(quarter, 0, 0);
    near(eyes[0].forward, {-1, 0, 0}, "turned right");
    near(eyes[0].up, {0, 1, 0}, "turned right, up");
    turned(0, quarter, 0);
    near(eyes[0].forward, {0, 1, 0}, "turned up");
    near(eyes[0].up, {0, 0, -1}, "turned up, up");
    turned(0, 0, quarter);
    near(eyes[0].forward, {0, 0, 1}, "clockwise");
    near(eyes[0].up, {-1, 0, 0}, "clockwise, up");

    // Whoever sits somewhere else and looks elsewhere looks ahead after that.
    const Quaternion q = head_turned(0.7, 0, 0);
    const Vec3 at{3, 1.2, -2}, side = rotate(q, right);
    seat.origin = at;
    seat.look_ahead(q);
    seat.place({at - side, at + side}, {q, q}, eyes);
    near(eyes[0].forward, {0, 0, 1}, "recentered");
    near(eyes[0].position, {0.032, 0, 0}, "recentered, left eye");
    // A step forward from there, as far as the cockpit allows.
    const Vec3 step = rotate(q, {0, 0, -1});
    seat.place({at + step * 0.1 - side, at + step * 0.1 + side}, {q, q}, eyes);
    near(eyes[1].position, {-0.032, 0, 0.1}, "leaning forward");
    seat.place({at + step * 4 - side, at + step * 4 + side}, {q, q}, eyes);
    near(eyes[1].position, {-0.032, 0, 0.5}, "too far forward");

    std::printf("%d failures\n", failures);
    return failures != 0;
}
