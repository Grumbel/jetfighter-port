// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model_data.hpp"
#include "drive.hpp"
#include "machine.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>

// Addresses are those of v1.05wp, docs/model_format.md.

namespace jf2 {
namespace {

constexpr std::size_t file_header = 512;
constexpr unsigned slot_0 = 0x1770, slot_0_end = 0x2aa2; // aircraft being drawn
constexpr unsigned template_table = 0x1702;              // of the built-in objects
constexpr unsigned scenario_types = 0x15be, scenario_type_count = 82;
constexpr unsigned kind_table = 0x1576;
constexpr unsigned tile_base = 0x7d32;
constexpr unsigned palette_offset = 0x22d6c;                        // from the start of the image
constexpr unsigned window_lights = (0x5538 - 0x145c) * 16 - 0x8b7c; // before the data segment

struct Entry {
    unsigned routine = 0;
    std::uint16_t base = 0, lods = 0, nearest = 0;
};

// Type tables hold {routine, base}. Bit 15 of the routine makes it an offset
// to a template {routine, base, list, second list, extra} instead.
Entry read_entry(const Segment &s, unsigned at, unsigned templates) {
    Entry entry;
    const unsigned routine = s.u16(at);
    if (routine & 0x8000) {
        const unsigned t = templates + (routine & 0x7fff);
        entry = {s.u16(t), s.u16(t + 2), s.u16(t + 4), s.u16(t + 6)};
    } else
        entry = {routine, s.u16(at + 2), s.u16(at + 2), 0};
    return entry;
}

bool flat_routine(unsigned routine) { return routine == 0x0c || routine == 0x0f; }

int add_model(GameModels &game, std::size_t segment, std::string name, const Entry &entry,
              std::uint16_t file_base) {
    if (!entry.base)
        return -1;
    Model model;
    model.name = std::move(name);
    model.segment = std::uint8_t(segment);
    model.flat = flat_routine(entry.routine);
    model.base = entry.base;
    model.file_base = file_base;
    model.list = entry.lods;
    model.lods = read_lods(game.segments[segment], entry.base, entry.lods, model.flat);
    if (model.lods.empty())
        return -1;
    game.models.push_back(std::move(model));
    return int(game.models.size()) - 1;
}

} // namespace

int GameModels::find(std::string_view name) const {
    const auto same = [&](const Model &model) {
        return std::ranges::equal(model.name, name, [](unsigned char a, unsigned char b) {
            return std::toupper(a) == std::toupper(b);
        });
    };
    const auto it = std::ranges::find_if(models, same);
    return it == models.end() ? -1 : int(it - models.begin());
}

std::vector<Lod> read_lods(const Segment &s, std::uint16_t base, std::uint16_t list, bool flat) {
    std::vector<Lod> lods;
    unsigned at = list;
    // A list has at most five levels; the limit only stops damaged data.
    while (lods.size() < 16) {
        const unsigned word = s.u16(at);
        at += 2;
        if (word == 0xffff)
            break;
        Lod lod;
        const bool last = word & 0x8000;
        if (flat) {
            // threshold, next, header, stream; last level: mark, header, stream
            const unsigned next = last ? 0xffff : s.u16(at);
            if (!last) {
                lod.threshold = int(word);
                at += 2;
            }
            lod.header = std::uint16_t(base + s.u16(at));
            lod.stream = std::uint16_t(at + 2);
            lods.push_back(lod);
            if (next == 0 || next == 0xffff)
                break;
            at = base + next;
            continue;
        }
        unsigned descriptor = word, next = 0xffff;
        if (!last) {
            lod.threshold = int(word & 0x3fff);
            if (word & 0x4000) { // the next level follows two words on
                next = at + 4;
            } else {
                next = s.u16(at) == 0xffff ? 0xffff : base + s.u16(at);
                at += 2;
            }
            descriptor = s.u16(at);
            at += 2;
        }
        if (descriptor != 0xffff) {
            lod.header = std::uint16_t(base + (descriptor & 0x1fff));
            lod.stream = std::uint16_t(at);
            lods.push_back(lod);
        }
        if (next == 0xffff)
            break;
        at = next;
    }
    return lods;
}

void place_aircraft(Segment &segment, const std::vector<std::uint8_t> &file) {
    if (file.size() <= file_header || file.size() - file_header > slot_0_end - slot_0 + 256)
        throw std::runtime_error("not an aircraft file");
    std::copy(file.begin() + file_header, file.end(), segment.data() + slot_0);
}

void place_tile(Segment &s, const std::vector<std::uint8_t> &file) {
    if (file.size() <= file_header + 0x16 || file.size() - file_header > 0x10000 - tile_base)
        throw std::runtime_error("not a map tile file");
    std::copy(file.begin() + file_header, file.end(), s.data() + tile_base);
    const auto relocate = [&](unsigned at) { s.put16(at, std::uint16_t(s.u16(at) + tile_base)); };
    for (unsigned at : {0x08, 0x0c, 0x10, 0x12, 0x14})
        relocate(tile_base + at);
    const unsigned types = s.u16(tile_base + 0x08), type_count = s.u16(tile_base + 0x0a);
    const unsigned templates = s.u16(tile_base + 0x0c), count = s.u16(tile_base + 0x0e);
    if (type_count > 128 || count > 128)
        throw std::runtime_error("not a map tile file");
    for (unsigned i = 1; i < type_count; ++i)
        relocate(types + 4 * i + 2);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned t = templates + 10 * i;
        for (unsigned at : {2, 4, 6})
            relocate(t + at);
        if (s.u16(t + 8))
            relocate(t + 8);
    }
}

