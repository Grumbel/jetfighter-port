// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "flight_setup.hpp"
#include "machine.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdlib>

namespace jf2 {
namespace {

constexpr std::string_view aircraft[]{"F-14 Tomcat", "F-16 Falcon", "F/A-18 Hornet",
                                      "F-23 Black Widow", "F-22 Lightning"};
constexpr std::string_view airports[]{
    "Los Angeles International", "Vandenberg AFB", "San Francisco International",
    "Oakland International",     "Moffett Field",  "USS Constellation"};

// As the menu's AIRCRAFT / ARMAMENT page shows them, in its order.
constexpr unsigned no = 255;
constexpr WeaponLoad tomcat[]{
    {"Long Range Multi-Role", {no, no, 2, 2, 4, 675, no}},
    {"Long Range Fleet Defense", {no, no, 0, 2, 6, 675, no}},
    {"Dogfight", {no, no, 6, 2, 0, 675, no}},
    {"Empty", {no, no, 0, 0, 0, 0, no}},
    {"Medium Range Multi-Role", {no, no, 2, 4, 2, 675, no}},
    {"Long Range Dogfight", {no, no, 0, 4, 4, 675, no}},
    {"Medium Range Dogfight", {no, no, 4, 2, 2, 675, no}},
    {"Short Range Dogfight", {no, no, 4, 4, 0, 675, no}},
};
constexpr WeaponLoad falcon_and_hornet[]{
    {"Multi-Role", {4, 2, 4, 2, no, 500, no}},
    {"Dogfight", {0, 0, 4, 4, no, 500, no}},
    {"Ground Attack", {8, 2, 2, 2, no, 500, no}},
    {"Empty", {0, 0, 0, 0, no, 0, no}},
};
constexpr WeaponLoad stealth[]{
    {"Multi-Role", {8, 2, 4, 2, no, 995, 48}},
    {"Fleet Defense", {0, 0, 4, 4, no, 995, 48}},
    {"Long Range Dogfight", {0, 0, 4, 0, no, 995, 48}},
    {"Short Range Dogfight", {0, 0, 2, 2, no, 995, 48}},
    {"Ground Attack", {12, 4, 2, 2, no, 995, 0}},
    {"Empty", {0, 0, 0, 0, no, 0, 0}},
};

std::string plain(std::string_view text) {
    std::string result;
    for (const char c : text)
        if (std::isalnum(static_cast<unsigned char>(c)))
            result += char(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

// ROSTER.DAT: a header with the current pilot at 2, then the pilots.
constexpr std::size_t header_size = 4, record_size = 367, pilots = 8;
constexpr std::size_t hand_over_size = 344;

} // namespace

std::span<const std::string_view> aircraft_names() { return aircraft; }
std::span<const std::string_view> airport_names() { return airports; }
std::span<const WeaponLoad> weapon_loads(unsigned type) {
    if (type == 0)
        return tomcat;
    if (type <= 2)
        return falcon_and_hornet;
    return stealth;
}

std::optional<unsigned> find_name(std::span<const std::string_view> names, std::string_view text) {
    const std::string wanted = plain(text);
    if (wanted.empty())
        return {};
    for (unsigned i = 0; i < names.size(); ++i)
        if (plain(names[i]) == wanted)
            return i;
    for (unsigned i = 0; i < names.size(); ++i)
        if (plain(names[i]).find(wanted) != std::string::npos)
            return i;
    return {};
}

std::optional<unsigned> find_aircraft(std::string_view text) {
    const auto digits = [](std::string_view name) {
        std::string result;
        for (const char c : name)
            if (c >= '0' && c <= '9')
                result += c;
        return result;
    };
    const std::string number = digits(text);
    if (number.empty())
        return find_name(aircraft, text);
    for (unsigned i = 0; i < std::size(aircraft); ++i)
        if (digits(aircraft[i]) == number)
            return i;
    return {};
}

std::vector<std::string> mission_names(std::span<const std::uint8_t> file) {
    // The texts are scrambled. A line of the list: "FO000   2 - Lost Lamb".
    std::string text;
    for (const std::uint8_t byte : file)
        text += char(std::rotl(byte, 1) ^ 0x90);
    std::vector<std::string> names;
    for (std::size_t at = 0; (at = text.find("FO000", at)) != text.npos;) {
        at += 5;
        const auto end = std::min(text.find_first_of("\r\n", at), text.size());
        const std::string_view line = std::string_view(text).substr(at, end - at);
        const auto digit = line.find_first_not_of(' ');
        const std::string start = std::to_string(names.size() + 1) + " - ";
        if (digit == line.npos || !line.substr(digit).starts_with(start))
            continue;
        std::string name(line.substr(digit + start.size()));
        name.erase(name.find_last_not_of(' ') + 1);
        names.push_back(name);
    }
    return names;
}

std::vector<std::uint8_t> hand_over(const FlightSetup &setup,
                                    std::span<const std::uint8_t> roster) {
    if (roster.size() != header_size + pilots * record_size)
        return {};
    const std::size_t pilot = roster[2] < pilots ? roster[2] : 0;
    const auto record = roster.subspan(header_size + pilot * record_size, record_size);
    std::vector<std::uint8_t> data(hand_over_size);
    data[0] = setup.kind;
    data[1] = roster[0];
    // The name, the preferences, and what the pilot has done and calibrated.
    std::copy_n(record.begin(), 24, data.begin() + 8);
    std::copy_n(record.begin() + 25, 10, data.begin() + 0x34);
    std::copy(record.begin() + 137, record.end(), data.begin() + 0x72);
    const auto word = [&](std::size_t at, unsigned value) {
        data[at] = std::uint8_t(value);
        data[at + 1] = std::uint8_t(value >> 8);
    };
    if (setup.kind == FlightSetup::mission)
        word(0x20, setup.number);
    word(0x24, setup.aircraft);
    const WeaponLoad &load = weapon_loads(setup.aircraft)[setup.load];
    for (std::size_t i = 0; i < std::size(load.count); ++i)
        word(0x26 + 2 * i, load.count[i]);
    return data;
}

FlightStarter::FlightStarter(const FlightSetup &setup, Game game) : game_(game) {
    constexpr std::uint16_t enter = 0x1c, up = 0xe048, down = 0xe050, a = 0x1e, k = 0x25, l = 0x26;
    if (game == Game::jetfighter1) {
        // PRACTICE, FREE FLIGHT, and then a page with a line for the aircraft, two
        // below it for a takeoff and three below it for a landing.
        steps_ = {{0xe04d, 400}, {enter, 600}, {enter, 600}};
        const auto lines_down = [&](unsigned count) {
            for (unsigned i = 0; i < count; ++i)
                steps_.push_back({down, 250});
        };
        if (setup.aircraft) { // The F-14 is chosen already.
            steps_.push_back({enter, 600});
            lines_down(setup.aircraft);
            steps_.push_back({enter, 1200}); // This list closes by itself.
        }
        lines_down(setup.landing ? 3 : 2);
        steps_.push_back({enter, 600});
        lines_down(setup.airport);
        steps_.push_back({enter, 800});
        return;
    }
    if (setup.kind == FlightSetup::mission)
        steps_.push_back({enter, 800}); // ends the briefing
    if (setup.kind == FlightSetup::free_flight) {
        // Lines from the F-23, which the menu starts with.
        constexpr int lines[]{1, 2, 3, 0, -1};
        const int line = lines[setup.aircraft];
        steps_.push_back({a, 600});
        for (int i = 0; i < std::abs(line); ++i)
            steps_.push_back({line < 0 ? up : down, 200});
        steps_.push_back({enter, 600});
        steps_.push_back({setup.landing ? l : k, 600});
        for (unsigned i = 0; i < setup.airport; ++i)
            steps_.push_back({down, 200});
        steps_.push_back({enter, 800});
    }
}

void FlightStarter::press(Machine &machine, Step step) {
    machine.key(step.key, true);
    held_ = step.key;
    released_ = machine.now_us() + 80000;
    due_ = machine.now_us() + std::max(step.wait_ms, 100u) * 1000;
}

// JetFighter I first shows the pilot. For one with missions flown it then waits
// for a key, of which Escape leads to the menu.
bool FlightStarter::menu_ready(Machine &machine) {
    if (game_ != Game::jetfighter1 || next_ > 0)
        return true;
    const auto now = machine.now_us();
    if (machine.read(machine.simulator_data() + Simulator::of(game_).menu_shown, 1)[0]) {
        if (!menu_since_)
            menu_since_ = now;
        return now - *menu_since_ >= 700000; // It takes a moment to come up.
    }
    menu_since_.reset();
    if (now >= *due_ + 7000000)
        press(machine, {0x01, 1000});
    return false;
}

bool FlightStarter::update(Machine &machine) {
    if (done_)
        return false;
    const auto now = machine.now_us();
    if (!machine.simulator_data()) {
        due_.reset();
        return true;
    }
    if (!due_)
        due_ = now + 1000000; // for the menu or briefing to come up
    if (held_ && now >= released_) {
        machine.key(*held_, false);
        held_.reset();
    }
    const bool flight = machine.screen() == Screen::flight;
    if (!flight)
        flying_since_ = now;
    else if (next_ >= steps_.size() && !held_ && now - flying_since_ >= 200000) {
        done_ = true;
        return false;
    }
    if (now < *due_ || !menu_ready(machine))
        return true;
    // Enter also ends the zoom into the map, but in flight it would select a
    // weapon. In JetFighter I Space shortens the zoom.
    Step step{std::uint16_t(game_ == Game::jetfighter1 ? 0x39 : 0x1c), 1500};
    if (next_ < steps_.size())
        step = steps_[next_++];
    else if (flight || steps_.empty())
        return true;
    press(machine, step);
    return true;
}

} // namespace jf2
