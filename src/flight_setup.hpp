// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "simulator.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace jf2 {

class Machine;

// What the menu program JF2A.EXE of v1.05wp tells the simulator to fly. The
// simulator finds it in JF2Z.DAT; docs/findings.md describes the format.
struct FlightSetup {
    enum Kind : std::uint8_t { mission = 1, free_flight = 2, instant = 3 } kind = instant;
    unsigned number = 1;   // of the mission, as in the game's list
    unsigned airport = 0;  // free flight: 0 to 5
    bool landing = false;  // free flight: approach the airport instead
    unsigned aircraft = 3; // of aircraft_names(); Instant Flight has only the F-23
    unsigned load = 0;     // of weapons, one of weapon_loads(aircraft)
};

struct WeaponLoad {
    std::string_view name;
    // Mk-82, Mk-84, AIM-120, AIM-9L, AIM-54, cannon, AIM-166. 255: the
    // aircraft cannot carry it.
    std::uint16_t count[7];
};
std::span<const std::string_view> aircraft_names(); // in the game's numbering
std::span<const WeaponLoad> weapon_loads(unsigned aircraft);
std::span<const std::string_view> airport_names();

// The one of the names that text means: the same letters and digits, else the
// first name that contains them.
std::optional<unsigned> find_name(std::span<const std::string_view> names, std::string_view text);

// The same for aircraft, whose numbers are enough: "f18" is the F/A-18.
std::optional<unsigned> find_aircraft(std::string_view text);

// The names of the missions 1, 2, ... from MTM.MD0.
std::vector<std::string> mission_names(std::span<const std::uint8_t> file);

// JF2Z.DAT for the current pilot of ROSTER.DAT. Empty if the roster is not
// that of v1.05wp.
std::vector<std::uint8_t> hand_over(const FlightSetup &setup, std::span<const std::uint8_t> roster);

// The byte the menu leaves at 0000:0500. The simulator quits if it does not
// fit the hour on the clock.
constexpr std::uint8_t start_mark(int hour) { return std::uint8_t(0x42 + hour); }

// JetFighter I has the first three aircraft and the same airports, but its
// missions follow the pilot's progress.
constexpr unsigned first_game_aircraft = 3;

// Goes through the simulator's own menu or briefing until the flight begins.
class FlightStarter {
  public:
    explicit FlightStarter(const FlightSetup &setup, Game game = Game::jetfighter2);
    // To be called for each frame. False once the flight has begun.
    bool update(Machine &machine);

  private:
    struct Step {
        std::uint16_t key;
        unsigned wait_ms; // after it
    };
    bool menu_ready(Machine &machine);
    void press(Machine &machine, Step step);
    Game game_;
    std::vector<Step> steps_;
    std::size_t next_ = 0;
    std::optional<std::uint16_t> held_;
    std::optional<std::uint64_t> due_, menu_since_; // us
    std::uint64_t released_ = 0, flying_since_ = 0;
    bool done_ = false;
};

} // namespace jf2
