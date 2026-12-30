// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <memory>
#include <vector>

struct _opl3_chip;

namespace jf2 {
class StateIo;

// AdLib at 388h: status timers for detection, synthesis by Nuked OPL3.
class Opl {
  public:
    static constexpr unsigned sample_rate = 48000;
    // The third generation has a second set of registers at the next two ports.
    explicit Opl(bool third = false);
    ~Opl();
    std::uint8_t in(std::uint16_t port, std::uint64_t now_us);
    void out(std::uint16_t port, std::uint8_t value, std::uint64_t now_us);
    // Interleaved stereo generated from the previous call up to now.
    std::vector<std::int16_t> take_audio(std::uint64_t now_us);

    void state(StateIo &io);

  private:
    void render(std::uint64_t now_us);
    bool expired(unsigned timer, std::uint64_t now_us) const;
    std::unique_ptr<_opl3_chip> chip_;
    std::vector<std::int16_t> audio_;
    std::uint64_t frames_ = 0;
    std::uint64_t started_[2]{};
    const bool third_;
    bool second_ = false; // the set that address_ is in
    std::uint8_t address_ = 0, control_ = 0, value_[2]{};
};

} // namespace jf2
