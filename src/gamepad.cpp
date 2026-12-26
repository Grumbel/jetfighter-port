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

// Scan codes, see docs/keys.md for what the game does with them.
Keys flight_keys(Pad button, bool shifted, Game game) {
    if (shifted)
        switch (button) {
        case Pad::a:
            return {0x4c}; // keypad 5: look forward, from above
        case Pad::x:
            return {0x4f}; // keypad 1: look behind, from behind
        case Pad::y:
            return {0x0b}; // 0: full power, again for the afterburner
        case Pad::back:
            return {0x19}; // P: pause
        case Pad::start:
            // Ctrl+E, or Shift+E in JetFighter I: eject
            return {std::uint16_t(game == Game::jetfighter1 ? 0x2a : 0x1d), 0x12};
        case Pad::left_stick:
            return {0x4a}; // keypad -: outside view
        case Pad::right_stick:
            return {0x37}; // keypad *: tower view
        case Pad::up:
            return {0x23}; // H: HUD
        case Pad::down:
            return {0x30}; // B: wheel brakes
        case Pad::left:
            return {0x3b}; // F1: left display
        case Pad::right:
            return {0x3c}; // F2: right display
        default:
            return {};
        }
    switch (button) {
    case Pad::a:
        return {0x39}; // Space: fire
    case Pad::b:
        return {0x13}; // R: radar range
    case Pad::x:
        return {0x1c}; // Enter: next weapon
    case Pad::y:
        return {0x14}; // T: next target
    case Pad::back:
        return {0x32}; // M: map
    case Pad::start:
        return {0x01}; // Esc: menu
    case Pad::left_stick:
        return {0x2e}; // C: chaff
    case Pad::right_stick:
        return {0x21}; // F: flare
    case Pad::left_shoulder:
        return {0x43}; // F9: missile view
    case Pad::up:
        return {0x0e}; // Backspace: speed brakes
    case Pad::down:
        return {0x22}; // G: landing gear
    case Pad::left:
        return {0x1e}; // A: arrestor hook
    case Pad::right:
        return {0x24}; // J: ECM
    default:
        return {};
    }
}

// Where JetFighter III has something else on the same keys.
Keys third_flight_keys(Pad button, bool shifted) {
    if (shifted)
        switch (button) {
        case Pad::x:
            return {0x3e}; // F4: look behind
        case Pad::y:
            return {0x0b}; // 0: full power
        case Pad::left_shoulder:
            return {0x16}; // U: most centered target
        case Pad::left:
            return {0x3f}; // F5: left display
        case Pad::right:
            return {0x41}; // F7: right display
        default:
            break;
        }
    else if (button == Pad::left_shoulder)
        return {0x15}; // Y: closest target
    return flight_keys(button, shifted, Game::jetfighter2);
}

Keys menu_keys(Pad button, bool pointer) {
    switch (button) {
    case Pad::a:
        return {pointer ? click : std::uint16_t(0x1c)};
    case Pad::x:
        return {0x1c}; // Enter
    case Pad::b:
        return {0x01}; // Esc
    case Pad::start:
        return {std::uint16_t(pointer ? 0x1c : 0x01)};
    case Pad::y:
        return {0x15}; // Y, for the questions
    case Pad::back:
        return {0x19}; // P: end the pause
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
    constexpr std::string_view names[]{"a",  "b",  "x",  "y",  "back", "start", "ls",
                                       "rs", "lb", "rb", "up", "down", "left",  "right"};
    static_assert(std::size(names) == std::size_t(Pad::count));
    for (std::size_t i = 0; i < std::size(names); ++i)
        if (token == names[i])
            return buttons[i] = true;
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

void Gamepad::update(Machine &machine, const PadState &state, double seconds) {
    const Screen screen = machine.screen();
    const bool flight = screen == Screen::flight;
    const bool shifted = flight && state[Pad::right_shoulder];
    const auto third = third_simulator(machine.memory());

    Keys keys;
    for (std::size_t i = 0; i < bound_.size(); ++i) {
        if (state.buttons[i] && !previous_.buttons[i])
            bound_[i] = flight && third ? third_flight_keys(Pad(i), shifted)
                        : flight        ? flight_keys(Pad(i), shifted, machine.game())
                                        : menu_keys(Pad(i), screen == Screen::main_menu);
        else if (!state.buttons[i])
            bound_[i].clear();
        keys.insert(keys.end(), bound_[i].begin(), bound_[i].end());
    }
    previous_ = state;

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
        if (flight && third) {
            // Here each make code is one step, as a keyboard repeats them. The game
            // takes one per picture, so the next has to wait until it did.
            step_ = state.right_y == 0 ? 0 : step_ + std::abs(state.right_y) * seconds * 50;
            waited_ += seconds;
            if (step_ >= 1 && (third->throttle != throttle_ || waited_ > 0.2)) {
                const std::uint16_t key = state.right_y < 0 ? 0x0d : 0x0c;
                machine.key(key, true);
                machine.key(key, false);
                step_ = waited_ = 0;
                throttle_ = third->throttle;
            }
        } else
            axis(state.right_y, 0x0d, 0x0c); // + and -: throttle
        if (flight && !rudder)
            axis(state.right_x, 0x2c, 0x2d); // Z, X: rudder
    }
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
}

} // namespace jf2
