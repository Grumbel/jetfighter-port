// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gamepad.hpp"
#include "jetfighter3.hpp"
#include "machine.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace jf2 {
namespace {

using Keys = std::vector<std::uint16_t>;
constexpr std::uint16_t click = 0xffff; // the left mouse button

// Scan codes in the menus of the game.
Keys menu_keys(Pad button, bool pointer) {
    switch (button) {
    case Pad::a:
        return {pointer ? click : std::uint16_t(0x1c)};
    case Pad::x:
        return {0x1c}; // Enter
    case Pad::b:
    case Pad::back:
        return {0x01}; // Esc
    case Pad::y:
        return {0x15}; // Y, for the questions
    case Pad::left_shoulder:
        return {0xe049}; // Page Up
    case Pad::right_shoulder:
        return {0xe051}; // Page Down
    case Pad::up:
        return {0xe048};
    case Pad::down:
        return {0xe050};
    case Pad::left:
        return {0xe04b};
    case Pad::right:
        return {0xe04d};
    default:
        return {};
    }
}

} // namespace

bool PadState::set(std::string_view token) {
    if (const auto button = pad_by_name(token))
        return buttons[std::size_t(*button)] = true;
    const std::pair<std::string_view, double *> axes[]{
        {"lx=", &left_x},  {"ly=", &left_y},       {"rx=", &right_x},
        {"ry=", &right_y}, {"lt=", &left_trigger}, {"rt=", &right_trigger}};
    for (const auto &[name, axis] : axes)
        if (token.starts_with(name)) {
            token.remove_prefix(name.size());
            int percent = 0;
            const auto end = token.data() + token.size();
            const auto result = std::from_chars(token.data(), end, percent);
            *axis = percent / 100.0;
            return result.ec == std::errc{} && result.ptr == end && std::abs(percent) <= 100;
        }
    return false;
}

void Gamepad::update(Machine &machine, PadState state, double seconds, const Controls &controls) {
    const Screen screen = machine.screen();
    const bool flight = screen == Screen::flight;
    const bool with_rb = state[Pad::right_shoulder], shifted = flight && with_rb;
    const auto third = third_simulator(machine.memory());

    Keys keys;
    double throttle = shifted ? 0 : state.right_y;
    for (std::size_t i = 0; i < bound_.size(); ++i) {
        if (state.buttons[i] && !previous_.buttons[i]) {
            const Pad button = Pad(i);
            const auto action = button == Pad::right_shoulder || (button == Pad::start && !with_rb)
                                    ? std::nullopt
                                    : controls.pressed({button, with_rb});
            // Only its own key ends the pause, which looks like a menu from here.
            const bool resumes = screen == Screen::panel && action == Action::pause &&
                                 (with_rb || (button != Pad::a && button != Pad::b));
            if (flight || resumes) {
                actions_[i] = action;
                bound_[i] = action ? controls.sent(*action) : Keys{};
            } else
                bound_[i] = menu_keys(button, screen == Screen::main_menu);
        } else if (!state.buttons[i]) {
            bound_[i].clear();
            actions_[i].reset();
        }
        // These are also on the sticks and work in the same way.
        if (actions_[i] == Action::throttle_up)
            throttle = -1;
        else if (actions_[i] == Action::throttle_down)
            throttle = 1;
        else if (actions_[i] == Action::yaw_left)
            state.left_trigger = 1;
        else if (actions_[i] == Action::yaw_right)
            state.right_trigger = 1;
        else
            keys.insert(keys.end(), bound_[i].begin(), bound_[i].end());
    }
    previous_ = state;
    if (flight && controls.invert_pitch && !shifted)
        state.left_y = -state.left_y;

    auto axis = [&](double value, std::uint16_t negative, std::uint16_t positive) {
        constexpr double threshold = 0.45;
        if (std::abs(value) > threshold)
            keys.push_back(value < 0 ? negative : positive);
    };
    const bool rudder = flight && third && third->rudder;
    machine.joystick = {};
    if (screen == Screen::main_menu) {
        // Cross the screen in a little over a second, slowly near the center.
        auto speed = [&](double value) { return value * std::abs(value) * seconds * 0.8; };
        if (state.left_x != 0 || state.left_y != 0)
            machine.nudge_mouse(speed(state.left_x), speed(state.left_y));
    } else if (shifted) {
        if (third && third->looks) {
            // The second button turns the stick into a view control.
            if (state.right_x != 0 || state.right_y != 0)
                machine.joystick = {state.right_x, state.right_y, {false, true}};
        } else {
            axis(state.right_x, 0x47, 0x49); // keypad 7, 9: look left, right
            axis(state.right_y, 0x51, 0x53); // keypad 3, .: look up, down
        }
        axis(state.left_y, 0x34, 0x33); // . and ,: zoom in, out
    } else {
        machine.joystick = {state.left_x, state.left_y, {}};
        if (flight && !rudder)
            axis(state.right_x, 0x2c, 0x2d); // Z, X: rudder
    }
    if (flight && third) {
        // Here each make code is one step, as a keyboard repeats them. The game
        // takes one per picture, so the next has to wait until it did.
        step_ = throttle == 0 ? 0 : step_ + std::abs(throttle) * seconds * 50;
        waited_ += seconds;
        if (step_ >= 1 && (third->throttle != throttle_ || waited_ > 0.2)) {
            const std::uint16_t key = throttle < 0 ? 0x0d : 0x0c;
            machine.key(key, true);
            machine.key(key, false);
            step_ = waited_ = 0;
            throttle_ = third->throttle;
        }
    } else if (screen != Screen::main_menu)
        axis(throttle, 0x0d, 0x0c); // + and -: throttle
    if (rudder)
        machine.joystick.rudder = std::clamp(
            (shifted ? 0 : state.right_x) + state.right_trigger - state.left_trigger, -1.0, 1.0);
    else if (flight)
        axis(state.right_trigger - state.left_trigger, 0x2c, 0x2d);
    apply(machine, keys);
}

void Gamepad::apply(Machine &machine, const Keys &keys) {
    auto send = [&](std::uint16_t key, bool down) {
        key == click ? machine.mouse_button(0, down) : machine.key(key, down);
    };
    for (const auto key : held_)
        if (std::ranges::find(keys, key) == keys.end())
            send(key, false);
    Keys now;
    for (const auto key : keys)
        if (std::ranges::find(now, key) == now.end()) {
            if (std::ranges::find(held_, key) == held_.end())
                send(key, true);
            now.push_back(key);
        }
    held_ = std::move(now);
}

void Gamepad::release(Machine &machine) {
    machine.joystick = {};
    apply(machine, {});
    for (auto &keys : bound_)
        keys.clear();
    actions_ = {};
}

} // namespace jf2
