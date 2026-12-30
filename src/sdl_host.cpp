// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sdl_host.hpp"
#include "app_icon.h"
#include "gamepad.hpp"
#include "keyboard.hpp"
#include "machine.hpp"
#include "startup_report.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace jf2 {
namespace {

void checked(bool ok) {
    if (!ok)
        throw std::runtime_error(SDL_GetError());
}

// SDL scancodes are positions, which is what a PC keyboard sent.
std::uint16_t scancode(SDL_Scancode code) {
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) {
        constexpr std::uint8_t letters[]{0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17,
                                         0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13,
                                         0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c};
        return letters[code - SDL_SCANCODE_A];
    }
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0)
        return std::uint16_t(2 + code - SDL_SCANCODE_1);
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F10)
        return std::uint16_t(0x3b + code - SDL_SCANCODE_F1);
    switch (code) {
    case SDL_SCANCODE_F11:
        return 0x57;
    case SDL_SCANCODE_F12:
        return 0x58;
    case SDL_SCANCODE_ESCAPE:
        return 0x01;
    case SDL_SCANCODE_MINUS:
        return 0x0c;
    case SDL_SCANCODE_EQUALS:
        return 0x0d;
    case SDL_SCANCODE_BACKSPACE:
        return 0x0e;
    case SDL_SCANCODE_TAB:
        return 0x0f;
    case SDL_SCANCODE_LEFTBRACKET:
        return 0x1a;
    case SDL_SCANCODE_RIGHTBRACKET:
        return 0x1b;
    case SDL_SCANCODE_RETURN:
        return 0x1c;
    case SDL_SCANCODE_LCTRL:
        return 0x1d;
    case SDL_SCANCODE_SEMICOLON:
        return 0x27;
    case SDL_SCANCODE_APOSTROPHE:
        return 0x28;
    case SDL_SCANCODE_GRAVE:
        return 0x29;
    case SDL_SCANCODE_LSHIFT:
        return 0x2a;
    case SDL_SCANCODE_BACKSLASH:
    case SDL_SCANCODE_NONUSHASH:
        return 0x2b;
    case SDL_SCANCODE_COMMA:
        return 0x33;
    case SDL_SCANCODE_PERIOD:
        return 0x34;
    case SDL_SCANCODE_SLASH:
        return 0x35;
    case SDL_SCANCODE_RSHIFT:
        return 0x36;
    case SDL_SCANCODE_KP_MULTIPLY:
        return 0x37;
    case SDL_SCANCODE_LALT:
        return 0x38;
    case SDL_SCANCODE_SPACE:
        return 0x39;
    case SDL_SCANCODE_CAPSLOCK:
        return 0x3a;
    case SDL_SCANCODE_NUMLOCKCLEAR:
        return 0x45;
    case SDL_SCANCODE_SCROLLLOCK:
        return 0x46;
    case SDL_SCANCODE_KP_7:
        return 0x47;
    case SDL_SCANCODE_KP_8:
        return 0x48;
    case SDL_SCANCODE_KP_9:
        return 0x49;
    case SDL_SCANCODE_KP_MINUS:
        return 0x4a;
    case SDL_SCANCODE_KP_4:
        return 0x4b;
    case SDL_SCANCODE_KP_5:
        return 0x4c;
    case SDL_SCANCODE_KP_6:
        return 0x4d;
    case SDL_SCANCODE_KP_PLUS:
        return 0x4e;
    case SDL_SCANCODE_KP_1:
        return 0x4f;
    case SDL_SCANCODE_KP_2:
        return 0x50;
    case SDL_SCANCODE_KP_3:
        return 0x51;
    case SDL_SCANCODE_KP_0:
        return 0x52;
    case SDL_SCANCODE_KP_PERIOD:
        return 0x53;
    case SDL_SCANCODE_NONUSBACKSLASH:
        return 0x56;
    case SDL_SCANCODE_KP_ENTER:
        return 0xe01c;
    case SDL_SCANCODE_RCTRL:
        return 0xe01d;
    case SDL_SCANCODE_KP_DIVIDE:
        return 0xe035;
    case SDL_SCANCODE_RALT:
        return 0xe038;
    case SDL_SCANCODE_HOME:
        return 0xe047;
    case SDL_SCANCODE_UP:
        return 0xe048;
    case SDL_SCANCODE_PAGEUP:
        return 0xe049;
    case SDL_SCANCODE_LEFT:
        return 0xe04b;
    case SDL_SCANCODE_RIGHT:
        return 0xe04d;
    case SDL_SCANCODE_END:
        return 0xe04f;
    case SDL_SCANCODE_DOWN:
        return 0xe050;
    case SDL_SCANCODE_PAGEDOWN:
        return 0xe051;
    case SDL_SCANCODE_INSERT:
        return 0xe052;
    case SDL_SCANCODE_DELETE:
        return 0xe053;
    default:
        return 0;
    }
}

