// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "controls.hpp"
#include "keyboard.hpp"
#include <algorithm>
#include <iterator>
#include <utility>

namespace jf2 {
namespace {

constexpr std::string_view pad_names[]{"a",  "b",  "x",  "y",  "back", "start", "ls",
                                       "rs", "lb", "rb", "up", "down", "left",  "right"};
static_assert(std::size(pad_names) == std::size_t(Pad::count));

struct Entry {
    Action action;
    std::string_view name;
    const char *label;
    // The game's keys, see docs/keys.md: of JetFighter I, II and III. A high byte that is
    // no 0xe0 is a key to hold with it. 0: the game does not have this.
    std::uint16_t first, second, third;
    std::optional<PadButton> button;
};
constexpr PadButton plain(Pad button) { return {button, false}; }
constexpr PadButton shifted(Pad button) { return {button, true}; }
using enum Action;
constexpr Entry entries[]{
    {nose_down, "nose_down", "Nose down", 0x48, 0x48, 0x48, {}},
    {nose_up, "nose_up", "Nose up", 0x50, 0x50, 0x50, {}},
    {roll_left, "roll_left", "Roll left", 0x4b, 0x4b, 0x4b, {}},
    {roll_right, "roll_right", "Roll right", 0x4d, 0x4d, 0x4d, {}},
    {yaw_left, "yaw_left", "Rudder left", 0x2c, 0x2c, 0x2c, {}},
    {yaw_right, "yaw_right", "Rudder right", 0x2d, 0x2d, 0x2d, {}},
    {throttle_up, "throttle_up", "Throttle up", 0x0d, 0x0d, 0x0d, {}},
    {throttle_down, "throttle_down", "Throttle down", 0x0c, 0x0c, 0x0c, {}},
    {full_power, "full_power", "Full power", 0x0b, 0x0b, 0x0b, shifted(Pad::y)},
    {power_off, "power_off", "Power off", 0x29, 0x29, 0x29, {}},
    {fire, "fire", "Fire", 0x39, 0x39, 0x39, plain(Pad::a)},
    {next_weapon, "next_weapon", "Next weapon", 0x1c, 0x1c, 0x1c, plain(Pad::x)},
    {next_target, "next_target", "Next target", 0x14, 0x14, 0x14, plain(Pad::y)},
    {closest_target, "closest_target", "Closest target", 0, 0, 0x15, plain(Pad::left_shoulder)},
    {centered_target, "centered_target", "Centered target", 0, 0, 0x16,
     shifted(Pad::left_shoulder)},
    {radar_range, "radar_range", "Radar range", 0x13, 0x13, 0x13, plain(Pad::b)},
    {chaff, "chaff", "Chaff", 0x2e, 0x2e, 0x2e, plain(Pad::left_stick)},
    {flare, "flare", "Flare", 0x21, 0x21, 0x21, plain(Pad::right_stick)},
    {ecm, "ecm", "ECM jammer", 0x24, 0x24, 0x24, plain(Pad::right)},
    {landing_gear, "landing_gear", "Landing gear", 0x22, 0x22, 0x22, plain(Pad::down)},
    {speed_brakes, "speed_brakes", "Speed brakes", 0x0e, 0x0e, 0x0e, plain(Pad::up)},
    {wheel_brakes, "wheel_brakes", "Wheel brakes", 0x30, 0x30, 0x30, shifted(Pad::down)},
    {arrestor_hook, "arrestor_hook", "Arrestor hook", 0x1e, 0x1e, 0x1e, plain(Pad::left)},
    {eject, "eject", "Eject", 0x2a12, 0x1d12, 0x1d12, shifted(Pad::start)},
    {map, "map", "Map", 0x32, 0x32, 0x32, shifted(Pad::b)},
    {look_forward, "look_forward", "Look forward", 0x4c, 0x4c, 0x4c, shifted(Pad::a)},
    {look_behind, "look_behind", "Look behind", 0x4f, 0x4f, 0x3e, shifted(Pad::x)},
    {outside_view, "outside_view", "Outside view", 0x4a, 0x4a, 0x4a, shifted(Pad::left_stick)},
    {tower_view, "tower_view", "Tower view", 0x37, 0x37, 0x37, shifted(Pad::right_stick)},
    {missile_view, "missile_view", "Missile view", 0x43, 0x43, 0, plain(Pad::left_shoulder)},
    {hud, "hud", "HUD brightness", 0x23, 0x23, 0x23, shifted(Pad::up)},
    {left_display, "left_display", "Left display", 0x3b, 0x3b, 0x3f, shifted(Pad::left)},
    {right_display, "right_display", "Right display", 0x3c, 0x3c, 0x41, shifted(Pad::right)},
    {Action::pause, "pause", "Pause", 0x19, 0x19, 0, shifted(Pad::back)},
    {panel, "panel", "Panel on / off", 0, 0, 0x19, shifted(Pad::back)},
    {game_menu, "game_menu", "Game menu", 0x01, 0x01, 0x01, plain(Pad::back)},
};
static_assert(std::size(entries) == std::size_t(Action::count));
static_assert([] {
    for (std::size_t i = 0; i < std::size(entries); ++i)
        if (std::size_t(entries[i].action) != i)
            return false;
    return true;
}());

const Entry &entry(Action action) { return entries[std::size_t(action)]; }

std::uint16_t code_of(const Entry &e, Controls::Rules rules) {
    return rules == Controls::Rules::first    ? e.first
           : rules == Controls::Rules::second ? e.second
                                              : e.third;
}

} // namespace

std::string_view pad_name(Pad button) { return pad_names[std::size_t(button)]; }

std::optional<Pad> pad_by_name(std::string_view name) {
    const auto *const at = std::ranges::find(pad_names, name);
    return at == std::end(pad_names) ? std::nullopt : std::optional(Pad(at - pad_names));
}

Controls::Controls() { reset(); }

void Controls::reset() {
    invert_pitch = false;
    keys_ = {};
    for (const Entry &e : entries)
        buttons_[std::size_t(e.action)] = e.button;
}

std::string_view Controls::name(Action action) { return entry(action).name; }
const char *Controls::label(Action action) { return entry(action).label; }
bool Controls::available(Action action) const { return code_of(entry(action), rules); }

Controls::Keys Controls::sent(Action action) const {
    const std::uint16_t code = code_of(entry(action), rules);
    if (!code)
        return {};
    if (code >> 8 && code >> 8 != 0xe0)
        return {std::uint16_t(code >> 8), std::uint16_t(code & 0xff)};
    return {code};
}

std::optional<PadButton> Controls::button(Action action) const {
    return buttons_[std::size_t(action)];
}

std::optional<Action> Controls::pressed(PadButton button) const {
    for (const Entry &e : entries)
        if (available(e.action) && buttons_[std::size_t(e.action)] == button)
            return e.action;
    return {};
}

void Controls::button(Action action, std::optional<PadButton> button) {
    auto &own = buttons_[std::size_t(action)];
    if (button)
        if (const auto other = pressed(*button); other && *other != action)
            buttons_[std::size_t(*other)] = own;
    own = button;
}

std::optional<Action> Controls::chosen(std::uint16_t code) const {
    for (const Entry &e : entries)
        if (available(e.action) && keys_[std::size_t(e.action)] == code)
            return e.action;
    return {};
}

Controls::Keys Controls::keys(Action action) const {
    if (!available(action))
        return {};
    if (const auto own = keys_[std::size_t(action)])
        return {*own};
    Keys usual = sent(action);
    if (usual.size() == 1 && chosen(usual[0]))
        return {};
    return usual;
}

void Controls::key(Action action, std::optional<std::uint16_t> code) {
    const auto set = [this](Action of, std::optional<std::uint16_t> to) {
        const Keys usual = sent(of);
        if (to && usual == Keys{*to})
            to.reset();
        keys_[std::size_t(of)] = to;
    };
    const Keys before = keys(action);
    std::optional<Action> other;
    if (code)
        for (const Entry &e : entries)
            if (e.action != action && keys(e.action) == Keys{*code})
                other = e.action;
    set(action, code);
    if (other)
        set(*other, before.size() == 1 ? std::optional(before[0]) : std::nullopt);
}

void Controls::read(std::string_view line) {
    const auto split = line.find('=');
    if (split == line.npos)
        return;
    const auto what = line.substr(0, split);
    auto value = line.substr(split + 1);
    if (what == "invert_pitch" && (value == "0" || value == "1"))
        invert_pitch = value == "1";
    const bool of_pad = what.starts_with("pad."), of_keyboard = what.starts_with("key.");
    if (!of_pad && !of_keyboard)
        return;
    const auto *const e = std::ranges::find(entries, what.substr(4), &Entry::name);
    if (e == std::end(entries))
        return;
    const auto at = std::size_t(e->action);
    if (of_keyboard) {
        if (const auto code = key_by_name(value); code && bindable(*code))
            keys_[at] = code;
        return;
    }
    if (value == "none") {
        buttons_[at].reset();
        return;
    }
    const bool with_rb = value.starts_with("rb+");
    if (with_rb)
        value.remove_prefix(3);
    if (const auto button = pad_by_name(value);
        button && *button != Pad::right_shoulder && (with_rb || *button != Pad::start))
        buttons_[at] = PadButton{*button, with_rb};
}

std::string Controls::write() const {
    std::string lines;
    if (invert_pitch)
        lines += "invert_pitch=1\n";
    for (const Entry &e : entries) {
        const auto &button = buttons_[std::size_t(e.action)];
        if (button != e.button)
            lines +=
                "pad." + std::string(e.name) + '=' +
                (button ? (button->shifted ? "rb+" : "") + std::string(pad_name(button->button))
                        : "none") +
                '\n';
        if (const auto &key = keys_[std::size_t(e.action)])
            lines += "key." + std::string(e.name) + '=' + key_name(*key) + '\n';
    }
    return lines;
}

std::string pad_token(std::optional<PadButton> button) {
    if (!button)
        return "-";
    return (button->shifted ? "{pad:rb}{pad:" : "{pad:") + std::string(pad_name(button->button)) +
           '}';
}

std::string key_token(const Controls::Keys &keys) {
    std::string all;
    for (const auto code : keys)
        all += "{key:" + key_label(code) + '}';
    return all.empty() ? "-" : all;
}

} // namespace jf2
