// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "soundblaster.hpp"
#include "pit.hpp"
#include <utility>

namespace jf2 {
namespace {
// Page registers do not follow the order of the channels.
int page_channel(std::uint16_t port) {
    switch (port) {
    case 0x87:
        return 0;
    case 0x83:
        return 1;
    case 0x81:
        return 2;
    case 0x82:
        return 3;
    case 0x8b:
        return 5;
    case 0x89:
        return 6;
    case 0x8a:
        return 7;
    default:
        return -1;
    }
}

unsigned parameters(std::uint8_t command) {
    switch (command) {
    case 0x10:
    case 0x40:
    case 0xe0:
    case 0xe2:
    case 0xe4:
        return 1;
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x17:
    case 0x24:
    case 0x41:
    case 0x42:
    case 0x48:
    case 0x74:
    case 0x75:
    case 0x76:
    case 0x77:
    case 0x80:
        return 2;
    default:
        return command >= 0xb0 && command < 0xd0 ? 3 : 0;
    }
}
} // namespace

bool SoundBlaster::handles_port(std::uint16_t port) {
    // The FM ports below 224h and at 228h belong to the OPL.
    if (port >= base + 4 && port < base + 0x10)
        return port != base + 8 && port != base + 9;
    return port < 0x10 || (port >= 0xc0 && port < 0xe0) || page_channel(port) >= 0;
}

void SoundBlaster::reset() {
    command_.clear();
    answers_.clear();
    playing_ = paused_ = interrupt_ = wide_interrupt_ = false;
    rate_ = 11025;
    size_ = 1;
}

std::uint8_t SoundBlaster::in(std::uint16_t port) {
    if (port < 0x10 || (port >= 0xc0 && port < 0xe0)) {
        const unsigned controller = port >= 0xc0;
        const unsigned reg = controller ? (port - 0xc0) / 2 : port;
        if (reg >= 8)
            return 0;
        const auto &c = channels_[controller * 4 + reg / 2];
        const auto value = reg & 1 ? c.count : c.address;
        return std::uint8_t(std::exchange(high_byte_[controller], !high_byte_[controller])
                                ? value >> 8
                                : value);
    }
    if (const int channel = page_channel(port); channel >= 0)
        return channels_[unsigned(channel)].page;
    switch (port - base) {
    case 0x4:
        return mixer_index_;
    case 0x5:
        switch (mixer_index_) {
        case 0x80:
            return 4; // IRQ 7
        case 0x81:
            return 1 << dma | 1 << wide_dma;
        case 0x82:
            return (interrupt_ ? 1 : 0) | (wide_interrupt_ ? 2 : 0);
        default:
            return mixer_[mixer_index_];
        }
    case 0xa: {
        if (answers_.empty())
            return 0xff;
        const auto value = answers_.front();
        answers_.pop_front();
        return value;
    }
    case 0xc:
        return 0x7f; // ready for a command
    case 0xe:
        interrupt_ = false;
        return answers_.empty() ? 0x7f : 0xff;
    case 0xf:
        wide_interrupt_ = false;
        return 0xff;
    default:
        return 0xff;
    }
}

void SoundBlaster::controller_out(unsigned controller, unsigned reg, std::uint8_t value) {
    if (reg < 8) {
        auto &c = channels_[controller * 4 + reg / 2];
        auto &half = reg & 1 ? c.base_count : c.base_address;
        const bool high = std::exchange(high_byte_[controller], !high_byte_[controller]);
        half = high ? std::uint16_t((half & 0xff) | value << 8)
                    : std::uint16_t((half & 0xff00) | value);
        (reg & 1 ? c.count : c.address) = half;
        return;
    }
    const auto first = controller * 4;
    switch (reg) {
    case 0xa:
        channels_[first + (value & 3)].masked = value & 4;
        break;
    case 0xb:
        channels_[first + (value & 3)].mode = value;
        break;
    case 0xc:
        high_byte_[controller] = false;
        break;
    case 0xd:
        high_byte_[controller] = false;
        for (unsigned i = 0; i < 4; ++i)
            channels_[first + i].masked = true;
        break;
    case 0xe:
        for (unsigned i = 0; i < 4; ++i)
            channels_[first + i].masked = false;
        break;
    case 0xf:
        for (unsigned i = 0; i < 4; ++i)
            channels_[first + i].masked = value & (1 << i);
        break;
    default:
        break;
    }
}

void SoundBlaster::out(std::uint16_t port, std::uint8_t value) {
    if (port < 0x10) {
        controller_out(0, port, value);
        return;
    }
    if (port >= 0xc0 && port < 0xe0) {
        controller_out(1, (port - 0xc0) / 2, value);
        return;
    }
    if (const int channel = page_channel(port); channel >= 0) {
        channels_[unsigned(channel)].page = value;
        return;
    }
    switch (port - base) {
    case 0x4:
        mixer_index_ = value;
        break;
    case 0x5:
        mixer_[mixer_index_] = value;
        break;
    case 0x6:
        if (std::exchange(reset_, value) && !value) {
            reset();
            answers_.push_back(0xaa);
        }
        break;
    case 0xc:
        command_.push_back(value);
        if (command_.size() == 1u + parameters(command_[0])) {
            command();
            command_.clear();
        }
        break;
    default:
        break;
    }
}

void SoundBlaster::play(bool wide, bool stereo, bool is_signed, bool repeat,
                        std::uint32_t samples) {
    wide_ = wide, stereo_ = stereo, signed_ = is_signed, repeat_ = repeat;
    block_ = left_ = samples / (stereo ? 2 : 1);
    if (!block_)
        block_ = left_ = 1;
    playing_ = true;
    paused_ = false;
}

void SoundBlaster::command() {
    const auto word = [this](unsigned at) {
        return std::uint32_t(command_[at] | command_[at + 1] << 8);
    };
    // The Sound Blaster Pro way of stereo, by a bit of the mixer.
    const bool pro_stereo = mixer_[0x0e] & 2;
    const auto code = command_[0];
    if (code >= 0xb0 && code < 0xd0) {
        if (code & 8) // recording
            return;
        play(code < 0xc0, command_[1] & 0x20, command_[1] & 0x10, code & 4, word(2) + 1);
        return;
    }
    switch (code) {
    case 0x10: // one sample
        previous_ = current_ = {(command_[1] - 128) * 256, (command_[1] - 128) * 256};
        break;
    case 0x14:
    case 0x91:
        play(false, pro_stereo, false, false, code == 0x14 ? word(1) + 1 : size_);
        break;
    case 0x1c:
    case 0x90:
        play(false, pro_stereo, false, true, size_);
        break;
    case 0x40:
        rate_ = 1000000u / (256u - command_[1]) / (pro_stereo ? 2 : 1);
        break;
    case 0x41:
        rate_ = unsigned(command_[1] << 8 | command_[2]);
        break;
    case 0x48:
        size_ = word(1) + 1;
        break;
    case 0xd0:
    case 0xd5:
        paused_ = true;
        break;
    case 0xd4:
    case 0xd6:
        paused_ = false;
        break;
    case 0xd9:
    case 0xda: // end after this block
        repeat_ = false;
        break;
    case 0xd8:
        answers_.push_back(0xff);
        break;
    case 0xe0:
        answers_.push_back(std::uint8_t(~command_[1]));
        break;
    case 0xe1:
        answers_.insert(answers_.end(), {4, 5});
        break;
    case 0xe4:
        test_ = command_[1];
        break;
    case 0xe8:
        answers_.push_back(test_);
        break;
    case 0xf2:
        interrupt_ = true;
        break;
    case 0xf3:
        wide_interrupt_ = true;
        break;
    case 0xf8:
        answers_.push_back(0);
        break;
    default:
        break; // the speaker switch and what only recording needs
    }
    if (rate_ < 1000 || rate_ > sample_rate)
        rate_ = rate_ < 1000 ? 1000 : sample_rate;
}

// One item from memory: a byte, or a word on the wide channel.
std::uint32_t SoundBlaster::transfer() {
    auto &c = channels_[wide_ ? wide_dma : dma];
    if (c.masked)
        return wide_ || signed_ ? 0 : 128;
    std::uint32_t value = 0;
    if (wide_) {
        const auto at = ((c.page & 0xfeu) << 16 | std::uint32_t(c.address) << 1) & 0xffffe;
        value = std::uint32_t(memory_[at] | memory_[at + 1] << 8);
    } else
        value = memory_[(std::uint32_t(c.page) << 16 | c.address) & 0xfffff];
    c.address = std::uint16_t(c.address + (c.mode & 0x20 ? -1 : 1));
    if (c.count-- == 0) {
        if (c.mode & 0x10)
            c.address = c.base_address, c.count = c.base_count;
        else
            c.masked = true;
    }
    return value;
}

void SoundBlaster::fetch() {
    auto sample = [this] {
        const auto value = transfer();
        if (wide_)
            return signed_ ? int(std::int16_t(value)) : int(value) - 32768;
        return (signed_ ? int(std::int8_t(value)) : int(value) - 128) * 256;
    };
    previous_ = current_;
    current_[0] = sample();
    current_[1] = stereo_ ? sample() : current_[0];
    if (--left_)
        return;
    (wide_ ? wide_interrupt_ : interrupt_) = true;
    left_ = block_;
    playing_ = repeat_;
}

void SoundBlaster::advance(std::uint64_t ticks) {
    tick_fraction_ += ticks * sample_rate;
    for (; tick_fraction_ >= Pit::frequency; tick_fraction_ -= Pit::frequency) {
        if (playing_ && !paused_)
            for (phase_ += rate_; phase_ >= sample_rate; phase_ -= sample_rate)
                if (playing_)
                    fetch();
        if (!playing_ || paused_) // no click where the sound stops
            for (unsigned side = 0; side < 2; ++side)
                previous_[side] = current_[side] = current_[side] * 63 / 64;
        for (unsigned side = 0; side < 2; ++side)
            audio_.push_back(std::int16_t(
                previous_[side] + std::int64_t(current_[side] - previous_[side]) * phase_ /
                                      std::int64_t(sample_rate)));
    }
}

std::uint64_t SoundBlaster::until_irq() const {
    if (!playing_ || paused_)
        return ~0ull;
    const std::uint64_t phase = std::uint64_t(left_) * sample_rate - phase_;
    const std::uint64_t frames = (phase + rate_ - 1) / rate_;
    return (frames * Pit::frequency - tick_fraction_ + sample_rate - 1) / sample_rate;
}

std::vector<std::int16_t> SoundBlaster::take_audio() { return std::exchange(audio_, {}); }

} // namespace jf2
