// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "flight_setup.hpp"
#include "gamepad.hpp"
#include "governor.hpp"
#include "headset_wear.hpp"
#include "jetfighter1.hpp"
#include "jetfighter3.hpp"
#include "machine.hpp"
#include "platform.hpp"
#include "png.hpp"
#include "savestate.hpp"
#include "scene_capture.hpp"
#include "third_scene.hpp"
#include "vr_headset.hpp"
#ifdef JF2_SDL
#include "chooser.hpp"
#include "gl_presenter.hpp"
#include "menu.hpp"
#include "menu_help.hpp"
#include "sdl_host.hpp"
#include "settings.hpp"
#include "startup_report.h"
#include <SDL3/SDL.h>
#endif
#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <unistd.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace fs = std::filesystem;
namespace {

constexpr const char *usage = R"(Usage: jetfighter123 [OPTION]... [GAME_DIRECTORY]

Run the original JetFighter program files on an emulated CPU, with DOS,
the BIOS and the PC hardware replaced by SDL3. A directory with JF2.EXE
starts JetFighter II; one with JF.EXE and no JF2.EXE starts JetFighter I.
JetFighter I skips its startup screens when their picture files are absent.
One with JF3.EXE starts JetFighter III. It needs the files of the CD, either as
GAME_DIRECTORY itself or, next to an installed game, with --cd.
One with CD1 to CD4 starts JetFighter: Full Burn; what is said about JetFighter III
below is also true for that. Without a GAME_DIRECTORY the port looks for games in
the current directory, then next to the program.

Without one of the first four, the game starts with its title and menus:

  --instant             go straight into Instant Flight
  --mission MISSION     go straight into a combat mission, by number or name
  --free-flight PLACE   take off in Free Flight, from an airport or the carrier:
                        "los angeles", vandenberg, "san francisco", oakland,
                        moffett or constellation
  --approach PLACE      the same, but already in the air and about to land there
  --aircraft NAME       for these three: f-14, f-16, f-18, f-22 or f-23 (default);
                        JetFighter I has the first three (default f-14)
  --weapons LOAD        with --mission: its weapons load, such as "dogfight",
                        "ground attack" or "empty" (default: the first)
  --list-missions       print the missions, aircraft and loads, then exit
  --program FILE        program to start (default JF2.EXE, or JF.EXE for
                        JetFighter I)
  --args TEXT           its command line
  --cd DIR              the files of JetFighter III's CD, or the directory of CD1
                        to CD4 of Full Burn
  --cycles N            instructions per millisecond (default 12000; 100000 for
                        JetFighter III); fewer while the computer is too slow
  --flight-time HH:MM   time of day at which flights begin; Instant Flight by
                        itself takes 06:08 or 23:30, as chance has it
  --state-dir DIR       where the game's own writes go
                        (default $XDG_STATE_HOME/jetfighter123, on Windows
                        %APPDATA%\jetfighter123\state)
  --config-dir DIR      where the choices of the menu are kept
                        (default $XDG_CONFIG_HOME/jetfighter123, on Windows
                        %APPDATA%\jetfighter123\config)
  --show-paths          print these directories and exit
  --load-state FILE     go on from a savestate
  --native              start with the 3D view drawn with OpenGL 3.3 at the window's
                        resolution; without this and the next one the view is the
                        one last chosen in the menu, at first this
  --original            start with the 3D view of the original
  --gles                like --native with OpenGL ES 3.0, or 2.0 for the first two
                        games
  --stereo              the same for two eyes, side by side
  --vr                  the same on a headset, through OpenXR; Ctrl+R makes the
                        head's place and direction the seat's
  --cockpit WHERE       a model of the cockpit in place of the instrument panel's
                        picture: "headset" (default), "always" or "never"; without
                        this it is as chosen in the menu. Not in JetFighter III
  --g-forces LEVEL      how much the pilot's head moves in that model: "off",
                        "normal" or "strong", in the window and on a headset
  --fov DEGREES         field of view of the window with that model, 60 to 120
                        (default 90), measured across a shape of 16:9
  --no-opengl           a window without OpenGL, which has only the original's view
  -g, --geometry WxH    size of the window at the start; the view fills any shape
  -f, --fullscreen      start in full screen
  --square-pixels       do not stretch 320x200 to 4:3
  --mute                no sound
  --joystick NAME       use the first joystick whose name contains NAME, or
                        "none" (default: a gamepad, else the first joystick)

In the window, F12 opens the menu of the port, as does Start on a gamepad: savestates,
the view, the headset, and which buttons and keys do what. Alt+F12 switches
the view, and Alt+Enter toggles full screen. Ctrl+F12 is F12 for the game.

Diagnostics:
  --headless            no window; run as fast as possible, fixed clock
  --run-ms N            stop after N emulated milliseconds
  --key MS:KEY[:HOLD]   press KEY at MS for HOLD milliseconds (default 100)
  --click MS:X,Y[,B]    move the mouse to a point of the screen at MS and press
                        button B (1, the left one, or 2)
  --stick MS:X,Y[,B]    from MS on, hold a joystick at X,Y (percent, right and
                        down positive) with button B (1, 2 or 12) pressed
  --pad MS:STATE        from MS on, hold a gamepad in STATE: buttons and axes in
                        percent joined by +, as in rb+up+lx=-50, or "none"
  --screenshot MS:FILE  write a PNG
  --native-shot MS:FILE write a PNG of what --native shows
  --save-state MS:FILE  write a savestate
  --vr-sim YAW,PITCH,ROLL[,MM[,FOV]]
                        --vr without a headset: both eyes side by side, the head
                        turned by degrees to the right, up and clockwise, eyes MM
                        millimetres apart (64), FOV degrees of view (90)
  --scene-stats         report on the scenes behind --native at the end
  --dump MS:FILE        write the program's memory at MS, or earlier when the
                        program fails
  --wav FILE            record the sound output
  --trace               log DOS calls to stderr

  -h, --help            print this and exit
  -v, --version         print the version and exit
)";

struct Options {
    fs::path game, state, cd;
    bool show_paths = false;
    std::string program = "JF2.EXE", arguments, wav, joystick;
    unsigned cycles = 0;            // as the game needs
    std::optional<int> flight_time; // minutes of the day
    std::optional<jf2::FlightSetup> flight;
    std::string mission, aircraft, weapons;
    bool list_missions = false;
    std::uint64_t run_ms = 0;
    int width = 0, height = 0; // of the window
    bool headless = false, trace = false, fullscreen = false, square = false, mute = false;
    bool program_set = false, state_set = false, full_burn = false;
    std::optional<bool> native; // or what the settings say
    std::optional<jf2::cockpit::Use> cockpit; // the same
    std::optional<int> g_forces;              // the same, 0 to 2
    std::optional<int> fov;                   // the same
#ifdef JF2_GLES
    bool gles = true;
#else
    bool gles = false;
#endif
    bool opengl = true, needs_opengl = false; // for the window
    fs::path load_state;
    bool stereo = false, scene_stats = false, vr = false;
    std::optional<jf2::SimulatedHead> simulated_head;
    std::multimap<std::uint64_t, std::pair<std::uint16_t, bool>> keys; // by microsecond
    struct Mouse {
        int x, y, button;
        bool down;
    };
    std::multimap<std::uint64_t, Mouse> mouse;
    std::multimap<std::uint64_t, std::string> screenshots, native_shots, dumps, savestates;
    std::multimap<std::uint64_t, jf2::Joystick> sticks;
    std::multimap<std::uint64_t, jf2::PadState> pads;
};

struct UsageError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

std::uint64_t number(std::string_view text) {
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value > 1000000000)
        throw UsageError("not a valid number: '" + std::string(text) + "'");
    return value;
}

