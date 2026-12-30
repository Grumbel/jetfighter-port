// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "menu_help.hpp"
#include <initializer_list>
#include <string>
#include <utility>

namespace jf2 {
namespace {

using enum Action;

std::string token(const Controls &controls, Action action, bool pad) {
    return pad ? pad_token(controls.button(action)) : key_token(controls.keys(action));
}

// "@fire" in a text is the button or key for that.
std::string with_controls(const Controls &controls, bool pad, std::string text) {
    for (unsigned i = 0; i < unsigned(count); ++i) {
        const std::string mark = '@' + std::string(Controls::name(Action(i))) + '@';
        for (std::size_t at; (at = text.find(mark)) != text.npos;)
            text.replace(at, mark.size(), token(controls, Action(i), pad));
    }
    return text;
}

// Those with a button, or on the keyboard those of the list.
void add(HelpBox &box, const Controls &controls, bool pad, std::initializer_list<Action> actions) {
    for (const Action action : actions)
        if (controls.available(action))
            if (const std::string what = token(controls, action, pad); what != "-")
                box.rows.push_back({what, Controls::label(action)});
}

HelpBox pad_first(const Controls &controls) {
    HelpBox box{"CONTROLS", {}};
    box.rows = {{"{pad:lstick}", "Fly: roll and pitch"},
                {"{pad:rstick}", "Throttle and rudder"},
                {"{pad:lt}{pad:rt}", "Rudder"}};
    for (unsigned i = 0; i < unsigned(Pad::count); ++i)
        if (const auto action = controls.pressed({Pad(i), false}))
            box.rows.push_back({pad_token(PadButton{Pad(i), false}), Controls::label(*action)});
    box.rows.push_back({"{pad:start}", "This menu"});
    return box;
}

HelpBox pad_second(const Controls &controls) {
    HelpBox box{"WHILE {pad:rb} IS HELD", {}};
    box.rows = {{"{pad:rstick}", "Look around"}, {"{pad:lstick}", "Zoom"}};
    for (unsigned i = 0; i < unsigned(Pad::count); ++i)
        if (const auto action = controls.pressed({Pad(i), true}))
            box.rows.push_back({pad_token(PadButton{Pad(i), false}), Controls::label(*action)});
    return box;
}

HelpBox keys_first(const Controls &controls) {
    HelpBox box{"CONTROLS", {}};
    const auto pair = [&](Action a, Action b, const char *label) {
        const std::string one = token(controls, a, false), other = token(controls, b, false);
        box.rows.push_back({(one == "-" ? "" : one) + (other == "-" ? "" : other), label});
    };
    pair(nose_down, nose_up, "Nose");
    pair(roll_left, roll_right, "Roll");
    pair(yaw_left, yaw_right, "Rudder");
    pair(throttle_down, throttle_up, "Throttle");
    box.rows.push_back({"{key:1} - {key:9}", "10 to 90 %"});
    add(box, controls, false,
        {full_power, power_off, fire, next_weapon, next_target, closest_target, centered_target,
         radar_range, chaff, flare, ecm, landing_gear, speed_brakes, wheel_brakes, arrestor_hook,
         eject});
    return box;
}

HelpBox keys_second(const Controls &controls) {
    HelpBox box{"VIEWS, DISPLAYS AND MENUS", {}};
    add(box, controls, false,
        {map, look_forward, look_behind, outside_view, tower_view, missile_view, hud, left_display,
         right_display, Action::pause, panel, game_menu});
    box.rows.push_back({"{key:F12}", "This menu"});
    box.rows.push_back({"{key:Alt}{key:F12}", "Old graphics"});
    box.rows.push_back({"{key:Alt}{key:Enter}", "Full screen"});
    return box;
}

HelpBox how_to_play(const Controls &controls, bool pad) {
    const auto rules = controls.rules;
    const char *const start =
        rules == Controls::Rules::first
            ? "Free Flight is for practice. The missions follow the progress of your pilot."
        : rules == Controls::Rules::second
            ? "Instant Flight puts you in the air at once. Free Flight is for practice, Combat "
              "Missions are single sorties, and The Adventure is the campaign."
            : "Enter a pilot first. Free flight is for practice, and the campaign has the "
              "missions.";
    HelpBox box{"HOW TO PLAY", {}};
    const auto part = [&](const char *title, const std::string &text) {
        box.rows.push_back({"", title, true});
        box.rows.push_back({"", with_controls(controls, pad, text)});
    };
    part("Start", start);
    part("Take off", std::string("Full power @full_power@, and wheel brakes @wheel_brakes@ off. ") +
                         "Lift the nose gently once you are fast, then gear up @landing_gear@.");
    part("Fight", "Choose a weapon @next_weapon@ and a target @next_target@, turn towards it and "
                  "fire @fire@ when it is in range. Drop chaff @chaff@ against radar missiles and "
                  "flares @flare@ against heat seekers.");
    part("Land", "Little power, gear down @landing_gear@, brakes @speed_brakes@ to slow down. "
                 "A carrier needs the hook @arrestor_hook@ too.");
    return box;
}

} // namespace

std::array<HelpBox, 3> menu_help(const Controls &controls, bool pad, const MenuRoom &room) {
    std::array<HelpBox, 3> boxes;
    HelpBox first = pad ? pad_first(controls) : keys_first(controls);
    if (room.sides) {
        boxes[HelpBox::left] = std::move(first);
        boxes[HelpBox::right] = how_to_play(controls, pad);
        if (room.below)
            boxes[HelpBox::below] = pad ? pad_second(controls) : keys_second(controls);
    } else if (room.below)
        boxes[HelpBox::below] = std::move(first);
    return boxes;
}

} // namespace jf2
