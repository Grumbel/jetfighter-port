// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "world_state.hpp"
#include <initializer_list>
#include <span>

// The city's buildings share three models. The game keeps a few measures and
// colors for each building and writes them into the model right before it
// draws it. These are the routines 145C:8354, 81DF and 804C as tables: which
// measure goes where, how often and with what added.

namespace jf2 {
namespace {

struct Fill {
    std::uint8_t measure; // offset in the building's record
    std::int8_t factor;
    std::int8_t extra;
    std::initializer_list<std::uint16_t> places;
};

void fill(Segment &s, unsigned building, unsigned at, std::initializer_list<Fill> table,
          unsigned shift = 0) {
    for (const Fill &f : table) {
        const int value = (s.s16(building + f.measure) >> shift) * f.factor + f.extra;
        for (const unsigned place : f.places)
            s.put16(at + place, std::uint16_t(value));
    }
}

void tower(Segment &s, unsigned building, unsigned header) {
    // Whether it is tall, 5280 and up; the drawing of shadows asks.
    const unsigned flags = s.u16(building + 0x10) & ~4u;
    s.put16(building + 0x10, std::uint16_t(flags | (s.s16(building) >= 0x14a0 ? 4 : 0)));
    fill(s, building, header + 10,
         {{0x00, 1, 0, {0x02, 0x1a, 0x20, 0x2c}},
          {0x02, 1, 0, {0x00, 0x06, 0x12, 0x1e}},
          {0x02, -1, 0, {0x0c, 0x18, 0x24, 0x2a}},
          {0x04, 1, 0, {0x16, 0x22, 0x28, 0x2e}},
          {0x04, -1, 0, {0x04, 0x0a, 0x10, 0x1c}}});
    fill(s, building, 0,
         {{0x06, 1, 0, {0x6244, 0x636e, 0x642e, 0x6494, 0x6496}},
          {0x08, 1, 0, {0x627a, 0x639e, 0x644a}},
          {0x0a, 1, 0, {0x62b0, 0x63ce, 0x6466}},
          {0x0c, 1, 0, {0x62e6, 0x63fe, 0x6482}},
          {0x0e, 1, 0, {0x6322, 0x6348}},
          {0x24, 1, 0, {0x625c, 0x6292, 0x62c8, 0x62fe, 0x6386, 0x63b6, 0x63e6, 0x6416}}});
}

// The corners of windows, for the nearest and the second level.
void tower_windows_near(Segment &s, unsigned building, unsigned header) {
    fill(s, building, header + 10,
         {{0x12, 1, 0, {0x32, 0x44, 0x50, 0x62, 0x6e, 0x80, 0x8c, 0x9e}},
          {0x14, 1, 0, {0x38, 0x3e, 0x56, 0x5c, 0x74, 0x7a, 0x92, 0x98}},
          {0x16, 1, 0, {0x4a, 0x68, 0x86, 0xa4}},
          {0x02, 1, 0, {0x8a, 0x90, 0x96, 0x9c, 0xa2}},
          {0x02, -1, 0, {0x4e, 0x54, 0x5a, 0x60, 0x66}},
          {0x04, 1, 0, {0x70, 0x76, 0x7c, 0x82, 0x88}},
          {0x04, -1, 0, {0x34, 0x3a, 0x40, 0x46, 0x4c}},
          {0x18, 1, 0, {0x30, 0x36, 0x48}},
          {0x18, -1, 0, {0x6c, 0x72, 0x84}},
          {0x1a, 1, 0, {0x3c}},
          {0x1a, -1, 0, {0x78}},
          {0x1c, 1, 0, {0x42}},
          {0x1c, -1, 0, {0x7e}},
          {0x1e, 1, 0, {0x52, 0x58, 0x6a}},
          {0x1e, -1, 0, {0x8e, 0x94, 0xa6}},
          {0x20, 1, 0, {0x5e}},
          {0x20, -1, 0, {0x9a}},
          {0x22, 1, 0, {0x64}},
          {0x22, -1, 0, {0xa0}}});
}
void tower_windows_far(Segment &s, unsigned building, unsigned header) {
    fill(s, building, header + 10,
         {{0x12, 1, 0, {0x32, 0x38, 0x44, 0x4a, 0x56, 0x5c, 0x68, 0x6e}},
          {0x16, 1, 0, {0x3e, 0x50, 0x62, 0x74}},
          {0x02, 1, 0, {0x66, 0x6c, 0x72}},
          {0x02, -1, 0, {0x42, 0x48, 0x4e}},
          {0x04, 1, 0, {0x58, 0x5e, 0x64}},
          {0x04, -1, 0, {0x34, 0x3a, 0x40}},
          {0x18, 1, 0, {0x30, 0x3c}},
          {0x18, -1, 0, {0x54, 0x60}},
          {0x1c, 1, 0, {0x36}},
          {0x1c, -1, 0, {0x5a}},
          {0x1e, 1, 0, {0x46, 0x52}},
          {0x1e, -1, 0, {0x6a, 0x76}},
          {0x22, 1, 0, {0x4c}},
          {0x22, -1, 0, {0x70}}});
}
// The dividing planes around a building, in units instead of vertex steps.
void tower_planes(Segment &s, unsigned building, unsigned at, unsigned shift) {
    if (s.u16(at + 0x18) != 5)
        return;
    fill(s, building, at,
         {{0x00, 1, 0, {0x4c}},
          {0x00, 1, 0x60, {0x00, 0x0a}},
          {0x02, 1, 0, {0x1a, 0x3e, 0x4a}},
          {0x02, -1, 0, {0x26, 0x32}},
          {0x02, -1, -0x60, {0x02, 0x0c}},
          {0x02, 1, 0x60, {0x04, 0x0e}},
          {0x04, 1, 0, {0x36, 0x42}},
          {0x04, -1, 0, {0x1e, 0x2a, 0x4e}},
          {0x04, -1, -0x60, {0x06, 0x10}},
          {0x04, 1, 0x60, {0x08, 0x12}}},
         shift);
}

void house(Segment &s, unsigned building, unsigned header) {
    fill(s, building, header + 10,
         {{0x00, 1, 0, {0x02, 0x26, 0x2c, 0x32, 0x38, 0x44}},
          {0x02, 1, 0, {0x24, 0x30}},
          {0x02, -1, 0, {0x2a, 0x36}},
          {0x02, 2, 0, {0x00}},
          {0x02, -2, 0, {0x42}},
          {0x06, 1, 0, {0x0c, 0x18}},
          {0x06, -1, 0, {0x12, 0x1e}},
          {0x06, 2, 0, {0x06}},
          {0x04, 1, 0, {0x34, 0x3a}},
          {0x04, -1, 0, {0x28, 0x2e}},
          {0x08, 1, 0, {0x1c, 0x22}},
          {0x08, -1, 0, {0x10, 0x16}}});
    fill(s, building, 0,
         {{0x0a, 1, 0, {0x65dc, 0x665c, 0x6698, 0x669a}},
          {0x0c, 1, 0, {0x65ea, 0x666a}},
          {0x0e, 1, 0, {0x65fa}},
          {0x10, 1, 0, {0x660a, 0x6678}},
          {0x12, 1, 0, {0x6618, 0x6686}},
          {0x14, 1, 0, {0x6628}},
          {0x16, 1, 0, {0x663c, 0x6694}}});
}
void house_planes(Segment &s, unsigned building, unsigned at, unsigned shift) {
    if (s.s16(at + 0x18) < 3 || s.s16(at + 0x18) >= 8)
        return;
    fill(s, building, at,
         {{0x00, 1, 0, {0x64}},
          {0x00, 1, 0x30, {0x00, 0x0a}},
          {0x06, 1, 0, {0x1a, 0x4a}},
          {0x06, 2, 0, {0x56}},
          {0x06, -1, 0, {0x26, 0x3e}},
          {0x06, -2, 0, {0x32}},
          {0x06, -2, -0x30, {0x02, 0x0c}},
          {0x06, 2, 0x30, {0x04, 0x0e}},
          {0x08, 1, 0, {0x42, 0x4e}},
          {0x08, -1, 0, {0x1e, 0x2a}},
          {0x08, -2, -0x30, {0x06, 0x10}},
          {0x08, 2, 0x30, {0x08, 0x12}},
          {0x02, 1, 0, {0x62}},
          {0x04, -1, 0, {0x66}}},
         shift);
}

void block(Segment &s, unsigned building, unsigned header) {
    // One of these has no walls of its own, only colors.
    const bool plain = s.u16(building) == 0;
    s.put16(0x67bc, std::uint16_t((s.u16(0x67bc) & 0x7fff) | (plain ? 0x8000 : 0)));
    s.put16(0x6870, std::uint16_t((s.u16(0x6870) & 0xbfff) | (plain ? 0x4000 : 0)));
    if (!plain)
        fill(s, building, header + 10,
             {{0x06, 1, 0, {0x02}},
              {0x06, 2, 0, {0x7a}},
              {0x08, 1, 0, {0x1a}},
              {0x08, 4, 0, {0x80}},
              {0x0a, 1, 0, {0x20}},
              {0x0a, 2, 0, {0x8c}},
              {0x0c, 1, 0, {0x2c}},
              {0x0c, 3, 0, {0x86}},
              {0x02, 1, 0, {0x00, 0x06, 0x12, 0x1e, 0x78, 0x8a}},
              {0x02, -1, 0, {0x0c, 0x18, 0x24, 0x2a, 0x7e, 0x84}},
              {0x04, 1, 0, {0x16, 0x22, 0x28, 0x2e, 0x88, 0x8e}},
              {0x04, -1, 0, {0x04, 0x0a, 0x10, 0x1c, 0x7c, 0x82}}});
    fill(s, building, header + 10,
         {{0x0e, 1, 0, {0x30}},
          {0x10, 1, 0, {0x34, 0x48, 0x4c}},
          {0x12, 1, 0, {0x36}},
          {0x14, 1, 0, {0x3a}},
          {0x16, 1, 0, {0x40}},
          {0x18, 1, 0, {0x42}},
          {0x1a, 1, 0, {0x46}}});
}
void block_planes(Segment &s, unsigned building, unsigned at, unsigned shift) {
    if (s.u16(at + 0x18) != 6)
        return;
    fill(s, building, at,
         {{0x0a, 1, 0x30, {0x00, 0x0a}},
          {0x06, 1, 0, {0x4c}},
          {0x08, 1, 0, {0x58}},
          {0x02, 1, 0, {0x1a, 0x3e, 0x4a}},
          {0x02, -1, 0, {0x26, 0x32, 0x56}},
          {0x04, 1, 0, {0x36, 0x42}},
          {0x04, -1, 0, {0x1e, 0x2a, 0x4e, 0x5a}}},
         shift);
    fill(s, building, at,
         {{0x1c, 1, 0, {0x50}},
          {0x1e, 1, 0, {0x52}},
          {0x20, 1, 0, {0x54}},
          {0x22, 1, 0, {0x5c}},
          {0x24, 1, 0, {0x5e}},
          {0x26, 1, 0, {0x60}}});
}

} // namespace

void shape_building(Segment &s, unsigned kind, unsigned building, unsigned base, unsigned header) {
    const unsigned planes = s.u16(header) + base, shift = s.u8(header + 6) & 15;
    const bool windows = s.u16(building + 0x10) & 2;
    if (kind == 1) {
        if (header == 0x6020) {
            tower(s, building, header);
            if (windows)
                tower_windows_near(s, building, header);
            tower_planes(s, building, planes, shift);
        } else if (header == 0x60d2) {
            tower(s, building, header);
            if (windows)
                tower_windows_far(s, building, header);
        } else if (header == 0x6154) {
            s.put16(header + 10 + 8, s.u16(building));
            s.put16(0x64ae, s.u16(building + 6));
        }
    } else if (kind == 2) {
        if (header == 0x66a6) {
            house(s, building, header);
            house_planes(s, building, planes, shift);
        } else if (header == 0x6722) {
            s.put16(header + 10 + 8, s.u16(building));
            s.put16(0x66a4, s.u16(building + 10));
        }
    } else if (kind == 3 && header == 0x6898) {
        block(s, building, header);
        block_planes(s, building, planes, shift);
    }
}

} // namespace jf2
