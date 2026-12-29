// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "drive.hpp"
#include "gl_view.hpp"
#include "model_data.hpp"
#include "model_draw.hpp"
#include "png.hpp"
#include "third_viewer.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using namespace jf2;

constexpr const char *usage =
    R"(Usage: jetfighter-viewer [OPTION]... GAME-DIRECTORY
Show the 3D models of JetFighter II v1.05wp, or of JetFighter III or its sequel
Full Burn if the directory has the files of their CDs.

  --model NAME        start with this model (see --list)
  --tile NAME         show a whole map tile (ORAA, ORA9, OR99, OR88, OR89)
  --lod N             level of detail, 0 is the nearest and the default
  --auto              level of detail by distance, always so for tiles
  --yaw DEG --pitch DEG --distance UNITS
  --gles              use OpenGL ES 2.0 instead of OpenGL 3.3
  --stereo            two eyes side by side
  --depth             depth test instead of the original drawing order
  --wireframe
  --night             night lights and darkness
  --gear N            landing gear and flaps, 0 to 6; all moving parts, 0 to 8,
                      of JetFighter III

JetFighter III has other tiles and no --auto, --gles, --depth and --night:
  --tile X,Z          terrain, in half degrees from 360 degrees west and from
                      the south pole; 578,111 is Santiago de Chile. Those east
                      of Greenwich, in Full Burn, begin at 0, as in 23,310

Without a window that stays:
  --list              list the models and their levels of detail
  --check             decode everything from all sides, report problems
  --obj FILE          write the model as Wavefront OBJ
  --size WxH          window or screenshot size (default 960x720)
  --screenshot FILE   write a PNG and exit

Keys: Left/Right model, PageUp/PageDown ten models, T next tile,
Up/Down level of detail, A automatic, mouse drag or Shift+arrows orbit,
right drag move, wheel or +/- zoom, W wireframe, D depth test, S stereo,
N night, G gear, Space turn, R reset, P screenshot, Esc quit.
JetFighter III: T terrain, arrows go to the next tile, F pixels of textures.
)";

struct Options {
    std::string game, model, tile, obj, screenshot;
    int lod = -1, width = 960, height = 720;
    double yaw = 35, pitch = 20, distance = 0;
    bool automatic = false, gles = false, stereo = false, depth = false, wireframe = false,
         night = false;
    bool list = false, check = false;
    unsigned gear = 0;
};

double number(const std::string &text) {
    std::size_t used = 0;
    double value = 0;
    try {
        value = std::stod(text, &used);
    } catch (const std::exception &) {
        used = 0;
    }
    if (!used || used != text.size() || !std::isfinite(value))
        throw std::invalid_argument("not a number: " + text);
    return value;
}

Options parse(int argc, char **argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (++i >= argc)
                throw std::invalid_argument(arg + " needs a value");
            return argv[i];
        };
        if (arg == "--model")
            o.model = value();
        else if (arg == "--tile")
            o.tile = value();
        else if (arg == "--lod")
            o.lod = int(number(value()));
        else if (arg == "--auto")
            o.automatic = true;
        else if (arg == "--yaw")
            o.yaw = number(value());
        else if (arg == "--pitch")
            o.pitch = std::clamp(number(value()), -89.0, 89.0);
        else if (arg == "--distance")
            o.distance = std::clamp(number(value()), 0.0, 1e7);
        else if (arg == "--gles")
            o.gles = true;
        else if (arg == "--stereo")
            o.stereo = true;
        else if (arg == "--depth")
            o.depth = true;
        else if (arg == "--wireframe")
            o.wireframe = true;
        else if (arg == "--night")
            o.night = true;
        else if (arg == "--gear")
            o.gear = unsigned(std::clamp(number(value()), 0.0, 8.0));
        else if (arg == "--list")
            o.list = true;
        else if (arg == "--check")
            o.check = true;
        else if (arg == "--obj")
            o.obj = value();
        else if (arg == "--screenshot")
            o.screenshot = value();
        else if (arg == "--size") {
            const std::string text = value();
            const auto x = text.find('x');
            if (x == std::string::npos)
                throw std::invalid_argument("--size needs WxH");
            o.width = int(number(text.substr(0, x)));
            o.height = int(number(text.substr(x + 1)));
            if (o.width < 16 || o.height < 16 || o.width > 8192 || o.height > 8192)
                throw std::invalid_argument("--size is out of range");
        } else if (arg == "--help") {
            std::fputs(usage, stdout);
            std::exit(0);
        } else if (arg.starts_with("--") || !o.game.empty())
            throw std::invalid_argument("unexpected argument " + arg);
        else
            o.game = arg;
    }
    if (o.game.empty())
        throw std::invalid_argument("no game directory given");
    return o;
}

