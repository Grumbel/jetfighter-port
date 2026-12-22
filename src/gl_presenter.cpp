// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gl_presenter.hpp"
#include "gl_view.hpp"
#include "machine.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace jf2 {
namespace {
[[noreturn]] void fail(const char *what) {
    throw std::runtime_error(std::string(what) + ": " + SDL_GetError());
}
struct Rectangle {
    int x = 0, y = 0, width = 0, height = 0;
};
constexpr double view_rows = 176, picture_rows = 200;
// The panel and the status bar of the outside views begin below this row.
constexpr int panel_row = 0x77;
// The status bar has a frame, inside of which its color begins.
constexpr int inset = 3;
} // namespace

struct GlPresenter::Impl {
    GlPresenterOptions options;
    SDL_Window *window = nullptr;
    SDL_GLContext context = nullptr;
    std::unique_ptr<GlView> view;
    bool in_flight = false; // what draw() showed last

    ~Impl() {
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

GlPresenter::GlPresenter(const GlPresenterOptions &options) : impl_(std::make_unique<Impl>()) {
    Impl &s = *impl_;
    s.options = options;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                        options.gles ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, options.gles ? 2 : 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, options.gles ? 0 : 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    s.window = SDL_CreateWindow("JetFighter II", options.width, options.height,
                                SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                    (options.hidden ? SDL_WINDOW_HIDDEN : 0) |
                                    (options.fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
    if (!s.window)
        fail("window");
    s.context = SDL_GL_CreateContext(s.window);
    if (!s.context)
        fail("OpenGL context");
    SDL_GL_SetSwapInterval(0); // the machine's clock paces the frames
    s.view = std::make_unique<GlView>(
        [](const char *name) -> GlProc { return SDL_GL_GetProcAddress(name); }, options.gles);
}

GlPresenter::~GlPresenter() = default;

SDL_Window *GlPresenter::window() const { return impl_->window; }

void GlPresenter::locate(float &x, float &y) const {
    int width = 0, height = 0;
    SDL_GetWindowSize(impl_->window, &width, &height);
    const Rectangle r = impl_->picture(width, height);
    x = (x - float(r.x)) / float(std::max(r.width, 1));
    y = (y - float(height - r.y - r.height)) / float(std::max(r.height, 1));
}

void GlPresenter::draw(Machine &machine, const Scene *scene) {
    Impl &s = *impl_;
    int width = 0, height = 0;
    s.size(width, height);
    if (width < 2 || height < 2)
        return;
    s.in_flight = scene != nullptr;
    s.view->clear(0, 0, width, height, {0, 0, 0});
    const auto image = machine.pixels();
    const int eyes = s.options.stereo ? 2 : 1;
    if (scene) {
        std::array<std::array<std::uint8_t, 3>, 256> palette;
        for (unsigned i = 0; i < 256; ++i) {
            const auto c = machine.vga().dac(std::uint8_t(i));
            for (unsigned k = 0; k < 3; ++k)
                palette[i][k] = std::uint8_t(c[k] << 2 | c[k] >> 4);
        }
        s.view->palette(palette);
        s.view->haze(palette[0x6f], scene->haze);
        s.view->upload(scene->list, false);
        for (int eye = 0; eye < eyes; ++eye) {
            Rectangle r = s.picture(width / eyes, height);
            const int left = eye * (width / eyes), full = width / eyes;
            r.x += left;
            const int rows = int(r.height * view_rows / picture_rows + 0.5);
            // Half the distance between the eyes; a unit is about a foot.
            const double offset = s.options.stereo ? (eye ? 1 : -1) * 0.105 : 0;
            const Vec3 at = scene->right_to_left * -offset;
            GlView::Options look;
            // An original pixel is not square, but has this area.
            look.point_scale = float(std::sqrt(rows / view_rows * r.width / 320.0));
            look.line_width = std::max(1.0f, float(rows / view_rows / 2));
            // The original's view keeps its place and scale; the picture goes on
            // from there to the edges of the window.
            const double middle_x = r.x + r.width / 2.0, middle_y = r.y + r.height - rows / 2.0;
            const double across = 2 * scene->tan_side / r.width, upward = 2 * scene->tan_up / rows;
            const Mat4 matrix =
                multiply(projection((left - middle_x) * across, (left + full - middle_x) * across,
                                    -middle_y * upward, (height - middle_y) * upward, 0.05),
                         look_along(at, scene->forward, scene->up));
            s.view->draw(left, 0, full, height, matrix, look);
        }
    }
    const auto hole = scene ? machine.world_mask() : std::vector<std::uint8_t>{};
    for (int eye = 0; eye < eyes; ++eye) {
        const int left = eye * (width / eyes), full = width / eyes;
        Rectangle r = s.picture(full, height);
        r.x += left;
        if (scene)
            s.extend_panel(r, left, left + full, image, hole, machine.width(), machine.height());
        s.view->draw_picture(r.x, r.y, r.width, r.height, image, hole, machine.width(),
                             machine.height());
    }
}

void GlPresenter::swap() { SDL_GL_SwapWindow(impl_->window); }

std::vector<std::uint32_t> GlPresenter::pixels(int &width, int &height) {
    impl_->size(width, height);
    return impl_->view->read_pixels(width, height);
}

} // namespace jf2
