// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Runs small hand-assembled COM programs. No game data is involved.
#include "flight_setup.hpp"
#include "game_search.hpp"
#include "gamepad.hpp"
#include "governor.hpp"
#include "jetfighter1.hpp"
#include "jetfighter3.hpp"
#include "machine.hpp"
#include "prefetch.hpp"
#include "savestate.hpp"
#include "settings.hpp"
#include "soundblaster.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <string_view>
#include <unistd.h>

namespace fs = std::filesystem;
namespace {

using Bytes = std::vector<std::uint8_t>;
int failures = 0;

void expect(bool ok, const std::string &what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
}

struct Sandbox {
    fs::path root, game, state;
    Sandbox() {
        std::string name = (fs::temp_directory_path() / "jf2-test-XXXXXX").string();
        if (!::mkdtemp(name.data()))
            throw std::runtime_error("mkdtemp failed");
        root = name;
        game = root / "game";
        state = root / "state";
        fs::create_directory(game);
    }
    ~Sandbox() { fs::remove_all(root); }
    void file(const std::string &name, const Bytes &data) {
        std::ofstream(game / name, std::ios::binary)
            .write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
    }
};

std::string slurp(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// Runs a program for up to a second and returns its exit code, or -1.
int run(Sandbox &box, const Bytes &code, const std::function<void(jf2::Machine &)> &setup = {}) {
    box.file("test.exe", code);
    jf2::Drive drive(box.game, box.state);
    jf2::Machine machine(drive, {});
    machine.start("TEST.EXE", "");
    if (setup)
        setup(machine);
    machine.run_until(1000000);
    return machine.exited() ? int(machine.exit_code()) : -1;
}

void exit_code() {
    Sandbox box;
    expect(run(box, {0xb8, 0x2a, 0x4c, 0xcd, 0x21}) == 42, "AH=4Ch exit code");
    // The chain of memory blocks from AH=52h leads to the program's own block and ends:
    // 100: mov ah,52h; int 21h; mov ax,es:[bx-2]; mov bx,cs; xor cl,cl
    // 10c: mov es,ax; inc ax; cmp ax,bx; jne 115h; mov cl,1
    // 115: add ax,es:[3]; cmp byte es:[0],5ah; jne 10ch; mov al,cl; mov ah,4ch; int 21h
    expect(run(box, {0xb4, 0x52, 0xcd, 0x21, 0x26, 0x8b, 0x47, 0xfe, 0x8c, 0xcb, 0x30, 0xc9,
                     0x8e, 0xc0, 0x40, 0x39, 0xd8, 0x75, 0x02, 0xb1, 0x01, 0x26, 0x03, 0x06,
                     0x03, 0x00, 0x26, 0x80, 0x3e, 0x00, 0x00, 0x5a, 0x75, 0xea, 0x88, 0xc8,
                     0xb4, 0x4c, 0xcd, 0x21}) == 1,
           "AH=52h leads to the memory blocks");
    // mov bx,cs / xor / ret: a near return from a COM program reaches INT 20h
    expect(run(box, {0xc3}) == 0, "COM return ends the program");
}

void divide_fault() {
    // The pushed return address of a divide fault is the DIV itself.
    // 100: mov ax,2500h; mov dx,011Ah; int 21h; xor cx,cx; mov ax,1; cwd
    // 10e: nop nop; 110: div cx; 112: mov ax,4c00h; int 21h; pad to 11a
    // 11a: pop ax (IP); mov ah,4ch; int 21h
    Sandbox box;
    const int code = run(box, {0xb8, 0x00, 0x25, 0xba, 0x1a, 0x01, 0xcd, 0x21, 0x31, 0xc9, 0xb8,
                               0x01, 0x00, 0x99, 0x90, 0x90, 0xf7, 0xf1, 0xb8, 0x00, 0x4c, 0xcd,
                               0x21, 0x90, 0x90, 0x90, 0x58, 0xb4, 0x4c, 0xcd, 0x21});
    expect(code == 0x10, "divide fault address, got " + std::to_string(code));
}

void timer_hook() {
    // Hook INT 8, chain to the BIOS, leave after five ticks.
    // 100: mov ax,3508h; int 21h; mov [200h],bx; mov [202h],es
    // 10d: mov ax,2508h; mov dx,0122h; int 21h; sti
    // 116: cmp byte [204h],5; jb 116h; mov ax,4c05h; int 21h
    // 122: inc byte cs:[204h]; jmp far cs:[200h]
    Sandbox box;
    const int code = run(box, {0xb8, 0x08, 0x35, 0xcd, 0x21, 0x89, 0x1e, 0x00, 0x02, 0x8c, 0x06,
                               0x02, 0x02, 0xb8, 0x08, 0x25, 0xba, 0x22, 0x01, 0xcd, 0x21, 0xfb,
                               0x80, 0x3e, 0x04, 0x02, 0x05, 0x72, 0xf9, 0xb8, 0x05, 0x4c, 0xcd,
                               0x21, 0x2e, 0xfe, 0x06, 0x04, 0x02, 0x2e, 0xff, 0x2e, 0x00, 0x02});
    expect(code == 5, "hooked timer chains to the BIOS");
}

void user_timer_hook() {
    // The BIOS timer interrupt raises INT 1Ch through the vector table.
    // 100: mov ax,251ch; mov dx,0110h; int 21h; sti; jmp $
    // 110: mov ax,4c07h; int 21h
    Sandbox box;
    expect(run(box, {0xb8, 0x1c, 0x25, 0xba, 0x10, 0x01, 0xcd, 0x21, 0xfb, 0xeb, 0xfe,
                     0x90, 0x90, 0x90, 0x90, 0x90, 0xb8, 0x07, 0x4c, 0xcd, 0x21}) == 7,
           "hooked INT 1Ch runs");
}

void test_registers() {
    // mov ebx,12345629h; mov tr6,ebx; xor ebx,ebx; mov ebx,tr6
    // mov al,bl; mov ah,4ch; int 21h
    Sandbox box;
    expect(run(box, {0x66, 0xbb, 0x29, 0x56, 0x34, 0x12, 0x0f, 0x26, 0xf3, 0x66, 0x31,
                     0xdb, 0x0f, 0x24, 0xf3, 0x88, 0xd8, 0xb4, 0x4c, 0xcd, 0x21}) == 0x29,
           "test register round trip");
}

void parse_file_name() {
    // mov si,0120h; mov di,0130h; mov ax,2901h; int 21h
    // mov ah,4ch; int 21h (AL is the parse result), text at 120h
    Sandbox box;
    Bytes code{0xbe, 0x20, 0x01, 0xbf, 0x30, 0x01, 0xb8, 0x01,
               0x29, 0xcd, 0x21, 0xb4, 0x4c, 0xcd, 0x21};
    auto parse = [&](std::string_view text, int result, std::string_view expected) {
        auto program = code;
        program.resize(0x20);
        program.insert(program.end(), text.begin(), text.end());
        program.resize(0x40);
        box.file("test.exe", program);
        jf2::Drive drive(box.game, box.state);
        jf2::Machine machine(drive, {});
        machine.start("TEST.EXE", "");
        std::uint32_t base = 0;
        for (std::uint32_t at = 0x1000; at < 0xa0000 && !base; at += 16)
            if (machine.read(at + 0x100, program.size()) == program)
                base = at;
        machine.run_until(100000);
        const auto fcb = machine.read(base + 0x130, 12);
        expect(machine.exited() && int(machine.exit_code()) == result &&
                   std::string(fcb.begin(), fcb.end()) == expected,
               "parse file name '" + std::string(text) + "'");
    };
    using namespace std::string_view_literals;
    parse("  vdata.exe 8", 0, "\0VDATA   EXE"sv);
    parse("c:a*.d?t", 1, "\3A???????D?T"sv);
    parse("", 0, "\0           "sv);
    parse("z:x", 255, "\x1aX          "sv);
}

void keyboard() {
    // mov ah,0; int 16h; mov ah,4ch; int 21h
    Sandbox box;
    const Bytes program{0xb4, 0x00, 0xcd, 0x16, 0xb4, 0x4c, 0xcd, 0x21};
    expect(run(box, program) == -1, "INT 16h waits");
    expect(run(box, program, [](auto &m) { m.key(0x1e, true); }) == 'a', "INT 16h key");
    expect(run(box, program,
               [](auto &m) {
                   m.key(0x2a, true);
                   m.key(0x1e, true);
               }) == 'A',
           "INT 16h shifted key");
}

void joystick() {
    // Count the reads until one axis bit falls, then return the count / 2.
    // 100: mov dx,201h; xor cx,cx; out dx,al
    // 106: in al,dx; test al,MASK; jz 10eh; inc cx; jmp 106h
    // 10e: shr cx,1; mov al,cl; mov ah,4ch; int 21h
    Sandbox box;
    auto axis = [&](std::uint8_t mask, double x, double y) {
        return run(box, {0xba, 0x01, 0x02, 0x31, 0xc9, 0xee, 0xec, 0xa8, mask, 0x74, 0x03,
                         0x41, 0xeb, 0xf8, 0xd1, 0xe9, 0x88, 0xc8, 0xb4, 0x4c, 0xcd, 0x21},
                   [&](auto &m) { m.joystick = {x, y, {}}; });
    };
    expect(axis(1, 0, 1) == 150, "joystick x center");
    expect(axis(2, 0, 1) == 225, "joystick y down");
    expect(axis(1, -1, 0) == 75, "joystick x left");

    // mov dx,201h; in al,dx; mov ah,4ch; int 21h
    const Bytes buttons{0xba, 0x01, 0x02, 0xec, 0xb4, 0x4c, 0xcd, 0x21};
    expect((run(box, buttons, [](auto &m) { m.joystick = {0, 0, {false, true}}; }) & 0x30) == 0x10,
           "second joystick button");
}

void gamepad() {
    // mov ah,0; int 16h; mov al,ah; mov ah,4ch; int 21h: the scan code
    Sandbox box;
    const Bytes program{0xb4, 0x00, 0xcd, 0x16, 0x88, 0xe0, 0xb4, 0x4c, 0xcd, 0x21};
    jf2::Gamepad pad;
    auto press = [&](std::string_view token) {
        return run(box, program, [&](auto &m) {
            jf2::PadState state;
            expect(state.set(token), "gamepad token");
            pad.update(m, state, 0.01);
            pad.update(m, {}, 0.01);
        });
    };
    expect(press("b") == 0x01 && press("back") == 0x01, "gamepad B and Back are Esc in the menus");
    expect(press("start") == -1, "gamepad Start is not for the game");
    expect(press("down") == 0x50, "gamepad D-pad is the arrow keys");
    expect(press("a") == -1, "gamepad A is no key where the mouse works");
    jf2::PadState state;
    expect(state.set("lx=-50") && state.left_x == -0.5, "gamepad axis");
    expect(!state.set("lx=101") && !state.set("lx=") && !state.set("q"), "bad gamepad token");
}

void controls() {
    using jf2::Action;
    using jf2::Pad;
    using jf2::PadButton;
    using Keys = jf2::Controls::Keys;
    jf2::Controls c;
    expect(c.pressed({Pad::back, false}) == Action::game_menu &&
               c.sent(Action::game_menu) == Keys{1},
           "Back is Esc");
    expect(!c.pressed({Pad::start, false}), "Start is not for the game");
    expect(c.pressed({Pad::b, true}) == Action::map, "RB+B is the map");
    // No button may have two meanings, nor any key, in any of the games.
    for (const auto rules :
         {jf2::Controls::Rules::first, jf2::Controls::Rules::second, jf2::Controls::Rules::third}) {
        c.rules = rules;
        for (unsigned i = 0; i < unsigned(Action::count); ++i) {
            const Action action{i};
            if (!c.available(action))
                continue;
            if (const auto button = c.button(action))
                expect(c.pressed(*button) == action, "a button for one action");
            expect(!jf2::key_token(c.keys(action)).starts_with("{key:}"), "keys have labels");
        }
    }
    c.rules = jf2::Controls::Rules::second;
    c.button(Action::fire, PadButton{Pad::x, false});
    expect(c.button(Action::next_weapon) == PadButton{Pad::a, false}, "buttons change places");
    c.button(Action::flare, {});
    c.key(Action::fire, 0x21); // F, which was for flares
    expect(c.keys(Action::fire) == Keys{0x21} && c.keys(Action::flare) == Keys{0x39} &&
               c.chosen(0x39) == Action::flare,
           "keys change places");
    c.key(Action::map, 0x47); // keypad 7
    c.invert_pitch = true;

    Sandbox box;
    jf2::Settings settings;
    settings.new_view = false;
    settings.cockpit = jf2::cockpit::Use::always;
    settings.g_forces = 2;
    settings.vr_g_forces = 1;
    settings.fov = 110;
    settings.controls = c;
    settings.save(box.root / "conf" / "settings.conf");
    jf2::Settings read;
    read.load(box.root / "conf" / "settings.conf");
    expect(!read.new_view && read.cockpit == settings.cockpit && read.g_forces == 2 &&
               read.vr_g_forces == 1 && read.fov == 110 &&
               read.controls.write() == c.write() && read.controls.invert_pitch &&
               read.controls.keys(Action::map) == Keys{0x47} &&
               !read.controls.button(Action::flare),
           "the settings keep the controls");
    for (const char *wrong : {"fov=59", "fov=121", "fov=", "fov=80x"}) {
        std::ofstream(box.root / "wrong.conf") << wrong << '\n';
        read.load(box.root / "wrong.conf");
        expect(read.fov == 110, "a wrong field of view is left out");
    }
    c.key(Action::fire, {});
    c.key(Action::flare, {});
    expect(c.keys(Action::fire) == Keys{0x39} && c.keys(Action::flare) == Keys{0x21},
           "keys go back to the game's");
    c.reset();
    expect(c.write().empty(), "after a reset nothing is left to save");
    for (const char *line : {"pad.fire=start", "pad.fire=rb", "pad.fire=q", "key.fire=esc",
                             "pad.=a", "key.fire", "nonsense=1"})
        c.read(line);
    expect(c.write().empty(), "bad lines have no effect");
}

// JFCON.DAT as shipped, but for what the port changes.
void first_joystick() {
    const auto data = jf2::calibrated_joystick(std::vector<std::uint8_t>(64));
    const auto word = [&](unsigned i) { return data.at(2 * i) | data.at(2 * i + 1) << 8; };
    expect(word(0) == 150 && word(1) == 450 && word(2) == 150 && word(3) == 450, "stick limits");
    expect(word(4) == 0x7f00 / 150 && word(7) == 0x7f00 / 150, "stick scale");
    expect(word(8) == 300 && word(9) == 300 && word(14) == 1, "stick center and switch");
    expect(jf2::calibrated_joystick(std::vector<std::uint8_t>(63)).empty(), "another JFCON.DAT");
}

// JF3.CFG: what the simulator makes of a stick at its limits, and which settings of
// earlier versions of the port are replaced.
void third_joystick() {
    auto data = jf2::third_game_settings();
    const auto value = [&](std::size_t at) { return int(data.at(at) | data.at(at + 1) << 8); };
    const auto set = [&](std::size_t at, int v) {
        data.at(at) = std::uint8_t(v);
        data.at(at + 1) = std::uint8_t(v >> 8);
    };
    expect(data.size() == 1108 && value(0xa0) == 1 && value(0xa8) == 1 && value(0xa4) == 0,
           "stick and rudder are on, the throttle is off");
    for (const std::size_t axis : {0xbc, 0xd8}) {
        expect(value(axis) == 150 && value(axis + 4) == 300 && value(axis + 8) == 450,
               "limits of the stick");
        const int raw = (150 * value(axis + 16) >> 8) - value(axis + 12) - 4;
        const int full = (raw / 2 * value(axis + 24)) >> 7;
        expect(full >= 125 && full <= 127, "all of the stick's way counts");
    }
    const auto present = data;
    expect(!jf2::update_third_joystick(data) && data == present, "present settings stay");

    set(0xa8, 0);
    for (const std::size_t axis : {0xbc, 0xd8}) {
        set(axis + 12, 9);
        set(axis + 24, 0x102);
    }
    for (const std::size_t axis : {0xf4, 0x110})
        for (const std::size_t field : {0, 4, 8, 16, 20})
            set(axis + field, 0);
    set(0x38c, 3); // something that the player chose
    auto chosen = data;
    expect(jf2::update_third_joystick(data) && value(0x38c) == 3, "earlier defaults are replaced");
    set(0x38c, value(0x38c) & 0);
    expect(data == present, "by the present ones");
    data = chosen;
    set(0xc0, 310); // calibrated by the player
    chosen = data;
    expect(!jf2::update_third_joystick(data) && data == chosen, "a calibration stays");
}

// In planar modes each pixel of a byte remembers who drew it.
void planar_layers() {
    jf2::Vga vga;
    vga.set_mode(0x0d);
    const auto graphics = [&](unsigned index, unsigned value) {
        vga.out(0x3ce, std::uint8_t(index));
        vga.out(0x3cf, std::uint8_t(value));
    };
    vga.out(0x3c4, 2);
    vga.out(0x3c5, 15);
    vga.drawing(jf2::Vga::Layer::world);
    vga.write(0, 0xff);
    vga.drawing(jf2::Vga::Layer::other);
    graphics(8, 0xf0); // the left four pixels
    vga.write(0, 0xff);
    auto layers = vga.layers();
    expect(layers[3] == jf2::Vga::Layer::other && layers[4] == jf2::Vga::Layer::world,
           "layers within a byte");
    graphics(5, 1); // copies pixels
    vga.read(0);
    vga.write(1, 0);
    layers = vga.layers();
    expect(layers[11] == jf2::Vga::Layer::other && layers[12] == jf2::Vga::Layer::world,
           "layers of copied pixels");
}

void exec_child() {
    // The child exits with 93h, the parent passes AH=4Dh's code on.
    // 100: mov sp,0400h; mov ah,4ah; mov bx,40h; int 21h
    // 10a: mov ax,4b00h; mov dx,0120h; mov bx,0130h; int 21h
    // 115: mov ah,4dh; int 21h; mov ah,4ch; int 21h
    Sandbox box;
    box.file("child.exe", {0xb8, 0x93, 0x4c, 0xcd, 0x21});
    Bytes parent{0xbc, 0x00, 0x04, 0xb4, 0x4a, 0xbb, 0x40, 0x00, 0xcd, 0x21,
                 0xb8, 0x00, 0x4b, 0xba, 0x20, 0x01, 0xbb, 0x30, 0x01, 0xcd,
                 0x21, 0xb4, 0x4d, 0xcd, 0x21, 0xb4, 0x4c, 0xcd, 0x21};
    parent.resize(0x20);
    for (char c : std::string("CHILD.EXE"))
        parent.push_back(std::uint8_t(c));
    parent.resize(0x50);
    expect(run(box, parent) == 0x93, "EXEC and child exit code");
    const auto skip = [](jf2::Machine &machine) { machine.skip_program("CHILD.EXE", 0x42); };
    expect(run(box, parent, skip) == 0x42, "skipped child");
}

void flight_setup() {
    Bytes list;
    for (const char c : std::string("FO000 COMBAT\r\nFO000   1 - One \r\nFO000   2 - Two\r\n~~\r\n"
                                    "FO000   3 - F-3 (easy) \r\n"))
        list.push_back(std::rotr(std::uint8_t(c ^ 0x90), 1));
    expect(jf2::mission_names(list) == std::vector<std::string>{"One", "Two", "F-3 (easy)"},
           "mission names");
    expect(jf2::find_aircraft("f18") == 2 && jf2::find_aircraft("F/A-18") == 2 &&
               jf2::find_aircraft("tomcat") == 0 && !jf2::find_aircraft("f-15"),
           "aircraft by name");
    expect(jf2::find_name(jf2::airport_names(), "san francisco") == 2 &&
               !jf2::find_name(jf2::airport_names(), "-"),
           "airport by name");

    Bytes roster(4 + 8 * 367);
    roster[0] = 2;
    roster[2] = 1; // the second pilot
    for (std::size_t i = 0; i < 367; ++i)
        roster[4 + 367 + i] = std::uint8_t(i % 251);
    jf2::FlightSetup setup{jf2::FlightSetup::mission};
    setup.number = 125;
    setup.aircraft = 0;
    setup.load = 1;
    const auto data = jf2::hand_over(setup, roster);
    expect(data.size() == 344 && data[0] == 1 && data[1] == 2 && data[8 + 23] == 23 &&
               data[0x20] == 125 && data[0x24] == 0 && data[0x26] == 255 && data[0x2e] == 6 &&
               data[0x30] == (675 & 255) && data[0x31] == 675 >> 8 && data[0x34] == 25 &&
               data[0x72] == 137 && data[343] == 366 % 251,
           "JF2Z.DAT");
    expect(jf2::start_mark(12) == 0x4e && jf2::start_mark(14) == 0x50, "mark for the hour");
    roster.pop_back();
    expect(jf2::hand_over(setup, roster).empty(), "roster of another version");
}

void state_overlay() {
    // Create a file and write two bytes; the game directory stays untouched.
    // 100: mov ah,3ch; xor cx,cx; mov dx,0120h; int 21h; mov bx,ax
    // 10b: mov ah,40h; mov cx,2; mov dx,0120h; int 21h; mov ax,4c00h; int 21h
    Sandbox box;
    Bytes program{0xb4, 0x3c, 0x31, 0xc9, 0xba, 0x20, 0x01, 0xcd, 0x21, 0x89, 0xc3, 0xb4, 0x40,
                  0xb9, 0x02, 0x00, 0xba, 0x20, 0x01, 0xcd, 0x21, 0xb8, 0x00, 0x4c, 0xcd, 0x21};
    program.resize(0x20);
    for (char c : std::string("ROSTER.DAT"))
        program.push_back(std::uint8_t(c));
    program.push_back(0);
    box.file("roster.dat", {'o', 'l', 'd'});
    expect(run(box, program) == 0, "file program exits");
    expect(slurp(box.game / "roster.dat") == "old", "original is unchanged");
    expect(slurp(box.state / "ROSTER.DAT") == "RO", "write goes to the state directory");

    jf2::Drive drive(box.game, box.state);
    expect(drive.load("c:\\roster.dat").size() == 2, "state copy hides the original");
    drive.remove("ROSTER.DAT");
    expect(!drive.exists("ROSTER.DAT"), "removed file is gone");
    expect(fs::exists(box.game / "roster.dat"), "removal leaves the original");
    bool refused = false;
    try {
        drive.exists("..\\secret");
    } catch (const jf2::DosError &) {
        refused = true;
    }
    expect(refused, "paths cannot leave the drive");
}

void video() {
    // Mode 13h, one pixel through the A0000 window.
    // mov ax,13h; int 10h; mov ax,0a000h; mov es,ax; mov byte es:[321],15; jmp $
    Sandbox box;
    box.file("test.exe", {0xb8, 0x13, 0x00, 0xcd, 0x10, 0xb8, 0x00, 0xa0, 0x8e, 0xc0, 0x26, 0xc6,
                          0x06, 0x41, 0x01, 0x0f, 0xeb, 0xfe});
    jf2::Drive drive(box.game, box.state);
    jf2::Machine machine(drive, {});
    machine.start("TEST.EXE", "");
    machine.run_until(50000);
    const auto image = machine.pixels();
    expect(machine.width() == 320 && machine.height() == 200, "mode 13h size");
    expect(image.at(321) == 0xffffffff && image.at(322) == 0xff000000, "mode 13h pixel");
}

void planar_write() {
    jf2::Vga vga;
    vga.set_mode(0x0d);
    auto index = [&](unsigned port, unsigned reg, unsigned value) {
        vga.out(std::uint16_t(port), std::uint8_t(reg));
        vga.out(std::uint16_t(port + 1), std::uint8_t(value));
    };
    index(0x3ce, 5, 2);    // write mode 2
    index(0x3ce, 8, 0x40); // second pixel only
    vga.read(0);
    vga.write(0, 11);
    expect(vga.pixel(1, 0) == 11 && vga.pixel(0, 0) == 0, "write mode 2 with bit mask");
}

void handle_count() {
    // mov bx,40; mov ax,6700h; int 21h; mov ax,[32h]; mov ah,4ch; int 21h
    Sandbox box;
    const int code = run(box, {0xbb, 0x28, 0x00, 0xb8, 0x00, 0x67, 0xcd, 0x21, 0xa1, 0x32, 0x00,
                               0xb4, 0x4c, 0xcd, 0x21});
    expect(code == 40, "AH=67h sets the handle count, got " + std::to_string(code));
}

Bytes read_bytes(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::uint64_t mix_bytes(const Bytes &data) {
    std::uint64_t mix = 0;
    for (const auto byte : data)
        mix = mix * 131 + byte;
    return mix;
}

std::optional<fs::path> first_present(std::initializer_list<fs::path> paths) {
    for (const auto &path : paths)
        if (fs::is_regular_file(path))
            return path;
    return {};
}

void expect_prefetch(const fs::path &path, std::uint64_t want, std::string_view first) {
    const auto image = read_bytes(path);
    const auto plain = jf2::decrypt_prefetch_stub(image);
    expect(plain.has_value(), "decrypts " + path.string());
    if (!plain)
        return;
    std::string head;
    for (std::size_t i = 0; i < 16 && i < plain->size(); ++i) {
        constexpr char digits[] = "0123456789abcdef";
        head += digits[(*plain)[i] >> 4];
        head += digits[(*plain)[i] & 15];
    }
    expect(plain->size() == image.size() && mix_bytes(*plain) == want && head == first,
           path.filename().string() + " plaintext, got " + head + " mix " +
               std::to_string(mix_bytes(*plain)));
    const auto again = read_bytes(path);
    expect(again.size() >= 3 && again[0] == 0xeb && again[1] == 0x33 && again[2] == 0x90,
           "source file stays encrypted: " + path.string());
}

void prefetch_stub() {
    expect(!jf2::decrypt_prefetch_stub(Bytes{0xe9, 0x4d, 0x1b}), "v1.05 entry is not a stub");
    const auto vdata = first_present({"local/jf2/VDATA.EXE", "../local/jf2/VDATA.EXE"});
    const auto edata = first_present({"local/jf2/EDATA.EXE", "../local/jf2/EDATA.EXE"});
    const auto cdata = first_present({"local/jf2/CDATA.EXE", "../local/jf2/CDATA.EXE"});
    const auto jf1 = first_present({"../jetfighter/EDATA.EXE", "../../jetfighter/EDATA.EXE"});
    if (!vdata && !edata && !cdata && !jf1) {
        std::cout << "prefetch golden skipped (no 1991 game files)\n";
        return;
    }
    if (vdata)
        expect_prefetch(*vdata, 0x9f61fb739b212c17, "e94d1ba9be45e4f3e6e4e4c4e464c91b");
    if (edata)
        expect_prefetch(*edata, 0xabf8df44561ac6d5, "e94d1b9f88e1d2ddd0d2d2f2d214f92d");
    if (cdata)
        expect_prefetch(*cdata, 0x64f583d71e7dcf42, "e94d1baabd4ee6f6e5e7e7c7e716ca18");
    if (jf1)
        expect_prefetch(*jf1, 0x70c5ca2b70838d9a, "e94d1b2433a1686f6b69694969444696");

    const fs::path *sample = nullptr;
    const char *head = nullptr;
    if (jf1) {
        sample = &*jf1;
        head = "\xe9\x4d\x1b\x24\x33\xa1\x68\x6f\x6b\x69\x69\x49\x69\x44\x46\x96";
    } else if (edata) {
        sample = &*edata;
        head = "\xe9\x4d\x1b\x9f\x88\xe1\xd2\xdd\xd0\xd2\xd2\xf2\xd2\x14\xf9\x2d";
    } else if (vdata) {
        sample = &*vdata;
        head = "\xe9\x4d\x1b\xa9\xbe\x45\xe4\xf3\xe6\xe4\xe4\xc4\xe4\x64\xc9\x1b";
    } else {
        sample = &*cdata;
        head = "\xe9\x4d\x1b\xaa\xbd\x4e\xe6\xf6\xe5\xe7\xe7\xc7\xe7\x16\xca\x18";
    }
    Sandbox box;
    const auto image = read_bytes(*sample);
    box.file("EDATA.EXE", image);
    jf2::Drive drive(box.game, box.state);
    jf2::Machine machine(drive, {});
    machine.start("EDATA.EXE", "");
    const auto memory = machine.read(0x10000, 0x90000);
    bool found = false;
    for (std::size_t i = 0; i + 16 <= memory.size(); ++i)
        if (std::equal(head, head + 16, reinterpret_cast<const char *>(memory.data() + i)))
            found = true;
    expect(found, "loaded COM image starts decrypted");
    const auto left = read_bytes(*sample);
    expect(left == image, "loading does not rewrite the game file");
}

void pit_rate() {
    jf2::Pit pit;
    pit.out(0x43, 0x36);
    pit.out(0x40, 0xa9);
    pit.out(0x40, 0x04); // 1193: about 1 kHz
    unsigned edges = 0;
    for (std::uint64_t left = jf2::Pit::frequency; left;) {
        const auto step = std::min(left, pit.until_irq());
        pit.advance(step);
        left -= step;
        edges += pit.pending();
        pit.acknowledge();
    }
    expect(edges == 1000, "PIT rate, got " + std::to_string(edges));
    expect(pit.take_audio().size() == 48000, "speaker sample count");
}

// A 32-bit program for the DPMI host. It faults twice, which its own handler
// gets over and counts, and asks DOS for its version through real mode.
void protected_mode() {
    Sandbox box;
    const Bytes code{0xb8, 0x87, 0x16, 0xcd, 0x2f, 0x09, 0xc0, 0x75, 0x46, 0x89, 0x3e, 0x62, 0x01,
                     0x8c, 0x06, 0x64, 0x01, 0xb8, 0x01, 0x00, 0xff, 0x1e, 0x62, 0x01, 0x72, 0x35,
                     0xb8, 0x03, 0x02, 0xb3, 0x0d, 0x8c, 0xc9, 0x66, 0xba, 0x54, 0x01, 0x00, 0x00,
                     0xcd, 0x31, 0xb8, 0xfc, 0xff, 0x8e, 0xe8, 0x8e, 0xe8, 0x1e, 0x07, 0x66, 0xbf,
                     0x66, 0x01, 0x00, 0x00, 0xb8, 0x00, 0x03, 0xbb, 0x21, 0x00, 0x31, 0xc9, 0xcd,
                     0x31, 0x72, 0x0b, 0xa0, 0x82, 0x01, 0x02, 0x06, 0x61, 0x01, 0xb4, 0x4c, 0xcd,
                     0x21, 0xb8, 0x63, 0x4c, 0xcd, 0x21, 0xfe, 0x06, 0x61, 0x01, 0x67, 0x66, 0x83,
                     0x44, 0x24, 0x0c, 0x02, 0x66, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                     0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                     0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                     0x00, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                     0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    box.file("test.exe", code);
    jf2::Drive drive(box.game, box.state, box.game); // only these have the host
    jf2::Machine machine(drive, {});
    machine.start("TEST.EXE", "");
    machine.run_until(1000000);
    const int result = machine.exited() ? int(machine.exit_code()) : -1;
    expect(result == 5 + 2,
           "DPMI: exceptions and simulated interrupts, got " + std::to_string(result));
}

void drive_tree() {
    Sandbox box;
    const auto cd = box.root / "cd";
    fs::create_directories(cd / "MOVIES");
    fs::create_directory(box.game / "USER");
    box.file("JF3X.EXE", {1});
    box.file("USER/pilot00.dat", {2});
    std::ofstream(cd / "MOVIES" / "INTRO.SMK") << "smk";
    jf2::Drive drive(box.game, box.state, cd);
    expect(drive.has_directories() && drive.present(3) && !drive.present(4), "drives C: and D:");
    expect(drive.exists("C:\\JF3\\USER\\PILOT00.DAT"), "file in a directory");
    drive.change_directory("user");
    expect(drive.exists("pilot00.dat") && drive.exists("..\\jf3x.exe"), "relative paths");
    expect(drive.exists("d:\\movies\\intro.smk"), "file on the CD");
    expect(drive.list("d:\\movies\\*.*").size() >= 1, "listing of the CD");
    const int fd = drive.create("new.dat", false);
    expect(fd >= 0 && fs::exists(box.state), "writes go to the state directory");
    ::close(fd);
    expect(drive.exists("C:\\JF3\\USER\\NEW.DAT") && !fs::exists(box.game / "USER" / "NEW.DAT"),
           "new files are not among the originals");
    bool failed = false;
    try {
        ::close(drive.create("d:\\movies\\new.dat", false));
    } catch (const jf2::DosError &) {
        failed = true;
    }
    expect(failed, "the CD is read-only");
}

// The CDs of Full Burn trade places, and all of them stay in reach.
void several_cds() {
    Sandbox box;
    std::vector<jf2::Drive::Cd> cds;
    for (const std::string name : {"1", "2", "3"}) {
        const auto cd = box.root / ("cd" + name);
        fs::create_directories(cd / "X");
        std::ofstream(cd / "X" / ("FILE" + name)) << name;
        cds.push_back({cd, "FULLBURN" + name});
    }
    jf2::Drive drive(box.game, box.state, "JFFB", cds);
    expect(drive.cd_count() == 3 && drive.present(5) && !drive.present(6), "a drive for each CD");
    expect(drive.exists("d:\\x\\file1") && drive.exists("f:\\x\\file3"), "files of all CDs");
    drive.insert("FULLBURN3");
    expect(drive.label(3) == "FULLBURN3" && drive.exists("d:\\x\\file3") &&
               drive.exists("e:\\x\\file2") && drive.exists("f:\\x\\file1"),
           "the CD that is asked for is in the first drive");
    drive.insert("OTHER");
    expect(drive.label(3) == "FULLBURN3", "an unknown CD changes nothing");
}

void sound_blaster() {
    Bytes memory(0x100000, 128);
    for (unsigned i = 0; i < 100; ++i)
        memory[0x20000 + i] = 228;
    jf2::SoundBlaster card(memory.data());
    using Card = jf2::SoundBlaster;
    card.out(Card::base + 6, 1);
    card.out(Card::base + 6, 0);
    expect(card.in(Card::base + 0xe) & 0x80 && card.in(Card::base + 0xa) == 0xaa, "DSP reset");
    // DMA channel 1: 200 bytes at 20000h, over and over
    for (const auto &[port, value] : std::initializer_list<std::pair<int, int>>{{0x0a, 5},
                                                                                {0x0c, 0},
                                                                                {0x0b, 0x59},
                                                                                {2, 0},
                                                                                {2, 0},
                                                                                {3, 199},
                                                                                {3, 0},
                                                                                {0x83, 2},
                                                                                {0x0a, 1}})
        card.out(std::uint16_t(port), std::uint8_t(value));
    // 8 bits unsigned at 10000 Hz, blocks of 100
    for (int value : {0x41, 10000 >> 8, 10000 & 255, 0xc6, 0, 99, 0})
        card.out(Card::base + 0xc, std::uint8_t(value));
    const auto wait = card.until_irq();
    expect(wait > jf2::Pit::frequency / 101 && wait < jf2::Pit::frequency / 99, "a block of 10 ms");
    card.advance(wait);
    expect(card.pending(), "interrupt at the end of a block");
    card.in(Card::base + 0xe);
    expect(!card.pending(), "acknowledged");
    const unsigned count = card.in(3) | unsigned(card.in(3)) << 8;
    expect(count == 99, "half of the DMA buffer is left, got " + std::to_string(count));
    card.advance(card.until_irq());
    const auto audio = card.take_audio();
    expect(audio.size() >= 1900 && audio[400] == 100 * 256 && audio[401] == audio[400],
           "sound of the first block");
    expect(audio.size() >= 1900 && audio[1600] == 0, "sound of the second block");
}

void governor() {
    // A computer that needs a hundredth of a step for each instruction per ms.
    const auto settle = [](jf2::Governor &g, double full_load, unsigned speed) {
        double worst = 0;
        for (int step = 0; step < 2000; ++step) {
            speed = g.update(speed / 1000.0 * full_load);
            if (step > 1000)
                worst = std::max(worst, speed / 1000.0 * full_load);
        }
        return std::pair(speed, worst);
    };
    jf2::Governor g(1000);
    expect(settle(g, 0.5, 1000).first == 1000, "a fast computer has the full speed");
    const auto [slow, load] = settle(g, 1.6, 1000);
    expect(slow > 400 && slow < 560 && load < 0.9,
           "a slow one keeps some time, got " + std::to_string(slow));
    expect(settle(g, 0.5, slow).first == 1000, "the full speed comes back");
}

void savestate() {
    // Reads a byte of a file, waits for eight ticks, and exits with the next byte.
    // 100: mov ax,3d00h; mov dx,132h; int 21h; mov bx,ax; mov cx,1; mov dx,200h; mov ah,3fh;
    // 112: int 21h; xor ax,ax; mov es,ax; mov di,es:[46ch]; add di,8
    // 120: cmp di,es:[46ch]; jne 120h; mov ah,3fh; int 21h; mov al,[200h]; mov ah,4ch; int 21h
    const Bytes code = {0xb8, 0x00, 0x3d, 0xba, 0x32, 0x01, 0xcd, 0x21, 0x89, 0xc3, 0xb9, 0x01,
                        0x00, 0xba, 0x00, 0x02, 0xb4, 0x3f, 0xcd, 0x21, 0x31, 0xc0, 0x8e, 0xc0,
                        0x26, 0x8b, 0x3e, 0x6c, 0x04, 0x83, 0xc7, 0x08, 0x26, 0x3b, 0x3e, 0x6c,
                        0x04, 0x75, 0xf9, 0xb4, 0x3f, 0xcd, 0x21, 0xa0, 0x00, 0x02, 0xb4, 0x4c,
                        0xcd, 0x21, 'D',  '.',  'B',  'I',  'N',  0};
    Sandbox box;
    box.file("test.exe", code);
    box.file("d.bin", {7, 42});
    jf2::Drive drive(box.game, box.state);
    jf2::Machine machine(drive, {});
    machine.start("TEST.EXE", "");
    machine.run_until(200000);
    expect(!machine.exited(), "the program waits");
    const auto state = machine.snapshot();
    const auto time = machine.now_us();
    const auto finish = [](jf2::Machine &of, const std::string &what) {
        of.run_until(1000000);
        expect(of.exited() && of.exit_code() == 42, what);
    };
    finish(machine, "the program ends after a snapshot");

    machine.restore(state);
    expect(!machine.exited() && machine.now_us() == time, "restore goes back in time");
    expect(machine.snapshot() == state, "a restored machine has the same state");
    finish(machine, "a restored program continues, with its file");

    jf2::Drive other_drive(box.game, box.state);
    jf2::Machine other(other_drive, {});
    other.start("TEST.EXE", "");
    other.restore(state);
    finish(other, "another machine continues the program");

    machine.restore(state);
    for (const std::size_t size : {std::size_t(0), state.size() / 2, state.size() - 1}) {
        bool refused = false;
        try {
            machine.restore({state.begin(), state.begin() + std::ptrdiff_t(size)});
        } catch (const std::runtime_error &) {
            refused = true;
        }
        expect(refused, "a savestate with an end missing is refused");
        expect(machine.snapshot() == state, "and leaves the machine as it was");
    }
    finish(machine, "which still runs");
}

void savestate_file() {
    Sandbox box;
    const auto path = box.root / "slots" / "slot-1.state";
    expect(!jf2::read_save_info(path), "an empty slot");
    Bytes state(100000);
    for (std::size_t i = 0; i < state.size(); ++i)
        state[i] = std::uint8_t(i * i >> 7);
    const std::vector<std::uint32_t> picture(jf2::SaveInfo::width * jf2::SaveInfo::height,
                                             0x123456);
    jf2::write_savestate(path, 5, 1234567890, picture, state);
    const auto info = jf2::read_save_info(path);
    expect(info && info->problem.empty() && info->time == 1234567890 && info->picture == picture,
           "time and picture of a savestate");
    expect(jf2::read_savestate(path, 5) == state, "a savestate comes back from its file");

    const auto refused = [&](std::uint32_t game) {
        try {
            jf2::read_savestate(path, game);
        } catch (const std::runtime_error &) {
            return true;
        }
        return false;
    };
    expect(refused(6), "a savestate of another game is refused");
    fs::resize_file(path, fs::file_size(path) - 10);
    expect(refused(5), "a truncated file is refused");
    std::ofstream(path, std::ios::binary) << "nonsense";
    expect(refused(5), "a file of something else is refused");
    const auto broken = jf2::read_save_info(path);
    expect(broken && !broken->problem.empty(), "and its slot says so");
}

} // namespace

// The CPU skips loops that wait for the vertical retrace, but not past its edges.
void retrace() {
    jf2::Vga vga;
    bool same = true;
    unsigned most = 0;
    for (unsigned from = 0; from < jf2::Vga::frame_us; ++from) {
        const unsigned stays = jf2::Vga::status_stays_us(from, 8);
        most = std::max(most, stays);
        for (unsigned t = 0; t <= stays; ++t)
            same = same && (vga.in(0x3da, from + t) & 8) == (vga.in(0x3da, from) & 8);
    }
    expect(same && most > jf2::Vga::frame_us / 2, "how long the retrace bit stays");
    expect(!jf2::Vga::status_stays_us(100, 9), "the horizontal blank does not stay");

    // Waits for the end and then the begin of 20 retraces.
    Sandbox box;
    std::uint64_t end = 0;
    box.file("test.exe", {0xb9, 20,   0,    0xba, 0xda, 0x03, 0xec, 0xa8, 0x08, 0x75, 0xfb, 0xec,
                          0xa8, 0x08, 0x74, 0xfb, 0xe2, 0xf4, 0xb8, 0x07, 0x4c, 0xcd, 0x21});
    jf2::Drive drive(box.game, box.state);
    jf2::Machine machine(drive, {});
    machine.start("TEST.EXE", "");
    while (!machine.exited() && end < 1000000)
        machine.run_until(end += 100);
    const auto wanted = 19 * jf2::Vga::frame_us + 412 * jf2::Vga::frame_us / 449;
    expect(machine.exited() && machine.exit_code() == 7 && machine.now_us() >= wanted &&
               machine.now_us() < wanted + 300,
           "waiting for 20 retraces took " + std::to_string(machine.now_us()) + " us");
}

void game_search() {
    Sandbox box;
    const auto put = [&](const char *name) {
        fs::create_directories((box.game / name).parent_path());
        std::ofstream(box.game / name) << "x";
    };
    for (const char *name : {"games/burn/CD1/JFFBX.DAT", "games/burn/CD2/OTHER.DAT", "games/one/jf.exe",
                             "games/two/JF2.EXE", "games/two/JF.EXE", "three/JF3X.EXE", ".old/JF.EXE"})
        put(name);
    const auto found = jf2::find_games(box.game);
    expect(found.size() == 4 && found[0].title == "JetFighter" && found[1].title == "JetFighter II" &&
               found[1].directory == box.game / "games/two" && found[2].title == "JetFighter III" &&
               found[3].directory == box.game / "games/burn",
           "games in the folders below");
    expect(jf2::find_games(box.game, 0).empty(), "nothing that deep");
}

int main() {
    for (auto test : {exit_code,       divide_fault,  timer_hook,   user_timer_hook, test_registers,
                      parse_file_name, keyboard,      joystick,     first_joystick,  third_joystick,
                      gamepad,         exec_child,    flight_setup, state_overlay,   video,
                      planar_write,    planar_layers, handle_count, prefetch_stub,   pit_rate,
                      protected_mode,  drive_tree,    several_cds,  sound_blaster,   governor,
                      retrace,         game_search,   savestate,    savestate_file,  controls})
        try {
            test();
        } catch (const std::exception &error) {
            expect(false, std::string("exception: ") + error.what());
        }
    if (!failures)
        std::cout << "all machine tests passed\n";
    return failures ? 1 : 0;
}
