// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cpu.h"
#include "drive.hpp"
#include "machine.hpp"
#include "model_data.hpp"
#include "model_draw.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <stdexcept>

// Without arguments: the decoder on small models written here. With a game
// directory: every model from many sides, by the native decoder and by the
// original code on the CPU of the port, which must draw the same.

namespace {

using namespace jf2;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition))                                                                          \
            throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) +      \
                                     ": " #condition);                                             \
    } while (false)

struct Writer {
    Segment segment;
    unsigned at = 0x1000;
    Writer &words(std::initializer_list<int> values) {
        for (const int v : values) {
            segment.put16(at, std::uint16_t(v));
            at += 2;
        }
        return *this;
    }
};

void test_levels() {
    Writer w;
    // Two levels linked by offsets, then one that follows directly.
    w.words({100, 0x20, 0x4300, 0x8000});
    w.at = 0x1020;
    w.words({0x4000 | 200, 0x4310, 0xa400, 0x8320, 0xffff});
    const auto lods = read_lods(w.segment, 0x1000, 0x1000, false);
    CHECK(lods.size() == 3);
    CHECK(lods[0].threshold == 100 && lods[0].header == 0x1300 && lods[0].stream == 0x1006);
    CHECK(lods[1].threshold == 200 && lods[1].header == 0x1310 && lods[1].stream == 0x1024);
    CHECK(lods[2].threshold == 0 && lods[2].header == 0x1320 && lods[2].stream == 0x1028);
    Model model;
    model.lods = lods;
    CHECK(select_lod(model, 50) == 0 && select_lod(model, 100) == 1 && select_lod(model, 1e6) == 2);
    model.lods.pop_back();
    CHECK(select_lod(model, 200) == -1);
}

// A pyramid's side and a line, both in one list, seen from two sides.
void test_facing() {
    Writer w;
    w.words({0x8100, 0xa200}); // the only level: header 100, list 200
    w.at = 0x1100;
    w.words({0, 0, 0, 0x0001, 3}); // vertices are halved
    w.words({0, 0, 0, 0, 20, 0, 20, 0, 0});
    w.at = 0x1200;
    w.words({0x8006, 0, 6, 12 | 0x8000, 0, 0x33}); // one-sided polygon
    w.words({0xc004, 0, 6, 0x44});                 // line, end of list
    Model model;
    model.base = 0x1000;
    model.lods = read_lods(w.segment, 0x1000, 0x1000, false);
    ModelView view;
    DrawList list;
    view.eye = {5, 5, -100};
    CHECK(decode_model(w.segment, model, view, 0, {1000, 0, 0}, list).problems.empty());
    const std::size_t front = list.primitives.size();
    if (front) {
        CHECK(front == 2);
        CHECK(list.primitives[0].kind == Primitive::polygon && list.primitives[0].color == 0x33);
        CHECK(list.vertices[1].y == 10 && list.vertices[1].x == 1000);
        CHECK(list.primitives[1].kind == Primitive::line && list.primitives[1].color == 0x44);
    }
    list.clear();
    view.eye.z = 100;
    decode_model(w.segment, model, view, 0, {}, list);
    // Turned away, the polygon also hides the line behind it.
    CHECK(front + list.primitives.size() == 2);
}

void test_damaged_data() {
    // Whatever the bytes, the decoder ends and stays inside the segment.
    std::uint32_t random = 1;
    for (int round = 0; round < 300; ++round) {
        Segment segment;
        for (unsigned i = 0; i < 0x10000; ++i) {
            random = random * 1664525 + 1013904223;
            segment.data()[i] = std::uint8_t(random >> 24);
        }
        Model model;
        model.flat = round & 1;
        model.base = 0x4000;
        model.lods = read_lods(segment, 0x4000, 0x4000, model.flat);
        for (int lod = 0; lod < int(model.lods.size()); ++lod) {
            DrawList list;
            ModelView view;
            view.eye = {10, 20, 30};
            decode_model(segment, model, view, lod, {}, list);
            for (const Primitive &p : list.primitives)
                CHECK(p.first + p.count <= list.vertices.size());
        }
    }
    std::vector<std::uint8_t> file(600);
    bool refused = false;
    try {
        Segment segment;
        place_tile(segment, file);
        place_tile(segment, std::vector<std::uint8_t>(100));
    } catch (const std::runtime_error &) {
        refused = true;
    }
    CHECK(refused);
}

