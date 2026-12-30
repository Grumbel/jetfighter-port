// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "cockpit.hpp"
#include "menu.hpp"
#include "scene_capture.hpp"
#include "vr_headset.hpp"
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct SDL_Window;

namespace jf2 {
class Machine;

enum class HeadsetMode {
    off,
    on,
    automatic, // while somebody wears it
};

struct GlPresenterOptions {
    bool gles = false, hidden = false, fullscreen = false, square_pixels = false;
    int width = 960, height = 720;
    bool stereo = false;                         // side by side, for crossed or parallel viewing
    bool vr = false;                             // on a simulated headset, for draw()
    std::optional<SimulatedHead> simulated_head; // instead of a real one
    cockpit::Use cockpit = cockpit::Use::headset; // of the first two games
    int g_forces = 1, vr_g_forces = 0;            // see g_forces()
    int fov = 90;                                 // see fov()
};

// Shows the machine's picture with OpenGL. Where the picture is the 3D view
// of a flight, the scene is drawn in its place at the window's resolution and
// fills the whole window, whatever its shape. Head-up display, panel and menus
// stay the original's, in a picture of the original shape in the middle.
// On a headset the scene surrounds the pilot instead, with the panel in front of
// the seat and the head-up display far away, as a real one appears, except for
// the frame of its glass. A model of the cockpit can take the panel's place, there and in
// the window, see cockpit.hpp. Everything else is shown on a screen. See docs/vr.md.
class GlPresenter {
  public:
    explicit GlPresenter(const GlPresenterOptions &options);
    ~GlPresenter();
    GlPresenter(const GlPresenter &) = delete;
    GlPresenter &operator=(const GlPresenter &) = delete;

    SDL_Window *window() const;
    // image is the machine's picture. scene may be null.
    void draw(Machine &machine, std::vector<std::uint32_t> image, const Scene *scene);
    // In place of that, and to the window: hands the picture to a thread that draws the newest
    // one, repeatedly if the headset wants it. The first call starts it, and
    // from then on nothing else may draw. due is when the machine's clock and that of
    // the world agree. Between the scenes of JetFighter III, it shows the way from one
    // to the next at the rate of the display.
    void show(Machine &machine, std::vector<std::uint32_t> image, const Scene *scene,
              std::chrono::steady_clock::time_point due);
    // For show(): what it gets from now on has nothing to do with what was before.
    void forget();
    // Over what is shown, or nothing. Also to be called while only the window changes.
    void show_menu(std::shared_ptr<const MenuPicture> menu);
    // What the window shows but for the menu. Empty if that takes too long.
    std::vector<std::uint32_t> snapshot(int &width, int &height);

    void cockpit(cockpit::Use use); // from the next picture on
    // How much the pilot's head moves in that cockpit, in the window and on a headset:
    // 0 not at all, 1 normally, 2 strongly. See pilot_motion.hpp.
    void g_forces(int window, int headset);
    // Of the window with that cockpit, in degrees across a shape of 16:9. Other shapes have
    // the same height, and high ones the width of 4:3. 90 is that of the original.
    void fov(int degrees);

    // The headset, with show(). It is started and ended by the thread, which reports
    // what came of it. Needs desktop OpenGL.
    struct HeadsetNews {
        HeadsetMode mode; // from now on
        bool failed;
        std::string text; // the headset, or what is wrong
    };
    void headset(HeadsetMode mode);
    std::optional<HeadsetNews> headset_news();
    bool in_headset() const; // the last picture went there
    void recenter();         // where the head is and looks now is the seat

    // What draw() made, XRGB8888.
    std::vector<std::uint32_t> pixels(int &width, int &height);
    // From window coordinates to 0..1 across the picture, or that of the menu.
    void locate(float &x, float &y, const MenuPicture *menu = nullptr) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2
