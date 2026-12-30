// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace jf2 {

enum class Pad : unsigned {
    a,
    b,
    x,
    y,
    back,
    start,
    left_stick,
    right_stick,
    left_shoulder,
    right_shoulder,
    up,
    down,
    left,
    right,
    count
};
std::string_view pad_name(Pad button); // "a", "rb", "up"
std::optional<Pad> pad_by_name(std::string_view name);

// A button, by itself or while RB is held.
struct PadButton {
    Pad button = Pad::a;
    bool shifted = false;
    bool operator==(const PadButton &) const = default;
};

// What the player can do in a flight.
enum class Action : unsigned {
    nose_down,
    nose_up,
    roll_left,
    roll_right,
    yaw_left,
    yaw_right,
    throttle_up,
    throttle_down,
    full_power,
    power_off,
    fire,
    next_weapon,
    next_target,
    closest_target,
    centered_target,
    radar_range,
    chaff,
    flare,
    ecm,
    landing_gear,
    speed_brakes,
    wheel_brakes,
    arrestor_hook,
    eject,
    map,
    look_forward,
    look_behind,
    outside_view,
    tower_view,
    missile_view,
    hud,
    left_display,
    right_display,
    pause,
    panel,
    game_menu,
    count
};

// Which buttons and keys do what in a flight. The player can change them in the menu.
// All games share the choices, but not all actions, nor the keys that they expect.
class Controls {
  public:
    enum class Rules { first, second, third }; // of JetFighter I, II, and III with Full Burn
    using Keys = std::vector<std::uint16_t>;   // scan codes, as in keyboard.hpp

    Controls();
    Rules rules = Rules::second;
    bool invert_pitch = false; // of the left stick

    static std::string_view name(Action action); // in the settings
    static const char *label(Action action);
    bool available(Action action) const;
    // The keys that the game knows for it, to be held together.
    Keys sent(Action action) const;

    std::optional<PadButton> button(Action action) const;
    // Another action that has this button gets that of this one.
    void button(Action action, std::optional<PadButton> button);
    std::optional<Action> pressed(PadButton button) const;

    // What to press on the keyboard: the player's key or the game's own. Empty if that
    // key now does something else.
    Keys keys(Action action) const;
    // Likewise. Nothing means the game's own key.
    void key(Action action, std::optional<std::uint16_t> code);
    // Where the player has chosen a key.
    std::optional<Action> chosen(std::uint16_t code) const;

    void reset();
    // For the settings: "pad.fire=a", "key.fire=space", "invert_pitch=1".
    void read(std::string_view line);
    std::string write() const; // lines for what is not as usual

  private:
    static constexpr std::size_t count = std::size_t(Action::count);
    std::array<std::optional<PadButton>, count> buttons_;
    std::array<std::optional<std::uint16_t>, count> keys_;
};

// Tokens that Menu draws as a button or as keys, or "-" if there is none.
std::string pad_token(std::optional<PadButton> button);
std::string key_token(const Controls::Keys &keys);

} // namespace jf2