std::pair<std::uint64_t, std::string> timed(std::string_view text) {
    const auto colon = text.find(':');
    if (colon == text.npos || colon + 1 == text.size())
        throw UsageError("expected MS:VALUE, got '" + std::string(text) + "'");
    return {number(text.substr(0, colon)) * 1000, std::string(text.substr(colon + 1))};
}

void add_key(Options &options, std::uint64_t at, std::string_view name, std::uint64_t hold_us) {
    const auto code = jf2::key_by_name(name);
    if (!code)
        throw UsageError("unknown key: '" + std::string(name) + "'");
    options.keys.emplace(at, std::pair(*code, true));
    options.keys.emplace(at + hold_us, std::pair(*code, false));
}

jf2::Joystick stick(const std::string &text) {
    int x = 0, y = 0, buttons = 0, used = 0;
    const int fields = std::sscanf(text.c_str(), "%d,%d%n,%d%n", &x, &y, &used, &buttons, &used);
    if (fields < 2 || std::size_t(used) != text.size() || std::abs(x) > 100 || std::abs(y) > 100 ||
        (buttons != 0 && buttons != 1 && buttons != 2 && buttons != 12))
        throw UsageError("expected X,Y or X,Y,BUTTONS, got '" + text + "'");
    return {x / 100.0, y / 100.0, {buttons == 1 || buttons == 12, buttons >= 2}};
}

jf2::PadState pad(std::string_view text) {
    jf2::PadState state;
    while (text != "none") {
        const auto plus = text.find('+');
        if (!state.set(text.substr(0, plus)))
            throw UsageError("unknown gamepad state: '" + std::string(text) + "'");
        if (plus == text.npos)
            break;
        text.remove_prefix(plus + 1);
    }
    return state;
}

jf2::SimulatedHead head(const std::string &text) {
    jf2::SimulatedHead h;
    int used[3]{};
    std::sscanf(text.c_str(), "%lf,%lf,%lf%n,%lf%n,%lf%n", &h.yaw, &h.pitch, &h.roll, &used[0],
                &h.eye_distance, &used[1], &h.field, &used[2]);
    if (std::size_t(*std::max_element(used, used + 3)) != text.size() || text.empty() ||
        !(h.eye_distance >= 0 && h.eye_distance <= 10000) || !(h.field >= 10 && h.field <= 170))
        throw UsageError("expected YAW,PITCH,ROLL[,MM[,FOV]], got '" + text + "'");
    return h;
}

Options parse(int argc, char **argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        auto value = [&]() -> std::string {
            if (++i >= argc)
                throw UsageError(std::string(arg) + " needs a value");
            return argv[i];
        };
        auto fly = [&](jf2::FlightSetup::Kind kind) -> jf2::FlightSetup & {
            if (options.flight)
                throw UsageError("only one of --instant, --mission, --free-flight and --approach");
            return options.flight.emplace(jf2::FlightSetup{kind});
        };
        if (arg == "--instant")
            fly(jf2::FlightSetup::instant);
        else if (arg == "--mission") {
            fly(jf2::FlightSetup::mission);
            options.mission = value();
        } else if (arg == "--free-flight" || arg == "--approach") {
            auto &flight = fly(jf2::FlightSetup::free_flight);
            flight.landing = arg == "--approach";
            const std::string place = value();
            const auto airport = jf2::find_name(jf2::airport_names(), place);
            if (!airport)
                throw UsageError("unknown airport: '" + place + "'");
            flight.airport = *airport;
        } else if (arg == "--aircraft")
            options.aircraft = value();
        else if (arg == "--weapons")
            options.weapons = value();
        else if (arg == "--list-missions")
            options.list_missions = true;
        else if (arg == "--program") {
            options.program = value();
            options.program_set = true;
        } else if (arg == "--args")
            options.arguments = " " + value();
        else if (arg == "--cycles") {
            options.cycles = unsigned(number(value()));
            if (options.cycles < 100 || options.cycles > 1000000)
                throw UsageError("--cycles must be between 100 and 1000000");
        } else if (arg == "--flight-time") {
            const std::string text = value();
            int hour = 0, minute = 0, used = 0;
            if (std::sscanf(text.c_str(), "%2d:%2d%n", &hour, &minute, &used) != 2 ||
                std::size_t(used) != text.size() || hour < 0 || hour > 23 || minute < 0 ||
                minute > 59)
                throw UsageError("--flight-time expects HH:MM, got '" + text + "'");
            options.flight_time = hour * 60 + minute;
        } else if (arg == "--cd")
            options.cd = value();
        else if (arg == "--state-dir")
            jf2::platform::set_state_directory(value()), options.state_set = true;
        else if (arg == "--config-dir")
            jf2::platform::set_config_directory(value());
        else if (arg == "--show-paths")
            options.show_paths = true;
        else if (arg == "--geometry" || arg == "-g") {
            const std::string size(value());
            const auto x = size.find('x');
            if (x == size.npos)
                throw UsageError("expected WIDTHxHEIGHT, got '" + size + "'");
            const auto width = number(std::string_view(size).substr(0, x)),
                       height = number(std::string_view(size).substr(x + 1));
            if (width < 64 || height < 64 || width > 16384 || height > 16384)
                throw UsageError("the window cannot be " + size);
            options.width = int(width);
            options.height = int(height);
        } else if (arg == "--fullscreen" || arg == "-f")
            options.fullscreen = true;
        else if (arg == "--native")
            options.native = options.needs_opengl = true;
        else if (arg == "--original")
            options.native = false;
        else if (arg == "--no-opengl")
            options.opengl = false;
        else if (arg == "--gles")
            options.native = options.needs_opengl = options.gles = true;
        else if (arg == "--stereo")
            options.native = options.needs_opengl = options.stereo = true;
        else if (arg == "--cockpit") {
            const std::string where = value();
            using jf2::cockpit::Use;
            if (where != "never" && where != "headset" && where != "always")
                throw UsageError("--cockpit is never, headset or always, not '" + where + "'");
            options.cockpit = where == "never"     ? Use::never
                              : where == "headset" ? Use::headset
                                                   : Use::always;
        } else if (arg == "--fov") {
            const auto degrees = number(value());
            if (degrees < jf2::Settings::least_fov || degrees > jf2::Settings::most_fov)
                throw UsageError("--fov is from 60 to 120 degrees");
            options.fov = int(degrees);
        } else if (arg == "--g-forces") {
            const std::string level = value();
            if (level != "off" && level != "normal" && level != "strong")
                throw UsageError("--g-forces is off, normal or strong, not '" + level + "'");
            options.g_forces = level == "off" ? 0 : level == "normal" ? 1 : 2;
        } else if (arg == "--vr")
            options.native = options.needs_opengl = options.vr = true;
        else if (arg == "--vr-sim") {
            options.simulated_head = head(value());
            options.native = options.needs_opengl = options.vr = true;
        } else if (arg == "--load-state")
            options.load_state = value();
        else if (arg == "--save-state")
            options.savestates.insert(timed(value()));
        else if (arg == "--scene-stats")
            options.scene_stats = true;
        else if (arg == "--native-shot")
            options.native_shots.insert(timed(value()));
        else if (arg == "--square-pixels")
            options.square = true;
        else if (arg == "--mute")
            options.mute = true;
        else if (arg == "--headless")
            options.headless = true;
        else if (arg == "--run-ms")
            options.run_ms = number(value());
        else if (arg == "--key") {
            auto [at, name] = timed(value());
            std::uint64_t hold = 100;
            if (const auto colon = name.find(':', 1); colon != name.npos) {
                hold = number(std::string_view(name).substr(colon + 1));
                name.resize(colon);
            }
            add_key(options, at, name, hold * 1000);
        } else if (arg == "--click") {
            const auto [at, where] = timed(value());
            Options::Mouse m{0, 0, 1, false};
            char end = 0;
            if (const int n = std::sscanf(where.c_str(), "%d,%d,%d%c", &m.x, &m.y, &m.button, &end);
                (n != 2 && n != 3) || m.button < 1 || m.button > 2)
                throw UsageError("not a click: " + where);
            options.mouse.emplace(at, m);
            m.down = true;
            options.mouse.emplace(at + 100'000, m);
            m.down = false;
            options.mouse.emplace(at + 250'000, m);
        } else if (arg == "--stick") {
            const auto [at, position] = timed(value());
            options.sticks.emplace(at, stick(position));
        } else if (arg == "--pad") {
            const auto [at, state] = timed(value());
            options.pads.emplace(at, pad(state));
        } else if (arg == "--joystick")
            options.joystick = value();
        else if (arg == "--screenshot")
            options.screenshots.insert(timed(value()));
        else if (arg == "--dump")
            options.dumps.insert(timed(value()));
        else if (arg == "--wav")
            options.wav = value();
        else if (arg == "--trace")
            options.trace = true;
        else if (arg.starts_with("-"))
            throw UsageError("unknown option: " + std::string(arg));
        else if (options.game.empty())
            options.game = arg;
        else
            throw UsageError("more than one game directory");
    }
    if (options.show_paths)
        return options;
#ifdef JF2_SDL
    if (options.game.empty() && options.headless)
#else
    if (options.game.empty())
#endif
        throw UsageError("missing GAME_DIRECTORY");
    if (!(options.sticks.empty() && options.pads.empty()) && !options.headless)
        throw UsageError("--stick and --pad need --headless");
    if (!options.aircraft.empty()) {
        if (!options.flight || options.flight->kind == jf2::FlightSetup::instant)
            throw UsageError("--aircraft needs --mission, --free-flight or --approach");
        const auto type = jf2::find_aircraft(options.aircraft);
        if (!type)
            throw UsageError("unknown aircraft: '" + options.aircraft + "'");
        options.flight->aircraft = *type;
    }
    if (!options.weapons.empty()) {
        if (options.mission.empty())
            throw UsageError("--weapons needs --mission");
        std::vector<std::string_view> names;
        for (const auto &load : jf2::weapon_loads(options.flight->aircraft))
            names.push_back(load.name);
        const auto load = jf2::find_name(names, options.weapons);
        if (!load)
            throw UsageError("the aircraft has no weapons load '" + options.weapons + "'");
        options.flight->load = *load;
    }
    if (options.vr && (options.gles || options.stereo))
        throw UsageError("--vr goes with neither --gles nor --stereo");
    if (!options.opengl && options.needs_opengl)
        throw UsageError("--no-opengl goes with neither --native, --gles, --stereo nor --vr");
    if (options.headless && !options.run_ms && !options.list_missions)
        throw UsageError("--headless needs --run-ms");
    options.state = jf2::platform::state_directory();
    if (options.state.empty())
        throw UsageError("the home directory is not known; use --state-dir");
    return options;
}

void write_file(const std::string &path, std::span<const std::uint8_t> data) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
    if (!out.flush())
        throw std::runtime_error("cannot write " + path);
}

