// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "third_viewer.hpp"
#include "png.hpp"
#include "third_paint.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <set>
#include <stdexcept>

namespace jf2::third {
namespace {

constexpr unsigned poses = 9;
// Without the simulator nobody says what a part's number means, so all of them
// move together, from one end to the other.
Pose pose_of(unsigned step) {
    Pose pose;
    pose.choice = [step](unsigned) { return step; };
    pose.position = [step](unsigned) { return int(step) * 0x800; };
    return pose;
}

struct Subject {
    explicit Subject(Assets &a) : assets(a), painter(a.palette) {}
    Assets &assets;
    Painter painter;
    int model = -1;
    std::optional<std::array<int, 2>> tile; // in place of a model
    unsigned level = 0, step = 0;
    double yaw = 35, pitch = 20, distance = 0, radius = 1;
    Vec3 center;
    std::size_t triangles = 0;

    const Model &shown() const { return assets.models.all()[std::size_t(model)]; }
    Mesh mesh(std::vector<std::string> *problems = nullptr) const {
        return assets.models.decode(shown(), level, pose_of(step), problems);
    }
    double stretch() const {
        return std::cos(((*tile)[1] / 2.0 + 0.25 - 90) * std::numbers::pi / 180);
    }
    double ground(double x, double z) const {
        double height = 0, nearest = 1e18;
        if (const auto t = assets.tile((*tile)[0], (*tile)[1], true))
            for (const Triangle &triangle : t->triangles)
                for (const Corner &c : triangle.corners)
                    if (const double d = std::hypot(c.x - x, c.z - z); d < nearest) {
                        nearest = d;
                        height = c.y;
                    }
        return height;
    }
    void frame() {
        if (tile) {
            const double middle = Tile::size / 2;
            center = {middle * stretch(), ground(middle, middle), middle};
            radius = Tile::size / 2;
            distance = radius / 2;
            return;
        }
        Vec3 low{1e9, 1e9, 1e9}, high{-1e9, -1e9, -1e9};
        const auto include = [&](const Vec3 &v) {
            low = {std::min(low.x, v.x), std::min(low.y, v.y), std::min(low.z, v.z)};
            high = {std::max(high.x, v.x), std::max(high.y, v.y), std::max(high.z, v.z)};
        };
        const Mesh m = mesh();
        for (const Triangle &t : m.triangles)
            for (const Corner &c : t.corners)
                include({c.x, c.y, c.z});
        for (const Line &line : m.lines) {
            include(line.from);
            include(line.to);
        }
        for (const Lamp &lamp : m.lamps)
            include(lamp.position);
        center = low.x > high.x ? Vec3{} : (low + high) * 0.5;
        radius = low.x > high.x ? 1 : std::max(length(high - low) / 2, 0.1);
        distance = radius * 2.1;
    }
    Vec3 forward() const {
        const double y = yaw * std::numbers::pi / 180, p = pitch * std::numbers::pi / 180;
        return {std::sin(y) * std::cos(p), -std::sin(p), std::cos(y) * std::cos(p)};
    }
    void build(TexturedList &list) {
        list.clear();
        const Vec3 eye = center - forward() * distance;
        if (!tile) {
            Placement at;
            at.position = eye * -1;
            const Mesh m = mesh();
            triangles = m.triangles.size();
            painter.mesh(m, at, Assets::thing_texture, list);
            return;
        }
        const double cosine = stretch();
        triangles = 0;
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx) {
                const bool fine = std::max(std::abs(dx), std::abs(dz)) < 2;
                const auto t = assets.tile((*tile)[0] + dx, (*tile)[1] + dz, fine);
                if (!t)
                    continue;
                const Vec3 corner = Vec3{dx * Tile::size * cosine, 0, dz * Tile::size} - eye;
                painter.land(*t, corner, cosine, list);
                triangles += t->triangles.size();
                for (const Tile::Object &o : t->objects) {
                    const Vec3 at = corner + Vec3{o.x * cosine, o.y, o.z};
                    if (length(at) > 60000)
                        continue;
                    if (o.box) {
                        const Mesh m = build_box(*o.box);
                        painter.mesh(m, upright(at, o.heading), Assets::thing_texture, list);
                        triangles += m.triangles.size();
                        continue;
                    }
                    const Model *m = o.general ? assets.object(o.type, o.variant) : nullptr;
                    if (!m)
                        continue;
                    unsigned l = 0;
                    while (l + 1 < m->levels.size() && m->levels[l].distance < length(at))
                        ++l;
                    const Mesh object = assets.models.decode(*m, l, {});
                    triangles += object.triangles.size();
                    painter.mesh(object, upright(at, o.heading), Assets::thing_texture, list);
                }
            }
    }
    std::string title() const {
        char text[200];
        if (tile)
            std::snprintf(text, sizeof text, "%s and around: %zu triangles",
                          tile_path((*tile)[0], (*tile)[1], true).c_str(), triangles);
        else
            std::snprintf(text, sizeof text, "%s (%d/%zu): level %u of %zu, %zu triangles",
                          shown().name.c_str(), model + 1, assets.models.all().size(), level,
                          shown().levels.size(), triangles);
        return text;
    }
    void step_model(int by) {
        tile.reset();
        const int count = int(assets.models.all().size());
        do
            model = ((model + by) % count + count) % count;
        while (!shown().base);
        level = 0;
        frame();
    }
};

void write_obj(const std::string &path, const Subject &subject) {
    std::ofstream out(path);
    out << "# vertex colors, but no textures; z is mirrored, for a right-handed system\n";
    std::size_t next = 1;
    for (const Triangle &t : subject.mesh().triangles) {
        const Rgb &c = subject.assets.palette[t.color];
        for (const Corner &v : t.corners)
            out << "v " << v.x << ' ' << v.y << ' ' << -v.z << ' ' << c[0] / 255.0 << ' '
                << c[1] / 255.0 << ' ' << c[2] / 255.0 << '\n';
        out << "f " << next << ' ' << next + 1 << ' ' << next + 2 << '\n';
        next += 3;
    }
    if (!out.flush())
        throw std::runtime_error("cannot write " + path);
}

void list_models(const Assets &assets) {
    for (const Model &m : assets.models.all()) {
        std::printf("%-10s %-20s", m.name.c_str(), m.long_name.c_str());
        if (!m.base)
            std::printf(" not on the CD");
        for (unsigned level = 0; level < m.levels.size(); ++level)
            std::printf(" %zu", assets.models.decode(m, level, {}).triangles.size());
        std::printf("\n");
    }
}

int check(Assets &assets, const std::filesystem::path &directory) {
    std::vector<std::string> problems;
    std::set<std::string> missing; // the original has nothing there either
    std::size_t meshes = 0, triangles = 0, tiles = 0, objects = 0, land = 0;
    const auto look = [&](const Mesh &mesh, const Model &model) {
        ++meshes;
        triangles += mesh.triangles.size();
        if (mesh.repeated * 10 > mesh.triangles.size())
            problems.push_back(model.name + ": polygons have the same corner again and again");
        for (const Triangle &t : mesh.triangles)
            if ((t.kind == Triangle::textured || t.kind == Triangle::glow) &&
                (t.texture >= assets.things.size() || !assets.things[t.texture].size))
                missing.insert(model.name + " asks for texture " + std::to_string(t.texture) +
                               ", which is not on the CD");
    };
    for (const Model &m : assets.models.all())
        for (unsigned level = 0; level <= m.levels.size(); ++level)
            for (unsigned step = 0; step < poses; ++step)
                look(assets.models.decode(m, level < m.levels.size() ? level : Models::seat,
                                          pose_of(step), &problems),
                     m);
    for (const auto &entry : std::filesystem::recursive_directory_iterator(directory)) {
        const auto path = entry.path();
        if (path.extension() != ".TER" && path.extension() != ".ter")
            continue;
        std::ifstream in(path, std::ios::binary);
        std::vector<std::uint8_t> data(std::istreambuf_iterator<char>(in), {});
        try {
            const Tile tile = read_tile(unpack_tile(std::move(data)), assets.land_ids, assets.land);
            ++tiles;
            land += tile.triangles.size();
            objects += tile.objects.size();
            for (const Triangle &t : tile.triangles)
                if (t.texture >= assets.land.size() || !assets.land[t.texture].size)
                    problems.push_back(path.filename().string() + ": texture " +
                                       std::to_string(t.texture) + " is missing");
            for (const Tile::Object &o : tile.objects)
                if (o.type != 0x42 && !assets.object(o.type, o.variant))
                    problems.push_back(path.filename().string() + ": there is no object " +
                                       std::to_string(o.type));
        } catch (const std::exception &error) {
            problems.push_back(path.filename().string() + ": " + error.what());
        }
    }
    for (const std::string &note : missing)
        std::printf("%s\n", note.c_str());
    std::ranges::sort(problems);
    problems.erase(std::unique(problems.begin(), problems.end()), problems.end());
    for (std::size_t i = 0; i < std::min<std::size_t>(problems.size(), 60); ++i)
        std::printf("%s\n", problems[i].c_str());
    std::printf("%zu meshes with %zu triangles, %zu tiles with %zu triangles and %zu objects, "
                "%zu problems\n",
                meshes, triangles, tiles, land, objects, problems.size());
    return problems.empty() ? 0 : 1;
}

struct Window {
    SDL_Window *window = nullptr;
    SDL_GLContext context = nullptr;
    explicit Window(const ViewerOptions &o) {
        if (!SDL_Init(SDL_INIT_VIDEO))
            fail();
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
        window = SDL_CreateWindow("JetFighter III models", o.width, o.height,
                                  SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                      (o.screenshot.empty() ? 0 : SDL_WINDOW_HIDDEN));
        if (!window || !(context = SDL_GL_CreateContext(window)))
            fail();
        SDL_GL_SetSwapInterval(1);
    }
    ~Window() { close(); }
    void close() {
        if (context)
            SDL_GL_DestroyContext(context);
        if (window)
            SDL_DestroyWindow(window);
        SDL_Quit();
    }
    [[noreturn]] void fail() {
        const std::string message = SDL_GetError();
        close();
        throw std::runtime_error("OpenGL window: " + message);
    }
};
} // namespace