void test_palette() {
    std::uint8_t six[768]{};
    six[3 * 0x80] = 63;
    six[3 * 0x7f] = 63;
    const auto colors = expand_palette(six);
    CHECK(colors[0x80][0] == 255 && colors[0x7f][0] == 255);
    CHECK(colors[0x84][0] > colors[0x84][1] && colors[0x84][0] < colors[0x83][0]);
}

// ---- the original ----------------------------------------------------------

struct Drawn {
    Primitive::Kind kind = Primitive::polygon;
    unsigned color = 0;
    std::vector<Vec3> vertices;
    bool shadow = false; // of an aircraft
};

class Original {
  public:
    explicit Original(Drive &drive) {
        Machine machine(drive, {});
        machine.start("VDATA.EXE", " 8 8");
        machine.run_until(480000);
        memory_ = machine.read(0, 0xa0000);
        static constexpr std::uint8_t templates[] = {0x12, 0x00, 0x86, 0x17,
                                                     0x86, 0x17, 0x7e, 0x17};
        const auto found =
            std::search(memory_.begin(), memory_.end(), std::begin(templates), std::end(templates));
        if (found == memory_.end())
            throw std::runtime_error("the data segment was not found");
        ds_ = unsigned(found - memory_.begin() - 0x1702) / 16;
        // Close to the ground the game leaves out what it could hardly show.
        // Make its tests for that, cmp word [9A],-1 and jne, never succeed.
        static constexpr std::uint8_t near_ground[] = {0x83, 0x3e, 0x9a, 0x00, 0xff, 0x75};
        for (auto at = memory_.begin() + cs() * 16;;) {
            at = std::search(at, memory_.begin() + ds_ * 16, std::begin(near_ground),
                             std::end(near_ground));
            if (at == memory_.begin() + ds_ * 16)
                break;
            at[4] = 0x7f;
        }
        // The game turns the patterns of lit windows at its start (8ACC).
        std::vector<std::uint8_t> lights(memory_.begin() + cs() * 16 + 0x8b7c,
                                         memory_.begin() + cs() * 16 + 0x8c9c);
        turn_window_patterns(lights);
        std::ranges::copy(lights, memory_.begin() + cs() * 16 + 0x8b7c);
        check(uc_open(UC_ARCH_X86, UC_MODE_16, &uc_));
        check(uc_mem_map_ptr(uc_, 0, ram_.size(), UC_PROT_ALL, ram_.data()));
        for (const unsigned entry : {0xad44u, 0xad45u, 0x9f8bu, 0x9f90u, 0x9f96u, 0x9f9bu, 0x9fb4u,
                                     0x9efau, 0x9e3du, 0xa09bu, 0xa1c1u, 0x2fu}) {
            uc_hook hook;
            const std::uint64_t at = cs() * 16 + entry;
            check(uc_hook_add(uc_, &hook, UC_HOOK_CODE, reinterpret_cast<void *>(&on_code), this,
                              at, at));
        }
        uc_hook hook;
        check(uc_hook_add(uc_, &hook, UC_HOOK_CODE, reinterpret_cast<void *>(&on_level), this,
                          cs() * 16 + 0x470, cs() * 16 + 0x470));
        check(uc_hook_add(uc_, &hook, UC_HOOK_INTR, reinterpret_cast<void *>(&on_interrupt), this,
                          1, 0));
    }
    ~Original() { uc_close(uc_); }
    Original(const Original &) = delete;
    Original &operator=(const Original &) = delete;

