// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <optional>
#include <string>

namespace jf2 {

// Whether SteamVR's headset is worn, which its OpenXR does not tell. OpenVR does, but
// not to a process that has an OpenXR session, so another one asks: this program,
// started with openvr_wear_option.
class HeadsetWear {
  public:
    explicit HeadsetWear(const std::string &runtime); // its name
    ~HeadsetWear();
    HeadsetWear(const HeadsetWear &) = delete;
    HeadsetWear &operator=(const HeadsetWear &) = delete;

    // Nothing as long as it is not known.
    std::optional<bool> worn();

  private:
    void end();
    int pipe_ = -1, process_ = 0;
    std::optional<bool> worn_;
    bool covered_once_ = false; // before, a sensor that is stuck would hide the picture
};

inline constexpr const char *openvr_wear_option = "--openvr-wear";
int report_headset_wear(); // what that process does

} // namespace jf2
