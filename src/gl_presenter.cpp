// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gl_presenter.hpp"
#include "cockpit_view.hpp"
#include "gl_view.hpp"
#include "machine.hpp"
#include "pilot_motion.hpp"
#include "textured_view.hpp"
#include "third_motion.hpp"
#include "third_scene.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace jf2 {
namespace {
[[noreturn]] void fail(const char *what) {
    throw std::runtime_error(std::string(what) + ": " + SDL_GetError());
}
struct Rectangle {
    int x = 0, y = 0, width = 0, height = 0;
};
constexpr double picture_rows = 200;
// The panel and the status bar of the outside views begin below this row.
constexpr int panel_row = Scene::panel_top;
// The status bar has a frame, inside of which its color begins.
constexpr int inset = 3;
constexpr double eye_distance = 0.064; // metres, without a headset

// On a headset, in metres. The panel has the size at which it covers the same
// part of the view as in the original, whose picture has these tangents.
constexpr double tan_side = 128.0 / 168;
// Of a row of the picture, whose view has its middle at half of its rows.
double row_tangent(const Scene &scene) { return 128.0 / 252 / (scene.rows / 2.0); }
constexpr double panel_distance = 0.7, tub_behind = 0.6;
constexpr double screen_distance = 2, screen_width = 2.2;
constexpr double menu_distance = 1.5, menu_width = 1.6;
// The boxes with help stand around it, each turned to the eyes: a pixel's size, and the
// angles to the middle of those beside it and to the upper edge of the one below.
constexpr double box_pixel = 0.0021, box_aside = 0.80, box_below = -0.42;

// Takes a picture's corners to a rectangle with this middle; right and up
// lead from there to its edges.
Mat4 rectangle(const Vec3 &middle, const Vec3 &right, const Vec3 &up) {
    return {float(right.x),
            float(right.y),
            float(right.z),
            0,
            float(up.x),
            float(up.y),
            float(up.z),
            0,
            0,
            0,
            1,
            0,
            float(middle.x),
            float(middle.y),
            float(middle.z),
            1};
}

using Palette = std::array<std::array<std::uint8_t, 3>, 256>;

using Clock = std::chrono::steady_clock;
constexpr double usual_refresh = 60; // of a display that does not tell

// All that is needed of the machine to draw.
struct Frame {
    double time = 0;       // of the machine, in seconds
    Clock::time_point due; // when the world comes to it
    std::vector<std::uint32_t> image;
    // With a scene, where the world is and the frame of the display's glass.
    std::vector<std::uint8_t> hole, glass_frame;
    int columns = 0, rows = 0;
    Palette palette{};
    std::shared_ptr<const Scene> scene;
    unsigned generation = 0; // see GlPresenter::forget()

    Frame() = default;
    Frame(Machine &machine, std::vector<std::uint32_t> of_machine, std::shared_ptr<const Scene> of)
        : time(double(machine.now_us()) / 1e6), image(std::move(of_machine)),
          columns(machine.width()), rows(machine.height()), scene(std::move(of)) {
        if (!scene)
            return;
        if (scene->third) {
            for (const std::uint8_t color : machine.vga().indices())
                hole.push_back(color == third::Picture::world_color);
            glass_frame.resize(hole.size());
            return;
        }
        const auto layers = machine.layers();
        hole.resize(layers.size());
        glass_frame.resize(layers.size());
        for (std::size_t i = 0; i < layers.size(); ++i) {
            hole[i] = layers[i] == Vga::Layer::world;
            glass_frame[i] = layers[i] == Vga::Layer::glass_frame;
        }
        for (unsigned i = 0; i < 256; ++i) {
            const auto c = machine.vga().dac(std::uint8_t(machine.vga().dac_index(i)));
            for (unsigned k = 0; k < 3; ++k)
                palette[i][k] = std::uint8_t(c[k] << 2 | c[k] >> 4);
        }
    }
};
} // namespace

struct GlPresenter::Impl {
    GlPresenterOptions options;
    SDL_Window *window = nullptr;
    SDL_GLContext context = nullptr;
    std::unique_ptr<GlView> view;
    std::unique_ptr<TexturedView> textured; // for JetFighter III
    std::unique_ptr<CockpitView> cockpit;   // for the first two games
    std::atomic<cockpit::Use> cockpit_use = cockpit::Use::headset;
    std::atomic<int> g_forces = 1, vr_g_forces = 0, fov = 90;
    PilotMotion pilot; // as of what is drawn now
    unsigned pilot_generation = 0;
    std::optional<third::Palette> texture_palette;
    std::shared_ptr<const third::Picture> uploaded;
    std::map<std::uint32_t, std::shared_ptr<const TextureImage>> live; // the same
    std::map<std::uint32_t, std::shared_ptr<const Overlay>> live_overlays;
    GlLoader loader;
    std::unique_ptr<VrHeadset> headset;
    std::atomic<bool> in_headset = false;                   // what was shown last
    std::shared_ptr<const MenuPicture> menu, uploaded_menu; // of the thread
    bool with_menu = true;
    std::atomic<bool> in_flight = false; // what was shown last

    // ---- the presentation thread, see show() ----
    std::thread thread;
    std::mutex mutex; // of what follows
    std::condition_variable changed, answered;
    std::shared_ptr<const Frame> newest;
    unsigned generation = 0;
    std::shared_ptr<const MenuPicture> newest_menu;
    bool redraw = false;
    HeadsetMode wanted = HeadsetMode::off;
    std::optional<HeadsetNews> news;
    bool recenter = false;
    enum class Snapshot { none, wanted, ready } snapshot = Snapshot::none;
    std::vector<std::uint32_t> snapshot_pixels;
    int snapshot_width = 0, snapshot_height = 0;
    bool stop = false;
    int width = 0, height = 0;      // SDL wants to be asked for them by the main thread
    double refresh = usual_refresh; // of the display, per second
    std::exception_ptr failure;

