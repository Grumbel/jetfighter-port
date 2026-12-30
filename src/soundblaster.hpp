// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <vector>

namespace jf2 {

// The digital half of a Sound Blaster 16 at 220h, IRQ 7, DMA 1 and 5, and the
// two DMA controllers. Only playback works. Time is in ticks of the PIT.
class SoundBlaster {
  public:
    static constexpr unsigned base = 0x220, irq = 7, dma = 1, wide_dma = 5, sample_rate = 48000;

    explicit SoundBlaster(const std::uint8_t *memory) : memory_(memory) {}

    // True for the ports of the DSP, the mixer and the DMA controllers.
    static bool handles_port(std::uint16_t port);
    std::uint8_t in(std::uint16_t port);
    void out(std::uint16_t port, std::uint8_t value);

    void advance(std::uint64_t ticks);
    bool pending() const { return interrupt_ || wide_interrupt_; }
    // Ticks until the block that plays now ends, or a very large number.
    std::uint64_t until_irq() const;
    // Interleaved stereo generated since the previous call.
    std::vector<std::int16_t> take_audio();

    template <class Io> void state(Io &io) {
        io(channels_, high_byte_, mixer_, mixer_index_, reset_, test_, command_, answers_, rate_,
           size_, block_, left_, playing_, paused_, repeat_, wide_, stereo_, signed_, interrupt_,
           wide_interrupt_, tick_fraction_, phase_, previous_, current_, audio_);
    }

  private:
    struct Channel {
        std::uint16_t base_address = 0, base_count = 0, address = 0, count = 0;
        std::uint8_t page = 0, mode = 0;
        bool masked = true;
        template <class Io> void state(Io &io) {
            io(base_address, base_count, address, count, page, mode, masked);
        }
    };
    void reset();
    void command();
    void play(bool wide, bool stereo, bool is_signed, bool repeat, std::uint32_t samples);
    std::uint32_t transfer();
    void fetch();
    void controller_out(unsigned controller, unsigned reg, std::uint8_t value);

    const std::uint8_t *memory_; // the first megabyte
    std::array<Channel, 8> channels_;
    std::array<bool, 2> high_byte_{};
    std::array<std::uint8_t, 256> mixer_{};
    std::uint8_t mixer_index_ = 0, reset_ = 0, test_ = 0;
    std::vector<std::uint8_t> command_;
    std::deque<std::uint8_t> answers_;

    unsigned rate_ = 11025;
    std::uint32_t size_ = 1;             // what command 48h set
    std::uint32_t block_ = 0, left_ = 0; // in samples of one side
    bool playing_ = false, paused_ = false, repeat_ = false;
    bool wide_ = false, stereo_ = false, signed_ = false;
    bool interrupt_ = false, wide_interrupt_ = false;

    std::uint64_t tick_fraction_ = 0;
    std::uint32_t phase_ = 0; // of the next output frame between two samples, times sample_rate
    std::array<int, 2> previous_{}, current_{};
    std::vector<std::int16_t> audio_;
};

} // namespace jf2