void write_wav(const std::string &path, std::span<const std::int16_t> samples) {
    std::vector<std::uint8_t> out;
    auto text = [&](std::string_view s) { out.insert(out.end(), s.begin(), s.end()); };
    auto put = [&](std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i)
            out.push_back(std::uint8_t(value >> (8 * i)));
    };
    const auto size = std::uint32_t(samples.size() * 2);
    text("RIFF"), put(size + 36, 4), text("WAVEfmt "), put(16, 4), put(1, 2), put(2, 2);
    put(48000, 4), put(48000 * 4, 4), put(4, 2), put(16, 2), text("data"), put(size, 4);
    for (auto sample : samples)
        put(std::uint16_t(sample), 2);
    write_file(path, out);
}

// The game comes set to the PC speaker. As long as nobody has changed the
// roster, make that AdLib, for its pilot and for the free places.
void default_to_adlib(const Options &options, jf2::Drive &drive) {
    constexpr std::size_t header = 4, record = 367, pilots = 8, sound = 25;
    std::vector<std::uint8_t> roster;
    try {
        roster = jf2::Drive(options.game, {}).load("ROSTER.DAT");
        if (roster.size() != header + pilots * record || drive.load("ROSTER.DAT") != roster)
            return;
    } catch (const jf2::DosError &) {
        return; // no roster, nothing to set
    }
    for (std::size_t i = 0; i < pilots; ++i)
        roster[header + i * record + sound] = 1;
    write_file((options.state / "ROSTER.DAT").string(), roster);
}

// JetFighter I comes with the joystick off. As long as nobody has saved other
// settings, make that the port's.
void default_to_joystick(const Options &options, jf2::Drive &drive) {
    std::vector<std::uint8_t> settings;
    try {
        settings = jf2::Drive(options.game, {}).load("JFCON.DAT");
        if (drive.load("JFCON.DAT") != settings)
            return;
    } catch (const jf2::DosError &) {
        return;
    }
    const auto data = jf2::calibrated_joystick(settings);
    if (data.empty())
        return;
    fs::create_directories(options.state);
    write_file((options.state / "JFCON.DAT").string(), data);
}

std::vector<std::string> missions(const jf2::Drive &drive) {
    return drive.exists("MTM.MD0") ? jf2::mission_names(drive.load("MTM.MD0"))
                                   : std::vector<std::string>{};
}

int list_missions(const jf2::Drive &drive) {
    const auto names = missions(drive);
    if (names.empty())
        throw std::runtime_error("no missions found; this needs JetFighter II v1.05wp");
    for (std::size_t i = 0; i < names.size(); ++i)
        std::cout << (i < 9 ? "  " : i < 99 ? " " : "") << i + 1 << "  " << names[i] << '\n';
    for (unsigned type = 0; type < jf2::aircraft_names().size(); ++type) {
        std::cout << '\n' << jf2::aircraft_names()[type] << ":\n";
        for (const auto &load : jf2::weapon_loads(type))
            std::cout << "  " << load.name << '\n';
    }
    return 0;
}

// Leaves the choices for the simulator where the menu program would. False if
// this is not v1.05wp, whose files are known.
bool prepare_flight(Options &options, jf2::Drive &drive) {
    auto &flight = *options.flight;
    const auto names = missions(drive);
    if (names.empty() || !drive.exists("ROSTER.DAT"))
        return false;
    if (flight.kind == jf2::FlightSetup::mission) {
        const std::vector<std::string_view> views(names.begin(), names.end());
        const std::string &wanted = options.mission;
        std::optional<unsigned> index;
        if (wanted.find_first_not_of("0123456789") == wanted.npos)
            index = unsigned(number(wanted)) - 1;
        else
            index = jf2::find_name(views, wanted);
        if (!index || *index >= names.size())
            throw UsageError("unknown mission: '" + wanted + "'; see --list-missions");
        flight.number = *index + 1;
        std::cerr << "mission " << flight.number << ": " << names[*index] << '\n';
    }
    const auto data = jf2::hand_over(flight, drive.load("ROSTER.DAT"));
    if (data.empty())
        return false;
    fs::create_directories(options.state);
    write_file((options.state / "JF2Z.DAT").string(), data);
    return true;
}

// JetFighter III is on a CD, and its programs may be on a hard disk as well.
bool is_third_game(const fs::path &game) { return !jf2::find_file(game, "JF3X.EXE").empty(); }
// So is its sequel Full Burn, on four CDs.
bool is_full_burn(const fs::path &game) { return !jf2::find_file(game, "JFFBX.DAT").empty(); }

// The CDs of Full Burn that are directories in this one. The first may be all there is.
std::vector<jf2::Drive::Cd> full_burn_cds(const fs::path &directory) {
    std::vector<jf2::Drive::Cd> cds;
    for (const std::string number : {"1", "2", "3", "4"})
        if (auto cd = jf2::find_file(directory, "CD" + number); fs::is_directory(cd))
            cds.push_back({std::move(cd), "FULLBURN" + number});
    return cds;
}