// Thumbsticks do not return to the exact center. This is the dead zone that
// XInput recommends for the left stick; the rest keeps its full range.
double thumbstick(Sint16 value) {
    constexpr double dead = 7849 / 32768.0;
    const double x = value / 32768.0;
    return std::abs(x) <= dead ? 0 : std::copysign((std::abs(x) - dead) / (1 - dead), x);
}

// By Pad.
constexpr SDL_GamepadButton pad_buttons[]{
    SDL_GAMEPAD_BUTTON_SOUTH,         SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_WEST,          SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_BACK,          SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_LEFT_STICK,    SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_DPAD_UP,       SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT,     SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
static_assert(std::size(pad_buttons) == std::size_t(Pad::count));

constexpr int sample_rate = 48000, frame_bytes = 4;

} // namespace

struct SdlHost::Impl {
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    SDL_Texture *texture = nullptr;
    std::unique_ptr<GlPresenter> native; // in place of the two above
    SDL_AudioStream *audio = nullptr;
    SDL_Joystick *joystick = nullptr;
    SDL_Gamepad *gamepad = nullptr; // set as well when it is a known gamepad
    Gamepad player;
    std::string joystick_name;
    std::map<std::uint16_t, Controls::Keys> held; // what the game got for a key
    bool pad_used = false;                        // and not the keyboard
    int width = 0, height = 0;
    bool square = false, stereo = false;
    Request request = Request::none;
    // The button that closes the menu is not one for the game.
    bool pad_must_rest = false, centered = true;
    std::vector<std::uint32_t> image; // without OpenGL: what is shown, and the menu
    SDL_Texture *menu_texture = nullptr;
    std::shared_ptr<const MenuPicture> menu, uploaded_menu;

    void close_joystick() {
        SDL_CloseGamepad(gamepad);
        SDL_CloseJoystick(joystick);
        gamepad = nullptr;
        joystick = nullptr;
    }

    void let_go(Machine &machine, std::uint16_t key) {
        const auto at = held.find(key);
        if (at == held.end())
            return;
        const Controls::Keys keys = std::move(at->second);
        held.erase(at);
        for (const auto code : keys)
            if (std::ranges::none_of(held, [code](const auto &other) {
                    return std::ranges::find(other.second, code) != other.second.end();
                }))
                machine.key(code, false);
    }
    void let_go(Machine &machine) {
        while (!held.empty())
            let_go(machine, held.begin()->first);
    }

    void press(Machine &machine, std::uint16_t key, bool repeat, const Controls &controls) {
        // Repeats pass through: PC keyboards repeat make codes as well. But not of a key
        // that went down in the menu.
        if (repeat) {
            if (const auto at = held.find(key); at != held.end() && !at->second.empty())
                machine.key(at->second.back(), true);
            return;
        }
        // The player's keys are for flights: in menus one has to type. With Shift, Ctrl
        // or Alt a key is still the game's.
        const bool modified = std::ranges::any_of(held, [](const auto &other) {
            constexpr std::uint16_t modifiers[]{0x1d, 0xe01d, 0x2a, 0x36, 0x38, 0xe038};
            return std::ranges::find(modifiers, other.first) != std::end(modifiers) &&
                   other.second == Controls::Keys{other.first};
        });
        const auto action =
            modified || machine.screen() != Screen::flight ? std::nullopt : controls.chosen(key);
        Controls::Keys keys = action ? controls.sent(*action) : Controls::Keys{key};
        for (const auto code : keys)
            machine.key(code, true);
        held[key] = std::move(keys);
    }

