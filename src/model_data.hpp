// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "simulator.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace jf2 {

class Drive;

// A copy of the simulator's data segment. Every offset in a model is an
// offset into this segment. Reads past the end wrap, as on the 8086.
class Segment {
  public:
    std::uint8_t u8(unsigned offset) const { return data_[offset & 0xffff]; }
    std::uint16_t u16(unsigned offset) const {
        return std::uint16_t(u8(offset) | u8(offset + 1) << 8);
    }
    std::int16_t s16(unsigned offset) const { return std::int16_t(u16(offset)); }
    void put16(unsigned offset, std::uint16_t value) {
        data_[offset & 0xffff] = std::uint8_t(value);
        data_[(offset + 1) & 0xffff] = std::uint8_t(value >> 8);
    }
    std::uint8_t *data() { return data_.data(); }
    const std::uint8_t *data() const { return data_.data(); }

  private:
    std::array<std::uint8_t, 65536> data_{};
};

// One level of detail: the vertices and the draw stream to use while the
// scaled distance is below the threshold.
struct Lod {
    int threshold = 0; // 0: no limit, the last level
    std::uint16_t header = 0, stream = 0;
};

struct Model {
    std::string name;
    std::uint8_t segment = 0;      // index into GameModels::segments
    bool flat = false;             // ground object: x and z only
    Game game = Game::jetfighter2; // whose operations its draw stream uses
    std::uint16_t base = 0;        // offsets in the draw stream count from here
    std::uint16_t file_base = 0;   // "long" references count from here
    std::uint16_t list = 0;        // the levels of detail
    std::vector<Lod> lods;
};

// A static object on a map tile, in world units from the tile's corner.
struct Placement {
    enum Map : std::uint8_t { far_a, far_b, near } map = near;
    bool built_in = false; // type is one of VDATA's rather than the tile's
    std::uint8_t type = 0;
    int model = -1; // index into GameModels::models, -1: nothing to draw
    double x = 0, z = 0;
};

struct Tile {
    std::string name;
    std::vector<Placement> objects;
    static constexpr double size = 8 * 65536;
};

// Everything the game directory holds in the way of 3D objects.
struct GameModels {
    std::vector<Segment> segments;
    std::vector<Model> models;
    std::vector<Tile> tiles;
    std::array<std::array<std::uint8_t, 3>, 256> palette{}; // 8 bits per gun
    // 145C:8B7C: patterns of 16 windows a word, then one word for each of 16
    // steps of darkness. In the form the game brings them into at its start.
    std::vector<std::uint8_t> window_lights;

    int find(std::string_view name) const; // -1 if there is none
};

// Runs VDATA.EXE until it has unpacked itself and takes the data segment
// from memory, then adds the aircraft and map tile files.
GameModels load_models(Drive &drive);

// The parts of the above that work on bytes alone.
std::vector<Lod> read_lods(const Segment &segment, std::uint16_t base, std::uint16_t list,
                           bool flat);
void place_aircraft(Segment &segment, const std::vector<std::uint8_t> &file);
void place_tile(Segment &segment, const std::vector<std::uint8_t> &file);
// The maps give the model of each type of the tile and of VDATA.
Tile read_tile(const Segment &segment, std::string name, const std::map<int, int> &own,
               const std::map<int, int> &built_in);
inline constexpr std::size_t window_patterns_size = 0x100, window_lights_size = 0x120;
void turn_window_patterns(std::vector<std::uint8_t> &lights); // rows to columns
std::array<std::array<std::uint8_t, 3>, 256> expand_palette(const std::uint8_t *six_bit);

} // namespace jf2
