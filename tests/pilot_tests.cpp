// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// How the pilot's head moves in the 3D cockpit, see pilot_motion.hpp.
#include "pilot_motion.hpp"
#include <cstdio>

namespace {

int failures = 0;
void expect(bool ok, const char *what) {
    if (ok)
        return;
    std::fprintf(stderr, "pilot-tests: %s\n", what);
    ++failures;
}

struct Flyer {
    jf2::PilotMotion motion;
    jf2::FlightState flight{.speed = 500, .moving = true};
    double time = 10, rate = 60;
    bool flying = true;
    jf2::PilotMotion::Pose run(double seconds, double acceleration = 0) {
        for (const double end = time + seconds; time < end; time += 1 / rate) {
            flight.speed += acceleration / rate;
            motion.update(flight, time, flying);
        }
        return motion.pose();
    }
    void shock(double strength) {
        ++flight.shocks;
        flight.shock = strength;
    }
};

double size(const jf2::PilotMotion::Pose &p) {
    double most = 0;
    for (const double v : {p.position.x, p.position.y, p.position.z, p.pitch, p.yaw, p.roll})
        most = std::max(most, std::abs(v));
    return most;
}

} // namespace

int main() {
    Flyer p;
    expect(size(p.run(2)) < 1e-6 && p.motion.calm(), "level flight leaves the head alone");
    p.flight.load = 2.4;
    const auto pressed = p.run(2);
    expect(pressed.position.y < -0.02 && pressed.position.y > -0.07 && pressed.pitch < 0,
           "a load presses down");
    p.flight.load = -0.4;
    expect(p.run(2).position.y > 0.02, "a negative load lifts");
    p.flight.load = 1;
    p.run(2);
    expect(p.run(1, 60).position.z < -0.02, "acceleration presses back");
    expect(p.run(2, -60).position.z > 0.02, "braking throws ahead");
    p.flight.roll = 1;
    expect(p.run(2).position.x < -0.01, "rolling to the right moves the head there");
    p.flight.roll = 0;
    expect(size(p.run(4)) < 1e-3 && p.motion.calm(), "the head comes back");

    p.shock(1);
    p.run(0.1);
    expect(p.motion.shaking() > 0.5 && !p.motion.calm(), "a hit shakes");
    p.run(2);
    expect(p.motion.shaking() < 0.01, "the shaking ends");
    ++p.flight.shots;
    p.run(0.1);
    expect(p.motion.shaking() > 0.2, "the gun shakes");
    p.flight.burner = true;
    p.run(1);
    expect(p.motion.shaking() > 0.05 && size(p.motion.pose()) < 0.02,
           "the afterburner shakes a little");
    p.flying = false;
    p.run(1);
    expect(p.motion.shaking() < 0.001, "nothing shakes under the menu");
    p.flying = true;
    p.flight.moving = false;
    p.run(1);
    expect(p.motion.shaking() < 0.001, "nothing shakes while the game waits");

    // Everything at once stays within the cockpit.
    p.flight.moving = p.flight.wrecked = p.flight.ground = true;
    p.flight.load = 9;
    double most = 0;
    for (int i = 0; i < 200; ++i) {
        p.shock(1);
        ++p.flight.shots;
        most = std::max(most, size(p.run(0.02, 300)));
    }
    expect(most < 0.16, "the head stays in the cockpit");

    // The same at any rate of pictures.
    const auto at = [](double rate) {
        Flyer q;
        q.rate = rate;
        q.run(0.5);
        q.flight.load = 3;
        return q.run(1).position.y;
    };
    expect(std::abs(at(50) - at(200)) < 2e-3, "the rate of pictures does not matter");

    p.flight = {.load = 1, .speed = 0, .ground = true, .wrecked = true};
    p.run(6);
    expect(p.motion.calm(), "a wreck lies still");

    // Another flight: nothing is left of what was before.
    p.flight = {.speed = 100, .moving = true, .flight = 1};
    p.run(0.01);
    expect(size(p.motion.pose()) < 1e-6, "a new flight begins calm");
    // The clock set back a little.
    p.time -= 0.02;
    p.run(0.05);
    expect(size(p.motion.pose()) < 1e-6, "the clock may jump back");
    return failures != 0;
}