int view(const ViewerOptions &o) {
    Assets assets(o.directory);
    if (o.list) {
        list_models(assets);
        return 0;
    }
    if (o.check)
        return check(assets, o.directory);

    Subject subject(assets);
    const std::string wanted = o.model.empty() ? "F22" : o.model;
    for (std::size_t i = 0; i < assets.models.all().size(); ++i)
        if (assets.models.all()[i].name == wanted && assets.models.all()[i].base)
            subject.model = int(i);
    if (subject.model < 0)
        throw std::runtime_error("there is no model " + wanted);
    if (!o.tile.empty()) {
        int x = 0, z = 0;
        if (std::sscanf(o.tile.c_str(), "%d,%d", &x, &z) != 2 || !assets.tile(x, z, true))
            throw std::runtime_error("there is no tile " + o.tile);
        subject.tile = {x, z};
    } else if (o.level >= int(subject.shown().levels.size()))
        throw std::runtime_error("the model has no level " + std::to_string(o.level));
    subject.level = unsigned(std::max(o.level, 0));
    subject.step = o.pose;
    subject.yaw = o.yaw;
    subject.pitch = o.pitch;
    subject.frame();
    if (o.distance > 0)
        subject.distance = o.distance;
    if (!o.obj.empty()) {
        write_obj(o.obj, subject);
        return 0;
    }

    Window window(o);
    const GlLoader loader = [](const char *name) -> GlProc { return SDL_GL_GetProcAddress(name); };
    GlView base(loader, false);
    TexturedView gl(loader, false);
    gl.textures([&](std::uint32_t number) { return assets.image(number, assets.palette); });
    TexturedView::Options look;
    look.wireframe = o.wireframe;
    Air air;
    air.visible_sky = true;
    air.haze = {0.62f, 0.68f, 0.74f};
    air.ground = {0.4f, 0.42f, 0.42f};
    constexpr Air::Color above{0.28f, 0.42f, 0.62f};
    for (std::size_t i = 0; i < air.sky.size(); ++i)
        for (std::size_t k = 0; k < 3; ++k)
            air.sky[i][k] = air.haze[k] + (above[k] - air.haze[k]) * float(i) / 9;
    for (std::size_t i = 0; i < air.amount.size(); ++i)
        air.amount[i] = float(std::pow(double(i) / double(air.amount.size() - 1), 1.5)) * 0.9f;
    air.distance = 2.2 * Tile::size;

    bool stereo = o.stereo, turning = false, running = true;
    std::string save = o.screenshot, shown_title;
    int shots = 0;
    TexturedList list;
    std::uint64_t last = SDL_GetTicks();
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT)
                running = false;
            else if (event.type == SDL_EVENT_MOUSE_MOTION &&
                     event.motion.state & SDL_BUTTON_LMASK) {
                subject.yaw += event.motion.xrel * 0.4;
                subject.pitch = std::clamp(subject.pitch + event.motion.yrel * 0.4, -89.0, 89.0);
            } else if (event.type == SDL_EVENT_MOUSE_MOTION &&
                       event.motion.state & SDL_BUTTON_RMASK) {
                const double step = subject.distance / o.height;
                Vec3 ahead = subject.forward();
                ahead.y = 0;
                ahead = normalize(ahead);
                const Vec3 right{ahead.z, 0, -ahead.x};
                subject.center = subject.center - right * (event.motion.xrel * step) +
                                 ahead * (event.motion.yrel * step);
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL)
                subject.distance = std::clamp(subject.distance * std::pow(0.88, event.wheel.y),
                                              subject.radius * 0.001, subject.radius * 200);
            else if (event.type == SDL_EVENT_KEY_DOWN) {
                const bool orbit = event.key.mod & SDL_KMOD_SHIFT;
                const auto go = [&](int x, int z) {
                    if (assets.tile((*subject.tile)[0] + x, (*subject.tile)[1] + z, true))
                        subject.tile = {(*subject.tile)[0] + x, (*subject.tile)[1] + z};
                    subject.center.y = subject.ground(Tile::size / 2, Tile::size / 2);
                };
                switch (event.key.key) {
                case SDLK_ESCAPE:
                    running = false;
                    break;
                case SDLK_LEFT:
                case SDLK_RIGHT: {
                    const int by = event.key.key == SDLK_LEFT ? -1 : 1;
                    if (orbit)
                        subject.yaw += 5 * by;
                    else if (subject.tile)
                        go(by, 0);
                    else
                        subject.step_model(by);
                    break;
                }
                case SDLK_PAGEUP:
                    subject.step_model(-10);
                    break;
                case SDLK_PAGEDOWN:
                    subject.step_model(10);
                    break;
                case SDLK_UP:
                case SDLK_DOWN: {
                    const int by = event.key.key == SDLK_UP ? 1 : -1;
                    if (orbit)
                        subject.pitch = std::clamp(subject.pitch + 5 * by, -89.0, 89.0);
                    else if (subject.tile)
                        go(0, by);
                    else
                        subject.level = unsigned(std::clamp(
                            int(subject.level) - by, 0, int(subject.shown().levels.size()) - 1));
                    break;
                }
                case SDLK_T:
                    if (subject.tile)
                        subject.tile.reset();
                    else
                        subject.tile = {578, 111}; // Santiago de Chile
                    subject.frame();
                    break;
                case SDLK_G:
                    subject.step = (subject.step + 1) % poses;
                    break;
                case SDLK_F:
                    look.smooth = !look.smooth;
                    break;
                case SDLK_W:
                    look.wireframe = !look.wireframe;
                    break;
                case SDLK_S:
                    stereo = !stereo;
                    break;
                case SDLK_SPACE:
                    turning = !turning;
                    break;
                case SDLK_R:
                    subject.frame();
                    break;
                case SDLK_PLUS:
                case SDLK_EQUALS:
                case SDLK_KP_PLUS:
                    subject.distance *= 0.88;
                    break;
                case SDLK_MINUS:
                case SDLK_KP_MINUS:
                    subject.distance /= 0.88;
                    break;
                case SDLK_P:
                    save = "model-" + std::to_string(++shots) + ".png";
                    break;
                default:
                    break;
                }
            }
        }
        const std::uint64_t now = SDL_GetTicks();
        if (turning)
            subject.yaw += double(now - last) * 0.03;
        last = now;
        int width = 0, height = 0;
        SDL_GetWindowSizeInPixels(window.window, &width, &height);
        subject.build(list);
        gl.upload(list);
        const Vec3 forward = subject.forward(), ahead{-forward.x, forward.y, forward.z};
        const Vec3 left = normalize(cross({0, 1, 0}, ahead));
        const int eyes = stereo ? 2 : 1, eye_width = std::max(width / eyes, 1);
        const double tan_up = 0.5, tan_side = tan_up * eye_width / std::max(height, 1);
        for (int eye = 0; eye < eyes; ++eye) {
            const double offset = stereo ? (eye ? 1 : -1) * subject.distance / 60 : 0;
            const double shift = -offset / subject.distance;
            base.clear(eye * eye_width, 0, eye_width, height, {0, 0, 0});
            gl.draw(eye * eye_width, 0, eye_width, height,
                    projection(-tan_side + shift, tan_side + shift, -tan_up, tan_up,
                               std::max(subject.distance / 1000, 0.01)),
                    look_along(left * -offset, ahead, {0, 1, 0}), air, look);
        }
        if (!save.empty()) {
            const auto png =
                encode_png(unsigned(width), unsigned(height), base.read_pixels(width, height));
            std::ofstream out(save, std::ios::binary);
            out.write(reinterpret_cast<const char *>(png.data()), std::streamsize(png.size()));
            if (!out.flush())
                throw std::runtime_error("cannot write " + save);
            save.clear();
            if (!o.screenshot.empty()) {
                std::printf("%s\n", subject.title().c_str());
                return 0;
            }
        }
        if (const auto title = subject.title(); title != shown_title) {
            SDL_SetWindowTitle(window.window, title.c_str());
            shown_title = title;
        }
        SDL_GL_SwapWindow(window.window);
    }
    return 0;
}

} // namespace jf2::third