    HeadsetMode mode = HeadsetMode::off; // of the thread

    // ---- the way between the scenes of JetFighter III, also of that thread ----
    std::shared_ptr<const Frame> frame;
    std::deque<std::shared_ptr<const Frame>> scenes; // the last frame of each
    third::Timeline timeline;
    bool moves = false; // the next picture will differ without a new frame

    ~Impl() {
        if (thread.joinable()) {
            {
                const std::lock_guard lock(mutex);
                stop = true;
            }
            changed.notify_all();
            thread.join();
            SDL_GL_MakeCurrent(window, context);
        }
        headset.reset();
        textured.reset();
        cockpit.reset();
        view.reset();
        if (context)
            SDL_GL_DestroyContext(context);
        if (window)
            SDL_DestroyWindow(window);
    }
    void size(int &width, int &height) const { SDL_GetWindowSizeInPixels(window, &width, &height); }
    // Every mode filled the same 4:3 monitor. In flight the panel belongs at
    // the lower edge; a high window shows more sky.
    Rectangle picture(int width, int height) const {
        const double aspect = options.square_pixels ? 1.6 : 4.0 / 3;
        Rectangle r;
        r.width = std::min(width, int(height * aspect + 0.5));
        r.height = std::min(height, int(width / aspect + 0.5));
        r.x = (width - r.width) / 2;
        r.y = in_flight ? 0 : (height - r.height) / 2; // from below
        return r;
    }
    void upload(const Frame &frame) {
        if (const auto &picture = frame.scene->third) {
            if (uploaded == picture)
                return;
            if (!textured)
                textured = std::make_unique<TexturedView>(loader, options.gles);
            if (texture_palette != picture->palette) {
                texture_palette = picture->palette;
                live.clear();
                live_overlays.clear();
                textured->textures(
                    [assets = picture->assets, palette = picture->palette](std::uint32_t texture) {
                        return assets->image(texture, palette);
                    });
            }
            for (const auto &[number, image] : picture->live) {
                const auto ov_it = picture->live_overlays.find(number);
                const std::shared_ptr<const Overlay> ov =
                    ov_it != picture->live_overlays.end() ? ov_it->second : nullptr;
                auto &shown = live[number];
                auto &shown_ov = live_overlays[number];
                if (shown != image || shown_ov != ov) {
                    if (ov)
                        textured->composite(number, *image, *ov, 4);
                    else
                        textured->replace(number, *image);
                    shown = image;
                    shown_ov = ov;
                }
            }
            TexturedView::Pieces pieces;
            for (const third::Picture::Piece &piece : picture->pieces)
                pieces.push_back(piece.list);
            textured->upload(picture->list, pieces);
            uploaded = picture;
            return;
        }
        view->palette(frame.palette);
        view->haze(frame.palette[0x6f], frame.scene->haze);
        constexpr Vec3 eye{}; // of the scene, whose list counts from it
        view->upload(frame.scene->list, false, &eye);
    }

    static double unit(const Scene &scene) { // in metres
        return scene.third ? third::metres_per_unit : metres_per_unit;
    }
    void draw_world(const Scene &scene, int x, int y, int width, int height, const Mat4 &lens,
                    const Mat4 &turned, const GlView::Options &look, const third::Moment &moment) {
        if (scene.third)
            textured->draw(x, y, width, height, lens, turned, scene.third->air, {}, moment.places);
        else
            view->draw(x, y, width, height, multiply(lens, turned), look);
    }

    static third::Moment moment_of(const Scene *from, const Scene &scene, double part) {
        if (scene.third)
            return third::between(from, scene, part);
        return {{}, scene.right_to_left, scene.up, scene.forward, {}};
    }

    // ---- the model of the cockpit ----
    // The game's picture taken apart. The head-up display is where it is as long as the
    // pilot looks ahead, the rest (messages) where the game shows it.
    struct Pieces {
        std::vector<std::uint32_t> display;
        std::vector<std::uint8_t> display_hole, rest_hole;
    } pieces;
    std::vector<std::uint32_t> panel_picture; // of the last pictures that showed it
    bool panel_flat = false;

