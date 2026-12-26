// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "scene_capture.hpp"
#include "vr_headset.hpp"
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

struct SDL_Window;

namespace jf2 {
class Machine;

struct GlPresenterOptions {
    bool gles = false, hidden = false, fullscreen = false, square_pixels = false;
    int width = 960, height = 720;
    bool stereo = false;                         // side by side, for crossed or parallel viewing
    bool vr = false;                             // on a headset; desktop OpenGL only
    std::optional<SimulatedHead> simulated_head; // instead of a real one, with vr
};

// Shows the machine's picture with OpenGL. Where the picture is the 3D view
// of a flight, the scene is drawn in its place at the window's resolution and
// fills the whole window, whatever its shape. Head-up display, panel and menus
// stay the original's, in a picture of the original shape in the middle.
// On a headset the scene surrounds the pilot instead, with the panel in front of
// the seat and the head-up display far away, as a real one appears, except for
// the frame of its glass. Everything else is shown on a screen. See docs/vr.md.
class GlPresenter {
  public:
    explicit GlPresenter(const GlPresenterOptions &options);
    ~GlPresenter();
    GlPresenter(const GlPresenter &) = delete;
    GlPresenter &operator=(const GlPresenter &) = delete;

    SDL_Window *window() const;
    // scene may be null.
    void draw(Machine &machine, const Scene *scene);
    void swap();
    // In place of these two: hands the picture to a thread that draws the newest
    // one, repeatedly if the headset wants it. The first call starts it, and
    // from then on nothing else may draw. due is when the machine's clock and that of
    // the world agree. Between the scenes of JetFighter III, it shows the way from one
    // to the next at the rate of the display.
    void show(Machine &machine, const Scene *scene, std::chrono::steady_clock::time_point due);
    // Null without vr.
    VrHeadset *headset() const;
    // What draw() made, XRGB8888.
    std::vector<std::uint32_t> pixels(int &width, int &height);
    // From window coordinates to 0..1 across the picture.
    void locate(float &x, float &y) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2