// Finds out where the third game and its sequel are. The directory of all CDs stands
// for the first one, which has the programs.
void find_third_game(Options &options) {
    if (const auto cds = full_burn_cds(options.game);
        !cds.empty() && !is_full_burn(options.game) && is_full_burn(cds[0].files)) {
        if (options.cd.empty())
            options.cd = options.game;
        options.game = cds[0].files;
    }
    options.full_burn = is_full_burn(options.game);
    // Its settings have the names of JetFighter III's.
    if (options.full_burn && !options.state_set)
        options.state /= "full-burn";
}

jf2::Drive open_drive(const Options &options) {
    if (options.full_burn) {
        auto cds = full_burn_cds(options.cd.empty() ? options.game : options.cd);
        if (cds.empty())
            throw UsageError("Full Burn needs its CDs; name the directory of CD1 to CD4 with --cd");
        return {options.game, options.state, "JFFB", std::move(cds)};
    }
    if (!is_third_game(options.game))
        return {options.game, options.state};
    if (options.cd.empty() && jf2::find_file(options.game, "MOVIES").empty())
        throw UsageError("this JetFighter III has no CD files; name them with --cd");
    return {options.game, options.state, options.cd.empty() ? options.game : options.cd};
}

void write_new(jf2::Drive &drive, std::string_view name, std::span<const std::uint8_t> data) {
    const int fd = drive.create(name, false);
    const bool written = ::write(fd, data.data(), data.size()) == ssize_t(data.size());
    if (::close(fd) || !written)
        throw std::runtime_error("cannot write " + std::string(name));
}

// What the installer of Full Burn would have written.
void default_full_burn_files(jf2::Drive &drive) {
    for (const auto &[name, text] : jf2::full_burn_files())
        if (!drive.exists(name))
            write_new(drive, name,
                      {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()});
}

// The launcher runs the installer when there are no settings.
void default_third_settings(jf2::Drive &drive) {
    std::vector<std::uint8_t> settings;
    if (drive.exists("JF3.CFG")) {
        settings = drive.load("JF3.CFG");
        if (!jf2::update_third_joystick(settings))
            return;
    } else
        settings = jf2::third_game_settings();
    write_new(drive, "JF3.CFG", settings);
}

// One start of a game, from the command line to its end.
class Session {
  public:
    explicit Session(Options given)
        : options(std::move(given)), drive(open_drive(options)), third(drive.has_directories()),
          machine(drive, prepare())
#ifdef JF2_SDL
          ,
          governor(options.cycles), slowest(options.cycles)
#endif
    {
        open_windows();
        begin();
    }
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    // Runs the machine for one of its pictures. False when it has ended.
    bool step();
#ifdef JF2_SDL
    // Instead, while the menu is open. False to quit.
    bool paused() const { return menu.open(); }
    bool pause();
    void present(); // shows the last one
    // Waits until it is due, or gives up on time that is lost. busy is how long the
    // computer worked on so many steps.
    void pace(std::chrono::duration<double, std::micro> busy, unsigned steps);
    bool moves_smoothly() const { return third; } // also between two steps
    bool behind() const { return starting || Clock::now() >= due(); }
#endif
    bool skipping() const { return starting; } // as fast as possible, without showing it
    int finish();

    using Clock = std::chrono::steady_clock;

  private:
    jf2::Machine::Config prepare();
    void open_windows();
    void begin();
    void make_captures();
    const jf2::Scene *captured() const {
        return third_capture ? third_capture->shown() : capture ? capture->shown() : nullptr;
    }
    std::vector<std::uint8_t> save() { return machine.snapshot(); }
    void load(const fs::path &path);
    std::vector<std::uint32_t> image(); // of the machine, without holes
    void write_state(const fs::path &path, std::vector<std::uint32_t> picture);
#ifdef JF2_SDL
    const jf2::Scene *shown() const { return native ? captured() : nullptr; }
    void handle_requests();
    void handle_headset();
    void choose_view(bool of_opengl);
    std::vector<std::uint32_t> snapshot(); // of the window, as for a savestate
    void open_menu();
    void open_slots(bool saving, std::size_t at = 0);
    jf2::MenuPage graphics_page();
    jf2::MenuPage controls_page();
    jf2::MenuPage bindings_page(bool of_pad);
    void save_settings();
    fs::path slot(std::size_t index) const;
    std::string game_title() const;
#endif
    Clock::time_point due() const { return origin + std::chrono::microseconds(machine.now_us()); }

    Options options;
    jf2::Drive drive;
    const bool third;
    std::optional<jf2::FlightStarter> starter;
    jf2::Machine::Config config;
    jf2::Machine machine;
#ifdef JF2_SDL
    std::unique_ptr<jf2::SdlHost> host;
    struct Video { // for pictures without a window
        Video() {
            if (!SDL_Init(SDL_INIT_VIDEO))
                throw std::runtime_error(SDL_GetError());
        }
        ~Video() { SDL_Quit(); }
    };
    std::optional<Video> video;
    std::unique_ptr<jf2::GlPresenter> offscreen;
    jf2::Governor governor;
    unsigned slowest, late = 0;
    jf2::Settings settings;
    jf2::cockpit::Use cockpit = jf2::cockpit::Use::headset;
    int g_forces = 1, vr_g_forces = 0, fov = 90;
    jf2::Menu menu;
    bool quit = false;
    jf2::HeadsetMode headset = jf2::HeadsetMode::off;
    bool headset_starts = false;        // and is not there yet
    std::vector<std::uint32_t> picture; // of the moment when the menu opened, for a savestate
#endif
    // Scenes of JetFighter III leave holes in the machine's picture, which stay for a
    // moment, or longer in its menu, when the scene is gone. This is what was there.
    bool holes = false;
    std::vector<std::uint32_t> backdrop;
    bool native = false;           // show the scenes
    std::uint32_t game_number = 0; // for savestates
    std::optional<jf2::SceneCapture> capture;
    std::optional<jf2::third::Capture> third_capture;
    std::uint64_t scenes = 0, last_scene = 0, imprecise = 0;
    jf2::Gamepad scripted;
    jf2::Controls scripted_controls;
    std::optional<jf2::PadState> pad;
    std::vector<std::int16_t> recording;
    Clock::time_point origin, began = Clock::now();
    std::uint64_t end = 0, frame = 0;
    bool starting = false;
};

jf2::Machine::Config Session::prepare() {
    if (!options.cycles)
        options.cycles = third ? 100000 : 12000;
    if (third) {
        if (options.flight || options.flight_time)
            throw UsageError("JetFighter III has no flight options; its missions are in its menu");
        if (!options.program_set)
            options.program = options.full_burn ? "FB.EXE" : "JF3.EXE";
        default_third_settings(drive);
        if (options.full_burn)
            default_full_burn_files(drive);
    } else if (!options.program_set && !drive.exists("JF2.EXE") && drive.exists("JF.EXE"))
        options.program = "JF.EXE";
    // The intro is three pictures. Without them the menu never appears;
    // "JF B" is the game's own way past that.
    if (options.arguments.empty() && drive.resolve(options.program) == "JF.EXE" &&
        !drive.exists("ELOGO6.PCC") && !drive.exists("EVEL2.PCC") && !drive.exists("SBOR.PCX"))
        options.arguments = " B";
    if (!third) {
        default_to_adlib(options, drive);
        default_to_joystick(options, drive);
    }
    if (options.flight && drive.resolve(options.program) == "JF.EXE") {
        auto &flight = *options.flight;
        if (flight.kind != jf2::FlightSetup::free_flight)
            throw std::runtime_error("JetFighter I has only --free-flight and --approach; its "
                                     "missions are in its menu, for a pilot who has qualified");
        if (options.aircraft.empty())
            flight.aircraft = 0;
        if (flight.aircraft >= jf2::first_game_aircraft)
            throw UsageError("JetFighter I has the F-14, F-16 and F/A-18");
        starter.emplace(flight, jf2::Game::jetfighter1);
    } else if (options.flight) {
        if (prepare_flight(options, drive))
            starter.emplace(*options.flight);
        else if (options.flight->kind == jf2::FlightSetup::instant && drive.exists("JF2.EXE")) {
            // The title ignores keys, so wait until the main menu is up.
            add_key(options, 2000000, "1", 100000);
            add_key(options, 16000000, "8", 100000);
        } else
            throw std::runtime_error("choosing the flight needs v1.05wp");
    }
    config.cycles_per_ms = options.cycles;
    config.trace = options.trace;
    config.sound_blaster = third;
    if (options.headless) {
        std::tm noon{};
        noon.tm_year = 91;
        noon.tm_mon = 5;
        noon.tm_mday = 7;
        noon.tm_hour = 12;
        noon.tm_isdst = -1;
        config.start_time = std::mktime(&noon);
    } else
        config.start_time = std::time(nullptr);
    return config;
}