    bool with_cockpit(const Frame &frame, bool on_headset) const {
        const cockpit::Use use = cockpit_use;
        return frame.scene && !frame.scene->third && frame.scene->cockpit.seen &&
               frame.columns == CockpitView::columns && frame.rows == CockpitView::rows &&
               (use == cockpit::Use::always || (on_headset && use == cockpit::Use::headset));
    }
    void prepare_cockpit(const Frame &frame) {
        if (!cockpit)
            cockpit = std::make_unique<CockpitView>(loader, options.gles);
        const Scene &scene = *frame.scene;
        const std::size_t count = frame.image.size();
        if (panel_picture.size() != count || panel_flat != scene.cockpit.flat)
            panel_picture.assign(count, 0);
        panel_flat = scene.cockpit.flat;
        pieces.display.assign(count, 0);
        pieces.display_hole.assign(count, 1);
        pieces.rest_hole.assign(count, 1);
        // Columns and rows between which the display's symbols stay.
        constexpr int left = 74, right = 246, top = 30;
        for (std::size_t i = 0; i < count; ++i) {
            if (frame.hole[i] || frame.glass_frame[i])
                continue;
            const int column = int(i) % frame.columns, row = int(i) / frame.columns;
            const int in_place = column - scene.cockpit.panned;
            const std::size_t at = i - std::size_t(column) + std::size_t(std::max(in_place, 0));
            const bool there = in_place >= 0 && in_place < frame.columns;
            if (in_panel(scene, column, row)) {
                if (there)
                    panel_picture[at] = frame.image[i];
            } else if (scene.cockpit.panned && there && in_place >= left && in_place < right &&
                       row >= top) {
                pieces.display[at] = frame.image[i];
                pieces.display_hole[at] = 0;
            } else
                pieces.rest_hole[i] = 0;
        }
        cockpit->picture(panel_picture);
    }
    static bool in_panel(const Scene &scene, int column, int row) {
        row -= Scene::panel_top;
        return row >= int(scene.panel.size()) ||
               (row >= 0 && column >= scene.panel[std::size_t(row)][0] &&
                column <= scene.panel[std::size_t(row)][1]);
    }
    // To be called for each picture. time is the machine's. True if the head moves on
    // without a new frame.
    bool move_pilot(const Frame &frame, double time) {
        const bool on_headset = in_headset;
        const bool felt =
            with_cockpit(frame, on_headset) && (on_headset ? vr_g_forces : g_forces) > 0;
        if (!felt || std::exchange(pilot_generation, frame.generation) != frame.generation)
            pilot.forget();
        if (!felt)
            return false;
        pilot.update(frame.scene->cockpit.flight, time, !menu);
        return !pilot.calm();
    }
    // Moves an eye, in the axes of the scene's camera, with the pilot's head. Those of the
    // head are the aircraft's. On a headset it never turns.
    void shake_eye(const Scene &scene, bool on_headset, EyeView &eye) const {
        const int level = on_headset ? vr_g_forces : g_forces;
        if (!level)
            return;
        const PilotMotion::Pose pose = pilot.pose(on_headset ? 0.5 * level : level);
        eye.position = eye.position + from_aircraft(scene, pose.position);
        if (on_headset)
            return;
        const Quaternion head = head_turned(pose.yaw, pose.pitch, pose.roll);
        const auto turned = [&](const Vec3 &v) { // of the camera
            const Vec3 a = to_aircraft(scene, v);
            const Vec3 r = rotate(head, {-a.x, a.y, -a.z});
            return from_aircraft(scene, {-r.x, r.y, -r.z});
        };
        eye.forward = turned(eye.forward);
        eye.up = turned(eye.up);
    }
    static Vec3 from_aircraft(const Scene &scene, const Vec3 &v) {
        const auto &c = scene.cockpit;
        const Vec3 w = c.right_to_left * v.x + c.up * v.y + c.forward * v.z;
        return {dot(w, scene.right_to_left), dot(w, scene.up), dot(w, scene.forward)};
    }
    // A direction or place, from the axes of the scene's camera to those of the aircraft.
    static Vec3 to_aircraft(const Scene &scene, const Vec3 &v) {
        const Vec3 w = scene.right_to_left * v.x + scene.up * v.y + scene.forward * v.z;
        const auto &c = scene.cockpit;
        return {dot(w, c.right_to_left), dot(w, c.up), dot(w, c.forward)};
    }
    // The game never changes the colors of its cockpit, but a model that stays as bright
    // at night would not belong to the world around it. The sky tells how light it is.
    static CockpitView::Look cockpit_look(const Frame &frame, bool seat) {
        const Scene &scene = *frame.scene;
        CockpitView::Look look;
        look.panel = scene.cockpit.flat ? cockpit::Panel::flat : cockpit::Panel::round;
        look.roll = scene.cockpit.roll;
        look.pitch = scene.cockpit.pitch;
        look.throttle = scene.cockpit.throttle;
        look.seat = seat;
        std::array<double, 3> sky{0.45, 0.5, 0.55};
        for (const Primitive &p : scene.list.primitives) {
            const Vec3 &v = scene.list.vertices[p.first];
            if (v.y > 10 * std::hypot(v.x, v.z)) { // straight above
                for (std::size_t k = 0; k < 3; ++k)
                    sky[k] = frame.palette[p.color][k] / 255.0;
                break;
            }
        }
        const double bright = 0.3 * sky[0] + 0.59 * sky[1] + 0.11 * sky[2];
        const double day = std::clamp((bright - 0.1) / 0.25, 0.0, 1.0);
        for (std::size_t k = 0; k < 3; ++k) // a little of the sky's color
            look.ambient[k] =
                float((0.32 + 0.53 * day) * (0.85 + 0.15 * sky[k] / std::max(bright, 0.05)));
        if (scene.light) {
            const auto &c = scene.cockpit;
            const Vec3 &l = *scene.light;
            look.sun = Vec3{dot(l, c.right_to_left), dot(l, c.up), dot(l, c.forward)} *
                       (0.08 + 0.42 * day);
        }
        return look;
    }
    // The middle of the view is that of its rows, not of the picture.
    static Mat4 picture_place(const Scene &scene, double distance) {
        const double tan_line = row_tangent(scene), middle_row = scene.rows / 2.0,
                     low = (middle_row - picture_rows) * tan_line, high = middle_row * tan_line;
        return rectangle(Vec3{0, (low + high) / 2, 1} * distance, Vec3{-tan_side * distance, 0, 0},
                         Vec3{0, (high - low) / 2 * distance, 0});
    }
    // Display, cockpit and messages over the world, for an eye in the axes of the camera.
    // The cockpit can have a lens of its own.
    void draw_cockpit(const Frame &frame, int x, int y, int width, int height, const Mat4 &lens,
                      const Mat4 &cockpit_lens, const EyeView &eye, const CockpitView::Look &look) {
        const Scene &scene = *frame.scene;
        const Vec3 at = to_aircraft(scene, eye.position), ahead = to_aircraft(scene, eye.forward),
                   up = to_aircraft(scene, eye.up);
        const Mat4 place = picture_place(scene, 1);
        const auto far = [&](const std::vector<std::uint32_t> &pixels,
                             const std::vector<std::uint8_t> &hole, const Mat4 &turned) {
            view->draw_picture(x, y, width, height, pixels, hole, frame.columns, frame.rows,
                               multiply(multiply(lens, turned), place));
        };
        if (scene.cockpit.panned)
            far(pieces.display, pieces.display_hole, look_along({}, ahead, up));
        far(frame.image, pieces.rest_hole, look_along({}, eye.forward, eye.up));
        cockpit->draw(x, y, width, height, multiply(cockpit_lens, look_along(at, ahead, up)), at,
                      look);
    }