struct Scene {
    explicit Scene(const GameModels &models) : game(models) {}
    const GameModels &game;
    int model = 0, tile = -1; // a tile hides the model
    int lod = -1;
    double yaw = 35, pitch = 20, distance = 0;
    Vec3 center;
    double radius = 1;
    bool night = false;
    unsigned gear = 0, frame = 0;

    // Looks at the middle of what the nearest level of detail draws.
    void frame_subject() {
        lod = tile < 0 ? 0 : -1;
        if (tile >= 0) {
            // The busiest place, usually an airfield.
            center = {Tile::size / 2, 0, Tile::size / 2};
            radius = 4096;
            const auto &objects = game.tiles[std::size_t(tile)].objects;
            const auto solid = [&](const Placement &p) {
                return p.model >= 0 && !game.models[std::size_t(p.model)].flat;
            };
            std::size_t most = 0;
            for (const Placement &a : objects) {
                if (!solid(a))
                    continue;
                Vec3 sum;
                std::size_t count = 0;
                for (const Placement &b : objects)
                    if (solid(b) && std::hypot(a.x - b.x, a.z - b.z) < radius) {
                        sum = sum + Vec3{double(b.x), 0, double(b.z)};
                        ++count;
                    }
                if (count > most) {
                    most = count;
                    center = sum * (1.0 / double(count));
                }
            }
        } else {
            Vec3 low{1e9, 1e9, 1e9}, high{-1e9, -1e9, -1e9};
            const Model &m = game.models[std::size_t(model)];
            for (const Vec3 &from : {Vec3{1, 1, 1}, Vec3{-1, 1, -1}, Vec3{1, -1, -1}}) {
                DrawList list;
                ModelView view;
                view.eye = from * 1e5;
                decode_model(game.segments[m.segment], m, view, 0, {}, list);
                for (const Primitive &p : list.primitives)
                    for (unsigned i = 0; i < p.count; ++i) {
                        const Vec3 &v = list.vertices[p.first + i];
                        const double r = p.kind == Primitive::disc ? p.size : 0;
                        const Vec3 half{r, r, r}, a = v - half, b = v + half;
                        low = {std::min(low.x, a.x), std::min(low.y, a.y), std::min(low.z, a.z)};
                        high = {std::max(high.x, b.x), std::max(high.y, b.y),
                                std::max(high.z, b.z)};
                    }
            }
            center = low.x > high.x ? Vec3{} : (low + high) * 0.5;
            radius = low.x > high.x ? 100 : std::max(length(high - low) / 2, 1.0);
        }
        distance = radius * (tile < 0 ? 2.6 : 1.2);
    }

    Vec3 forward() const {
        const double y = yaw * std::numbers::pi / 180, p = pitch * std::numbers::pi / 180;
        return {std::sin(y) * std::cos(p), -std::sin(p), std::cos(y) * std::cos(p)};
    }
    Vec3 eye() const { return center - forward() * distance; }

    ModelView view_from(const Vec3 &eye) const {
        ModelView view;
        view.eye = eye;
        view.night = night;
        view.brightness = night ? 0x1000 : 0xffff;
        view.window_lights = game.window_lights;
        if (!night)
            view.shadow = view.sunlight;
        view.gear = gear;
        view.frame = frame;
        return view;
    }