void Session::open_windows() {
    native = options.native.value_or(false);
#ifdef JF2_SDL
    if (!options.headless) {
        settings.load(jf2::platform::config_directory() / "settings.conf");
        cockpit = options.cockpit.value_or(settings.cockpit);
        g_forces = options.g_forces.value_or(settings.g_forces);
        vr_g_forces = options.g_forces.value_or(settings.vr_g_forces);
        fov = options.fov.value_or(settings.fov);
        host = std::make_unique<jf2::SdlHost>(jf2::HostOptions{
            options.fullscreen, options.mute, options.square, options.opengl, options.needs_opengl,
            options.gles, options.stereo, options.vr, options.simulated_head, options.width,
            options.height, cockpit, g_forces, vr_g_forces, fov, options.joystick});
        native = host->presenter() && options.native.value_or(settings.new_view);
        headset_starts = options.vr;
        if (options.vr)
            headset = jf2::HeadsetMode::on;
    }
    if (!options.native_shots.empty()) {
        if (!host)
            video.emplace();
        jf2::GlPresenterOptions gl;
        gl.gles = options.gles;
        gl.stereo = options.stereo;
        gl.vr = options.vr; // without the headset, which the window may be using
        if (options.vr)
            gl.simulated_head = options.simulated_head.value_or(jf2::SimulatedHead{});
        gl.hidden = true;
        gl.square_pixels = options.square;
        gl.cockpit = options.cockpit.value_or(cockpit);
        gl.g_forces = options.g_forces.value_or(g_forces);
        gl.vr_g_forces = options.g_forces.value_or(vr_g_forces);
        gl.fov = options.fov.value_or(fov);
        gl.width = options.width ? options.width : options.stereo || options.vr ? 1920 : 960;
        gl.height = options.height ? options.height : options.vr ? 960 : options.square ? 600 : 720;
        offscreen = std::make_unique<jf2::GlPresenter>(gl);
    }
#else
    if (!options.headless)
        throw std::runtime_error("built without SDL3; only --headless is available");
#endif
}

void Session::begin() {
    machine.start(options.program, options.arguments);
    if (starter && drive.resolve(options.program) != "JF.EXE") {
        const std::tm now = jf2::platform::local_time(config.start_time);
        machine.poke16(0x500, jf2::start_mark(now.tm_hour));
        // The menu's exit code for a flight in VGA.
        machine.skip_program("JF2A.EXE", 0x93);
    }
    make_captures();
    if (capture)
        capture->flight_time = options.flight_time;
    const std::string program = drive.resolve(options.program);
    for (const std::string &name : {program, std::string("JF3X.EXE")})
        if (drive.exists(name))
            game_number = jf2::checksum(drive.load(name), game_number);
    scripted_controls.rules = third ? jf2::Controls::Rules::third
                              : machine.game() == jf2::Game::jetfighter1
                                  ? jf2::Controls::Rules::first
                                  : jf2::Controls::Rules::second;
#ifdef JF2_SDL
    settings.controls.rules = scripted_controls.rules;
#endif
    if (!options.load_state.empty())
        load(options.load_state);
    // The machine's clock is coarser than a microsecond and may stop one short.
    end = options.run_ms ? options.run_ms * 1000 - 1 : ~0ull;
    origin = Clock::now() - std::chrono::microseconds(machine.now_us());
}

void Session::make_captures() {
    if (!native && !options.scene_stats && options.native_shots.empty() && !options.flight_time)
        return;
    if (third && !third_capture)
        third_capture.emplace(machine,
                              options.full_burn || options.cd.empty() ? options.game : options.cd);
    else if (!third && !capture)
        capture.emplace(machine);
}

void Session::load(const fs::path &path) {
    auto state = jf2::read_savestate(path, game_number);
    // They know the machine as it was, and loading ends their watches.
    capture.reset();
    third_capture.reset();
    try {
        machine.restore(std::move(state));
    } catch (...) {
        make_captures();
        throw;
    }
    make_captures();
    starter.reset();
    starting = false;
    last_scene = 0;
    frame = machine.now_us() / jf2::Vga::frame_us;
    origin = Clock::now() - std::chrono::microseconds(machine.now_us());
#ifdef JF2_SDL
    if (host && host->presenter())
        host->presenter()->forget();
#endif
    if (const auto info = jf2::read_save_info(path); info && third) {
        holes = true;
        backdrop = info->picture;
    }
}

std::vector<std::uint32_t> Session::image() {
    auto pixels = machine.pixels();
    if (!holes)
        return pixels;
    constexpr std::uint8_t hole = jf2::third::Picture::world_color;
    const auto colors = machine.vga().indices();
    holes = !captured() && colors.size() == pixels.size() && !backdrop.empty() &&
            std::ranges::count(colors, hole) > std::ptrdiff_t(colors.size() / 100);
    if (!holes)
        return pixels;
    const std::size_t width = std::size_t(machine.width()), height = pixels.size() / width;
    for (std::size_t i = 0; i < pixels.size(); ++i)
        if (colors[i] == hole)
            pixels[i] = backdrop[i / width * jf2::SaveInfo::height / height * jf2::SaveInfo::width +
                                 i % width * jf2::SaveInfo::width / width];
    return pixels;
}

// A part of the picture in the shape of a savestate's, without steps.
std::vector<std::uint32_t> reduced(const std::vector<std::uint32_t> &from, int width, int height,
                                   bool crop) {
    constexpr int columns = jf2::SaveInfo::width, rows = jf2::SaveInfo::height;
    std::vector<std::uint32_t> to(std::size_t(columns) * rows);
    if (width < 1 || height < 1 || from.size() < std::size_t(width) * std::size_t(height))
        return to;
    const int w = crop ? std::max(1, std::min(width, height * columns / rows)) : width;
    const int h = crop ? std::max(1, std::min(height, width * rows / columns)) : height;
    const int left = (width - w) / 2, top = (height - h) / 2;
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column) {
            const int x0 = left + column * w / columns, y0 = top + row * h / rows;
            const int x1 = std::max(x0 + 1, left + (column + 1) * w / columns),
                      y1 = std::max(y0 + 1, top + (row + 1) * h / rows);
            unsigned sum[3]{}, count = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x, ++count)
                    for (int k = 0; k < 3; ++k)
                        sum[k] += from[std::size_t(y * width + x)] >> 8 * k & 255;
            for (int k = 0; k < 3; ++k)
                to[std::size_t(row * columns + column)] |= sum[k] / count << 8 * k;
        }
    return to;
}

void Session::write_state(const fs::path &path, std::vector<std::uint32_t> of_moment) {
    jf2::write_savestate(path, game_number, std::int64_t(std::time(nullptr)), std::move(of_moment),
                         save());
}

