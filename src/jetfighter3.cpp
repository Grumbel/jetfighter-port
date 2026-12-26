// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jetfighter3.hpp"
#include "machine.hpp"
#include "soundblaster.hpp"

namespace jf2 {

std::vector<std::uint8_t> third_game_settings() {
    constexpr struct {
        std::uint16_t offset;
        std::uint32_t value;
    } values[]{
        // The joystick is on and calibrated: for each axis the counts at one end,
        // in the middle and at the other end, the dead zone and two scales. The
        // simulator saves these after "Calibrate".
        {0x0a0, 0x1}, {0x0bc, Joystick::center - Joystick::reach}, {0x0c0, Joystick::center},
        {0x0c4, Joystick::center + Joystick::reach}, {0x0cc, 0x7f00 / Joystick::reach},
        {0x0d0, 0x7f00 / Joystick::reach}, {0x0d8, Joystick::center - Joystick::reach},
        {0x0dc, Joystick::center}, {0x0e0, Joystick::center + Joystick::reach},
        {0x0e8, 0x7f00 / Joystick::reach}, {0x0ec, 0x7f00 / Joystick::reach},
        // digiOn, digiBoard (HMI's number for a Sound Blaster 16), digiPort, digiIRQ, digiDMA
        {0x000, 0x1}, {0x004, 0xe016}, {0x008, SoundBlaster::base}, {0x00c, SoundBlaster::irq},
        {0x010, SoundBlaster::dma},
        // midiOn, midiBoard (an OPL3), midiPort
        {0x020, 0x1}, {0x024, 0xa009}, {0x028, 0x388},
        // musicVolume, chatterVolume, effectsVolume
        {0x040, 0x7fff}, {0x044, 0x7fff}, {0x048, 0x7fff},
        {0x054, 0x1}, {0x0c8, 0x9}, {0x0d4, 0x102}, {0x0e4, 0x9}, {0x0f0, 0x102}, {0x100, 0x9},
        {0x10c, 0x102}, {0x11c, 0x9}, {0x128, 0x102}, {0x2ec, 0x1}, {0x2f0, 0xf89e7f1c},
        {0x2f4, 0xf0e9c588}, {0x2f8, 0x5}, {0x308, 0x2}, {0x318, 0x3}, {0x34c, 0x1},
        {0x350, 0x1}, {0x388, 0xa}, {0x394, 0x1}, {0x398, 0x1}, {0x39c, 0x1}, {0x3a0, 0x1},
        {0x3a4, 0x1}, {0x3b0, 0x1}, {0x3b4, 0x1}, {0x3c4, 0x1}, {0x3e8, 0x1}, {0x3ec, 0x1},
        {0x3f0, 0xf}, {0x3fc, 0xffffffff}, {0x418, 0xffffffff}, {0x41c, 0x100}, {0x420, 0x101},
        {0x424, 0xffffffff}, {0x428, 0x1}, {0x42c, 0x1644}};
    std::vector<std::uint8_t> file(1108);
    for (const auto &v : values)
        for (unsigned i = 0; i < 4; ++i)
            file[v.offset + i] = std::uint8_t(v.value >> (8 * i));
    return file;
}

} // namespace jf2