    // Some keyboards also register as joysticks, so a device that SDL knows
    // to be a gamepad wins over one that merely comes first.
    void choose_joystick() {
        close_joystick();
        if (joystick_name == "none")
            return;
        int count = 0;
        SDL_JoystickID *ids = SDL_GetJoysticks(&count);
        for (const bool want_gamepad : {true, false})
            for (int i = 0; i < count && !joystick; ++i) {
                const char *name = SDL_GetJoystickNameForID(ids[i]);
                if (joystick_name.empty() ? SDL_IsGamepad(ids[i]) != want_gamepad
                                          : !name || !SDL_strcasestr(name, joystick_name.c_str()))
                    continue;
                joystick = SDL_OpenJoystick(ids[i]);
                if (joystick && SDL_GetNumJoystickAxes(joystick) < 2)
                    close_joystick();
                if (joystick && SDL_IsGamepad(ids[i]))
                    gamepad = SDL_OpenGamepad(ids[i]);
            }
        pad_used = gamepad;
        SDL_free(ids);
        if (joystick)
            SDL_Log("Joystick: %s", SDL_GetJoystickName(joystick));
        else if (!joystick_name.empty())
            SDL_Log("No joystick matches '%s'", joystick_name.c_str());
        report_gamepad(gamepad);
    }

    PadState read_gamepad() const {
        PadState state;
        for (std::size_t i = 0; i < std::size(pad_buttons); ++i)
            state.buttons[i] = SDL_GetGamepadButton(gamepad, pad_buttons[i]);
        auto axis = [&](SDL_GamepadAxis which) { return SDL_GetGamepadAxis(gamepad, which); };
        state.left_x = thumbstick(axis(SDL_GAMEPAD_AXIS_LEFTX));
        state.left_y = thumbstick(axis(SDL_GAMEPAD_AXIS_LEFTY));
        state.right_x = thumbstick(axis(SDL_GAMEPAD_AXIS_RIGHTX));
        state.right_y = thumbstick(axis(SDL_GAMEPAD_AXIS_RIGHTY));
        state.left_trigger = axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.0;
        state.right_trigger = axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.0;
        return state;
    }

    Joystick read_joystick() const {
        return {SDL_GetJoystickAxis(joystick, 0) / 32768.0,
                SDL_GetJoystickAxis(joystick, 1) / 32768.0,
                {SDL_GetJoystickButton(joystick, 0), SDL_GetJoystickButton(joystick, 1)}};
    }

    // The guest runs on the system clock and the sound card on its own. Hold
    // the queue near a fixed length by resampling, too little to be heard.
    void play(std::span<const std::int16_t> samples) {
        constexpr int target = sample_rate * 60 / 1000; // frames
        const int queued = SDL_GetAudioStreamQueued(audio) / frame_bytes;
        if (queued == 0) { // starting, or the emulation fell behind
            const std::vector<std::int16_t> silence(std::size_t(target) * 2);
            SDL_PutAudioStreamData(audio, silence.data(), target * frame_bytes);
        } else if (queued > 4 * target)
            return;
        const float error = float(queued - target) / target;
        SDL_SetAudioStreamFrequencyRatio(audio, 1 + 0.005f * std::clamp(error, -1.0f, 1.0f));
        SDL_PutAudioStreamData(audio, samples.data(), int(samples.size_bytes()));
    }

    void toggle_fullscreen() {
        SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
    }

    // Without OpenGL.
    void draw() {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        checked(SDL_RenderClear(renderer));
        checked(SDL_RenderTexture(renderer, texture, nullptr, nullptr));
        if (menu) {
            if (!menu_texture) {
                menu_texture =
                    SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                      SDL_TEXTUREACCESS_STREAMING, menu->width, menu->height);
                checked(menu_texture);
                SDL_SetTextureBlendMode(menu_texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
            }
            if (uploaded_menu != menu)
                checked(
                    SDL_UpdateTexture(menu_texture, nullptr, menu->pixels.data(), menu->width * 4));
            uploaded_menu = menu;
            const SDL_FRect place = menu_place();
            checked(SDL_RenderTexture(renderer, menu_texture, nullptr, &place));
        }
        checked(SDL_RenderPresent(renderer));
    }
    SDL_FRect menu_place() const { // the picture is 960 wide
        const float height = square ? 600 : 720, width = height * 4 / 3;
        return {(960 - width) / 2, 0, width, height};
    }