    // Draws one level of a model for an eye at whole units.
    std::vector<Drawn> draw(const Segment &segment, const Model &model, std::uint16_t list,
                            const Vec3 &eye, unsigned descriptor, unsigned header_shift,
                            const Vec3 &shadow, int altitude, const ModelView &view) {
        drawn_.clear();
        failure_.clear();
        flat_ = model.flat;
        check(uc_mem_write(uc_, 0, memory_.data(), memory_.size()));
        check(uc_mem_write(uc_, ds_ * 16, segment.data(), 0x10000));
        // Look along the axis the model lies on, so that rotating is exact.
        const Vec3 to = eye * -1;
        const double ax = std::abs(to.x), ay = std::abs(to.y), az = std::abs(to.z);
        if (az >= ax && az >= ay)
            axes_ = {Vec3{}, {0, 1, 0}, {0, 0, to.z < 0 ? -1.0 : 1.0}};
        else if (ax >= ay)
            axes_ = {Vec3{}, {0, 1, 0}, {to.x < 0 ? -1.0 : 1.0, 0, 0}};
        else
            axes_ = {Vec3{}, {0, 0, 1}, {0, to.y < 0 ? -1.0 : 1.0, 0}};
        axes_[0] = cross(axes_[1], axes_[2]);
        eye_ = eye;
        for (unsigned row = 0; row < 3; ++row) {
            const Vec3 &a = axes_[row];
            const double values[] = {a.x, a.y, a.z};
            for (unsigned i = 0; i < 3; ++i) {
                data(0x00 + 6 * row + 2 * i, row == i ? 256 : 0);
                data(0x12 + 6 * row + 2 * i, int(values[i] * 256));
                data(0x24 + 6 * row + 2 * i, int(values[i] * 256));
                group(0x310 + 0x92 + 6 * row + 2 * i, row == i ? 0x4000 : 0);
            }
        }
        const auto wide = [&](unsigned at, double value) {
            const std::int32_t v = std::int32_t(value);
            data(at, v >> 16);
            data(at + 2, v & 0xffff);
        };
        // Buildings vary their lit windows by where they stand.
        const int place_x = model.flat ? 0 : int(view.place_x);
        const int place_z = model.flat ? 0 : int(view.place_z);
        wide(0x84, (to.x - place_x) * 256);
        // Aircraft fly at some height, everything else stands on the ground.
        wide(0x88, (to.y - altitude) * 256);
        wide(0x8c, (to.z - place_z) * 256);
        data(0x96, int(to.x) - place_x);
        data(0x98, int(to.z) - place_z);
        wide(0x9a, to.y);
        for (unsigned at = 0x200; at < 0x216; at += 2)
            data(at, 0);
        data(0x200, place_x);
        data(0x204, place_z);
        wide(0x206, place_x * 256);
        wide(0x20e, place_z * 256);
        wide(0x20a, altitude * 256);
        wide(0x212, to.y * 256); // the height again, for turning objects
        data(0x7e, 0x80);
        byte(0xb4, 1); // no zoom
        data(0xa0, 0x310);
        data(0xa4, 0x310);
        data(0xac, 0);
        byte(0xaf, 0);
        data(0x1068, model.file_base);
        data(0x218, list);
        data(0x21a, list);
        data(0x21c, int(length(eye)));
        byte(0x21e, 0);
        for (unsigned at = 0x220; at < 0x228; ++at)
            byte(at, 0);
        byte(0x222, altitude ? 0x40 : 0); // in the air
        byte(0x225, descriptor & 0x2000 ? 0 : 1);
        byte(0x10da, 0x30);
        byte(0x10de, 1);
        byte(0x10df, 0);
        data(0x1124, 0x2000); // sunlight, z y x
        data(0x1126, -0x2d41);
        data(0x1128, 0x2000);
        data(0x112e, 0x2000); // the same as 1128: the sun, with shadows
        data(0x1134, int(shadow.x));
        data(0x1132, int(shadow.y));
        data(0x1130, int(shadow.z));
        data(0x1136, view.brightness);
        data(0x1160, 0x6ac2);
        data(0x6ac2 + 0x10, 7); // details: lines, windows and points
        data(0xaa, 0);
        group(0x2514, 0); // age of an explosion
        group(0x310, 0x0040);
        group(0x310 + 0x02, 0);
        group(0x310 + 0x04, 0);
        group(0x310 + 0x10, altitude); // whole, and below in 1/256
        group(0x310 + 0x18, altitude << 8);
        group(0x310 + 0x1a, altitude >> 8);
        byte(0xb1, 3); // shadows of aircraft at all distances
        group(0x310 + 0x7c, int(header_shift << 8));
        stack(0x2fc4, -1); // no target for the head-up display
        stack(0x15d, 1);
        stack(0x2de0, 1);
        stack(0x2c86, 0);
        stack(0x3044, 0x8000);
        stack(0x3046, 0);
        stack(0x27d0, 0);
        stack(0x27dc, 0);

        constexpr std::uint16_t stop = 0xfff0, sp = 0x9000;
        stack(sp, stop);
        // Two far calls that prepare the shadow code for the sun's quadrant.
        for (const unsigned prepare : {0x6c7du, 0x6dd2u}) {
            stack(sp + 2, int(cs()));
            reg(UC_X86_REG_CS, cs());
            reg(UC_X86_REG_DS, ds_);
            reg(UC_X86_REG_SS, ss());
            reg(UC_X86_REG_SP, sp);
            check(uc_emu_start(uc_, cs() * 16 + prepare, cs() * 16 + stop, 0, 1000));
        }
        reg(UC_X86_REG_CS, cs());
        reg(UC_X86_REG_DS, ds_);
        reg(UC_X86_REG_ES, ds_);
        reg(UC_X86_REG_SS, ss());
        reg(UC_X86_REG_SP, sp);
        reg(UC_X86_REG_DI, model.base);
        reg(UC_X86_REG_SI, list);
        reg(UC_X86_REG_EFLAGS, 2);
        const uc_err error = uc_emu_start(uc_, cs() * 16 + (model.flat ? 0x50f8 : 0x0364),
                                          cs() * 16 + stop, 0, 4000000);
        if (error)
            fail(uc_strerror(error));
        if (reg(UC_X86_REG_IP) != stop)
            fail("did not return");
        return drawn_;
    }
    // The precision of the last drawing.
    double unit() const { return flat_ ? 1 : std::ldexp(1.0, -(word(0x10cf) & 15)); }
    const std::string &failure() const { return failure_; }
    bool in_front(const Vec3 &v) const { return dot(v - eye_, axes_[2]) >= 1; }
    // Points and balls are left out unless their center is well in view.
    bool in_view(const Vec3 &v) const {
        const Vec3 d = v - eye_;
        const double z = dot(d, axes_[2]) * 0.98;
        return std::abs(dot(d, axes_[0])) < z && std::abs(dot(d, axes_[1])) < z;
    }
    // The original skips what lies behind the camera.
    bool visible(const Primitive &p, const DrawList &list) const {
        if (p.kind == Primitive::point || p.kind == Primitive::disc)
            return in_view(list.vertices[p.first]);
        for (unsigned i = 0; i < p.count; ++i)
            if (in_front(list.vertices[p.first + i]))
                return true;
        return false;
    }

