// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "third_motion.hpp"
#include <algorithm>
#include <cmath>

namespace jf2::third {
namespace {
constexpr double fastest = 2000 / metres_per_unit; // units per second, of anything
constexpr double start = 10 / metres_per_unit;     // for what is slow, but uneven
constexpr double widest_turn = 0.5;                // cosine, between two pictures
constexpr double longest_gap = 0.25;               // seconds
constexpr std::size_t waits_kept = 16;

struct Turn {
    double w = 1;
    Vec3 v;
};
using Axes = std::array<Vec3, 3>;

// What takes the axes b to a. Of a turn and its opposite the one that is shorter.
Turn turn_between(const Axes &a, const Axes &b) {
    std::array<std::array<double, 3>, 3> m{};
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 to = normalize(a[i]), from = normalize(b[i]);
        const std::array<double, 3> t{to.x, to.y, to.z}, f{from.x, from.y, from.z};
        for (std::size_t r = 0; r < 3; ++r)
            for (std::size_t c = 0; c < 3; ++c)
                m[r][c] += t[r] * f[c];
    }
    // Turns of up to a half have a w that is not small, see widest_turn.
    const double w = std::sqrt(std::max(1 + m[0][0] + m[1][1] + m[2][2], 1e-9)) / 2;
    return {w, Vec3{m[2][1] - m[1][2], m[0][2] - m[2][0], m[1][0] - m[0][1]} * (1 / (4 * w))};
}
// The rest of a turn after a part of it. Linear, so that two things that turn
// together stay together.
Turn rest(const Turn &turn, double part) {
    Turn t{turn.w * (1 - part) + part, turn.v * (1 - part)};
    const double size = std::sqrt(t.w * t.w + dot(t.v, t.v));
    return {t.w / size, t.v * (1 / size)};
}
Vec3 turned(const Turn &t, const Vec3 &p) {
    const Vec3 c = cross(t.v, p) * 2;
    return p + c * t.w + cross(t.v, c);
}

Mat4 moved(const Vec3 &by) {
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, float(by.x), float(by.y), float(by.z), 1};
}
// The world is mirrored on its way to the vertices.
Vec3 mirrored(const Vec3 &v) { return {-v.x, v.y, v.z}; }
Axes axes_of(const Placement &p) { // of the thing, in the world of the vertices
    return {Vec3{-p.right.x, p.up.x, p.forward.x}, Vec3{-p.right.y, p.up.y, p.forward.y},
            Vec3{-p.right.z, p.up.z, p.forward.z}};
}
} // namespace

Moment between(const Scene *from, const Scene &to, double part) {
    const Picture &b = *to.third;
    Moment moment{{}, to.right_to_left, to.up, to.forward, {}};
    for (const Picture::Piece &piece : b.pieces)
        moment.places.push_back(moved(piece.key ? Vec3{} : mirrored(piece.at.position)));
    if (!from || !from->third || part >= 1)
        return moment;
    const Picture &a = *from->third;
    const double gap = b.time - a.time, furthest = fastest * gap + start;
    Vec3 apart = a.eye - b.eye;
    apart.x *= b.stretch;
    const Turn turn = turn_between({from->right_to_left, from->up, from->forward},
                                   {to.right_to_left, to.up, to.forward});
    if (gap <= 0 || gap > longest_gap || a.outside != b.outside || from->in_seat != to.in_seat ||
        length(apart) > furthest || turn.w < widest_turn)
        return moment;

    moment.eye = mirrored(apart) * (1 - part);
    const Turn left = rest(turn, part);
    moment.right_to_left = turned(left, to.right_to_left);
    moment.up = turned(left, to.up);
    moment.forward = turned(left, to.forward);
    for (std::size_t i = 0; i < b.pieces.size(); ++i) {
        const Picture::Piece &piece = b.pieces[i];
        const auto before = std::ranges::find(a.pieces, piece.key, &Picture::Piece::key);
        if (!piece.key || before == a.pieces.end())
            continue;
        const Vec3 way = before->at.position + apart - piece.at.position;
        const Turn whole = turn_between(axes_of(before->at), axes_of(piece.at));
        if (length(way) > furthest || whole.w < widest_turn)
            continue;
        const Turn some = rest(whole, part);
        const Vec3 middle = mirrored(piece.at.position), was = mirrored(before->at.position),
                   x = turned(some, {1, 0, 0}), y = turned(some, {0, 1, 0}),
                   z = turned(some, {0, 0, 1}),
                   by = piece.cockpit ? moment.eye + (was - turned(whole, middle)) * (1 - part)
                                      : middle + mirrored(way) * (1 - part) - turned(some, middle);
        moment.places[i] = {
            float(x.x), float(x.y), float(x.z), 0, float(y.x),  float(y.y),  float(y.z),  0,
            float(z.x), float(z.y), float(z.z), 0, float(by.x), float(by.y), float(by.z), 1};
    }
    return moment;
}

void Timeline::add(double time, double now) {
    if (!times_.empty()) {
        if (time - times_.back() <= longest_gap)
            waits_.push_back(std::clamp(now - times_.back(), 0.0, longest_gap));
        if (waits_.size() > waits_kept)
            waits_.pop_front();
    }
    times_.push_back(time);
}

Timeline::Choice Timeline::at(double now, std::size_t &forgotten) {
    forgotten = 0;
    if (times_.empty())
        return {};
    // Changes of the delay slow down or speed up what is to be seen, but it goes on.
    const double wanted = waits_.empty() ? 0 : *std::ranges::max_element(waits_);
    const double passed = running_ ? std::max(now - delay_ - shown_, 0.0) : 0;
    if (!running_)
        delay_ = wanted;
    else
        delay_ += std::clamp(wanted - delay_, -0.1 * passed, 0.3 * passed);
    running_ = true;
    shown_ = std::max(shown_, now - delay_);
    while (times_.size() > 1 && times_[1] <= shown_) {
        times_.pop_front();
        ++forgotten;
    }
    if (times_.size() == 1)
        return {0, 0, 1, true};
    const double part = std::clamp((shown_ - times_[0]) / (times_[1] - times_[0]), 0.0, 1.0);
    return {0, 1, part, false};
}

} // namespace jf2::third
