// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "gl_view.hpp"
#include "vr_math.hpp"
#include <array>
#include <memory>
#include <optional>
#include <string>

namespace jf2 {

// A headset that is not there: the head stays as it is and the pictures only
// go to the window. For tests. In degrees to the right, up, clockwise.
struct SimulatedHead {
    double yaw = 0, pitch = 0, roll = 0;
    double eye_distance = 64; // millimetres
    double field = 90;        // of view of each eye, both ways
};

// A headset through OpenXR, on the OpenGL context that is current. For each
// picture: begin(), then for both eyes begin_eye(), drawing, end_eye(), and
// at last end().
class VrHeadset {
  public:
    static bool supported(); // built with OpenXR
    // To be called before the window is made: chooses the video driver whose
    // contexts most runtimes accept.
    static void prepare_video();
    // Whether this computer seems to have an OpenXR runtime, without starting it.
    static bool configured();
    // Throws if there is no headset.
    VrHeadset(GlLoader loader, const std::optional<SimulatedHead> &simulated);
    ~VrHeadset();
    VrHeadset(const VrHeadset &) = delete;
    VrHeadset &operator=(const VrHeadset &) = delete;

    std::string description() const;
    // Whether begin() returns false also while nobody wears the headset.
    void follow_wearer(bool follow);
    // Waits for the headset's next picture. False if it wants none now.
    bool begin(std::array<EyeView, 2> &eyes);
    void begin_eye(int eye);
    void end_eye(int eye);
    void end();
    bool exit_requested() const; // by the runtime
    // Into the window: the middle of the left eye's picture, or both of a
    // simulated headset.
    void mirror(int width, int height);

    bool paced() const; // begin() waits for the display
    void recenter();    // where the head is and looks now is the seat

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jf2
