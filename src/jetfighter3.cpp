// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jetfighter3.hpp"
#include "dpmi.hpp"
#include "machine.hpp"
#include "soundblaster.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace jf2 {
namespace {

// The part of JF3.CFG about the joystick.
constexpr std::size_t joystick_at = 0xa0, joystick_size = 0x12c - 0xa0;
using JoystickSettings = std::array<std::uint8_t, joystick_size>;

struct Feel {
    std::uint32_t dead, sensitivity;
    bool rudder;
};
JoystickSettings joystick_settings(const Feel &feel) {
    constexpr std::uint32_t center = Joystick::center, reach = Joystick::reach;
    JoystickSettings result{};
    const auto set = [&](std::size_t offset, std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            result[offset - joystick_at + i] = std::uint8_t(value >> (8 * i));
    };
    set(0xa0, 1); // the stick is on
    set(0xa8, feel.rudder);
    // For each axis the counts at one end, in the middle and at the other end, the
    // dead zone, two scales and the sensitivity, as the simulator saves them after
    // "Calibrate". The third axis is the rudder, the last one the throttle.
    for (const std::size_t axis : {0xbc, 0xd8, 0xf4, 0x110}) {
        const bool stick = axis < 0xf4;
        if (stick || feel.rudder) {
            set(axis, center - reach);
            set(axis + 4, center);
            set(axis + 8, center + reach);
            set(axis + 16, 0x7f00 / reach);
            set(axis + 20, 0x7f00 / reach);
        }
        set(axis + 12, stick ? feel.dead : 9);
        set(axis + 24, stick ? feel.sensitivity : 0x102);
    }
    return result;
}
// The simulator adds 4 to the dead zone and takes it off the deflection, which is
// 126 at most. Its own defaults leave only 113 of 127 for a stick at its limit. The
// port's sticks need little of a dead zone, and here they reach 126.
constexpr Feel feel{2, 0x10e, true}, earlier_feel{9, 0x102, false};

} // namespace

std::vector<std::uint8_t> third_game_settings() {
    constexpr struct {
        std::uint16_t offset;
        std::uint32_t value;
    } values[]{
        // digiOn, digiBoard (HMI's number for a Sound Blaster 16), digiPort, digiIRQ, digiDMA
        {0x000, 0x1},
        {0x004, 0xe016},
        {0x008, SoundBlaster::base},
        {0x00c, SoundBlaster::irq},
        {0x010, SoundBlaster::dma},
        // midiOn, midiBoard (an OPL3), midiPort
        {0x020, 0x1},
        {0x024, 0xa009},
        {0x028, 0x388},
        // musicVolume, chatterVolume, effectsVolume (JF3X.EXE reads these as
        // 0 = FULL .. 4 = OFF, and its sound menu only writes the low byte)
        {0x040, 0x0},
        {0x044, 0x0},
        {0x048, 0x0},
        {0x054, 0x1},
        {0x2ec, 0x1},
        {0x2f0, 0xf89e7f1c},
        {0x2f4, 0xf0e9c588},
        {0x2f8, 0x5},
        {0x308, 0x2},
        {0x318, 0x3},
        {0x34c, 0x1},
        {0x350, 0x1},
        {0x388, 0xa},
        {0x394, 0x1},
        {0x398, 0x1},
        {0x39c, 0x1},
        {0x3a0, 0x1},
        {0x3a4, 0x1},
        {0x3b0, 0x1},
        {0x3b4, 0x1},
        {0x3c4, 0x1},
        {0x3e8, 0x1},
        {0x3ec, 0x1},
        {0x3f0, 0xf},
        {0x3fc, 0xffffffff},
        {0x418, 0xffffffff},
        {0x41c, 0x100},
        {0x420, 0x101},
        {0x424, 0xffffffff},
        {0x428, 0x1},
        {0x42c, 0x1644}};
    std::vector<std::uint8_t> file(1108);
    for (const auto &v : values)
        for (unsigned i = 0; i < 4; ++i)
            file[v.offset + i] = std::uint8_t(v.value >> (8 * i));
    std::ranges::copy(joystick_settings(feel), file.begin() + joystick_at);
    return file;
}