    // An event while the menu waits for a button or a key.
    void listen(Menu &m, const SDL_Event &event) {
        const auto cancel = [&] {
            m.stop_listening();
            m.message.clear();
        };
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            const std::uint16_t code = scancode(event.key.scancode);
            if (event.key.scancode == SDL_SCANCODE_ESCAPE || event.key.scancode == SDL_SCANCODE_F12)
                cancel();
            else if (m.on_key && bindable(code)) {
                const auto heard = std::exchange(m.on_key, {});
                m.stop_listening();
                heard(code);
            } else if (m.on_key)
                m.message = "This key cannot be used";
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
            cancel();
        else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            if (m.on_key)
                return cancel();
            const auto *const at = std::ranges::find(pad_buttons, event.gbutton.button);
            if (at == std::end(pad_buttons))
                return;
            const auto button = Pad(at - pad_buttons);
            const bool shifted =
                gamepad && SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
            if (button == Pad::right_shoulder)
                return; // the one to hold
            if (button == Pad::start && !shifted)
                return cancel();
            const auto heard = std::exchange(m.on_button, {});
            m.stop_listening();
            heard({button, shifted});
        }
    }

    // An event for the menu, whose page may be gone after it.
    void navigate(Menu &m, SDL_Event &event) {
        using Key = Menu::Key;
        const auto place = [&](float x, float y) {
            const MenuPicture size{m.room.width, m.room.height, {}};
            if (native)
                native->locate(x, y, &size);
            else {
                SDL_RenderCoordinatesFromWindow(renderer, x, y, &x, &y);
                const SDL_FRect r = menu_place();
                x = (x - r.x) / r.w;
                y = (y - r.y) / r.h;
            }
            return std::pair(double(x) * size.width, double(y) * size.height);
        };
        if (m.listening())
            return listen(m, event);
        switch (event.type) {
        case SDL_EVENT_KEY_DOWN:
            switch (event.key.scancode) {
            case SDL_SCANCODE_UP:
            case SDL_SCANCODE_KP_8:
                return m.key(Key::up);
            case SDL_SCANCODE_DOWN:
            case SDL_SCANCODE_KP_2:
                return m.key(Key::down);
            case SDL_SCANCODE_LEFT:
            case SDL_SCANCODE_KP_4:
                return m.key(Key::left);
            case SDL_SCANCODE_RIGHT:
            case SDL_SCANCODE_KP_6:
                return m.key(Key::right);
            default:
                break;
            }
            if (event.key.repeat)
                return;
            switch (event.key.scancode) {
            case SDL_SCANCODE_RETURN:
            case SDL_SCANCODE_KP_ENTER:
            case SDL_SCANCODE_SPACE:
                return m.key(Key::select);
            case SDL_SCANCODE_ESCAPE:
            case SDL_SCANCODE_BACKSPACE:
                return m.key(Key::back);
            case SDL_SCANCODE_DELETE:
                return m.key(Key::clear);
            case SDL_SCANCODE_F12:
                return m.close();
            default:
                return;
            }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            switch (event.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP:
                return m.key(Key::up);
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
                return m.key(Key::down);
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
                return m.key(Key::left);
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
                return m.key(Key::right);
            case SDL_GAMEPAD_BUTTON_SOUTH:
                return m.key(Key::select);
            case SDL_GAMEPAD_BUTTON_EAST:
            case SDL_GAMEPAD_BUTTON_BACK:
                return m.key(Key::back);
            case SDL_GAMEPAD_BUTTON_NORTH:
                return m.key(Key::clear);
            case SDL_GAMEPAD_BUTTON_START:
            case SDL_GAMEPAD_BUTTON_GUIDE:
                return m.close();
            default:
                return;
            }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            if (event.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTY)
                return;
            const int value = event.gaxis.value;
            if (std::abs(value) < 12000)
                centered = true;
            else if (std::abs(value) > 20000 && std::exchange(centered, false))
                m.key(value < 0 ? Key::up : Key::down);
            return;
        }
        case SDL_EVENT_MOUSE_MOTION: {
            const auto [x, y] = place(event.motion.x, event.motion.y);
            return m.point(x, y);
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            const auto [x, y] = place(event.button.x, event.button.y);
            if (event.button.button == SDL_BUTTON_LEFT)
                m.click(x, y);
            else if (event.button.button == SDL_BUTTON_RIGHT)
                m.key(Key::back);
            return;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            if (event.wheel.y != 0)
                m.key(event.wheel.y > 0 ? Key::up : Key::down);
            return;
        default:
            return;
        }
    }

    ~Impl() {
        close_joystick();
        SDL_DestroyAudioStream(audio);
        SDL_DestroyTexture(texture);
        SDL_DestroyTexture(menu_texture);
        SDL_DestroyRenderer(renderer);
        if (native)
            native.reset(); // owns the window
        else
            SDL_DestroyWindow(window);
        SDL_Quit();
    }
};