Tile read_tile(const Segment &s, std::string name, const std::map<int, int> &own,
               const std::map<int, int> &built_in) {
    Tile tile;
    tile.name = std::move(name);
    const unsigned maps = s.u16(tile_base + 0x10);
    // Three maps behind each other, each a table of row offsets followed
    // (somewhere) by its rows and cell lists, all relative to that table.
    struct Layout {
        Placement::Map map;
        unsigned table, rows;
        double cell, unit;
    };
    for (const Layout &l :
         {Layout{Placement::far_a, 0x00, 8, 65536, 4}, Layout{Placement::far_b, 0x40, 8, 65536, 4},
          Layout{Placement::near, 0x80, 32, 16384, 1}}) {
        const unsigned table = maps + l.table;
        for (unsigned row = 0; row < l.rows; ++row) {
            const unsigned at = table + s.u16(table + 2 * row);
            const int bytes = s.s16(at); // twice the number of cells
            if (bytes <= 0)
                continue;
            if (bytes > 64)
                throw std::runtime_error("bad row in map tile " + tile.name);
            for (unsigned i = 0; i < unsigned(bytes) / 2; ++i) {
                const unsigned column = s.u16(at + 2 + 2 * i);
                unsigned cell = table + s.u16(at + 2 + unsigned(bytes) + 2 * i);
                for (unsigned n = 0; s.u8(cell) != 0xff; ++n) {
                    if (n == 256 || column >= l.rows)
                        throw std::runtime_error("bad cell in map tile " + tile.name);
                    const unsigned sub = s.u8(cell) & 15, type = s.u8(cell + 1);
                    // Bit 7 would mean a packed position; no file uses it.
                    if (type & 0x80)
                        throw std::runtime_error("packed object in " + tile.name);
                    Placement p;
                    p.map = l.map;
                    p.type = std::uint8_t(type);
                    p.built_in = s.u8(cell) & 0x40;
                    const auto &models = p.built_in ? built_in : own;
                    const auto it = models.find(int(type));
                    p.model = it == models.end() ? -1 : it->second;
                    p.x = column * l.cell + (3 - (sub & 3)) * l.cell / 4 + s.s16(cell + 2) * l.unit;
                    p.z = row * l.cell + (3 - (sub >> 2)) * l.cell / 4 + s.s16(cell + 4) * l.unit;
                    tile.objects.push_back(p);
                    cell += 6;
                }
            }
        }
    }
    return tile;
}

std::array<std::array<std::uint8_t, 3>, 256> expand_palette(const std::uint8_t *six_bit) {
    std::array<std::array<std::uint8_t, 3>, 256> gun{};
    std::memcpy(gun.data(), six_bit, 768);
    // From 70 on, each row of 16 holds three colors of five shades and one
    // single color. The table only has the first shade; the game mixes the
    // others towards the haze, which is gray 27 of 63 in clear daylight.
    constexpr int haze = 27;
    for (unsigned row = 0x70; row <= 0xc0; row += 16)
        for (unsigned first = row; first < row + 15; first += 5)
            for (unsigned shade = 1; shade < 5; ++shade)
                for (unsigned c = 0; c < 3; ++c)
                    gun[first + shade][c] =
                        std::uint8_t((gun[first][c] * int(5 - shade) + haze * int(shade)) / 5);
    for (auto &color : gun)
        for (auto &c : color)
            c = std::uint8_t((c & 63) << 2 | (c & 63) >> 4);
    return gun;
}