bool update_third_joystick(std::span<std::uint8_t> settings) {
    if (settings.size() < joystick_at + joystick_size)
        return false;
    const auto part = settings.subspan(joystick_at, joystick_size);
    if (!std::ranges::equal(part, joystick_settings(earlier_feel)))
        return false;
    std::ranges::copy(joystick_settings(feel), part.begin());
    return true;
}

std::vector<std::pair<std::string_view, std::string>> full_burn_files() {
    // Every CD drive is searched for a path that begins with *:.
    constexpr std::string_view settings = R"([PATHS]
scene = *:\x\scenes
sound = *:\x\sound
maps = *:\x\maps
script= C:\JFFB\scripts
campaigns = C:\JFFB\campaign
interface= C:\JFFB\campaign
missions = C:\JFFB\mission

[FILES]
settings= settings.def
save=bd.sav
text=gametext.tf
interface=interfac.pl
)";
    struct Campaign {
        int number;
        std::string_view name;
        bool russian, training;
    };
    std::string campaigns;
    for (const Campaign &c : {Campaign{30, "US Training", false, true},
                              {31, "Nordic Fire", false, false},
                              {32, "Russian Training", true, true},
                              {33, "Phoenix Rising", true, false}}) {
        const auto number = std::to_string(c.number);
        campaigns += "[camp-" + number + "]\ncamp-fname = " + number +
                     ".CMP\ncamp-name = " + std::string(c.name) +
                     "\ncamp-russian = " + (c.russian ? "1" : "0") +
                     "\nveto-instant = 0\nid = " + number +
                     "\nvalid = 1\ntraining = " + (c.training ? "1" : "0") + "\n";
    }
    std::vector<std::pair<std::string_view, std::string>> files{
        {"FULLBURN.INI", std::string(settings)}, {"CAMPAIGN\\AVLCAMPS.DAT", campaigns}};
    for (auto &[name, text] : files)
        for (std::size_t at = 0; (at = text.find('\n', at)) != text.npos; at += 2)
            text.insert(at, 1, '\r');
    return files;
}

std::optional<ThirdSimulator> third_simulator(std::span<const std::uint8_t> memory) {
    struct Places {
        std::uint32_t base; // of all addresses in the program
        std::uint32_t code; // the beginning of the routine that draws the world
        std::array<std::uint8_t, 19> begins;
        std::uint32_t own, menu, rudder, looks;
    };
    static constexpr Places jetfighter3{Dpmi::heap,
                                        0x23631,
                                        {0xe8, 0xf7, 0x01, 0x04, 0x00, 0xf6, 0x05, 0x13, 0x75, 0x1b,
                                         0x00, 0xff, 0x75, 0x05, 0xe8, 0x75, 0x18, 0x05, 0x00},
                                        0x1b8160,
                                        0xb2ed0,
                                        0x1c7cf8,
                                        0x1c7c7d},
        full_burn{0,
                  0x10e0807,
                  {0xe8, 0xb2, 0x19, 0x03, 0x00, 0xf6, 0x05, 0x8b, 0xf4, 0x19, 0x01, 0xff, 0x75,
                   0x05, 0xe8, 0xfa, 0x3d, 0x09, 0x00},
                  0x133ad30,
                  0x131d043,
                  0x13518fa,
                  0x135186d};
    constexpr std::size_t end = 0x1400000;
    if (memory.size() < end)
        return {};
    for (const Places *p : {&jetfighter3, &full_burn}) {
        const auto program = memory.subspan(p->base);
        if (!std::ranges::equal(program.subspan(p->code, p->begins.size()), p->begins))
            continue;
        std::uint32_t own = 0; // aircraft, by its address in the program
        std::memcpy(&own, &program[p->own], sizeof own);
        constexpr std::uint32_t throttle = 0x3fd;
        ThirdSimulator result;
        result.full_burn = p == &full_burn;
        result.menu = program[p->menu] != 0;
        result.rudder = program[p->rudder] != 0;
        result.throttle = own < end - p->base - throttle ? program[own + throttle] : 0;
        result.looks = program[p->looks] == 0;
        return result;
    }
    return {};
}

} // namespace jf2
