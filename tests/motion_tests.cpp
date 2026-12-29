// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// What is shown between two of JetFighter III's pictures.

#include "third_motion.hpp"
#include <cmath>
#include <cstdio>
#include <memory>

namespace jf2::third {
namespace {
int failures = 0;
void check(bool good, const char *what, int line) {
    if (good)
        return;
    std::printf("line %d: %s\n", line, what);
    ++failures;
}
#define CHECK(x) check(bool(x), #x, __LINE__)

bool near(const Vec3 &a, const Vec3 &b, double e = 1e-3) { return length(a - b) < e; }
Vec3 by(const Mat4 &m, const Vec3 &v) {
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12],
            m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13],
            m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14]};
}
Vec3 vertex(const Placement &p, const Vec3 &v) { // as Painter makes them
    const Vec3 at = p.out(v);
    return {-at.x, at.y, at.z};
}

// Looking and flying at a heading, with the cockpit around the eye and another
// aircraft at a place in the world.
Scene scene(double time, const Vec3 &eye, double heading, const Vec3 &other) {
    Scene s;
    s.valid = s.in_seat = true;
    const Placement axes = upright({}, heading * full_circle / 360);
    auto picture = std::make_shared<Picture>();
    picture->time = time;
    picture->eye = eye;
    picture->stretch = 0.5;
    // upright() has the rows of the matrix; the view has the thing's axes in the world.
    s.right_to_left = {axes.right.x, -axes.up.x, -axes.forward.x};
    s.up = {-axes.right.y, axes.up.y, axes.forward.y};
    s.forward = {-axes.right.z, axes.up.z, axes.forward.z};
    const auto list = std::make_shared<TexturedList>();
    picture->pieces.push_back({list, 0, {.position = {5, 6, 7}}, false});
    Placement own = axes;
    own.position = own.turned({0, 1, 2}) * -1;
    picture->pieces.push_back({list, 1, own, true});
    Vec3 position = other - eye;
    position.x *= 0.5;
    picture->pieces.push_back({list, 2, {.position = position}, false});
    s.third = picture;
    return s;
}

void moments() {
    const Scene a = scene(1, {100, 50, 200}, 20, {300, 60, 400}),
                b = scene(1.05, {110, 52, 230}, 40, {320, 60, 400});
    const Vec3 corner{1, 2, 3};
    // Its end is the second scene.
    const Moment end = between(&a, b, 1), alone = between(nullptr, b, 0.3);
    for (const Moment &m : {end, alone}) {
        CHECK(near(m.eye, {}) && near(m.forward, b.forward) && near(m.up, b.up));
        CHECK(near(by(m.places[0], {}), {-5, 6, 7}));
        CHECK(near(by(m.places[1], corner), corner));
    }
    // Its beginning is the first one: things are where they were for that eye.
    const Moment begin = between(&a, b, 0);
    CHECK(near(begin.forward, a.forward) && near(begin.up, a.up));
    CHECK(near(begin.right_to_left, a.right_to_left));
    CHECK(near(begin.eye, {5, -2, -30}));
    for (const std::size_t i : {1, 2})
        CHECK(near(by(begin.places[i], vertex(b.third->pieces[i].at, corner)) - begin.eye,
                   vertex(a.third->pieces[i].at, corner)));
    // On the way the cockpit does not move for the eye.
    const auto seen = [&](const Moment &m) {
        const Vec3 v = by(m.places[1], vertex(b.third->pieces[1].at, corner)) - m.eye;
        return Vec3{dot(v, m.right_to_left), dot(v, m.up), dot(v, m.forward)};
    };
    for (const double part : {0.25, 0.5, 0.9}) {
        const Moment m = between(&a, b, part);
        CHECK(near(seen(m), seen(end)));
        CHECK(std::abs(length(m.forward) - 1) < 1e-6);
        CHECK(near(m.eye, begin.eye * (1 - part)));
    }
    const Vec3 half = between(&a, b, 0.5).forward;
    CHECK(near(half, normalize(a.forward + b.forward), 1e-2));

    // Jumps are not flown through.
    const Scene far = scene(1, {90000, 50, 200}, 20, {300, 60, 400}),
                behind = scene(1, {100, 50, 200}, 200, {300, 60, 400}),
                old = scene(0, {100, 50, 200}, 20, {300, 60, 400});
    for (const Scene *s : {&far, &behind, &old})
        CHECK(near(between(s, b, 0).eye, {}) && near(between(s, b, 0).forward, b.forward));
    // Nor by a single thing, such as another in the same place of the table.
    const Scene other = scene(1, {100, 50, 200}, 20, {90000, 60, 400});
    CHECK(near(by(between(&other, b, 0).places[2], corner), corner));
    CHECK(near(between(&other, b, 0).eye, begin.eye));
}

void times() {
    Timeline line;
    std::size_t gone = 0;
    CHECK(line.at(1, gone).last);
    // Pictures at uneven times, looked at evenly: what is shown never stops or jumps,
    // once it has seen how uneven they are.
    std::deque<double> kept;
    double next = 10, last = 0;
    int n = 0;
    for (double now = 10; now < 14; now += 0.007) {
        while (next <= now) {
            line.add(next, now);
            kept.push_back(next);
            next += ++n % 3 ? 0.02 : 0.035;
        }
        const auto c = line.at(now, gone);
        kept.erase(kept.begin(), kept.begin() + std::ptrdiff_t(gone));
        const double shown = kept[c.from] + (kept[c.to] - kept[c.from]) * c.part;
        if (now > 11) {
            // The delay is made longer by at most 30 percent of the time, and shorter
            // by at most 10.
            CHECK(shown - last > 0.0069 * 0.7 && shown - last < 0.0071 * 1.1);
            CHECK(now - shown < 0.0425);
        }
        CHECK(shown >= last);
        last = shown;
    }
    // Then none come any more.
    const auto c = line.at(15, gone);
    CHECK(c.last && c.part == 1 && c.from == c.to);
}

// A menu, where a display with 60 pictures per second gets each of the machine's 70
// frames when it comes, must not leave a pause for afterwards.
void pace() {
    using namespace std::chrono_literals;
    using Time = std::chrono::steady_clock::time_point;
    constexpr auto period = 16667us, frame = 14268us;
    Time now{}, next{};
    for (int i = 0; i < 5000; ++i) {
        now += frame;
        next = next_picture(next, now, period);
        CHECK(next >= now && next <= now + period);
    }
    // While something moves, a little lateness does not change the rate.
    const Time begin = next;
    for (int i = 1; i <= 100; ++i) {
        next = next_picture(next, next + 300us, period);
        CHECK(next == begin + i * period);
    }
    // But what was missed is not made up for.
    now = next + 1s;
    CHECK(next_picture(next, now, period) == now);
}
} // namespace
} // namespace jf2::third

int main() {
    jf2::third::moments();
    jf2::third::times();
    jf2::third::pace();
    if (jf2::third::failures)
        std::printf("%d failures\n", jf2::third::failures);
    return jf2::third::failures ? 1 : 0;
}
