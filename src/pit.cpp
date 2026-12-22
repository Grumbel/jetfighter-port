// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pit.hpp"

namespace jf2 {

std::uint16_t Pit::Channel::count() const {
    // Mode 3 decrements by two, twice per period.
    if (mode == 3) {
        const std::uint32_t half = (reload + 1) / 2;
        return ((remaining > half ? remaining - half : remaining) * 2) & 0xffff;
    }
    return remaining & 0xffff;
}

bool Pit::speaker_high() const {
    const auto &c = channels_[2];
    if (!(control_ & 1))
        return true;
    if (c.mode == 3)
        return c.remaining > c.reload / 2;
    if (c.mode == 2)
        return c.remaining != 1;
    return c.terminal;
}

void Pit::advance(std::uint64_t ticks) {
    refresh_ += ticks;
    // Average the speaker level over each output sample. That keeps
    // pulse-width modulated effects instead of aliasing them. The level puts
    // a full square wave near the loudness of the AdLib music.
    auto &speaker = channels_[2];
    for (std::uint64_t i = 0; i < ticks; ++i) {
        if (control_ & 2)
            audio_sum_ += speaker_high() ? 1800 : -1800;
        ++audio_ticks_;
        if (control_ & 1) {
            if (speaker.remaining > 1)
                --speaker.remaining;
            else if (speaker.one_shot())
                speaker.terminal = true;
            else
                speaker.remaining = speaker.reload;
        }
        audio_fraction_ += sample_rate;
        if (audio_fraction_ >= frequency) {
            audio_fraction_ -= frequency;
            audio_.push_back(std::int16_t(audio_sum_ / int(audio_ticks_)));
            audio_sum_ = 0;
            audio_ticks_ = 0;
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        auto &c = channels_[i];
        if (ticks < c.remaining) {
            c.remaining -= ticks;
            continue;
        }
        if (i == 0 && !c.terminal)
            pending_ = true;
        if (c.one_shot()) {
            c.terminal = true;
            c.remaining = 65536 - (ticks - c.remaining) % 65536;
        } else
            c.remaining = c.reload - (ticks - c.remaining) % c.reload;
    }
}

std::uint64_t Pit::until_irq() const {
    const auto &c = channels_[0];
    return c.terminal ? frequency : c.remaining;
}

void Pit::out(std::uint16_t port, std::uint8_t value) {
    if (port == 0x61) {
        if (!(control_ & 1) && (value & 1))
            channels_[2].remaining = channels_[2].reload;
        control_ = value & 15;
        return;
    }
    if (port == 0x43) {
        if (value >> 6 == 3)
            return; // 8254 read-back is absent on the 8253.
        auto &c = channels_[value >> 6];
        const unsigned access = (value >> 4) & 3;
        if (!access) {
            if (!c.latch_valid)
                c.latched = c.count();
            c.latch_valid = true;
            return;
        }
        c.access = access;
        c.mode = (value >> 1) & 7;
        if (c.mode >= 6)
            c.mode -= 4;
        c.high_write = c.high_read = c.latch_valid = false;
        c.terminal = true; // Counting starts when the count is written.
        return;
    }
    auto &c = channels_[port & 3];
    if (c.access == 1)
        c.write = value;
    else if (c.access == 2)
        c.write = value << 8;
    else if (!c.high_write) {
        c.write = value;
        c.high_write = true;
        return;
    } else {
        c.write |= value << 8;
        c.high_write = false;
    }
    const bool running = !c.terminal && !c.one_shot();
    c.reload = c.write ? c.write : 65536;
    if (c.reload == 1 && !c.one_shot())
        c.reload = 2;
    // Rewriting a periodic counter takes effect at the end of its period.
    // Sound code relies on that not stretching the current one.
    if (!running || c.remaining > c.reload)
        c.remaining = c.reload;
    c.terminal = false;
}

std::uint8_t Pit::in(std::uint16_t port) {
    if (port == 0x61)
        return control_ | ((refresh_ / 18 & 1) << 4) | (speaker_high() ? 0x20 : 0);
    if (port == 0x43)
        return 255;
    auto &c = channels_[port & 3];
    const std::uint16_t value = c.latch_valid ? c.latched : c.count();
    const bool high = c.access == 2 || (c.access == 3 && c.high_read);
    if (c.access == 3)
        c.high_read = !c.high_read;
    if (c.access != 3 || high)
        c.latch_valid = false;
    return high ? value >> 8 : value & 255;
}

} // namespace jf2
