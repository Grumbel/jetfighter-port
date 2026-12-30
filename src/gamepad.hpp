// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "controls.hpp"
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace jf2 {
class Machine;

struct PadState {
    std::array<bool, std::size_t(Pad::count)> buttons{};
    // -1..1, right and down positive; triggers 0..1
    double left_x = 0, left_y = 0, right_x = 0, right_y = 0;
    double left_trigger = 0, right_trigger = 0;

    bool operator[](Pad button) const { return buttons[std::size_t(button)]; }
    // "a", "rb", "up", or an axis in percent as in "lx=50". False if unknown.
    bool set(std::string_view token);
};

// Plays a gamepad into the machine: the left stick is the game's joystick,
// everything else presses keys. What a button does depends on the screen. Start is not
// for the game, but for the menu of the port, unless RB is held in a flight.
class Gamepad {
  public:
    void update(Machine &machine, PadState state, double seconds, const Controls &controls = {});
    void release(Machine &machine);

  private:
    using Keys = std::vector<std::uint16_t>;
    // Bound when the button goes down, so that changing the screen or
    // letting go of RB first cannot leave a key stuck.
    std::array<Keys, std::size_t(Pad::count)> bound_;
    std::array<std::optional<Action>, std::size_t(Pad::count)> actions_; // likewise
    PadState previous_;
    Keys held_;
    double step_ = 0, waited_ = 0; // towards the next one of the throttle; seconds
    int throttle_ = 0;             // when the last step was sent
    void apply(Machine &machine, const Keys &keys);
};

} // namespace jf2
