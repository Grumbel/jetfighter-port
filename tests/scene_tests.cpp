// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "drive.hpp"
#include "machine.hpp"
#include "scene_capture.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// scene-tests GAME_DIR FLIGHT: flies the running game and compares what the
// capture made of its pictures with what the original drew in them.

namespace {

using namespace jf2;

struct Press {
    int at; // ms
    unsigned scancode;
};
struct Stick {
    int at; // ms
    double x, y;
};
struct Flight {
    int end; // ms
    std::vector<Press> presses;
    bool map = false;
    std::vector<Stick> sticks = {};
    std::optional<int> minutes = {}; // of the day
};
const std::map<std::string, Flight> flights = {
    {"ahead", {24000, {}}},
    // On to the buildings of San Francisco, of which only the tall have red lights.
    {"city", {45000, {}, false, {}, 12 * 60}},
    {"zoom", {22000, {{18500, 0x34}, {19000, 0x34}}}},
    {"outside", {24000, {{19000, 0x4a}}}},
    {"map", {22000, {{19000, 0x32}}, true}},
    // Down to the ground, seen from behind, where the shadow comes into view.
    {"low", {28800, {{24500, 0x4a}}, false, {{18000, 0, -1}, {24000, 0, 0}}}},
    {"night", {28000, {{18500, 0x34}, {19000, 0x34}}, false, {}, 23 * 60 + 30}},
    {"dusk", {24000, {}, false, {}, 20 * 60}},
};

struct Point {
    double x, y;
};
// The middle of a primitive in pixels of the original, unless it reaches
// behind the eye.
std::optional<Point> project(const Scene &scene, const DrawList &list, const Primitive &p) {
    Point sum{0, 0};
    for (unsigned i = 0; i < p.count; ++i) {
        const Vec3 v = list.vertices[p.first + i];
        const double z = dot(v, scene.forward);
        if (z <= 1)
            return {};
        sum.x += 160 - dot(v, scene.right_to_left) / z / scene.tan_side * 160;
        sum.y += 88 - dot(v, scene.up) / z / scene.tan_up * 88;
    }
    return Point{sum.x / p.count, sum.y / p.count};
}

// The frame of the head-up display's glass is marked, and nothing within it, where
// the symbols are. The outside views have none.
bool glass_frame_right(const Machine &machine, bool in_seat) {
    const auto layers = machine.layers();
    unsigned frame = 0, within = 0;
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 320; ++x)
            if (layers[std::size_t(y * 320 + x)] == Vga::Layer::glass_frame) {
                ++frame;
                within += x > 84 && x < 234 && y > 46 && y < 113;
            }
    return in_seat ? frame > 200 && !within : !frame;
}

struct Totals {
    unsigned scenes = 0, compared = 0, missing = 0, native = 0, extra = 0, roofs = 0, specks = 0,
             shadows = 0, windows = 0, lights = 0, extra_lights = 0;
    // Things as a whole: in both, only in the original, only in the scene.
    unsigned parts = 0, unknown = 0, added = 0;
    double worst = 0;
    std::map<std::array<unsigned, 3>, unsigned> extra_of, unknown_of,
        added_of; // model, header, color
};

// Specks on the ground take their color from the pixel below: light on water,
// else dark. The original also finds the panel there, where nobody sees them.
bool same_color(unsigned original, unsigned native, bool specks) {
    return original == native || (specks && original == 0xba && native == 0x24);
}

// Distance to the nearest primitive of the same kind, or a negative number.
double nearest(const Scene &scene, const DrawList &list, std::size_t first, std::size_t end,
               const Primitive &like, Point at, bool specks, bool like_native) {
    double best = -1;
    for (std::size_t i = first; i < end; ++i) {
        const Primitive &p = list.primitives[i];
        if (p.kind != like.kind || p.count != like.count ||
            !(like_native ? same_color(p.color, like.color, specks)
                          : same_color(like.color, p.color, specks)))
            continue;
        if (const auto q = project(scene, list, p)) {
            const double d = std::hypot(q->x - at.x, q->y - at.y);
            best = best < 0 ? d : std::min(best, d);
        }
    }
    return best;
}