    std::vector<std::string> decode(DrawList &list, int *drawn_lod) const {
        list.clear();
        const Vec3 from = eye();
        if (tile < 0) {
            const Model &m = game.models[std::size_t(model)];
            const auto r =
                decode_model(game.segments[m.segment], m, view_from(from), lod, {}, list);
            if (drawn_lod)
                *drawn_lod = r.lod;
            return r.problems;
        }
        // The game fills everything below the horizon with one color.
        constexpr double far_away = 4e6;
        for (const auto &[x, z] : {std::pair{-1, -1}, {-1, 1}, {1, 1}, {1, -1}})
            list.vertices.push_back({center.x + x * far_away, 0, center.z + z * far_away});
        Primitive ground;
        ground.color = 0xa9; // this viewer's choice
        ground.count = 4;
        list.primitives.push_back(ground);
        // Ground first, then objects from far to near. The game orders them
        // by precomputed scripts instead.
        struct Item {
            const Model *model;
            Vec3 position;
            double distance;
        };
        std::vector<Item> items;
        std::vector<std::string> problems;
        for (const Placement &p : game.tiles[std::size_t(tile)].objects) {
            if (p.model < 0)
                continue;
            const Vec3 position{p.x, 0, p.z};
            items.push_back(
                {&game.models[std::size_t(p.model)], position, length(position - from)});
        }
        std::ranges::stable_sort(items, [](const Item &a, const Item &b) {
            if (a.model->flat != b.model->flat)
                return a.model->flat;
            return a.distance > b.distance;
        });
        for (const Item &item : items) {
            ModelView view = view_from(from - item.position);
            view.place_x = unsigned(int(item.position.x) >> 8);
            view.place_z = unsigned(int(item.position.z) >> 8);
            const auto r = decode_model(game.segments[item.model->segment], *item.model, view, lod,
                                        item.position, list);
            problems.insert(problems.end(), r.problems.begin(), r.problems.end());
        }
        return problems;
    }

    std::string title(int drawn_lod, std::size_t primitives) const {
        char text[200];
        if (tile >= 0) {
            const Tile &t = game.tiles[std::size_t(tile)];
            std::snprintf(text, sizeof text, "tile %s: %zu objects, %zu primitives", t.name.c_str(),
                          t.objects.size(), primitives);
        } else {
            const Model &m = game.models[std::size_t(model)];
            std::snprintf(text, sizeof text, "%s (%d/%zu): level %d of %zu%s, %zu primitives%s",
                          m.name.c_str(), model + 1, game.models.size(), drawn_lod, m.lods.size(),
                          lod < 0 ? " by distance" : "", primitives,
                          m.flat ? ", on the ground" : "");
        }
        return text;
    }
};

void write_png(const std::string &path, GlView &gl, int width, int height) {
    const auto pixels = gl.read_pixels(width, height);
    const auto png = encode_png(unsigned(width), unsigned(height), pixels);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(png.data()), std::streamsize(png.size()));
    if (!out.flush())
        throw std::runtime_error("cannot write " + path);
}

void write_obj(const std::string &path, const Scene &scene) {
    DrawList list;
    scene.decode(list, nullptr);
    std::ofstream out(path);
    out << "# polygons and lines facing the chosen view; vertex colors\n";
    for (const Primitive &p : list.primitives) {
        const auto &c = scene.game.palette[p.color];
        for (unsigned i = 0; i < p.count; ++i) {
            const Vec3 &v = list.vertices[p.first + i];
            out << "v " << v.x << ' ' << v.y << ' ' << v.z << ' ' << c[0] / 255.0 << ' '
                << c[1] / 255.0 << ' ' << c[2] / 255.0 << '\n';
        }
        out << (p.kind == Primitive::polygon ? 'f' : p.kind == Primitive::line ? 'l' : 'p');
        for (unsigned i = 0; i < p.count; ++i)
            out << ' ' << p.first + i + 1;
        out << '\n';
    }
    if (!out.flush())
        throw std::runtime_error("cannot write " + path);
}

void list_models(const GameModels &game) {
    for (const Model &m : game.models) {
        std::printf("%-12s base %04X%s\n", m.name.c_str(), m.base, m.flat ? "  on the ground" : "");
        for (unsigned i = 0; i < m.lods.size(); ++i)
            std::printf("    %u: %s\n", i, lod_info(game.segments[m.segment], m, i).c_str());
    }
    for (const Tile &t : game.tiles) {
        std::size_t missing = 0;
        for (const Placement &p : t.objects)
            missing += p.model < 0;
        std::printf("tile %s: %zu objects, %zu without a model\n", t.name.c_str(), t.objects.size(),
                    missing);
    }
}