  private:
    unsigned cs() const { return ds_ - (0x5538 - 0x145c); }
    unsigned ss() const { return ds_ + (0x7b79 - 0x5538); }
    static void check(uc_err error) {
        if (error)
            throw std::runtime_error(uc_strerror(error));
    }
    void fail(const std::string &what) {
        if (!failure_.empty())
            return;
        char at[16];
        std::snprintf(at, sizeof at, " at %04X", reg(UC_X86_REG_IP));
        failure_ = what + at;
        uc_emu_stop(uc_);
    }
    void reg(int id, unsigned value) { check(uc_reg_write(uc_, id, &value)); }
    unsigned reg(int id) const {
        unsigned value = 0;
        check(uc_reg_read(uc_, id, &value));
        return value & 0xffff;
    }
    void put(unsigned address, int value, unsigned size) {
        const std::uint8_t bytes[] = {std::uint8_t(value), std::uint8_t(value >> 8)};
        check(uc_mem_write(uc_, address, bytes, size));
    }
    void data(unsigned at, int value) { put(ds_ * 16 + at, value, 2); }
    void byte(unsigned at, int value) { put(ds_ * 16 + at, value, 1); }
    void group(unsigned at, int value) { put((ds_ + 0x7b7e - 0x5538) * 16 + at, value, 2); }
    void stack(unsigned at, int value) { put(ss() * 16 + at, value, 2); }
    int word(unsigned at) const {
        std::uint8_t b[2];
        check(uc_mem_read(uc_, ds_ * 16 + at, b, 2));
        return std::int16_t(b[0] | b[1] << 8);
    }
    // From the scaled and turned position back to the model.
    Vec3 back(int x, int y, int z, double scale = 1) const {
        return (axes_[0] * x + axes_[1] * y + axes_[2] * z) * (unit() * scale) + eye_;
    }

