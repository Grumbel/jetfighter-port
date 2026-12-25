// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "model_data.hpp"
#include "model_draw.hpp"
#include "simulator.hpp"
#include <array>
#include <cstdint>
#include <vector>

namespace jf2 {

// What stands and moves around the eye, read from the memory of the running
// simulator: the map, the objects on it, aircraft and wrecks. Unlike
// the game's own lists it holds what lies in any direction, not only what the
// original's view of 75 degrees can show. docs/model_format.md, "The world in
// memory", describes the tables.
class WorldState {
  public:
    // memory is all conventional memory, variables the address of the segment
    // Simulator::vars.
    WorldState(std::vector<std::uint8_t> memory, std::uint32_t variables,
               const Simulator &simulator);

    // Positions are relative to the eye, with the axes of the world.
    struct Polygon {
        std::vector<Vec3> vertices;
        std::uint8_t color = 0;
        bool covered = false; // replaced by nearer, finer tiles; not to be drawn
    };
    // In drawing order.
    std::vector<Polygon> terrain() const;

    struct Object {
        // Two types can share a model, but not number and place.
        enum Kind : std::uint8_t { fixed, aircraft, small } kind = fixed;
        unsigned number = 0; // the type, or the slot of a moving object
        unsigned entry = 0;  // in the data segment: routine and model
        unsigned group = 0;  // of the type table, 0..4
        bool ground = false; // from the maps of large areas
        Vec3 position;       // of the origin
        double distance = 0; // to the origin
        std::uint64_t rank = 0;
    };
    // Both back to front.
    std::vector<Object> ground_objects() const { return objects(true); }
    std::vector<Object> solid_objects() const { return objects(false); }

    // What the routine of an object decides before anything is drawn.
    struct Drawing {
        bool flat = false;
        std::uint16_t base = 0, file_base = 0, header = 0, stream = 0;
        double detail_distance = 0;
        unsigned record = 0; // in the variables, of an aircraft
        bool from_seat = false;
        Vec3 seat;
        unsigned gear_bits = 0; // to add to the record's
        unsigned place_x = 0, place_z = 0;
    };
    // False if there is nothing to draw. City buildings share their models,
    // which this changes in segment(): draw one before preparing the next.
    bool prepare(const Object &object, Drawing &drawing);
    const Segment &segment() const { return segment_; }

    double height() const { return height_; }

    // The player's aircraft around the seat even while the pilot looks ahead,
    // when the original leaves it out.
    bool aircraft_around_seat = false;

  private:
    std::uint32_t address(int segment, unsigned offset) const;
    std::uint8_t u8(int segment, unsigned offset) const;
    std::uint16_t u16(int segment, unsigned offset) const;
    std::int16_t s16(int segment, unsigned offset) const;
    std::uint32_t u32(int segment, unsigned offset) const;

    void tile(bool near, int column, int row, unsigned index,
              const std::vector<std::uint16_t> &covered, bool skip_covered,
              std::vector<Polygon> &out) const;
    std::vector<Object> objects(bool ground) const;
    void placed_objects(unsigned map, bool ground, std::vector<Object> &out) const;
    void moving_objects(std::vector<Object> &out) const;
    Object object_at(double x, double z, double y, double cell) const;
    bool own_aircraft(Drawing &drawing, unsigned &list, unsigned other_list) const;

    const Simulator &sim_;
    const int vars, view, data, map; // its segments
    std::vector<std::uint8_t> memory_;
    std::uint32_t variables_;
    Segment segment_;
    std::array<int, 2> cell_{};    // of 16384 units, that the eye is in
    double eye_x_ = 0, eye_z_ = 0; // in units from the corner of the map
    double height_ = 0;
    double zoom_ = 1; // below 1 when zoomed in
    bool raw_distance_ = false;
};

// Fill in the shape of one city building. kind is 1 to 3, building the place
// of its measures and header that of the vertices about to be used.
void shape_building(Segment &segment, unsigned kind, unsigned building, unsigned base,
                    unsigned header);

} // namespace jf2