SdlHost::SdlHost(const HostOptions &options) : impl_(std::make_unique<Impl>()) {
    // Leave SIGINT to the OS so that Ctrl-C works whatever the guest does.
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    SDL_SetAppMetadata("JetFighter", nullptr, "jetfighter123");
    // The keyboard is in the window, but the player looks at the headset.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    checked(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD));
    impl_->square = options.square_pixels;
    impl_->stereo = options.stereo;
    impl_->joystick_name = options.joystick;
    if (options.opengl) {
        GlPresenterOptions gl;
        gl.gles = options.gles;
        gl.stereo = options.stereo;
        gl.simulated_head = options.simulated_head;
        gl.fullscreen = options.fullscreen;
        gl.square_pixels = options.square_pixels;
        gl.cockpit = options.cockpit;
        gl.g_forces = options.g_forces;
        gl.vr_g_forces = options.vr_g_forces;
        gl.fov = options.fov;
        gl.width = options.width ? options.width : options.stereo ? 1600 : 960;
        gl.height = options.height                            ? options.height
                    : options.square_pixels || options.stereo ? 600
                                                              : 720;
        try {
            impl_->native = std::make_unique<GlPresenter>(gl);
            impl_->window = impl_->native->window();
        } catch (const std::exception &error) {
            if (options.needs_opengl)
                throw;
            SDL_Log("Without OpenGL: %s", error.what());
        }
        if (impl_->native && options.vr)
            impl_->native->headset(HeadsetMode::on);
    }
    if (!impl_->native)
        checked(SDL_CreateWindowAndRenderer("JetFighter", options.width ? options.width : 960,
                                            options.height          ? options.height
                                            : options.square_pixels ? 600
                                                                    : 720,
                                            SDL_WINDOW_RESIZABLE |
                                                (options.fullscreen ? SDL_WINDOW_FULLSCREEN : 0),
                                            &impl_->window, &impl_->renderer));
    app_icon_set(impl_->window);
    report_video(impl_->window);
    if (impl_->renderer)
        report_renderer(impl_->renderer);
    if (options.mute)
        return;
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, sample_rate};
    if (SDL_InitSubSystem(SDL_INIT_AUDIO))
        impl_->audio =
            SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (impl_->audio)
        SDL_ResumeAudioStreamDevice(impl_->audio);
    else
        SDL_Log("No sound: %s", SDL_GetError());
    if (impl_->audio)
        report_audio(SDL_GetAudioStreamDevice(impl_->audio));
}

SdlHost::~SdlHost() = default;

GlPresenter *SdlHost::presenter() const { return impl_->native.get(); }

SdlHost::Request SdlHost::request() { return std::exchange(impl_->request, Request::none); }

bool SdlHost::fullscreen() const {
    return SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN;
}

void SdlHost::fullscreen(bool on) { SDL_SetWindowFullscreen(impl_->window, on); }

std::string SdlHost::menu_help() const {
    return impl_->pad_used ? "{pad:dpad} choose{gap}{pad:a} select{gap}{pad:b} back"
                           : "Arrows: choose{gap}Enter: select{gap}Esc: back";
}