    // False if the headset takes no picture now.
    bool draw_headset(const Frame &frame, const third::Moment &moment, int width, int height) {
        std::array<EyeView, 2> eyes;
        if (!headset->begin(eyes))
            return false;
        const auto finish_eye = [&](int i, const EyeView &eye, const Mat4 &seat) {
            if (upload_menu()) {
                const double half = menu_width / 2;
                view->draw_overlay(
                    0, 0, eye.width, eye.height, 1, 1,
                    multiply(seat, rectangle({0, 0, menu_distance}, {-half, 0, 0},
                                             {0, half * menu->height / menu->width, 0})));
                for (std::size_t box = 0; box < menu->apart.size(); ++box)
                    if (menu->apart[box])
                        view->draw_overlay(0, 0, eye.width, eye.height, 1, 1,
                                           multiply(seat, box_place(box, *menu->apart[box])),
                                           1 + box);
            }
            headset->end_eye(i);
        };
        const Scene *scene = frame.scene.get();
        const auto &image = frame.image;
        const int columns = frame.columns, rows = frame.rows;
        const std::size_t count = image.size();
        // Holes of the head-up display and of the panel, to which the frame of the
        // display's glass belongs.
        std::vector<std::uint8_t> display, panel;
        const bool modelled = with_cockpit(frame, true);
        if (modelled) {
            upload(frame);
            prepare_cockpit(frame);
        } else if (scene) {
            upload(frame);
            display = panel = frame.hole;
            // The third game's cockpit is part of its world. Around the displays
            // its picture has a black border.
            if (scene->third)
                for (std::size_t i = 0; i < count; ++i)
                    display[i] |= (image[i] & 0xffffff) == 0;
            for (std::size_t i = 0; i < count && !scene->third; ++i) {
                const bool near =
                    frame.glass_frame[i] || in_panel(*scene, int(i) % columns, int(i) / columns);
                (near ? display : panel)[i] = 1;
            }
        }
        for (int i = 0; i < 2; ++i) {
            EyeView &eye = eyes[std::size_t(i)];
            headset->begin_eye(i);
            view->clear(0, 0, eye.width, eye.height, {0, 0, 0});
            const Mat4 lens = projection(eye.left, eye.right, eye.down, eye.up_tangent, 0.05);
            const Mat4 seat = multiply(lens, look_along(eye.position, eye.forward, eye.up));
            if (modelled) // but not the menu
                shake_eye(*scene, true, eye);
            const auto picture = [&](std::span<const std::uint32_t> pixels,
                                     std::span<const std::uint8_t> hole, int w, int h,
                                     const Mat4 &space, const Mat4 &place) {
                view->draw_picture(0, 0, eye.width, eye.height, pixels, hole, w, h,
                                   multiply(space, place));
            };
            if (!scene) {
                const double half = screen_width / 2;
                picture(image, {}, columns, rows, seat,
                        rectangle({0, 0, screen_distance}, {-half, 0, 0},
                                  {0, half / (options.square_pixels ? 1.6 : 4.0 / 3), 0}));
                finish_eye(i, eye, seat);
                continue;
            }
            const auto to_world = [&](const Vec3 &v) {
                return moment.right_to_left * v.x + moment.up * v.y + moment.forward * v.z;
            };
            const double tan_row = row_tangent(*scene);
            GlView::Options look;
            look.point_scale = float(std::sqrt(eye.width / (eye.right - eye.left) * tan_side / 160 *
                                               eye.height / (eye.up_tangent - eye.down) * tan_row));
            draw_world(*scene, 0, 0, eye.width, eye.height, lens,
                       look_along(moment.eye + to_world(eye.position) * (1 / unit(*scene)),
                                  to_world(eye.forward), to_world(eye.up)),
                       look, moment);
            if (scene->third) {
                const double tan_line = 2 * scene->tan_up / scene->rows, above = scene->tan_up,
                             below = above - picture_rows * tan_line;
                const Mat4 infinity = multiply(lens, look_along({}, eye.forward, eye.up));
                const Mat4 quad = rectangle({0, (above + below) / 2, 1}, {-scene->tan_side, 0, 0},
                                            {0, (above - below) / 2, 0});
                const Mat4 hud_place = multiply(infinity, quad);
                textured->draw_overlay(0, 0, eye.width, eye.height, scene->third->overlay, true,
                                       false, hud_place);
                picture(image, display, columns, rows, infinity, quad);
                textured->draw_overlay(0, 0, eye.width, eye.height, scene->third->overlay, false,
                                       true, hud_place);
                finish_eye(i, eye, seat);
                continue;
            }
            if (modelled) {
                draw_cockpit(frame, 0, 0, eye.width, eye.height, lens, lens, eye,
                             cockpit_look(frame, true));
                finish_eye(i, eye, seat);
                continue;
            }
            // Without the place of the eye it is infinitely far away.
            picture(image, display, columns, rows,
                    multiply(lens, look_along({}, eye.forward, eye.up)), picture_place(*scene, 1));
            if (scene->in_seat)
                tub(*scene, image, panel, columns, rows, seat, picture);
            picture(image, panel, columns, rows, seat, picture_place(*scene, panel_distance));
            finish_eye(i, eye, seat);
        }
        headset->end();
        headset->mirror(width, height);
        return true;
    }

