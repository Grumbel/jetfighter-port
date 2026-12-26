// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "vr_headset.hpp"
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace jf2 {
class Machine;
struct Scene;

struct HostOptions {
    bool fullscreen = false, mute = false, square_pixels = false;
    bool native = false, gles = false, stereo = false; // see GlPresenter
    bool vr = false;                                   // the same
    std::optional<SimulatedHead> simulated_head;       // the same
    int width = 0, height = 0; // of the window; 0: chosen by the shape of the picture
    std::string joystick;      // part of a name, "none", or empty for the default
    bool threaded = false;     // let OpenGL draw while the machine runs
};

// Window, sound and input. Knows the machine only through its host-side
// interface, so another presentation can replace it.
class SdlHost {
  public:
    explicit SdlHost(const HostOptions &options);
    ~SdlHost();
    SdlHost(const SdlHost &) = delete;
    SdlHost &operator=(const SdlHost &) = delete;
    bool poll(Machine &machine); // false when the user closed the window
    // The scene, if there is one, needs HostOptions::native.
    // due is when the machine should have come this far.
    void present(Machine &machine, const Scene *scene, std::chrono::steady_clock::time_point due);
    void play(std::span<const std::int16_t> audio);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace jf2
