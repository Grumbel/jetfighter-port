// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace jf2 {

// 8253 timer and the port 61h speaker gate. All times are PIT input ticks,
// which is also the machine's master clock.
class Pit {
  public:
    static constexpr std::uint64_t frequency = 1193182;
    static constexpr unsigned sample_rate = 48000;

    std::uint8_t in(std::uint16_t port);
    void out(std::uint16_t port, std::uint8_t value);
    void advance(std::uint64_t ticks);
    // Ticks until the next channel 0 edge, or a large number after a one-shot.
    std::uint64_t until_irq() const;
    bool pending() const { return pending_; }
    void acknowledge() { pending_ = false; }
    // Mono speaker output since the last call. 48 kHz.
    std::vector<std::int16_t> take_audio() { return std::exchange(audio_, {}); }

    template <class Io> void state(Io &io) {
        io(channels_, pending_, control_, refresh_, audio_fraction_, audio_sum_, audio_ticks_,
           audio_);
    }

  private:
    struct Channel {
        std::uint32_t reload = 65536, remaining = 65536;
        std::uint16_t write = 0, latched = 0;
        std::uint8_t access = 3, mode = 3;
        bool high_write = false, high_read = false, latch_valid = false, terminal = false;
        bool one_shot() const { return mode != 2 && mode != 3; }
        std::uint16_t count() const;
        template <class Io> void state(Io &io) {
            io(reload, remaining, write, latched, access, mode, high_write, high_read, latch_valid,
               terminal);
        }
    };
    bool speaker_high() const;
    std::array<Channel, 3> channels_{};
    bool pending_ = false;
    std::uint8_t control_ = 0;
    std::uint64_t refresh_ = 0, audio_fraction_ = 0;
    std::int64_t audio_sum_ = 0;
    unsigned audio_ticks_ = 0;
    std::vector<std::int16_t> audio_;
};

} // namespace jf2