// The red lights on city buildings, op E4.
bool roof_light(const Scene::Part &part, const Primitive &p) {
    return part.base == 0x5fd8 && p.kind == Primitive::point && p.color == 0x81;
}

void compare(const Scene &scene, Totals &totals) {
    ++totals.scenes;
    const double zoom = 128.0 / 168 / scene.tan_side;
    // The original's matrix is rounded, and so are its vertices.
    const double limit = 2 + 1.5 * zoom;
    const auto visible = [](const std::optional<Point> &p) {
        return p && p->x > 4 && p->x < 316 && p->y > 4 && p->y < 172;
    };
    const auto seen = [&](const Scene::Part &part) {
        for (std::size_t k = part.original_first; k < part.original_end; ++k)
            if (visible(project(scene, scene.original, scene.original.primitives[k])))
                return true;
        return false;
    };
    for (const auto &part : scene.unknown)
        if (seen(part)) {
            ++totals.unknown;
            ++totals.unknown_of[{part.base, part.header, 0}];
        }
    for (const auto &part : scene.parts) {
        if (part.covered)
            continue;
        const bool specks = part.base == 1;
        const std::size_t end = part.end, original_end = part.original_end;
        if (original_end == 0) { // The original did not draw it at all.
            for (std::size_t k = part.first; k < end; ++k)
                if (visible(project(scene, scene.list, scene.list.primitives[k]))) {
                    ++totals.added;
                    ++totals.added_of[{part.base, part.header, 0}];
                    break;
                }
            continue;
        }
        ++totals.parts;
        for (std::size_t k = part.original_first; k < original_end; ++k) {
            const Primitive &p = scene.original.primitives[k];
            const auto at = project(scene, scene.original, p);
            if (!visible(at))
                continue;
            ++totals.compared;
            totals.specks += specks;
            totals.shadows += part.base > 1 && p.kind == Primitive::polygon && p.color <= 4;
            // Of the generic city building.
            totals.windows += part.base == 0x5fd8 && (p.color == 0xa1 || p.color == 0xa2);
            totals.lights += roof_light(part, p);
            const double d = nearest(scene, scene.list, part.first, end, p, *at, specks, false);
            if (d < 0 || d > limit) {
                if (++totals.missing <= 10)
                    std::printf(
                        "missing: model %04x header %04x color %02x, %u vertices at %.0f,%.0f, "
                        "nearest %.1f\n",
                        part.base, part.header, p.color, unsigned(p.count), at->x, at->y, d);
            } else {
                totals.worst = std::max(totals.worst, d / limit);
            }
        }
        for (std::size_t k = part.first; k < end; ++k) {
            const Primitive &p = scene.list.primitives[k];
            const auto at = project(scene, scene.list, p);
            if (!visible(at))
                continue;
            ++totals.native;
            const double d = nearest(scene, scene.original, part.original_first, original_end, p,
                                     *at, specks, true);
            if (d < 0 || d > limit) {
                // The original leaves out these roofs, see op 4E.
                const bool roof = part.header == 0x60d2 && p.color >= 0xc0 && p.color <= 0xc2;
                ++(roof ? totals.roofs : totals.extra);
                totals.extra_lights += roof_light(part, p);
                if (!roof)
                    ++totals.extra_of[{part.base, part.header, p.color}];
            }
        }
    }
}