    static void on_code(uc_engine *, std::uint64_t address, std::uint32_t, void *self) {
        static_cast<Original *>(self)->raster(unsigned(address));
    }
    // Distant objects are skipped when their first vertex is out of view.
    static void on_level(uc_engine *, std::uint64_t, std::uint32_t, void *self) {
        static_cast<Original *>(self)->byte(0x10c4, 0);
    }
    // The game's own INT 0 handler lets divisions that overflow saturate.
    static void on_interrupt(uc_engine *, std::uint32_t number, void *self_) {
        Original &self = *static_cast<Original *>(self_);
        if (number)
            return self.fail("interrupt");
        const unsigned sp = self.reg(UC_X86_REG_SP) - 6;
        self.stack(sp, int(self.reg(UC_X86_REG_IP)));
        self.stack(sp + 2, int(self.reg(UC_X86_REG_CS)));
        self.stack(sp + 4, int(self.reg(UC_X86_REG_EFLAGS)));
        self.reg(UC_X86_REG_SP, sp);
        self.reg(UC_X86_REG_CS, unsigned(self.memory_[2] | self.memory_[3] << 8));
        self.reg(UC_X86_REG_IP, unsigned(self.memory_[0] | self.memory_[1] << 8));
    }
    void raster(unsigned address) {
        const unsigned entry = address - cs() * 16;
        if (entry == 0x2f)
            return fail("the original reports an error");
        // The body of AD45 follows AD44, which is a NOP.
        Drawn d;
        d.color = unsigned(word(0xb2)) & 0xff;
        const unsigned sp = reg(UC_X86_REG_SP);
        std::uint8_t b[2];
        check(uc_mem_read(uc_, ss() * 16 + sp, b, 2));
        // The shadow of an aircraft is computed with fewer bits.
        d.shadow = unsigned(b[0] | b[1] << 8) == 0x6473;
        const double scale = d.shadow ? std::ldexp(1.0, word(0x104a) & 15) : 1;
        const auto stored = [&](unsigned at) {
            return back(word(at), word(at + 2), word(at + 4), scale);
        };
        if (entry == 0xad44 || entry == 0xad45) {
            const int count = std::clamp(word(0x41a), 0, 64);
            for (int i = 0; i < count; ++i)
                d.vertices.push_back(stored(unsigned(0x41c + 6 * i)));
        } else if (entry == 0xa09b || entry == 0xa1c1) {
            d.kind = Primitive::line;
            d.vertices = {stored(0x282), stored(0x288)};
        } else {
            d.kind = entry == 0x9efa ? Primitive::disc : Primitive::point;
            // Balls come enlarged for a more precise projection.
            const int shift = d.kind == Primitive::disc ? word(0x10d0) & 15 : 0;
            d.vertices = {back(std::int16_t(reg(UC_X86_REG_AX)) >> shift,
                               std::int16_t(reg(UC_X86_REG_BX)) >> shift,
                               std::int16_t(reg(UC_X86_REG_DX)) >> shift)};
        }
        drawn_.push_back(d);
        reg(UC_X86_REG_SP, sp + 2);
        reg(UC_X86_REG_AX, 1);
        reg(UC_X86_REG_EFLAGS, 2);
        reg(UC_X86_REG_IP, unsigned(b[0] | b[1] << 8));
    }

