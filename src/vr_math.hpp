// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "model_draw.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace jf2 {

// From the lengths of the aircraft models: 41.6 units for the 19.1 m of an
// F-14, 36.9 for an F-18's 17.1 m, 42.5 for an F-22's 18.9 m.
inline constexpr double metres_per_unit = 0.46;

// The seat's space: the axes of a scene's camera, x to the left, y up, z
// forward, in metres from where the head rests. OpenXR has x to the right and
// z backward.
struct EyeView {
    Vec3 position, forward{0, 0, 1}, up{0, 1, 0};
    double left = -1, right = 1, down = -1, up_tangent = 1; // tangents of the half angles
    int width = 0, height = 0;                              // of the eye's picture
};

struct Quaternion {
    double x = 0, y = 0, z = 0, w = 1;
};

inline Vec3 rotate(const Quaternion &q, const Vec3 &v) {
    const Vec3 a{q.x, q.y, q.z};
    const Vec3 t = cross(a, v) * 2;
    return v + t * q.w + cross(a, t);
}

// Turned to the right, up and clockwise, in radians, as OpenXR would report it.
inline Quaternion head_turned(double yaw, double pitch, double roll) {
    const auto times = [](const Quaternion &a, const Quaternion &b) {
        const Vec3 u{a.x, a.y, a.z}, v{b.x, b.y, b.z};
        const Vec3 r = v * a.w + u * b.w + cross(u, v);
        return Quaternion{r.x, r.y, r.z, a.w * b.w - dot(u, v)};
    };
    const Quaternion y{0, std::sin(-yaw / 2), 0, std::cos(yaw / 2)};
    const Quaternion x{std::sin(pitch / 2), 0, 0, std::cos(pitch / 2)};
    const Quaternion z{0, 0, std::sin(-roll / 2), std::cos(roll / 2)};
    return times(y, times(x, z));
}

// Where the head rests and which way is straight ahead, in OpenXR's space.
struct Seat {
    Vec3 origin;
    double yaw = 0; // about the vertical, to the left

    // Of a direction or, less the origin, a place.
    Vec3 from_openxr(const Vec3 &v) const {
        const double c = std::cos(yaw), s = std::sin(yaw);
        return {-(c * v.x - s * v.z), v.y, -(s * v.x + c * v.z)};
    }
    void look_ahead(const Quaternion &head) {
        const Vec3 f = rotate(head, {0, 0, -1});
        if (std::hypot(f.x, f.z) > 1e-3) // else straight up or down
            yaw = std::atan2(-f.x, -f.z);
    }
    // The places are those of the eyes, in OpenXR's space. The head cannot leave
    // the cockpit; the eyes keep their distance.
    void place(const std::array<Vec3, 2> &places, const std::array<Quaternion, 2> &turned,
               std::array<EyeView, 2> &eyes) const {
        constexpr double reach = 0.5;
        const Vec3 middle = (places[0] + places[1]) * 0.5, moved = middle - origin;
        const Vec3 kept = moved * (reach / std::max(reach, length(moved)));
        for (std::size_t i = 0; i < 2; ++i) {
            eyes[i].position = from_openxr(kept + places[i] - middle);
            eyes[i].forward = from_openxr(rotate(turned[i], {0, 0, -1}));
            eyes[i].up = from_openxr(rotate(turned[i], {0, 1, 0}));
        }
    }
};

} // namespace jf2