// 145C:8ACC does this once: blocks of 16 words are transposed as bits.
void turn_window_patterns(std::vector<std::uint8_t> &lights) {
    for (std::size_t block = 0; block + 32 <= std::min(lights.size(), window_patterns_size);
         block += 32) {
        std::array<std::uint8_t, 32> turned{};
        const auto place = [](unsigned word, unsigned bit) { // bit 0 is the highest
            return std::pair{word * 2 + (bit < 8 ? 1 : 0), 0x80 >> (bit & 7)};
        };
        for (unsigned row = 0; row < 16; ++row)
            for (unsigned column = 0; column < 16; ++column) {
                const auto [from, from_bit] = place(column, row);
                const auto [to, to_bit] = place(row, column);
                if (lights[block + from] & from_bit)
                    turned[to] = std::uint8_t(turned[to] | to_bit);
            }
        std::ranges::copy(turned, lights.begin() + std::ptrdiff_t(block));
    }
}

GameModels load_models(Drive &drive) {
    GameModels game;
    // VDATA.EXE unpacks VDATA.DAT and itself in memory. Started without the
    // game's launcher it then gives up, after half a second of its time.
    Machine machine(drive, {});
    machine.start("VDATA.EXE", " 8 8");
    constexpr std::size_t memory_size = 0xa0000;
    std::vector<std::uint8_t> memory;
    std::size_t image = 0;
    // The template table and the type table's use of it identify the segment.
    static constexpr std::uint8_t templates[] = {0x12, 0x00, 0x86, 0x17, 0x86, 0x17, 0x7e, 0x17};
    for (std::uint64_t ms = 340; ms <= 480 && !image && !machine.exited(); ms += 20) {
        machine.run_until(ms * 1000);
        memory = machine.read(0, memory_size);
        for (std::size_t at = template_table; at + 0x10000 <= memory.size(); at += 1) {
            if ((at - template_table) & 15)
                continue;
            const std::uint8_t *s = memory.data() + at - template_table;
            // The color map is filled in last.
            if (!std::memcmp(memory.data() + at, templates, sizeof templates) && s[0x12c3] == 1 &&
                s[0x13c1] == 0xff) {
                image = at - template_table;
                break;
            }
        }
    }
    if (!image || image + 0x10000 > memory.size())
        throw std::runtime_error("VDATA.EXE did not unpack as v1.05wp does");
    Segment common;
    std::copy_n(memory.data() + image, 0x10000, common.data());
    if (palette_offset + 768 > memory.size())
        throw std::runtime_error("no palette");
    game.palette = expand_palette(memory.data() + palette_offset);
    if (image < window_lights)
        throw std::runtime_error("no code before the data");
    const auto lights = memory.begin() + std::ptrdiff_t(image - window_lights);
    game.window_lights.assign(lights, lights + window_lights_size);
    turn_window_patterns(game.window_lights);
    game.segments.push_back(common);

    std::map<std::uint16_t, int> seen;
    std::map<int, int> built_in_types;
    char name[32];
    const auto built_in = [&](unsigned at) {
        const Entry entry = read_entry(common, at, template_table);
        // The two aircraft slots are filled from files.
        if (entry.base < 0x391e)
            return -1;
        const auto [it, added] = seen.try_emplace(entry.base, -1);
        if (added) {
            std::snprintf(name, sizeof name, "VDATA-%04X", entry.base);
            it->second = add_model(game, 0, name, entry, 0);
        }
        return it->second;
    };
    for (unsigned at = kind_table; at < scenario_types; at += 4)
        built_in(at);
    for (unsigned i = 16; i < scenario_type_count; ++i)
        built_in_types[int(i)] = built_in(scenario_types + 4 * i);

    for (const DirEntry &file : drive.list("O*.DAT")) {
        game.segments.push_back(common);
        place_aircraft(game.segments.back(), drive.load(file.name));
        const std::string stem = file.name.substr(0, file.name.find('.'));
        add_model(game, game.segments.size() - 1, stem,
                  read_entry(common, scenario_types + 81 * 4, template_table), 0);
    }
    for (const DirEntry &file : drive.list("OR*.EXE")) {
        game.segments.push_back(common);
        const std::size_t index = game.segments.size() - 1;
        place_tile(game.segments[index], drive.load(file.name));
        const Segment &s = game.segments[index];
        const std::string stem = file.name.substr(0, file.name.find('.'));
        const unsigned types = s.u16(tile_base + 0x08), templates_at = s.u16(tile_base + 0x0c);
        std::map<int, int> by_type;
        std::map<std::uint16_t, int> by_list;
        for (unsigned i = 1; i < s.u16(tile_base + 0x0a); ++i) {
            const Entry entry = read_entry(s, types + 4 * i, templates_at);
            if (entry.base == tile_base)
                continue; // an unused type
            const auto known = by_list.find(entry.lods);
            int model;
            if (known != by_list.end())
                model = known->second;
            else {
                model = add_model(game, index, stem + "-" + std::to_string(i), entry, tile_base);
                by_list[entry.lods] = model;
            }
            if (model >= 0)
                by_type[int(i)] = model;
        }
        game.tiles.push_back(read_tile(s, stem, by_type, built_in_types));
    }
    return game;
}

} // namespace jf2
