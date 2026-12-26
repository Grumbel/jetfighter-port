// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <algorithm>

namespace jf2 {

// Keeps a machine in time on a computer that is too slow for its full speed. The sound
// needs that; a game only draws fewer pictures if its processor is slower.
class Governor {
  public:
    explicit Governor(unsigned full_speed) : full_(full_speed), speed_(full_speed) {}

    // After each step of the machine: how much of the step's time the computer was
    // busy with it, 1 for all. Returns the speed for the next one.
    unsigned update(double load) {
        load_ += (std::min(load, 3.0) - load_) * 0.1;
        if (load_ > most)
            speed_ *= 1 - std::min((load_ - most) * 0.2, 0.05);
        else if (load_ < enough)
            speed_ *= 1 + std::min((enough - load_) * 0.1, 0.02);
        speed_ = std::clamp(speed_, full_ * least, full_);
        return unsigned(speed_);
    }

  private:
    // The rest is for what else the computer does.
    static constexpr double most = 0.85, enough = 0.75, least = 0.2;
    double full_, speed_, load_ = enough;
};

} // namespace jf2
