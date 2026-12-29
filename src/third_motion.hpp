// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "third_scene.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <deque>
#include <vector>

namespace jf2::third {

// How to see a scene from a moment before it. Vectors have the axes of its vertices.
struct Moment {
    Vec3 eye; // from that of the scene
    Vec3 right_to_left, up, forward;
    std::vector<Mat4> places; // of the picture's pieces
};
// The moment that is part (0 to 1) of the way from one scene to the next. Without the
// first, or if the view jumps between them, it is the second itself.
Moment between(const Scene *from, const Scene &to, double part);

// Chooses what to show at a time. The simulator completes its pictures unevenly, and
// they arrive later than that. So it is as far in the past as the next one has lately
// been waited for: then one is there from before and one from after it.
class Timeline {
  public:
    // A picture that was complete at a time, in seconds, is there now.
    void add(double time, double now);
    void clear() { *this = Timeline(); }
    struct Choice {
        std::size_t from = 0, to = 0; // counted from the oldest picture that is kept
        double part = 1;
        bool last = true; // nothing more will move until there is another picture
    };
    // now is on the same clock and does not run backwards. Forgets the pictures that
    // are no longer needed, and says how many.
    Choice at(double now, std::size_t &forgotten);

  private:
    std::deque<double> times_, waits_;
    double delay_ = 0, shown_ = 0;
    bool running_ = false;
};

// When to draw the picture after the one that begins now and was due at a time. Those
// that come late are not made up for. One that comes early, because the machine had
// something new while nothing moved, does not put off the next by more than a period:
// the machine has more frames than many displays, and that would add up in a menu.
inline std::chrono::steady_clock::time_point
next_picture(std::chrono::steady_clock::time_point due, std::chrono::steady_clock::time_point now,
             std::chrono::steady_clock::duration period) {
    return std::clamp(due + period, now, now + period);
}

} // namespace jf2::third
