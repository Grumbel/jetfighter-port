// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "gl_presenter.hpp"
#include "menu.hpp"
#include "vr_headset.hpp"
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace jf2 {
class Machine;
struct Scene;

struct HostOptions {
    bool fullscreen = false, mute = false, square_pixels = false;
    // With OpenGL there can be scenes and a headset. If it does not work, there is a
    // window without it, unless it is needed.
    bool opengl = true, needs_opengl = false;
    bool gles = false, stereo = false;           // see GlPresenter
    bool vr = false;                             // start the headset
    std::optional<SimulatedHead> simulated_head; // instead of a real one
    int width = 0, height = 0; // of the window; 0: chosen by the shape of the picture
    cockpit::Use cockpit = cockpit::Use::headset;
    int g_forces = 1, vr_g_forces = 0, fov = 90; // see GlPresenter
    std::string joystick;      // part of a name, "none", or empty for the default
};

// Window, sound and input. Knows the machine only through its host-side
// interface, so another presentation can replace it.
class SdlHost {
  public:
    explicit SdlHost(const HostOptions &options);
    ~SdlHost();
    SdlHost(const SdlHost &) = delete;
    SdlHost &operator=(const SdlHost &) = delete;
    // False when the user closed the window. The menu gets the input while it is open.
    bool poll(Machine &machine, Menu &menu, const Controls &controls);
    // What the player has asked for since the last call.
    enum class Request { none, menu, view };
    Request request();
    // Lets go of all keys and buttons, and stops the sound that is still to come.
    void release(Machine &machine);
    std::string menu_help() const;
    // For the menu: its size and boxes, the letters of the buttons, and whether the
    // player uses a gamepad.
    MenuRoom menu_room() const;
    std::string faces() const;
    bool has_gamepad() const, uses_gamepad() const;

    // Null without OpenGL.
    GlPresenter *presenter() const;
    bool fullscreen() const;
    void fullscreen(bool on);

    // image is the machine's picture. The scene, if there is one, needs OpenGL.
    // due is when the machine should have come this far.
    void present(Machine &machine, std::vector<std::uint32_t> image, const Scene *scene,
                 std::chrono::steady_clock::time_point due);
    // Over that, or nothing. To be called again and again while it is open.
    void show_menu(std::shared_ptr<const MenuPicture> menu);
    // What the window shows but for the menu, as far as that is known.
    std::vector<std::uint32_t> snapshot(int &width, int &height);
    void play(std::span<const std::int16_t> audio);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace jf2