bool SdlHost::has_gamepad() const { return impl_->gamepad; }
bool SdlHost::uses_gamepad() const { return impl_->pad_used; }

std::string SdlHost::faces() const {
    std::string all;
    for (int i = 0; i < 4 && impl_->gamepad; ++i)
        switch (SDL_GetGamepadButtonLabel(impl_->gamepad, pad_buttons[i])) {
        case SDL_GAMEPAD_BUTTON_LABEL_A:
            all += 'A';
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_B:
            all += 'B';
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_X:
            all += 'X';
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_Y:
            all += 'Y';
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
            all += 'c';
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
            all += 'o';
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
            all += 's';
            break;
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
            all += 't';
            break;
        default:
            break;
        }
    return all.size() == 4 ? all : "ABXY";
}

MenuRoom SdlHost::menu_room() const {
    const auto &s = *impl_;
    if (!s.native)
        return {};
    if (s.native->in_headset())
        return {.sides = true, .below = true, .apart = true};
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(s.window, &width, &height);
    if (s.stereo)
        width /= 2;
    MenuRoom room;
    room.below = width >= 800 && height >= 600; // else the small letters cannot be read
    if (width < 800 || height < 480 || width * 2 < height * 3)
        return room;
    // The boxes beside the menu need this width.
    constexpr int least = 1280;
    room.sides = room.below;
    room.width = std::min(720 * width / height, 2600);
    if (room.width < least) {
        room.width = least;
        room.height = least * height / width;
    }
    return room;
}

void SdlHost::release(Machine &machine) {
    auto &s = *impl_;
    s.let_go(machine);
    for (unsigned button = 0; button < 3; ++button)
        machine.mouse_button(button, false);
    s.player.release(machine);
    s.pad_must_rest = true;
    if (s.audio)
        SDL_ClearAudioStream(s.audio);
}