    // The original's cockpit ends at the edges of its picture. Its outer columns
    // go on around the seat, and there is a floor.
    template <typename Picture>
    static void tub(const Scene &scene, std::span<const std::uint32_t> image,
                    std::span<const std::uint8_t> hole, int columns, int rows, const Mat4 &seat,
                    const Picture &picture) {
        const double tan_row = row_tangent(scene), middle_row = scene.rows / 2.0;
        const double side = tan_side * panel_distance, high = middle_row * tan_row * panel_distance,
                     low = (middle_row - picture_rows) * tan_row * panel_distance;
        const double middle = (panel_distance - tub_behind) / 2,
                     deep = (panel_distance + tub_behind) / 2;
        std::vector<std::uint32_t> color(std::size_t(rows), 0);
        std::vector<std::uint8_t> open(std::size_t(rows), 0);
        const auto wall = [&](int column, const Vec3 &at, const Vec3 &along) {
            for (int row = 0; row < rows; ++row) {
                color[std::size_t(row)] = image[std::size_t(row * columns + column)];
                open[std::size_t(row)] = hole[std::size_t(row * columns + column)];
            }
            picture(color, open, 1, rows, seat,
                    rectangle({at.x, (low + high) / 2, at.z}, along, {0, (high - low) / 2, 0}));
        };
        const std::uint32_t dark = image[std::size_t((rows - 1) * columns + inset)];
        picture({&dark, 1}, {}, 1, 1, seat,
                rectangle({0, low, middle}, {-side, 0, 0}, {0, 0, deep}));
        wall(inset, {0, 0, -tub_behind}, {side, 0, 0});
        wall(inset, {side, 0, middle}, {0, 0, deep});
        wall(columns - 1 - inset, {-side, 0, middle}, {0, 0, deep});
    }

    // With another scene, what is part of the way from there to that of the frame.
    void draw(const Frame &frame, int width, int height, const Scene *from = nullptr,
              double part = 1);

    // What the machine's clock would say now if it ran evenly.
    static double machine_time(const Frame &newest) {
        return newest.time + std::chrono::duration<double>(Clock::now() - newest.due).count();
    }

    void take(std::shared_ptr<const Frame> latest) {
        frame = std::move(latest);
        if (!scenes.empty() && scenes.back()->generation != frame->generation) {
            scenes.clear();
            timeline.clear();
        }
        if (!frame->scene || !frame->scene->third) {
            scenes.clear();
            timeline.clear();
        } else if (!scenes.empty() && scenes.back()->scene->number == frame->scene->number)
            scenes.back() = frame;
        else {
            scenes.push_back(frame);
            timeline.add(frame->scene->third->time, machine_time(*frame));
        }
    }

    void draw_now(int w, int h) {
        if (scenes.empty()) {
            moves = move_pilot(*frame, machine_time(*frame));
            draw(*frame, w, h);
            return;
        }
        std::size_t forgotten = 0;
        const auto choice = timeline.at(machine_time(*frame), forgotten);
        scenes.erase(scenes.begin(), scenes.begin() + std::ptrdiff_t(forgotten));
        moves = !choice.last;
        draw(*scenes[choice.to], w, h, scenes[choice.from]->scene.get(), choice.part);
    }

    // False if there is no menu to draw.
    bool upload_menu() {
        if (!menu || !with_menu)
            return false;
        if (uploaded_menu != menu) {
            view->upload_overlay(menu->pixels, menu->width, menu->height);
            for (std::size_t box = 0; box < menu->apart.size(); ++box)
                if (const auto &picture = menu->apart[box])
                    view->upload_overlay(picture->pixels, picture->width, picture->height, 1 + box);
        }
        uploaded_menu = menu;
        return true;
    }

    // On a headset. Like in rectangle(), x is to the left.
    static Mat4 box_place(std::size_t place, const MenuPicture &picture) {
        const double across = picture.width * box_pixel / 2, up = picture.height * box_pixel / 2;
        if (place == HelpBox::below) {
            const double angle = box_below - std::atan(up / menu_distance);
            const double c = std::cos(angle), s = std::sin(angle);
            return rectangle({0, s * menu_distance, c * menu_distance}, {-across, 0, 0},
                             {0, up * c, -up * s});
        }
        const double angle = place == HelpBox::left ? box_aside : -box_aside;
        const double c = std::cos(angle), s = std::sin(angle);
        return rectangle({s * menu_distance, 0, c * menu_distance}, {-across * c, 0, across * s},
                         {0, up, 0});
    }

    // The menu in the middle of a window or one half of it. Its edges fill the rest.
    static Rectangle menu_place(int width, int height, const MenuPicture &menu) {
        Rectangle r;
        r.width = std::min(width, height * menu.width / menu.height);
        r.height = std::min(height, width * menu.height / menu.width);
        r.x = (width - r.width) / 2;
        r.y = (height - r.height) / 2;
        return r;
    }