bool Session::step() {
    if (machine.exited() || machine.now_us() + 1 >= end)
        return false;
#ifdef JF2_SDL
    if (host && !host->poll(machine, menu, settings.controls))
        return false;
    if (host)
        handle_headset();
    if (host && !starting)
        handle_requests();
    if (paused())
        return true;
    // Only for a headset does it matter what is behind the player.
    const bool turns = host && !options.simulated_head
                           ? host->presenter() && host->presenter()->in_headset()
                           : options.vr;
    if (third_capture)
        third_capture->head_turns = turns;
    if (capture)
        capture->head_turns = turns;
#endif
            const auto now = machine.now_us();
            starting = starter && starter->update(machine);
            while (!options.keys.empty() && options.keys.begin()->first <= now) {
                const auto [code, down] = options.keys.begin()->second;
                machine.key(code, down);
                options.keys.erase(options.keys.begin());
            }
            while (!options.mouse.empty() && options.mouse.begin()->first <= now) {
                const auto m = options.mouse.begin()->second;
                machine.move_mouse((m.x + 0.5) / machine.width(), (m.y + 0.5) / machine.height());
                machine.mouse_button(unsigned(m.button - 1), m.down);
                options.mouse.erase(options.mouse.begin());
            }
            while (!options.sticks.empty() && options.sticks.begin()->first <= now) {
                machine.joystick = options.sticks.begin()->second;
                options.sticks.erase(options.sticks.begin());
            }
            while (!options.pads.empty() && options.pads.begin()->first <= now) {
                pad = options.pads.begin()->second;
                options.pads.erase(options.pads.begin());
            }
            if (pad)
                scripted.update(machine, *pad, jf2::Vga::frame_us / 1e6, scripted_controls);
            for (auto &[at, path] : options.screenshots)
                if (at <= now && !path.empty()) {
                    write_file(path, jf2::encode_png(unsigned(machine.width()),
                                                     unsigned(machine.height()), machine.pixels()));
                    path.clear();
                }
#ifdef JF2_SDL
            for (auto &[at, path] : options.native_shots)
                if (at <= now && !path.empty()) {
                    int width = 0, height = 0;
                    offscreen->draw(machine, image(), captured());
                    const auto picture = offscreen->pixels(width, height);
                    write_file(path, jf2::encode_png(unsigned(width), unsigned(height), picture));
                    path.clear();
                }
#endif
            for (auto &[at, path] : options.savestates)
                if (at <= now && !path.empty()) {
                    auto picture = reduced(image(), machine.width(), machine.height(), false);
#ifdef JF2_SDL
                    if (offscreen) {
                        int width = 0, height = 0;
                        offscreen->draw(machine, image(), captured());
                        const auto drawn = offscreen->pixels(width, height);
                        picture = reduced(drawn, width, height, true);
                    }
#endif
                    write_state(path, std::move(picture));
                    path.clear();
                }
            for (auto &[at, path] : options.dumps)
                if (at <= now && !path.empty()) {
                    write_file(path, machine.memory());
                    std::cerr << "dump " << path << ": " << machine.describe_cpu() << '\n';
                    path.clear();
                }

            // Stop where the display ends and vertical blanking begins. That
            // is when a frame is complete for guests that draw in the blank.
            const auto target = ++frame * jf2::Vga::frame_us + jf2::Vga::frame_us * 400 / 449;
            try {
                machine.run_until(std::min<std::uint64_t>(target, end));
            } catch (const std::exception &) {
                for (const auto &[at, path] : options.dumps) // of the state it failed in
                    if (!path.empty())
                        write_file(path, machine.memory());
                throw;
            }
            if (capture)
                capture->update();
            if (third_capture)
                third_capture->update();
            const jf2::Scene *scene = captured();
            if (options.scene_stats && scene && scene->number != last_scene) {
                last_scene = scene->number;
                imprecise += scene->stats.camera_error >= 0.03;
                if (scenes++ % 50 == 0 && scene->third) {
                    std::size_t corners = 0;
                    std::set<std::uint32_t> textures;
                    const auto count = [&](const jf2::TexturedList &list) {
                        for (const auto &[batch, vertices] : list.triangles) {
                            corners += vertices.size();
                            textures.insert(batch.texture);
                        }
                    };
                    count(scene->third->list);
                    for (const auto &piece : scene->third->pieces)
                        count(*piece.list);
                    std::cerr << "scene " << scene->number << " at " << machine.now_us() / 1000
                              << " ms: " << corners / 3 << " triangles of " << textures.size()
                              << " textures\n";
                } else if (scenes % 50 == 1)
                    std::cerr << "scene " << scene->number << " at " << machine.now_us() / 1000
                              << " ms: " << scene->stats.objects << " objects, " << scene->stats.terrain
                              << " terrain polygons, " << scene->stats.other << " others, "
                              << scene->list.primitives.size() << " primitives, camera error "
                              << scene->stats.camera_error << '\n';
            }
    const auto audio = machine.take_audio();
    if (!options.wav.empty())
        recording.insert(recording.end(), audio.begin(), audio.end());
#ifdef JF2_SDL
    if (host && !starting)
        host->play(audio);
#endif
    return true;
}

#ifdef JF2_SDL
void Session::present() {
    if (host && !starting)
        host->present(machine, image(), shown(), due());
}

void Session::handle_headset() {
    if (!host->presenter())
        return;
    const auto news = host->presenter()->headset_news();
    if (!news)
        return;
    if (news->failed && options.vr && headset_starts)
        throw std::runtime_error(news->text);
    headset_starts = false;
    headset = news->mode;
    if (!paused())
        return;
    if (menu.title() == "GRAPHICS")
        menu.replace(graphics_page());
    // The first of the reasons fits into the line. The log has all of it.
    std::string text = news->text;
    if (text.size() > 64)
        text.resize(std::min(text.size(), text.find_first_of(";,")));
    menu.message = text.substr(0, 70);
}

void Session::handle_requests() {
    switch (host->request()) {
    case jf2::SdlHost::Request::menu:
        open_menu();
        break;
    case jf2::SdlHost::Request::view:
        choose_view(!native);
        break;
    case jf2::SdlHost::Request::none:
        break;
    }
}

void Session::choose_view(bool of_opengl) {
    if (!host->presenter() || of_opengl == native)
        return;
    native = of_opengl;
    if (third && !native) {
        // It keeps the game from drawing the world.
        holes = true;
        backdrop = paused() ? picture : snapshot();
        third_capture.reset();
    }
    make_captures();
    if (third)
        host->presenter()->forget();
    else if (paused()) // else it is soon shown anyway
        present();
    settings.new_view = native;
    save_settings();
}

void Session::save_settings() {
    try {
        settings.save(jf2::platform::config_directory() / "settings.conf");
    } catch (const std::exception &error) {
        std::cerr << "jetfighter123: " << error.what() << '\n';
        menu.message = "The settings cannot be saved";
    }
}

std::string Session::game_title() const {
    return options.full_burn ? "JETFIGHTER: FULL BURN"
           : third           ? "JETFIGHTER III"
           : drive.resolve(options.program).find("JF.EXE") != std::string::npos ? "JETFIGHTER"
                                                                                : "JETFIGHTER II";
}

std::vector<std::uint32_t> Session::snapshot() {
    int width = 0, height = 0;
    const auto window = host->snapshot(width, height);
    return window.empty() ? reduced(image(), machine.width(), machine.height(), false)
                          : reduced(window, width, height, host->presenter());
}