bool SdlHost::poll(Machine &machine, Menu &menu, const Controls &controls) {
    auto &s = *impl_;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_KEY_DOWN)
            s.pad_used = false;
        else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                 (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
                  std::abs(event.gaxis.value) > 12000))
            s.pad_used = s.gamepad;
        if (event.type == SDL_EVENT_KEY_DOWN) {
            const SDL_Scancode key = event.key.scancode;
            const bool alt = event.key.mod & SDL_KMOD_ALT, shift = event.key.mod & SDL_KMOD_SHIFT,
                       ctrl = event.key.mod & SDL_KMOD_CTRL;
            if (key == SDL_SCANCODE_RETURN && alt && !menu.listening()) {
                if (!event.key.repeat)
                    s.toggle_fullscreen();
                continue;
            }
            if (key == SDL_SCANCODE_R && ctrl && !menu.listening() && s.native &&
                s.native->in_headset()) {
                s.native->recenter();
                continue;
            }
            if (!menu.open() && event.key.key == SDLK_G && alt) {
                if (!event.key.repeat)
                    s.request = Request::view;
                continue;
            }
            // JetFighter III has a view on F12 and a resolution on Shift+F12. The first
            // is Ctrl+F12 here, of which the game gets to see only the F12.
            if (!menu.open() && key == SDL_SCANCODE_F12 && !shift && !ctrl) {
                if (!event.key.repeat)
                    s.request = Request::menu;
                continue;
            }
            if (!menu.open() && key == SDL_SCANCODE_F12 && ctrl)
                for (const std::uint16_t code : {0x1d, 0xe01d})
                    s.let_go(machine, code);
        }
        if (menu.open()) {
            s.navigate(menu, event);
            if (event.type != SDL_EVENT_QUIT && event.type != SDL_EVENT_JOYSTICK_ADDED &&
                event.type != SDL_EVENT_JOYSTICK_REMOVED)
                continue;
        }
        switch (event.type) {
        case SDL_EVENT_QUIT:
            return false;
        case SDL_EVENT_KEY_DOWN:
            if (const auto code = scancode(event.key.scancode); code)
                s.press(machine, code, event.key.repeat, controls);
            break;
        case SDL_EVENT_KEY_UP:
            s.let_go(machine, scancode(event.key.scancode));
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            s.let_go(machine);
            break;
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (s.native) {
                const bool moved = event.type == SDL_EVENT_MOUSE_MOTION;
                float x = moved ? event.motion.x : event.button.x;
                float y = moved ? event.motion.y : event.button.y;
                s.native->locate(x, y);
                machine.move_mouse(x, y);
                if (!moved && event.button.button <= 3) {
                    constexpr unsigned index[]{0, 0, 2, 1};
                    machine.mouse_button(index[event.button.button], event.button.down);
                }
                break;
            }
            if (!s.width)
                break;
            SDL_ConvertEventToRenderCoordinates(s.renderer, &event);
            const bool motion = event.type == SDL_EVENT_MOUSE_MOTION;
            int w = 0, h = 0;
            SDL_GetRenderLogicalPresentation(s.renderer, &w, &h, nullptr);
            machine.move_mouse((motion ? event.motion.x : event.button.x) / std::max(w, 1),
                               (motion ? event.motion.y : event.button.y) / std::max(h, 1));
            if (!motion && event.button.button <= 3) {
                constexpr unsigned index[]{0, 0, 2, 1};
                machine.mouse_button(index[event.button.button], event.button.down);
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (event.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE ||
                (event.gbutton.button == SDL_GAMEPAD_BUTTON_START &&
                 !(machine.screen() == Screen::flight && s.gamepad &&
                   SDL_GetGamepadButton(s.gamepad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER))))
                s.request = Request::menu;
            break;
        case SDL_EVENT_JOYSTICK_ADDED:
            if (!s.joystick)
                s.choose_joystick();
            break;
        case SDL_EVENT_JOYSTICK_REMOVED:
            if (s.joystick && SDL_GetJoystickID(s.joystick) == event.jdevice.which)
                s.choose_joystick();
            break;
        }
    }
    if (menu.open())
        return true;
    if (s.gamepad) {
        const PadState state = s.read_gamepad();
        s.pad_must_rest &= std::ranges::count(state.buttons, true) != 0;
        if (!s.pad_must_rest)
            s.player.update(machine, state, Vga::frame_us / 1e6, controls);
    } else {
        s.player.release(machine);
        if (s.joystick)
            machine.joystick = s.read_joystick();
    }
    return true;
}

void SdlHost::play(std::span<const std::int16_t> audio) {
    if (impl_->audio && !audio.empty())
        impl_->play(audio);
}

void SdlHost::present(Machine &machine, std::vector<std::uint32_t> image, const Scene *scene,
                      std::chrono::steady_clock::time_point due) {
    auto &s = *impl_;
    if (s.native) {
        s.native->show(machine, std::move(image), scene, due);
        return;
    }
    s.image = std::move(image);
    if (!s.texture || s.width != machine.width() || s.height != machine.height()) {
        SDL_DestroyTexture(s.texture);
        s.width = machine.width();
        s.height = machine.height();
        s.texture = SDL_CreateTexture(s.renderer, SDL_PIXELFORMAT_XRGB8888,
                                      SDL_TEXTUREACCESS_STREAMING, s.width, s.height);
        checked(s.texture);
        SDL_SetTextureScaleMode(s.texture, SDL_SCALEMODE_NEAREST);
        // Every mode filled the same 4:3 monitor.
        checked(SDL_SetRenderLogicalPresentation(s.renderer, 960, s.square ? 600 : 720,
                                                 SDL_LOGICAL_PRESENTATION_LETTERBOX));
    }
    checked(SDL_UpdateTexture(s.texture, nullptr, s.image.data(), s.width * 4));
    s.draw();
}

void SdlHost::show_menu(std::shared_ptr<const MenuPicture> menu) {
    auto &s = *impl_;
    if (s.native) {
        s.native->show_menu(std::move(menu));
        return;
    }
    s.menu = std::move(menu);
    if (s.menu && s.texture)
        s.draw();
}

std::vector<std::uint32_t> SdlHost::snapshot(int &width, int &height) {
    auto &s = *impl_;
    if (s.native)
        return s.native->snapshot(width, height);
    width = s.width;
    height = s.height;
    return s.image;
}

} // namespace jf2