    static std::string sentence(std::string text) {
        if (!text.empty() && text[0] >= 'a' && text[0] <= 'z')
            text[0] = char(text[0] - 'a' + 'A');
        return text;
    }

    // Starts or ends the headset. The lock is open while that takes its time.
    void change_headset(std::unique_lock<std::mutex> &lock) {
        const HeadsetMode target = wanted;
        lock.unlock();
        HeadsetNews result{target, false, "VR headset off"};
        try {
            if (target == HeadsetMode::off)
                headset.reset();
            else {
                if (options.gles)
                    throw std::runtime_error("a headset needs desktop OpenGL");
                if (!headset)
                    headset = std::make_unique<VrHeadset>(loader, options.simulated_head);
                headset->follow_wearer(target == HeadsetMode::automatic);
                result.text = headset->description();
            }
        } catch (const std::exception &error) {
            headset.reset();
            result = {HeadsetMode::off, true, sentence(error.what())};
        }
        SDL_Log("Headset: %s", result.text.c_str());
        in_headset = false;
        lock.lock();
        mode = result.mode;
        if (wanted == target)
            wanted = mode;
        news = std::move(result);
    }

    // After a picture: whether the runtime wants the headset back.
    void check_headset() {
        if (!headset || !headset->exit_requested())
            return;
        SDL_Log("Headset: ended by the runtime");
        headset.reset();
        in_headset = false;
        const std::lock_guard lock(mutex);
        mode = wanted = HeadsetMode::off;
        news = HeadsetNews{mode, false, "The headset's runtime has ended it"};
    }

    void answer_snapshot(int w, int h) {
        with_menu = false;
        draw_now(w, h);
        with_menu = true;
        auto pixels = view->read_pixels(w, h);
        const std::lock_guard lock(mutex);
        snapshot_pixels = std::move(pixels);
        snapshot_width = w;
        snapshot_height = h;
        snapshot = Snapshot::ready;
        answered.notify_all();
    }

    // Draws as often as the headset or else the display wants while something moves
    // between two scenes, otherwise once per new frame. If GL falls behind, it picks
    // up the latest one without blocking the machine.
    void run() {
        try {
            if (!SDL_GL_MakeCurrent(window, context))
                fail("OpenGL context");
            Clock::time_point next = Clock::now();
            unsigned pictures = 0;
            Clock::duration worn{};
            for (;;) {
                const bool paced = headset && headset->paced();
                int w = 0, h = 0;
                bool asked = false;
                {
                    std::unique_lock lock(mutex);
                    const auto due = [&] {
                        return stop || newest != frame || redraw || wanted != mode ||
                               snapshot == Snapshot::wanted;
                    };
                    if (!paced && moves)
                        changed.wait_until(lock, next, [&] { return stop; });
                    else if (!paced && headset) // to notice when it wants to start
                        changed.wait_for(lock, std::chrono::milliseconds(50), due);
                    else if (!paced)
                        changed.wait(lock, due);
                    if (!stop && wanted != mode)
                        change_headset(lock);
                    if (stop)
                        break;
                    if (frame != newest)
                        take(newest);
                    menu = newest_menu;
                    redraw = false;
                    asked = snapshot == Snapshot::wanted;
                    if (std::exchange(recenter, false) && headset)
                        headset->recenter();
                    w = width;
                    h = height;
                    next = third::next_picture(next, Clock::now(),
                                               std::chrono::duration_cast<Clock::duration>(
                                                   std::chrono::duration<double>(1 / refresh)));
                }
                if (asked)
                    answer_snapshot(w, h);
                const auto start = Clock::now();
                draw_now(w, h);
                SDL_GL_SwapWindow(window);
                check_headset();
                if (paced) {
                    ++pictures;
                    worn += Clock::now() - start;
                }
            }
            if (pictures)
                SDL_Log("Headset: %u pictures, %.1f per second", pictures,
                        pictures / std::chrono::duration<double>(worn).count());
        } catch (...) {
            const std::lock_guard lock(mutex);
            failure = std::current_exception();
            answered.notify_all();
        }
        headset.reset(); // needs the context
        SDL_GL_MakeCurrent(window, nullptr);
    }

    // Continues the outer columns of panel and status bar to the sides of
    // the window. Above them is the world, over which nothing is drawn.
    void extend_panel(const Rectangle &r, int left, int right, std::span<const std::uint32_t> image,
                      std::span<const std::uint8_t> hole, int columns, int rows) {
        if (rows != int(picture_rows) || image.size() < std::size_t(columns * rows) ||
            hole.size() < std::size_t(columns * rows))
            return;
        std::vector<std::uint32_t> color(std::size_t(rows), 0);
        std::vector<std::uint8_t> open(std::size_t(rows), 1);
        const auto side = [&](int column, int x, int width) {
            if (width <= 0)
                return;
            for (int row = panel_row; row < rows; ++row) {
                const auto at = std::size_t(row * columns + column);
                color[std::size_t(row)] = image[at];
                open[std::size_t(row)] = hole[at];
            }
            view->draw_picture(x, r.y, width, r.height, color, open, 1, rows);
        };
        side(inset, left, r.x - left);
        side(columns - 1 - inset, r.x + r.width, right - r.x - r.width);
    }
};