int check(const GameModels &game) {
    std::size_t decoded = 0, primitives = 0, empty = 0;
    std::vector<std::string> problems;
    for (const Model &m : game.models) {
        std::size_t seen = 0;
        for (int lod = 0; lod < int(m.lods.size()); ++lod)
            for (int direction = 0; direction < 26; ++direction)
                for (const double distance : {60.0, 700.0, 9000.0})
                    for (unsigned state = 0; state < 7; ++state) {
                        const int n = direction < 13 ? direction : direction + 1;
                        ModelView view;
                        view.eye =
                            normalize({n % 3 - 1 + 0.01, n / 3 % 3 - 1 + 0.02, n / 9 - 1 + 0.03}) *
                            distance;
                        view.gear = state;
                        view.frame = state * 5;
                        view.night = state & 1;
                        view.brightness = state & 1 ? 0x1000 : 0xffff;
                        view.window_lights = game.window_lights;
                        DrawList list;
                        const auto r =
                            decode_model(game.segments[m.segment], m, view, lod, {}, list);
                        ++decoded;
                        seen += list.primitives.size();
                        for (const auto &p : r.problems)
                            if (std::ranges::find(problems, p) == problems.end())
                                problems.push_back(p);
                    }
        primitives += seen;
        if (!seen) {
            ++empty;
            std::printf("%s draws nothing\n", m.name.c_str());
        }
    }
    for (const auto &p : problems)
        std::printf("%s\n", p.c_str());
    std::printf("%zu models, %zu decodes, %zu primitives, %zu empty, %zu problems\n",
                game.models.size(), decoded, primitives, empty, problems.size());
    return problems.empty() ? 0 : 1;
}

struct Window {
    SDL_Window *window = nullptr;
    SDL_GLContext context = nullptr;
    Window(const Options &o) {
        if (!SDL_Init(SDL_INIT_VIDEO))
            fail("SDL");
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                            o.gles ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, o.gles ? 2 : 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, o.gles ? 0 : 3);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        const SDL_WindowFlags flags =
            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
            (o.screenshot.empty() ? SDL_WINDOW_HIGH_PIXEL_DENSITY : SDL_WINDOW_HIDDEN);
        window = SDL_CreateWindow("JetFighter II models", o.width, o.height, flags);
        if (!window)
            fail("window");
        context = SDL_GL_CreateContext(window);
        if (!context)
            fail("OpenGL context");
        SDL_GL_SetSwapInterval(1);
    }
    ~Window() {
        if (context)
            SDL_GL_DestroyContext(context);
        if (window)
            SDL_DestroyWindow(window);
        SDL_Quit();
    }
    [[noreturn]] void fail(const char *what) {
        const std::string message = std::string(what) + ": " + SDL_GetError();
        if (window)
            SDL_DestroyWindow(window);
        SDL_Quit();
        throw std::runtime_error(message);
    }
};

// Both eyes are drawn from one list, made for the point between them: the
// models' own back to front order is only valid for one position.
void render(GlView &gl, const Scene &scene, const DrawList &list, bool stereo,
            const GlView::Options &options, int width, int height) {
    gl.upload(list, options.wireframe);
    const Vec3 forward = scene.forward(), up{0, 1, 0};
    const Vec3 right = normalize(cross(forward, up));
    const std::array<float, 3> sky =
        scene.night ? std::array<float, 3>{0.02f, 0.03f, 0.08f} : std::array{0.35f, 0.5f, 0.65f};
    const int eyes = stereo ? 2 : 1, eye_width = width / eyes;
    const double aspect = double(eye_width) / height, tan_up = 0.5, tan_side = tan_up * aspect;
    const double near_plane = std::max(scene.distance / 1000, 0.05);
    for (int i = 0; i < eyes; ++i) {
        // Parallel eyes whose frustums meet at the subject.
        const double offset = stereo ? (i ? 1 : -1) * scene.distance / 60 : 0;
        const double shift = -offset / scene.distance;
        const Mat4 matrix =
            multiply(projection(-tan_side + shift, tan_side + shift, -tan_up, tan_up, near_plane),
                     look_along(scene.eye() + right * offset, forward, up));
        gl.clear(i * eye_width, 0, eye_width, height, sky);
        gl.draw(i * eye_width, 0, eye_width, height, matrix, options);
    }
}