    uc_engine *uc_ = nullptr;
    std::vector<std::uint8_t> ram_ = std::vector<std::uint8_t>(0x110000);
    std::vector<std::uint8_t> memory_;
    unsigned ds_ = 0;
    bool flat_ = false;
    std::array<Vec3, 3> axes_;
    Vec3 eye_;
    std::vector<Drawn> drawn_;
    std::string failure_;
};

bool same(const Drawn &a, const Primitive &p, const DrawList &list, double tolerance) {
    if (a.kind != p.kind || a.vertices.size() != p.count)
        return false;
    // Shades are computed from rounded vectors in the original.
    const int difference = std::abs(int(a.color) - int(p.color));
    if (difference > (a.color >= 0x10 && a.color < 0x40 ? 1 : 0))
        return false;
    // Shadows of buildings are computed in whole units.
    if (a.color == 0xba && a.kind == Primitive::polygon && a.vertices[0].y == 0)
        tolerance = std::max(tolerance, 1.5);
    // The original adds up rounded steps from one window to the next.
    if ((a.color == 0xa1 || a.color == 0xa2) && a.kind == Primitive::polygon)
        tolerance = std::max(tolerance, 3.0);
    for (std::size_t i = 0; i < a.vertices.size(); ++i)
        if (length(a.vertices[i] - list.vertices[p.first + i]) > tolerance)
            return false;
    return true;
}