void GlPresenter::Impl::draw(const Frame &frame, int width, int height, const Scene *from,
                             double part) {
    const Scene *scene = frame.scene.get();
    if (width < 2 || height < 2)
        return;
    in_flight = scene != nullptr;
    const third::Moment moment = scene ? moment_of(from, *scene, part) : third::Moment{};
    in_headset = headset && draw_headset(frame, moment, width, height);
    if (in_headset)
        return;
    view->clear(0, 0, width, height, {0, 0, 0});
    const auto &image = frame.image;
    const int eyes = options.stereo ? 2 : 1;
    const bool modelled = with_cockpit(frame, false);
    // By how much more than the original's the window shows.
    const double wider = modelled ? std::tan(fov * std::numbers::pi / 360) : 1;
    if (modelled)
        prepare_cockpit(frame);
    if (scene) {
        upload(frame);
        for (int eye = 0; eye < eyes; ++eye) {
            Rectangle r = picture(width / eyes, height);
            const int left = eye * (width / eyes), full = width / eyes;
            r.x += left;
            const double view_rows = scene->rows;
            const int rows = int(r.height * view_rows / picture_rows + 0.5);
            const double offset =
                options.stereo ? (eye ? 0.5 : -0.5) * eye_distance / unit(*scene) : 0;
            // The eye against the seat, which stays the original's without a cockpit.
            EyeView from_seat;
            from_seat.position.x = -offset * unit(*scene);
            if (modelled)
                shake_eye(*scene, false, from_seat);
            const auto to_world = [&](const Vec3 &v) {
                return moment.right_to_left * v.x + moment.up * v.y + moment.forward * v.z;
            };
            const Vec3 at = moment.eye + to_world(from_seat.position) * (1 / unit(*scene));
            GlView::Options look;
            // An original pixel is not square, but has this area.
            look.point_scale = float(std::sqrt(rows / view_rows * r.width / 320.0) / wider);
            look.line_width = std::max(1.0f, float(rows / view_rows / 2 / wider));
            // The original's view keeps its place and scale; the picture goes on
            // from there to the edges of the window.
            const double middle_x = r.x + r.width / 2.0, middle_y = r.y + r.height - rows / 2.0;
            const double across = 2 * scene->tan_side / r.width * wider,
                         upward = 2 * scene->tan_up / rows * wider;
            draw_world(*scene, left, 0, full, height,
                       projection((left - middle_x) * across, (left + full - middle_x) * across,
                                  -middle_y * upward, (height - middle_y) * upward, 0.05),
                       look_along(at, to_world(from_seat.forward), to_world(from_seat.up)), look,
                       moment);
            if (modelled) {
                // The game's zoom enlarges the world, but not the panel. That is at the same
                // place in both games, though the first has a higher view above it.
                const auto unzoomed = [&](double of_rows) {
                    const double shown = r.height * of_rows / picture_rows;
                    const double middle = r.y + r.height - shown / 2.0;
                    const double wide = 2 * tan_side / r.width * wider,
                                 high = 2 * 128.0 / 252 / shown * wider;
                    return projection((left - middle_x) * wide, (left + full - middle_x) * wide,
                                      -middle * high, (height - middle) * high, 0.05);
                };
                draw_cockpit(frame, left, 0, full, height, unzoomed(view_rows),
                             unzoomed(Scene{}.rows), from_seat, cockpit_look(frame, false));
            }
        }
    }
    const auto &hole = frame.hole;
    for (int eye = 0; eye < eyes; ++eye) {
        const int left = eye * (width / eyes), full = width / eyes;
        Rectangle r = picture(full, height);
        r.x += left;
        if (scene && scene->third)
            textured->draw_overlay(r.x, r.y, r.width, r.height, scene->third->overlay, true, false);
        if (scene && !scene->third && !modelled)
            extend_panel(r, left, left + full, image, hole, frame.columns, frame.rows);
        if (!modelled)
            view->draw_picture(r.x, r.y, r.width, r.height, image, hole, frame.columns, frame.rows);
        if (scene && scene->third)
            textured->draw_overlay(r.x, r.y, r.width, r.height, scene->third->overlay, false, true);
        if (upload_menu()) {
            const Rectangle place = menu_place(full, height, *menu);
            view->draw_overlay(left, 0, full, height, float(full) / float(place.width),
                               float(height) / float(place.height));
        }
    }
}