void Session::open_menu() {
    using jf2::MenuItem;
    host->release(machine);
    picture = snapshot();
    jf2::MenuPage page{game_title(), {}};
    page.items.push_back({.text = "Continue", .select = [this] { menu.close(); }});
    page.items.push_back({.text = "Load state", .select = [this] { open_slots(false); }});
    page.items.push_back({.text = "Save state", .select = [this] { open_slots(true); }});
    page.items.push_back({.text = "Graphics", .select = [this] { menu.push(graphics_page()); }});
    page.items.push_back({.text = "Controls", .select = [this] { menu.push(controls_page()); }});
    page.items.push_back({.text = "Full screen",
                          .value = [this] { return host->fullscreen() ? "on" : "off"; },
                          .change = [this](int) { host->fullscreen(!host->fullscreen()); }});
    page.items.push_back(
        {.text = "About", .select = [this] {
             jf2::MenuPage about{"ABOUT", {}};
             about.items.push_back({.text = "JetFighter123", .value = [] { return JF2_VERSION; }});
             about.items.push_back({.text = "License", .value = [] { return "GPL-3.0-or-later"; }});
             about.items.push_back({.text = "Back", .select = [this] { menu.pop(); }});
             about.at = 2;
             menu.push(std::move(about));
         }});
    page.items.push_back({.text = "Quit", .select = [this] { quit = true; }});
    menu.push(std::move(page));
}

jf2::MenuPage Session::graphics_page() {
    using jf2::HeadsetMode;
    jf2::MenuPage page{"GRAPHICS", {}};
    if (!host->presenter()) {
        page.items.push_back({.text = "3D view", .value = [] { return "original (no OpenGL)"; }});
        page.items.push_back({.text = "Back", .select = [this] { menu.pop(); }});
        return page;
    }
    page.items.push_back({.text = "3D view",
                          .value = [this] { return native ? "OpenGL" : "original"; },
                          .change = [this](int) { choose_view(!native); }});
    if (!third)
        page.items.push_back({.text = "3D cockpit",
                              .value =
                                  [this] {
                                      using jf2::cockpit::Use;
                                      return cockpit == Use::never     ? "off"
                                             : cockpit == Use::headset ? "headset only"
                                                                       : "on";
                                  },
                              .change =
                                  [this](int step) {
                                      cockpit = jf2::cockpit::Use((int(cockpit) + step + 3) % 3);
                                      settings.cockpit = cockpit;
                                      host->presenter()->cockpit(cockpit);
                                      if (paused())
                                          present();
                                      save_settings();
                                  }});
    const bool headsets = !options.gles && (jf2::VrHeadset::supported() || options.simulated_head);
    // Of the pilot's head in the 3D cockpit.
    const auto forces = [this](std::string text, int &now, int &kept,
                               std::array<const char *, 3> names) {
        return jf2::MenuItem{.text = std::move(text),
                             .value = [&now, names] { return names[std::size_t(now)]; },
                             .change =
                                 [this, &now, &kept](int step) {
                                     kept = now = (now + step + 3) % 3;
                                     host->presenter()->g_forces(g_forces, vr_g_forces);
                                     if (paused())
                                         present();
                                     save_settings();
                                 }};
    };
    if (!third) {
        page.items.push_back({.text = "Field of view",
                              .value = [this] { return std::to_string(fov) + " degrees"; },
                              .change =
                                  [this](int step) {
                                      using jf2::Settings;
                                      fov = (fov + 5) / 10 * 10 + 10 * step;
                                      if (fov > Settings::most_fov)
                                          fov = Settings::least_fov;
                                      else if (fov < Settings::least_fov)
                                          fov = Settings::most_fov;
                                      settings.fov = fov;
                                      host->presenter()->fov(fov);
                                      if (paused())
                                          present();
                                      save_settings();
                                  }});
        page.items.push_back(forces("G-forces and shaking", g_forces, settings.g_forces,
                                    {"off", "normal", "strong"}));
        if (headsets)
            page.items.push_back(forces("G-forces on the headset", vr_g_forces,
                                        settings.vr_g_forces, {"off", "gentle", "normal"}));
    }
    if (headsets) {
        page.items.push_back({.text = "VR headset",
                              .value =
                                  [this] {
                                      return headset == HeadsetMode::off  ? "off"
                                             : headset == HeadsetMode::on ? "on"
                                                                          : "auto";
                                  },
                              .change =
                                  [this](int step) {
                                      headset = HeadsetMode((int(headset) + step + 3) % 3);
                                      menu.message = headset == HeadsetMode::off
                                                         ? ""
                                                         : "Starting the headset ...";
                                      host->presenter()->headset(headset);
                                  }});
        if (headset != HeadsetMode::off)
            page.items.push_back({.text = "Recenter the headset (Ctrl+R)", .select = [this] {
                                      host->presenter()->recenter();
                                      menu.message = "The seat is where your head is now";
                                  }});
    }
    page.items.push_back({.text = "Back", .select = [this] { menu.pop(); }});
    return page;
}

jf2::MenuPage Session::controls_page() {
    jf2::Controls &controls = settings.controls;
    jf2::MenuPage page{"CONTROLS", {}};
    page.items.push_back({.text = "Gamepad", .select = [this] { menu.push(bindings_page(true)); }});
    page.items.push_back(
        {.text = "Keyboard", .select = [this] { menu.push(bindings_page(false)); }});
    page.items.push_back({.text = "Invert the stick's up and down",
                          .value = [&controls] { return controls.invert_pitch ? "on" : "off"; },
                          .change =
                              [this, &controls](int) {
                                  controls.invert_pitch = !controls.invert_pitch;
                                  save_settings();
                              }});
    page.items.push_back({.text = "Reset all controls", .select = [this, &controls] {
                              const std::string question = "Select again to reset all controls.";
                              if (menu.answered != question) {
                                  menu.message = question;
                                  return;
                              }
                              controls.reset();
                              menu.message = "The controls are as at first";
                              save_settings();
                          }});
    page.items.push_back({.text = "Back", .select = [this] { menu.pop(); }});
    return page;
}

// The player's choices for a flight. They are the same for all games.
jf2::MenuPage Session::bindings_page(bool of_pad) {
    jf2::Controls &controls = settings.controls;
    jf2::MenuPage page{of_pad ? "GAMEPAD" : "KEYBOARD", {}};
    page.help = host->uses_gamepad()
                    ? "{pad:a} change{gap}{pad:y} " + std::string(of_pad ? "none" : "reset") +
                          "{gap}{pad:b} back"
                    : "Enter: change{gap}Delete: " + std::string(of_pad ? "none" : "reset") +
                          "{gap}Esc: back";
    for (unsigned i = 0; i < unsigned(jf2::Action::count); ++i) {
        const auto action = jf2::Action(i);
        if (!controls.available(action))
            continue;
        const std::string label = jf2::Controls::label(action);
        jf2::MenuItem item{.text = label};
        if (of_pad) {
            item.value = [&controls, action] { return jf2::pad_token(controls.button(action)); };
            item.select = [this, &controls, action, label] {
                if (!host->has_gamepad()) {
                    menu.message = "There is no gamepad";
                    return;
                }
                menu.message = label + ": press a button, or hold {pad:rb} and press one";
                menu.on_button = [this, &controls, action](jf2::PadButton button) {
                    controls.button(action, button);
                    menu.message.clear();
                    save_settings();
                };
            };
            item.clear = [this, &controls, action] {
                controls.button(action, {});
                save_settings();
            };
        } else {
            item.value = [&controls, action] { return jf2::key_token(controls.keys(action)); };
            item.select = [this, &controls, action, label] {
                menu.message = label + ": press a key, or Esc to leave it";
                menu.on_key = [this, &controls, action](std::uint16_t code) {
                    controls.key(action, code);
                    menu.message.clear();
                    save_settings();
                };
            };
            item.clear = [this, &controls, action] {
                controls.key(action, {});
                save_settings();
            };
        }
        page.items.push_back(std::move(item));
    }
    page.items.push_back({.text = "Back", .select = [this] { menu.pop(); }});
    return page;
}

