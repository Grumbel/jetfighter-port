// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jf2 {

// JF3.CFG as the installer writes it, with the port's joystick calibrated.
std::vector<std::uint8_t> third_game_settings();
// Gives settings the present defaults for the joystick if they still have those of
// an earlier version of the port. False if there is nothing to change.
bool update_third_joystick(std::span<std::uint8_t> settings);

// Files that the installer of its sequel Full Burn writes for the CDs' programs, by name.
std::vector<std::pair<std::string_view, std::string>> full_burn_files();

// What the simulator, JF3X.EXE or that of Full Burn, says about its input.
struct ThirdSimulator {
    bool full_burn = false;
    bool menu = false;   // is open and stops the flight
    bool rudder = false; // is an axis of the joystick
    int throttle = 0;    // of the own aircraft, in percent
    bool looks = false;  // the stick looks around while the second button is held
};
// Nothing if it is not the program that runs in this memory of the machine.
std::optional<ThirdSimulator> third_simulator(std::span<const std::uint8_t> memory);

} // namespace jf2
