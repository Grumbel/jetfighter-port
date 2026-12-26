// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "opl.hpp"
#include "opl3.h"
#include <utility>

namespace jf2 {

Opl::Opl(bool third) : chip_(std::make_unique<opl3_chip>()), third_(third) { OPL3_Reset(chip_.get(), sample_rate); }
Opl::~Opl() = default;

bool Opl::expired(unsigned timer, std::uint64_t now_us) const {
    const unsigned period = (256 - value_[timer]) * (timer ? 320 : 80);
    return (control_ & (1 << timer)) && !(control_ & (0x40 >> timer)) &&
           now_us - started_[timer] >= period;
}

std::uint8_t Opl::in(std::uint16_t port, std::uint64_t now_us) {
    if (port & 1)
        return 255;
    const bool a = expired(0, now_us), b = expired(1, now_us);
    return (third_ ? 0 : 6) | (a ? 0x40 : 0) | (b ? 0x20 : 0) | (a || b ? 0x80 : 0);
}

void Opl::out(std::uint16_t port, std::uint8_t value, std::uint64_t now_us) {
    if (!(port & 1)) {
        address_ = value;
        second_ = third_ && (port & 2);
        return;
    }
    if (!second_ && (address_ == 2 || address_ == 3))
        value_[address_ - 2] = value;
    if (!second_ && address_ == 4) {
        if (value & 0x80) { // Reset the flags; the other bits are ignored.
            started_[0] = started_[1] = now_us;
        } else {
            for (unsigned i = 0; i < 2; ++i)
                if ((value & (1 << i)) && !(control_ & (1 << i)))
                    started_[i] = now_us;
            control_ = value;
        }
    }
    render(now_us);
    OPL3_WriteReg(chip_.get(), std::uint16_t(address_ | (second_ ? 0x100 : 0)), value);
}

void Opl::render(std::uint64_t now_us) {
    const std::uint64_t target = now_us * sample_rate / 1000000;
    if (target <= frames_)
        return;
    const auto count = target - frames_, old = std::uint64_t(audio_.size());
    audio_.resize(old + count * 2);
    OPL3_GenerateStream(chip_.get(), audio_.data() + old, std::uint32_t(count));
    frames_ = target;
}

std::vector<std::int16_t> Opl::take_audio(std::uint64_t now_us) {
    render(now_us);
    return std::exchange(audio_, {});
}

} // namespace jf2