// only: a model's name, or a part as in 2/4; a single model is explained.
int compare_with_original(const char *directory, const std::string &only) {
    Drive drive(directory, {});
    const GameModels game = load_models(drive);
    Original original(drive);
    std::size_t scenes = 0, equal = 0, primitives = 0, missing = 0, failures = 0;
    std::map<std::string, std::size_t> worst;
    unsigned part = 1, parts = 1;
    const bool verbose = !only.empty() && std::sscanf(only.c_str(), "%u/%u", &part, &parts) != 2;
    if (!parts)
        return 2;
    unsigned number = 0;
    for (const Model &m : game.models) {
        if (verbose ? m.name != only : number++ % parts != part % parts)
            continue;
        Segment segment = game.segments[m.segment];
        segment.data()[0x1160] = 0xc2; // parameters of a building
        segment.data()[0x1161] = 0x6a;
        const bool scenery = m.flat || m.name.starts_with("OR") || m.name.starts_with("VDATA");
        const int altitude = scenery ? 0 : 100;
        double low = 1;
        for (std::size_t lod = 0; lod < m.lods.size(); ++lod) {
            const Lod &level = m.lods[lod];
            const double limit = level.threshold ? level.threshold - 1 : low * 2;
            const unsigned shift = m.flat ? 0 : segment.u8(level.header + 6) & 15u;
            const std::uint16_t list = m.list;
            for (int direction = 0; direction < 26; ++direction) {
                const int n = direction < 13 ? direction : direction + 1;
                const Vec3 to =
                    normalize({n % 3 - 1 + 0.13, n / 3 % 3 - 1 + 0.21, n / 9 - 1 + 0.34});
                for (const double part : {0.45, 0.95}) {
                    // Positions must fit the original's 16 bits.
                    double distance = std::min(low + (limit - low) * part, 9000.0);
                    if (distance < 60 && limit > 60)
                        distance = 60;
                    Vec3 eye = to * distance;
                    eye = {std::round(eye.x), std::round(eye.y), std::round(eye.z)};
                    // Nothing is made to be seen from below the ground.
                    if (scenery && eye.y < 1)
                        continue;
                    if (select_lod(m, length(eye)) != int(lod))
                        continue;
                    const unsigned descriptor = m.flat ? 0 : segment.u16(level.stream - 2);
                    ModelView view;
                    // Slopes the original's 1/256 can hold.
                    view.shadow = {direction & 1 ? 8192.0 : -8192.0, -16384,
                                   direction & 2 ? 4096.0 : -4096.0};
                    static constexpr std::uint16_t brightness[] = {0xffff, 0x9000, 0x1000};
                    view.brightness = brightness[direction % 3];
                    view.window_lights = game.window_lights;
                    view.place_x = unsigned(direction) & 3;
                    view.place_z = unsigned(direction) >> 2 & 3;
                    auto theirs = original.draw(segment, m, list, eye, descriptor, shift,
                                                view.shadow, altitude, view);
                    view.aircraft_shadow = view.shadow;
                    view.altitude = altitude;
                    view.eye = eye;
                    view.detail_distance = std::floor(length(eye));
                    DrawList ours;
                    decode_model(segment, m, view, -1, {}, ours);
                    std::erase_if(ours.primitives,
                                  [&](const Primitive &p) { return !original.visible(p, ours); });
                    std::erase_if(theirs, [&](const Drawn &d) {
                        if (d.kind == Primitive::point || d.kind == Primitive::disc)
                            return !original.in_view(d.vertices[0]);
                        return std::ranges::none_of(
                            d.vertices, [&](const Vec3 &v) { return original.in_front(v); });
                    });
                    ++scenes;
                    if (!original.failure().empty()) {
                        ++failures;
                        ++worst[m.name];
                        if (verbose)
                            std::printf("%s level %zu: %s\n", m.name.c_str(), lod,
                                        original.failure().c_str());
                        continue;
                    }
                    // Both are in drawing order; count what has no partner.
                    // Rows of stripes add up the rounding.
                    const double tolerance = 0.5 + 4 * original.unit();
                    std::size_t at = 0, lost = 0;
                    for (const Drawn &d : theirs) {
                        std::size_t k = at;
                        while (k < ours.primitives.size() &&
                               !same(d, ours.primitives[k], ours, tolerance))
                            ++k;
                        if (k == ours.primitives.size()) {
                            ++lost;
                            if (verbose && lost < 4)
                                std::printf("%s level %zu from %g %g %g: only original kind %d "
                                            "color %02x n %zu (%g %g %g)..(%g %g %g)\n",
                                            m.name.c_str(), lod, eye.x, eye.y, eye.z, d.kind,
                                            d.color, d.vertices.size(), d.vertices[0].x,
                                            d.vertices[0].y, d.vertices[0].z, d.vertices.back().x,
                                            d.vertices.back().y, d.vertices.back().z);
                        } else
                            at = k + 1;
                    }
                    const std::size_t matched = theirs.size() - lost;
                    const std::size_t extra = ours.primitives.size() - matched;
                    if (verbose && extra) {
                        std::printf("%s level %zu from %g %g %g: %zu extra of %zu\n",
                                    m.name.c_str(), lod, eye.x, eye.y, eye.z, extra,
                                    ours.primitives.size());
                    }
                    primitives += theirs.size();
                    missing += lost + extra;
                    if (lost + extra)
                        worst[m.name] += 1;
                    else
                        ++equal;
                }
            }
            low = limit + 1;
        }
    }
    for (const auto &[name, count] : worst)
        std::printf("%s: %zu views differ\n", name.c_str(), count);
    std::printf("%zu views, %zu equal; %zu primitives, %zu without a partner; %zu failures\n",
                scenes, equal, primitives, missing, failures);
    // The original computes with whole units at the coarser levels, and with
    // products cut to 16 bits: surfaces near the edge or small ones then take
    // the wrong side, and dividing planes flip close to the eye.
    return !scenes || failures || equal * 100 < scenes * 95 ? 1 : 0;
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc > 1)
            return compare_with_original(argv[1], argc > 2 ? argv[2] : "");
        test_levels();
        test_facing();
        test_damaged_data();
        test_palette();
        std::puts("model tests passed");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