int fly(const char *game, const std::string &name) {
    const Flight &flight = flights.at(name);
    const auto state = std::filesystem::temp_directory_path() /
                       ("jf2-scene-" + name + "-" + std::to_string(std::time(nullptr)));
    std::filesystem::create_directories(state);
    Totals totals;
    bool shown_before = false, shown_at_end = false;
    unsigned lost = 0; // moments with a flight on display but no scene for it
    unsigned frames_wrong = 0;
    std::vector<std::string> problems;
    {
        Drive drive(game, state);
        Machine::Config config;
        std::tm start{};
        start.tm_year = 91;
        start.tm_mon = 5;
        start.tm_mday = 7;
        start.tm_hour = 12;
        start.tm_isdst = -1;
        config.start_time = std::mktime(&start);
        Machine machine(drive, config);
        SceneCapture capture(machine);
        capture.record_original = true;
        capture.flight_time = flight.minutes;
        // Past the title, then the first flight in the menu.
        std::vector<Press> presses = {{2000, 2}, {16000, 9}};
        presses.insert(presses.end(), flight.presses.begin(), flight.presses.end());
        std::multimap<int, std::pair<unsigned, bool>> keys;
        for (const Press &p : presses) {
            keys.insert({p.at, {p.scancode, true}});
            keys.insert({p.at + 100, {p.scancode, false}});
        }
        machine.start("JF2.EXE", "");
        const int settled = presses.back().at + 1500;
        std::uint64_t seen = 0;
        for (int t = 0; t < flight.end; t += 10) {
            for (; !keys.empty() && keys.begin()->first <= t; keys.erase(keys.begin()))
                machine.key(keys.begin()->second.first, keys.begin()->second.second);
            for (const Stick &stick : flight.sticks)
                if (stick.at == t)
                    machine.joystick = Joystick{stick.x, stick.y, {}};
            machine.run_until(std::uint64_t(t) * 1000);
            capture.update();
            const Scene *scene = capture.shown();
            shown_at_end = scene != nullptr;
            shown_before |= shown_at_end;
            lost += shown_before && !shown_at_end;
            if (scene && t >= settled && scene->number >= seen + 5) {
                seen = scene->number;
                compare(*scene, totals);
                frames_wrong += !glass_frame_right(machine, scene->in_seat);
            }
        }
        problems = capture.take_problems();
    }
    std::filesystem::remove_all(state);
    for (const auto &problem : problems)
        std::printf("problem: %s\n", problem.c_str());
    std::printf("%s: %u scenes, %u primitives compared, %u missing, worst %.2f of the limit; "
                "%u native, %u extra, %u roofs; %u specks, %u shadows, %u lit windows\n",
                name.c_str(), totals.scenes, totals.compared, totals.missing, totals.worst,
                totals.native, totals.extra, totals.roofs, totals.specks, totals.shadows,
                totals.windows);
    for (const auto &[key, count] : totals.extra_of)
        std::printf("extra: model %04x header %04x color %02x: %u\n", key[0], key[1], key[2],
                    count);
    std::printf("%u things in both, %u only in the original, %u only in the scene\n", totals.parts,
                totals.unknown, totals.added);
    for (const auto &[key, count] : totals.unknown_of)
        std::printf("only in the original: model %04x header %04x: %u\n", key[0], key[1], count);
    for (const auto &[key, count] : totals.added_of)
        std::printf("only in the scene: model %04x header %04x: %u\n", key[0], key[1], count);
    if (frames_wrong)
        std::printf("frame of the head-up display wrong in %u scenes\n", frames_wrong);
    if (!flight.map && lost)
        std::printf("no scene for the picture on display at %u moments\n", lost);
    if (flight.map)
        return !shown_before || shown_at_end || !problems.empty();
    if (frames_wrong)
        return true;
    std::printf("%u roof lights, %u extra\n", totals.lights, totals.extra_lights);
    // Late in this flight a bridge differs by one step of haze; only the lights count.
    if (name == "city")
        return !problems.empty() || lost || !totals.lights || totals.extra_lights;
    return !problems.empty() || totals.scenes < 3 || totals.compared < 200 || totals.missing ||
           totals.extra || lost || totals.unknown * 500 > totals.parts ||
           (name == "low" && !totals.shadows) || (flight.minutes && !totals.windows);
}

} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 3 || !flights.count(argv[2])) {
            std::cerr << "usage: scene-tests GAME_DIR ahead|city|zoom|outside|map|low|night|dusk\n";
            return 2;
        }
        return fly(argv[1], argv[2]);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
