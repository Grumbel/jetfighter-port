// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The decoders for JetFighter III's files, with small files made here.

#include "hud_font.hpp"
#include "hud_ladder.hpp"
#include "third_data.hpp"
#include "third_paint.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace jf2::third {
namespace {
int failures = 0;
void check(bool good, const char *what, int line) {
    if (!good) {
        std::printf("line %d: %s\n", line, what);
        ++failures;
    }
}
#define CHECK(condition) check(condition, #condition, __LINE__)

struct File {
    std::vector<std::uint8_t> bytes;
    void need(std::size_t size) {
        if (bytes.size() < size)
            bytes.resize(size);
    }
    void u8(std::size_t at, int v) {
        need(at + 1);
        bytes[at] = std::uint8_t(v);
    }
    void u16(std::size_t at, int v) {
        u8(at, v);
        u8(at + 1, v >> 8);
    }
    void u32(std::size_t at, long v) {
        u16(at, int(v & 0xffff));
        u16(at + 2, int(v >> 16 & 0xffff));
    }
};

void paths() {
    CHECK(tile_path(578, 110, true) == "W075S35/W071S35A.TER");
    CHECK(tile_path(579, 111, true) == "W075S35/W071S35D.TER");
    CHECK(tile_path(578, 111, false) == "W075S35/W071S35"
                                        "3.TER");
    CHECK(tile_path(550, 226, true) == "W085N20/W085N23A.TER");
    CHECK(tile_path(590, 178, true) == "W065S05/W065S01A.TER");
    // Full Burn is on both sides of Greenwich, whose half degrees begin at 0 again.
    CHECK(tile_path(23, 310, true) == "E010N65/E011N65B.TER");
}

void compressed_tile() {
    // The example that Ben Rudiak-Gould gave in comp.compression.
    const std::string packed("JF-3\x0d\0\0\0\x00\x04\x82\x24\x25\x8f\x80\x7f", 16);
    const auto tile = unpack_tile({packed.begin(), packed.end()});
    CHECK(std::string(tile.begin(), tile.end()) == "AIAIAIAIAIAIA");
    const std::vector<std::uint8_t> plain{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    CHECK(unpack_tile(plain) == plain);
}

void textures() {
    File file;
    file.u32(0, 0); // the first is missing
    file.u32(8, 16);
    file.u16(16 + 12, 1);
    file.u32(16 + 16, 28);
    file.u32(16 + 20, 31);
    file.u32(16 + 24, 28);
    const int pixels[] = {1, 0, 1, 3, 4, 3};
    for (int i = 0; i < 6; ++i)
        file.u8(std::size_t(16 + 28 + i), pixels[i]);
    const auto read = read_textures(file.bytes);
    CHECK(read.size() == 3 && !read[1].size && read[2].size == 2);
    CHECK((read[2].pixels == std::vector<std::uint8_t>{1, 0, 3, 4}));
}

// One model: a triangle whose last corner turns around a hinge.
struct ModelFile {
    std::vector<std::uint8_t> file, program;
    ModelFile() {
        File f;
        f.u32(0, 16);
        const std::size_t base = 16;
        f.u32(base + 8, 0); // stands on the ground
        f.u32(base + 12, 60);
        f.u32(base + 20, 1); // half units
        f.u32(base + 56, 9);
        const long level[] = {-0x7fffffff - 1L, 0, 110, 200, 300, 400, -1};
        for (std::size_t i = 0; i < 7; ++i)
            f.u32(base + 60 + 4 * i, level[i]);
        f.u32(base + 110, 118); // the list
        f.u32(base + 114, -1);
        f.u32(base + 118, 0x20); // a polygon
        const std::size_t polygon = base + 122;
        f.u16(polygon + 8, -0x4000); // its front looks south
        f.u32(polygon + 12, 0x40);
        f.u8(polygon + 0x18, 7);
        f.u8(polygon + 0x1e, 20);
        f.u8(polygon + 0x1f, 40);
        f.u16(polygon + 0x32, 3);
        for (int i = 0; i < 3; ++i)
            f.u16(polygon + 0x34 + std::size_t(2 * i), 16 * i);
        f.u16(base + 200, 3);
        const int corners[3][3] = {{0, 0, 0}, {0, 4, 0}, {4, 0, 0}};
        for (std::size_t i = 0; i < 3; ++i)
            for (std::size_t k = 0; k < 3; ++k)
                f.u16(base + 200 + 2 + 16 * i + 2 + 2 * k, corners[i][k]);
        f.u16(base + 300, 1);
        f.u16(base + 302 + 2, 2); // two to the side of the hinge
        f.u16(base + 400, 5);     // position 5
        f.u32(base + 404, 40);
        f.u8(base + 410, 2); // around y
        f.u16(base + 400 + 26, 2);
        f.u16(base + 432, -1);
        f.u16(base + 440, 2);
        f.u16(base + 442, 0x8000 | 32);
        f.u16(base + 444, -1);
        file = f.bytes;
        File p;
        p.u32(3, 0x99);
        static constexpr char names[] = "F14\0F-14";
        for (std::size_t i = 0; i < sizeof names; ++i)
            p.u8(19 + i, names[i]);
        p.u32(19 + sizeof names, -1);
        program = p.bytes;
    }
};

void models() {
    const ModelFile made;
    const Models models(made.file, made.program);
    CHECK(models.all().size() == 1);
    const Model &model = models.all()[0];
    CHECK(model.name == "F14" && model.long_name == "F-14" && model.id == 0x99);
    CHECK(!model.moving && model.levels.size() == 1);
    std::vector<std::string> problems;
    const Mesh mesh = models.decode(model, 0, {}, &problems);
    CHECK(problems.empty());
    CHECK(mesh.triangles.size() == 1);
    const Triangle &t = mesh.triangles[0];
    CHECK(t.light == Triangle::one && t.dark == 20 && t.lit == 40);
    CHECK(t.corners[0].nz == -1); // to the south
    CHECK(t.corners[1].y == 2 && t.corners[2].x == 2);

    Pose pose;
    pose.position = [](unsigned index) { return index == 5 ? full_circle / 4 : 0; };
    const Mesh turned = models.decode(model, 0, pose);
    const Corner &moved = turned.triangles[0].corners[2];
    // From two half units beside the hinge to two before it.
    CHECK(std::abs(moved.x - 1) < 1e-5 && std::abs(moved.z + 1) < 1e-5);

    // What is drawn: mirrored, and with light from the south fully lit.
    Palette palette{};
    palette[20] = {10, 10, 10};
    palette[40] = {200, 100, 50};
    Painter painter(palette);
    painter.sunlight = {0, 0, 1};
    TexturedList list;
    Placement at;
    at.position = {10, 0, 5};
    painter.mesh(mesh, at, 0, list);
    CHECK(list.triangles.size() == 1);
    const auto &vertices = list.triangles.begin()->second;
    CHECK(vertices.size() == 3 && vertices[2].x == -12 && vertices[2].z == 5);
    CHECK(vertices[0].r == 200 && vertices[0].g == 100 && vertices[0].b == 50);
    painter.sunlight = {0, 0, -1};
    list.clear();
    painter.mesh(mesh, at, 0, list);
    CHECK(list.triangles.begin()->second[0].r == 10);
}

void terrain() {
    File file, ids;
    for (int i = 0; i < 8; ++i)
        ids.u16(std::size_t(2 * i), i);
    constexpr std::size_t block = 4, cell = 0x1a4, corners = cell + 0x44;
    for (std::size_t i = 0; i < 100; ++i)
        file.u32(block + 0x10 + 4 * i, long(cell));
    const std::size_t at = block + cell;
    file.u32(at + 4, 1);
    file.u32(at + 8, 1);
    file.u32(at + 0x38, 0x80);
    file.u32(at + 0x3c, 0xc0);
    const int heights[] = {1, 2, 3, 4};
    for (std::size_t i = 0; i < 4; ++i)
        file.u16(block + corners + 10 * i, heights[i]);
    file.u16(block + corners + 2, 3);
    file.u16(block + corners + 8, 1); // mirrored in x
    const std::size_t object = at + 0x38 + 0x80;
    file.u16(object, 28);
    file.u16(object + 6, 0x81);
    file.u16(object + 8, 2);
    file.u16(object + 20, 100);
    file.u16(object + 22, 200);
    file.u16(object + 24, 300);
    file.u16(object + 26, 0x4000);
    file.u16(object + 28, -1);
    const std::size_t split = at + 0x3c + 0xc0;
    file.need(split + 32);
    Tile tile = read_tile(file.bytes, ids.bytes, {});
    CHECK(tile.triangles.size() == 200 && tile.objects.size() == 100);
    const Triangle &first = tile.triangles[0];
    CHECK(first.texture == 3 && first.corners[0].y == 64);
    CHECK(first.corners[0].u == 127.5f && first.corners[0].v == 0.5f);
    CHECK(first.corners[0].ny > 0);
    CHECK(tile.objects[1].x == 0x4000 + 100 && tile.objects[1].z == 200);
    CHECK(tile.objects[10].z == 0x4000 + 200 && tile.objects[10].heading == 0x4000);

    // A coast from the west to the east side, water in the south.
    file.u16(block + corners + 2, 0x4000);
    file.u16(split, 2);
    file.u16(split + 2, 0x4000);
    file.u16(split + 4, 0x1000);
    file.u16(split + 6, 0);
    file.u16(split + 8, 0x1000);
    file.u16(split + 18, 5);
    tile = read_tile(file.bytes, ids.bytes, {});
    CHECK(tile.triangles.size() == 400);
    double land = 0, water = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const Triangle &t = tile.triangles[i];
        const double area =
            std::abs((t.corners[1].x - t.corners[0].x) * (t.corners[2].z - t.corners[0].z) -
                     (t.corners[2].x - t.corners[0].x) * (t.corners[1].z - t.corners[0].z)) /
            2;
        (t.texture == 1 ? water : land) += area;
    }
    CHECK(std::abs(land + water - 0x4000 * double(0x4000)) < 1000);
    CHECK(std::abs(water - 0x4000 * double(0x1000)) < 1000);

    bool refused = false;
    try {
        read_tile(std::span(file.bytes).first(cell + 0x50), ids.bytes, {});
    } catch (const std::exception &) {
        refused = true;
    }
    CHECK(refused);

    // Type 0x42 procedural building box.
    const Mesh box = build_box({50, 40, 100, 0});
    CHECK(box.triangles.size() == 10 && box.lamps.size() == 4);
    CHECK(box.triangles[0].kind == Triangle::textured && box.triangles[0].texture == 14);
    CHECK(box.triangles[0].dark == 0xf0 && box.triangles[0].lit == 0);
    CHECK(box.triangles[8].kind == Triangle::flat && box.triangles[8].color == 32);
    CHECK(box.lamps[0].color == 0xd3);
}
void hud_font() {
    Overlay ov;
    const std::array<std::uint8_t, 4> green{0, 255, 0, 255};
    // Printable ASCII, lowercase normalization, and JF3 special HUD/MFD symbols.
    for (const char ch : std::string_view(
             "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.%\"#'^")) {
        const std::size_t before = ov.lines.size();
        CHECK(emit_hud_glyph(ov, ch, 10.0f, 20.0f, 6.0f, 9.0f, green));
        CHECK(ov.lines.size() > before);
    }
    // Space succeeds with no strokes; control char falls back (returns false).
    const std::size_t after_chars = ov.lines.size();
    CHECK(emit_hud_glyph(ov, ' ', 10.0f, 20.0f, 6.0f, 9.0f, green));
    CHECK(ov.lines.size() == after_chars);
    CHECK(!emit_hud_glyph(ov, '\x01', 10.0f, 20.0f, 6.0f, 9.0f, green));
    // All emitted stroke endpoints stay within the requested glyph cell.
    for (const Overlay::Line &l : ov.lines) {
        CHECK(l.x0 >= 9.9f && l.x0 <= 16.1f && l.x1 >= 9.9f && l.x1 <= 16.1f);
        CHECK(l.y0 >= 19.9f && l.y0 <= 29.1f && l.y1 >= 19.9f && l.y1 <= 29.1f);
    }
}
void hud_ladder() {
    HudLadder ladder;
    ladder.zoom = 160;
    ladder.middle = {160.5, 100.5};
    ladder.low = {97, 61};
    ladder.high = {224, 144};
    std::size_t most = 0;
    for (int roll = 0; roll < 360; roll += 7) {
        const double angle = roll * std::numbers::pi / 180;
        ladder.view = HudLadder::matrix(0.05, angle, {178, 152, 128});
        for (int degrees = -20; degrees <= 20; degrees += 5) {
            const auto left = ladder.project(-1664, degrees), right = ladder.project(1664, degrees);
            CHECK(left && right);
            const double x = (*right)[0] - (*left)[0], y = (*right)[1] - (*left)[1],
                         size = std::hypot(x, y);
            const auto lines = ladder.rung(degrees);
            std::size_t along = 0;
            for (const auto &[from, to] : lines) {
                for (const auto &p : {from, to})
                    for (std::size_t i = 0; i < 2; ++i)
                        CHECK(p[i] > ladder.low[i] - 1e-6 && p[i] < ladder.high[i] + 1e-6);
                // All dashes are on the line through the rung, cut off or not.
                const auto away = [&](const HudLadder::Point &p) {
                    return std::abs((p[0] - (*left)[0]) * y - (p[1] - (*left)[1]) * x) / size;
                };
                along += away(from) < 1e-6 && away(to) < 1e-6;
            }
            CHECK(lines.size() <= along + 2); // the others are the hooks
            most = std::max(most, along);
        }
    }
    CHECK(most == 8);
    // It moves along the horizon only.
    const auto moved = HudLadder::sideways({10, 5}, {0, 152});
    CHECK(moved[0] == 10 && moved[1] == 0);
}
int run() {
    paths();
    compressed_tile();
    textures();
    models();
    terrain();
    hud_font();
    hud_ladder();
    if (failures)
        std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
} // namespace
} // namespace jf2::third

int main() { return jf2::third::run(); }
