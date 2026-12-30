// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "model_draw.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// What the pilot in the 3D cockpit of the first two games feels: forces press them into
// the seat or lift them out of it, and the cockpit shakes. It only moves the eye, never
// the game. The same idea as in the port of F29 Retaliator.
namespace jf2 {

// What the game knows of the player's aircraft at one of its pictures.
struct FlightState {
    double load = 1;            // in g, as on the head-up display
    double speed = 0;           // in knots
    double roll = 0;            // the stick, up to 1, to the right
    double angle_of_attack = 0; // in degrees
    bool burner = false, ground = false;
    bool wrecked = false;
    bool moving = false;      // false: the game waits, or the aircraft stands
    std::uint64_t flight = 0; // another number: put somewhere else, or a new flight
    // Counted, for not every picture is shown. The last shock has a strength up to 1: a
    // touchdown, a missile that leaves or explodes nearby, a hit.
    std::uint64_t shots = 0, shocks = 0;
    double shock = 0;
};

class PilotMotion {
  public:
    // Of the head against the seat, in its axes: metres to the left, up and ahead, and
    // radians nodding up, turning right and rolling clockwise.
    struct Pose {
        Vec3 position;
        double pitch = 0, yaw = 0, roll = 0;
    };

    void forget() { *this = {}; }

    // time in seconds, of the picture. While the game waits, flying is false and
    // everything calms down.
    void update(const FlightState &f, double time, bool flying) {
        const double seconds = time - time_;
        time_ = time;
        if (!started_ || f.flight != last_.flight || seconds > 0.5) {
            *this = {};
            started_ = true;
            time_ = time;
            last_ = f;
            speed_ = f.speed;
            at_ = rest_ = resting_place(f, 0);
            return;
        }
        flying = flying && (f.moving || f.speed < 1);
        if (f.shocks != last_.shocks)
            jolt(f.shock);
        if (f.wrecked && !last_.wrecked)
            jolt(1);
        if (f.shots != last_.shots)
            firing_ = 0.15;
        last_ = f;
        // The clock can be set back a little, or after a pause.
        for (double left = std::max(seconds, 0.0); left > 1e-9;) {
            const double dt = std::min(left, 1 / 240.0);
            left -= dt;
            step(f, flying, dt);
        }
    }

    // strength 1 is normal.
    Pose pose(double strength = 1) const {
        const double s = shake_ * strength;
        Pose p;
        p.position = {-strength * at_[side] + 0.006 * s * noise(0, 19),
                      -strength * at_[down] + 0.010 * s * noise(1, 23),
                      -strength * at_[back] + 0.004 * s * noise(2, 17)};
        p.pitch = -strength * at_[down] * 0.5 + 0.011 * s * noise(3, 21);
        p.yaw = 0.007 * s * noise(4, 15);
        p.roll = strength * at_[side] * 0.8 + 0.012 * s * noise(5, 13);
        return p;
    }
    double shaking() const { return shake_; }
    // Nothing changes any more unless the flight does.
    bool calm() const {
        double most = shake_;
        for (std::size_t i = 0; i < axes; ++i)
            most = std::max({most, std::abs(rest_[i] - at_[i]), std::abs(moving_[i])});
        return most < 1e-3;
    }

  private:
    enum { down, back, side, axes };
    using Axes = std::array<double, axes>;

    // In metres. ahead is the acceleration in g.
    static Axes resting_place(const FlightState &f, double ahead) {
        return {0.055 * std::tanh((f.load - 1) / 2), 0.05 * std::tanh(ahead / 3),
                0.02 * std::clamp(f.roll, -1.0, 1.0)};
    }

    // Also throws the head forward and down, from where the springs return it. Several at
    // once do not add up.
    void jolt(double strength) {
        const double kick = std::min(strength, 1.0) - jolted_;
        if (kick <= 0)
            return;
        moving_[down] += 0.35 * kick;
        moving_[back] -= 0.25 * kick;
        jolted_ += kick;
    }

    void step(const FlightState &f, bool flying, double dt) {
        // The speed changes in steps, so it is compared with a slower copy of itself.
        constexpr double slow = 0.4, knots_per_second = 0.0525; // the latter in g
        const double ahead = flying ? (f.speed - speed_) / slow * knots_per_second : 0;
        speed_ += (f.speed - speed_) * std::min(1.0, dt / slow);
        if (flying)
            rest_ = resting_place(f, ahead);

        constexpr double stiff = 9, damping = 0.65; // rad/s; the head swings back a little
        for (std::size_t i = 0; i < axes; ++i) {
            moving_[i] +=
                (stiff * stiff * (rest_[i] - at_[i]) - 2 * damping * stiff * moving_[i]) * dt;
            at_[i] += moving_[i] * dt;
        }

        firing_ = std::max(0.0, firing_ - dt);
        jolted_ = std::max(0.0, jolted_ - 1.1 * dt);
        double shake = 0;
        if (flying) {
            const auto part = [](double v) { return std::clamp(v, 0.0, 1.0); };
            if (f.burner)
                shake += 0.20;
            if (f.wrecked && f.moving)
                shake += 0.45;
            if (firing_ > 0)
                shake += 0.45;
            if (f.ground)
                shake += 0.30 * part(f.speed / 200);
            else // about to stall
                shake += 0.35 * part((f.angle_of_attack - 14) / 10);
            shake += 0.20 * part((std::abs(f.load - 1) - 1) / 2); // buffeting in hard turns
        }
        steady_ += (shake - steady_) * std::min(1.0, dt / 0.08);
        shake_ = std::min(1.0, steady_ + jolted_ * jolted_);
        clock_ += dt;
    }

    // Smooth and irregular, -1 to 1, with the most at about hz.
    double noise(int axis, double hz) const {
        const double t = clock_ * 6.283185307 * hz, a = axis * 2.4;
        return (std::sin(t + a) + 0.7 * std::sin(t * 0.618 + 2 * a) +
                0.5 * std::sin(t * 1.37 + 3 * a)) /
               2.2;
    }

    bool started_ = false;
    FlightState last_;
    double time_ = 0, clock_ = 0, speed_ = 0;
    double jolted_ = 0, steady_ = 0, shake_ = 0, firing_ = 0;
    Axes rest_{}, at_{}, moving_{};
};

} // namespace jf2