int run(const Options &o) {
    // All CDs of Full Burn have the same terrain. The first one has the rest.
    const auto first_cd = find_file(o.game, "CD1");
    const auto third_game = first_cd.empty() ? std::filesystem::path(o.game) : first_cd;
    if (!find_file(third_game, "JF3X.EXE").empty() || !find_file(third_game, "JFFBX.DAT").empty()) {
        if (o.gles || o.depth || o.night || o.automatic)
            throw std::invalid_argument("JetFighter III has no such option");
        third::ViewerOptions v;
        v.directory = third_game;
        v.model = o.model;
        v.tile = o.tile;
        v.obj = o.obj;
        v.screenshot = o.screenshot;
        v.level = std::max(o.lod, 0);
        v.width = o.width;
        v.height = o.height;
        v.yaw = o.yaw;
        v.pitch = o.pitch;
        v.distance = o.distance;
        v.pose = o.gear;
        v.wireframe = o.wireframe;
        v.stereo = o.stereo;
        v.list = o.list;
        v.check = o.check;
        return third::view(v);
    }
    if (o.gear > 6)
        throw std::invalid_argument("--gear goes from 0 to 6");
    Drive drive(o.game, {});
    const GameModels game = load_models(drive);
    if (game.models.empty())
        throw std::runtime_error("no models found");
    if (o.list) {
        list_models(game);
        return 0;
    }
    if (o.check)
        return check(game);

    Scene scene(game);
    scene.model = std::max(game.find("O23"), 0);
    if (!o.model.empty() && (scene.model = game.find(o.model)) < 0)
        throw std::runtime_error("there is no model " + o.model);
    if (!o.tile.empty()) {
        for (std::size_t i = 0; i < game.tiles.size(); ++i)
            if (game.tiles[i].name == o.tile)
                scene.tile = int(i);
        if (scene.tile < 0)
            throw std::runtime_error("there is no tile " + o.tile);
    }
    scene.yaw = o.yaw;
    scene.pitch = o.pitch;
    scene.night = o.night;
    scene.gear = o.gear;
    scene.frame_subject();
    if (o.distance > 0)
        scene.distance = o.distance;
    if (scene.tile < 0 && o.lod >= int(game.models[std::size_t(scene.model)].lods.size()))
        throw std::runtime_error("the model has no level " + std::to_string(o.lod));
    if (o.lod >= 0)
        scene.lod = o.lod;
    if (o.automatic)
        scene.lod = -1;
    if (!o.obj.empty()) {
        write_obj(o.obj, scene);
        return 0;
    }

    Window window(o);
    GlView gl([](const char *name) -> GlProc { return SDL_GL_GetProcAddress(name); }, o.gles);
    gl.palette(game.palette);
    GlView::Options options;
    options.wireframe = o.wireframe;
    options.depth_test = o.depth;
    bool stereo = o.stereo, turning = false, running = true;
    std::string save = o.screenshot;
    DrawList list;
    std::string shown_title;
    int shots = 0;
    std::uint64_t last = SDL_GetTicks();
    while (running) {
        const auto select = [&](int step) {
            scene.tile = -1;
            const int count = int(game.models.size());
            scene.model = ((scene.model + step) % count + count) % count;
            scene.frame_subject();
        };
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
                running = false;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (event.motion.state & SDL_BUTTON_LMASK) {
                    scene.yaw += event.motion.xrel * 0.4;
                    scene.pitch = std::clamp(scene.pitch + event.motion.yrel * 0.4, -89.0, 89.0);
                } else if (event.motion.state & SDL_BUTTON_RMASK) {
                    const double step = scene.distance / o.height;
                    Vec3 ahead = scene.forward();
                    ahead.y = 0;
                    ahead = normalize(ahead);
                    const Vec3 right = normalize(cross(ahead, {0, 1, 0}));
                    scene.center = scene.center - right * (event.motion.xrel * step) +
                                   ahead * (event.motion.yrel * step);
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                scene.distance = std::clamp(scene.distance * std::pow(0.88, event.wheel.y),
                                            scene.radius * 0.05, scene.radius * 200);
                break;
            case SDL_EVENT_KEY_DOWN: {
                const bool orbit = event.key.mod & SDL_KMOD_SHIFT;
                const int levels =
                    scene.tile < 0 ? int(game.models[std::size_t(scene.model)].lods.size()) : 1;
                switch (event.key.key) {
                case SDLK_ESCAPE:
                    running = false;
                    break;
                case SDLK_LEFT:
                    orbit ? void(scene.yaw -= 5) : select(-1);
                    break;
                case SDLK_RIGHT:
                    orbit ? void(scene.yaw += 5) : select(1);
                    break;
                case SDLK_PAGEUP:
                    select(-10);
                    break;
                case SDLK_PAGEDOWN:
                    select(10);
                    break;
                case SDLK_UP:
                    if (orbit)
                        scene.pitch = std::min(scene.pitch + 5, 89.0);
                    else
                        scene.lod = std::max(scene.lod - 1, 0);
                    break;
                case SDLK_DOWN:
                    if (orbit)
                        scene.pitch = std::max(scene.pitch - 5, -89.0);
                    else
                        scene.lod = std::min(scene.lod + 1, levels - 1);
                    break;
                case SDLK_A:
                    scene.lod = -1;
                    break;
                case SDLK_T:
                    if (!game.tiles.empty()) {
                        scene.tile = (scene.tile + 1) % int(game.tiles.size());
                        scene.frame_subject();
                    }
                    break;
                case SDLK_PLUS:
                case SDLK_EQUALS:
                case SDLK_KP_PLUS:
                    scene.distance *= 0.88;
                    break;
                case SDLK_MINUS:
                case SDLK_KP_MINUS:
                    scene.distance /= 0.88;
                    break;
                case SDLK_W:
                    options.wireframe = !options.wireframe;
                    break;
                case SDLK_D:
                    options.depth_test = !options.depth_test;
                    break;
                case SDLK_S:
                    stereo = !stereo;
                    break;
                case SDLK_N:
                    scene.night = !scene.night;
                    break;
                case SDLK_G:
                    scene.gear = (scene.gear + 1) % 7;
                    break;
                case SDLK_SPACE:
                    turning = !turning;
                    break;
                case SDLK_R:
                    scene.frame_subject();
                    break;
                case SDLK_P:
                    save = "model-" + std::to_string(++shots) + ".png";
                    break;
                default:
                    break;
                }
                break;
            }
            default:
                break;
            }
        }
        const std::uint64_t now = SDL_GetTicks();
        if (turning)
            scene.yaw += double(now - last) * 0.03;
        last = now;
        scene.frame = o.screenshot.empty() ? unsigned(double(now) * 0.0182) : 0;

        int width = 0, height = 0, drawn = -1;
        SDL_GetWindowSizeInPixels(window.window, &width, &height);
        if (width < 2 || height < 2) {
            SDL_Delay(50);
            continue;
        }
        options.point_scale = float(height) / 176;
        options.line_width = float(std::max(1, height / 360));
        for (const std::string &p : scene.decode(list, &drawn))
            std::fprintf(stderr, "jetfighter-viewer: %s\n", p.c_str());
        render(gl, scene, list, stereo, options, width, height);
        if (!save.empty()) {
            write_png(save, gl, width, height);
            save.clear();
            if (!o.screenshot.empty()) {
                std::printf("%s\n", scene.title(drawn, list.primitives.size()).c_str());
                return 0;
            }
        }
        if (const auto title = scene.title(drawn, list.primitives.size()); title != shown_title) {
            SDL_SetWindowTitle(window.window, title.c_str());
            shown_title = title;
        }
        SDL_GL_SwapWindow(window.window);
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    try {
        return run(parse(argc, argv));
    } catch (const std::invalid_argument &error) {
        std::cerr << "jetfighter-viewer: " << error.what() << "\nTry --help.\n";
        return 2;
    } catch (const std::exception &error) {
        std::cerr << "jetfighter-viewer: " << error.what() << '\n';
        return 1;
    }
}