// Those of each game, and of each of its versions, are apart.
fs::path Session::slot(std::size_t index) const {
    std::string name = drive.resolve(options.program);
    name = name.substr(name.find_last_of("\\:") + 1);
    name = name.substr(0, name.find('.'));
    std::ranges::transform(name, name.begin(), [](char c) { return char(std::tolower(c)); });
    char number[16];
    std::snprintf(number, sizeof number, "-%08x", unsigned(game_number));
    return options.state / "savestates" / (name + number) /
           ("slot-" + std::to_string(index + 1) + ".state");
}

void Session::open_slots(bool saving, std::size_t at) {
    constexpr std::size_t slots = 10;
    jf2::MenuPage page{saving ? "SAVE STATE" : "LOAD STATE", {}};
    for (std::size_t i = 0; i < slots; ++i) {
        auto info = jf2::read_save_info(slot(i));
        std::string note = "empty";
        if (info && !info->problem.empty())
            note = "not usable";
        else if (info) {
            const std::tm when = jf2::platform::local_time(std::time_t(info->time));
            char text[32];
            std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", &when);
            note = text;
        }
        const std::string name = "Slot " + std::to_string(i + 1);
        jf2::MenuItem item{.text = name, .value = [note] { return note; }};
        if (info)
            item.picture = std::move(info->picture);
        const auto attempt = [this](const auto &action) {
            try {
                action();
                return true;
            } catch (const std::exception &error) {
                std::cerr << "jetfighter123: " << error.what() << '\n';
                std::string text = error.what();
                if (!text.empty())
                    text[0] = char(std::toupper(text[0]));
                menu.message = text.substr(0, 70);
                return false;
            }
        };
        if (saving)
            item.select = [this, i, name, attempt, used = info.has_value()] {
                const std::string question = name + " is in use. Select again to replace it.";
                if (used && menu.answered != question) {
                    menu.message = question;
                    return;
                }
                if (attempt([&] { write_state(slot(i), picture); })) {
                    menu.pop();
                    open_slots(true, i);
                    menu.message = name + " saved";
                }
            };
        else if (info)
            item.select = [this, i, attempt] {
                if (attempt([&] { load(slot(i)); }))
                    menu.close();
            };
        page.items.push_back(std::move(item));
    }
    page.at = at;
    menu.push(std::move(page));
}

bool Session::pause() {
    if (!host->poll(machine, menu, settings.controls) || quit)
        return false;
    host->request(); // no second menu
    handle_headset();
    if (!paused()) {
        host->show_menu(nullptr);
        host->release(machine);
        machine.take_audio();
        origin = Clock::now() - std::chrono::microseconds(machine.now_us());
        return true;
    }
    menu.help = host->menu_help();
    menu.faces = host->faces();
    menu.room = host->menu_room();
    menu.boxes = jf2::menu_help(settings.controls, host->uses_gamepad(), menu.room);
    host->show_menu(menu.draw());
#ifndef __EMSCRIPTEN__
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
    return true;
}

void Session::pace(std::chrono::duration<double, std::micro> busy, unsigned steps) {
    if (!host)
        return;
    if (starting) {
        origin = Clock::now() - std::chrono::microseconds(machine.now_us());
        return;
    }
    const unsigned speed = governor.update(busy.count() / jf2::Vga::frame_us / steps);
    machine.speed(speed);
    slowest = std::min(slowest, speed);
    const auto now = Clock::now();
    late += now > due() + std::chrono::milliseconds(40); // of sound there are 60
    if (now - due() > std::chrono::milliseconds(200))
        origin = now - std::chrono::microseconds(machine.now_us());
#ifndef __EMSCRIPTEN__ // The browser calls again.
    else if (now < due())
        std::this_thread::sleep_until(due());
#endif
}
#endif

int Session::finish() {
    if (options.scene_stats) {
#ifdef JF2_SDL
        if (host)
            std::cerr << "at least " << slowest << " instructions per ms, " << late << " of "
                      << frame << " steps late\n";
#endif
        std::cerr << scenes << " scenes, " << imprecise << " without a precise camera\n";
        for (const std::string &problem :
             third_capture ? third_capture->take_problems() : capture->take_problems())
            std::cerr << "problem: " << problem << '\n';
    }
    if (!options.wav.empty())
        write_wav(options.wav, recording);
    if (options.headless) {
        const double wall = std::chrono::duration<double>(Clock::now() - began).count();
        std::cerr << "ran " << double(machine.now_us()) / 1e6 << " s in " << wall << " s, mode "
                  << std::hex << machine.video_mode() << std::dec << ", " << machine.describe_cpu()
                  << '\n';
    }
    return machine.exited() ? int(machine.exit_code()) : 0;
}

#ifdef __EMSCRIPTEN__
EM_JS(void, game_ended, (int code), { Module.gameEnded(code); })

// Called for each picture of the display.
void browser_turn(void *user) {
    auto *const session = static_cast<Session *>(user);
    int code = 1;
    try {
        const auto begin = Session::Clock::now();
        const auto worked = [&] { return Session::Clock::now() - begin; };
        if (session->paused()) {
            if (session->pause())
                return;
            session->finish();
            emscripten_cancel_main_loop();
            delete session;
            game_ended(0);
            return;
        }
        // The machine shows 70 pictures a second, and one that is too slow for that
        // must leave time to the page.
        unsigned steps = 0;
        bool running = true;
        while (running && !session->paused() && session->behind() &&
               worked() < std::chrono::milliseconds(30)) {
            running = session->step();
            ++steps;
        }
        if (running) {
            if (session->paused())
                return;
            if (steps || session->moves_smoothly())
                session->present();
            if (steps)
                session->pace(worked(), steps);
            return;
        }
        code = session->finish();
    } catch (const std::exception &error) {
        std::cerr << "jetfighter123: " << error.what() << '\n';
    }
    emscripten_cancel_main_loop();
    delete session;
    game_ended(code);
}
#endif

int run(Options options) {
#ifdef JF2_SDL
    if (options.game.empty())
        options.game = jf2::choose_game(options.fullscreen);
    if (options.game.empty())
        return 1;
#endif
    find_third_game(options);
    if (options.list_missions) {
        const jf2::Drive drive = open_drive(options);
        if (drive.has_directories())
            throw UsageError("JetFighter III has no flight options; its missions are in its menu");
        return list_missions(drive);
    }
#ifdef __EMSCRIPTEN__
    // Does not return. The page is loaded again for another game.
    emscripten_set_main_loop_arg(browser_turn, new Session(std::move(options)), 0, true);
    return 0;
#else
    Session session(std::move(options));
    for (;;) {
        [[maybe_unused]] const auto begin = Session::Clock::now();
#ifdef JF2_SDL
        if (session.paused()) {
            if (!session.pause())
                break;
            continue;
        }
#endif
        if (!session.step())
            break;
#ifdef JF2_SDL
        if (session.paused())
            continue;
        session.present();
        session.pace(Session::Clock::now() - begin, 1);
#endif
    }
    return session.finish();
#endif
}

} // namespace

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            std::cout << usage;
            return 0;
        }
        if (arg == "--version" || arg == "-v") {
            std::cout << "jetfighter123 " JF2_VERSION "\n";
            return 0;
        }
    }
    if (argc == 2 && std::string_view(argv[1]) == jf2::openvr_wear_option)
        return jf2::report_headset_wear();
    try {
        const Options options = parse(argc, argv);
        if (options.show_paths) {
            jf2::platform::show_directories(stdout);
            return 0;
        }
#ifdef JF2_SDL
        report_program("jetfighter123", JF2_VERSION);
        jf2::platform::show_directories(stderr);
#endif
        return run(options);
    } catch (const UsageError &error) {
        std::cerr << "jetfighter123: " << error.what() << "\nTry --help.\n";
        return 2;
    } catch (const std::exception &error) {
        std::cerr << "jetfighter123: " << error.what() << '\n';
        return 1;
    }
}