GlPresenter::GlPresenter(const GlPresenterOptions &options) : impl_(std::make_unique<Impl>()) {
    Impl &s = *impl_;
    s.options = options;
    s.cockpit_use = options.cockpit;
    s.g_forces = options.g_forces;
    s.vr_g_forces = options.vr_g_forces;
    s.fov = options.fov;
    if (options.vr && options.gles)
        throw std::runtime_error("a headset needs desktop OpenGL");
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                        options.gles ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, options.gles ? 0 : 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    s.window = SDL_CreateWindow("JetFighter", options.width, options.height,
                                SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                    (options.hidden ? SDL_WINDOW_HIDDEN : 0) |
                                    (options.fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
    if (!s.window)
        fail("window");
    s.context = SDL_GL_CreateContext(s.window);
    if (!s.context && options.gles) { // enough for the first two games
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        s.context = SDL_GL_CreateContext(s.window);
    }
    if (!s.context)
        fail("OpenGL context");
#ifdef JF2_GLES
    SDL_GL_SetSwapInterval(1); // the display paces them, and nothing else waits for that
#else
    SDL_GL_SetSwapInterval(0); // the machine's clock paces the frames
#endif
    const GlLoader loader = [](const char *name) -> GlProc { return SDL_GL_GetProcAddress(name); };
    s.loader = loader;
    s.view = std::make_unique<GlView>(loader, options.gles);
    if (options.vr) {
        s.headset =
            std::make_unique<VrHeadset>(loader, options.simulated_head.value_or(SimulatedHead{}));
    }
}

GlPresenter::~GlPresenter() = default;

void GlPresenter::forget() { ++impl_->generation; }

void GlPresenter::show_menu(std::shared_ptr<const MenuPicture> menu) {
    Impl &s = *impl_;
    int width = 0, height = 0;
    s.size(width, height);
    {
        const std::lock_guard lock(s.mutex);
        if (s.failure)
            std::rethrow_exception(s.failure);
        if (s.newest_menu == menu && s.width == width && s.height == height)
            return;
        s.newest_menu = std::move(menu);
        s.width = width;
        s.height = height;
        s.redraw = true;
    }
#ifdef __EMSCRIPTEN__
    s.menu = s.newest_menu;
    if (s.frame) {
        s.draw_now(width, height);
        SDL_GL_SwapWindow(s.window);
    }
#endif
    s.changed.notify_all();
}

std::vector<std::uint32_t> GlPresenter::snapshot(int &width, int &height) {
    Impl &s = *impl_;
#ifdef __EMSCRIPTEN__
    if (!s.frame)
        return {};
    s.answer_snapshot(s.width, s.height);
#endif
    std::unique_lock lock(s.mutex);
    if (s.snapshot != Impl::Snapshot::ready) {
        if (!s.thread.joinable())
            return {};
        s.snapshot = Impl::Snapshot::wanted;
        s.changed.notify_all();
        s.answered.wait_for(lock, std::chrono::seconds(1),
                            [&] { return s.snapshot == Impl::Snapshot::ready || s.failure; });
    }
    const bool ready = s.snapshot == Impl::Snapshot::ready;
    s.snapshot = Impl::Snapshot::none;
    if (!ready)
        return {};
    width = s.snapshot_width;
    height = s.snapshot_height;
    return std::move(s.snapshot_pixels);
}

void GlPresenter::cockpit(cockpit::Use use) { impl_->cockpit_use = use; }

void GlPresenter::g_forces(int window, int headset) {
    impl_->g_forces = window;
    impl_->vr_g_forces = headset;
}

void GlPresenter::fov(int degrees) { impl_->fov = degrees; }

void GlPresenter::headset(HeadsetMode mode) {
    {
        const std::lock_guard lock(impl_->mutex);
        impl_->wanted = mode;
    }
    impl_->changed.notify_all();
}

std::optional<GlPresenter::HeadsetNews> GlPresenter::headset_news() {
    const std::lock_guard lock(impl_->mutex);
    return std::exchange(impl_->news, {});
}

bool GlPresenter::in_headset() const { return impl_->in_headset; }

void GlPresenter::recenter() {
    const std::lock_guard lock(impl_->mutex);
    impl_->recenter = true;
}

SDL_Window *GlPresenter::window() const { return impl_->window; }

void GlPresenter::locate(float &x, float &y, const MenuPicture *menu) const {
    int width = 0, height = 0;
    SDL_GetWindowSize(impl_->window, &width, &height);
    const Rectangle r =
        menu ? Impl::menu_place(width, height, *menu) : impl_->picture(width, height);
    x = (x - float(r.x)) / float(std::max(r.width, 1));
    y = (y - float(height - r.y - r.height)) / float(std::max(r.height, 1));
}

void GlPresenter::draw(Machine &machine, std::vector<std::uint32_t> image, const Scene *scene) {
    // Another presenter may have been here, or have left no context at all.
    if (!SDL_GL_MakeCurrent(impl_->window, impl_->context))
        fail("OpenGL context");
    int width = 0, height = 0;
    impl_->size(width, height);
    // The scene stays the caller's.
    const Frame frame(machine, std::move(image),
                      std::shared_ptr<const Scene>(std::shared_ptr<void>{}, scene));
    impl_->in_headset = impl_->headset != nullptr;
    impl_->move_pilot(frame, frame.time);
    impl_->draw(frame, width, height);
}

void GlPresenter::show(Machine &machine, std::vector<std::uint32_t> image, const Scene *scene,
                       Clock::time_point due) {
    Impl &s = *impl_;
    // The game soon draws over its scene, so the thread gets a copy.
    std::shared_ptr<const Scene> copy;
    if (scene && s.newest && s.newest->scene && s.newest->scene->number == scene->number &&
        s.newest->generation == s.generation)
        copy = s.newest->scene;
    else if (scene)
        copy = std::make_shared<Scene>(*scene);
    auto frame = std::make_shared<Frame>(machine, std::move(image), std::move(copy));
    frame->due = due;
    frame->generation = s.generation;
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(s.window));
    {
        const std::lock_guard lock(s.mutex);
        if (s.failure)
            std::rethrow_exception(s.failure);
        s.newest = std::move(frame);
        s.size(s.width, s.height);
        s.refresh = mode && mode->refresh_rate > 0 ? mode->refresh_rate : usual_refresh;
    }
#ifdef __EMSCRIPTEN__ // Without threads. This is called for each picture of the display.
    if (s.frame != s.newest)
        s.take(s.newest);
    s.draw_now(s.width, s.height);
    SDL_GL_SwapWindow(s.window);
    return;
#endif
    s.changed.notify_all();
    if (!s.thread.joinable()) {
        SDL_GL_MakeCurrent(s.window, nullptr);
        s.thread = std::thread([&s] { s.run(); });
    }
}

std::vector<std::uint32_t> GlPresenter::pixels(int &width, int &height) {
    impl_->size(width, height);
    return impl_->view->read_pixels(width, height);
}

} // namespace jf2
