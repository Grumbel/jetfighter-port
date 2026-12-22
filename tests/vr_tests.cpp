// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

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
} // namespace

int main() {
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
