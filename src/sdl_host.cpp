// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sdl_host.hpp"
#include "gamepad.hpp"
#include "gl_presenter.hpp"
#include "machine.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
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

constexpr int sample_rate = 48000, frame_bytes = 4;

} // namespace

struct SdlHost::Impl {
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    SDL_Texture *texture = nullptr;
    std::unique_ptr<GlPresenter> native; // in place of the two above
    bool threaded = false;
    SDL_AudioStream *audio = nullptr;
    SDL_Joystick *joystick = nullptr;
    SDL_Gamepad *gamepad = nullptr; // set as well when it is a known gamepad
    Gamepad player;
    std::string joystick_name;
    std::set<std::uint16_t> held;
    int width = 0, height = 0;
    bool fullscreen = false, square = false;

    void close_joystick() {
        SDL_CloseGamepad(gamepad);
        SDL_CloseJoystick(joystick);
        gamepad = nullptr;
        joystick = nullptr;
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
        SDL_free(ids);
        if (joystick)
            SDL_Log("Joystick: %s", SDL_GetJoystickName(joystick));
        else if (!joystick_name.empty())
            SDL_Log("No joystick matches '%s'", joystick_name.c_str());
    }

    PadState read_gamepad() const {
        constexpr SDL_GamepadButton buttons[]{
            SDL_GAMEPAD_BUTTON_SOUTH,         SDL_GAMEPAD_BUTTON_EAST,
            SDL_GAMEPAD_BUTTON_WEST,          SDL_GAMEPAD_BUTTON_NORTH,
            SDL_GAMEPAD_BUTTON_BACK,          SDL_GAMEPAD_BUTTON_START,
            SDL_GAMEPAD_BUTTON_LEFT_STICK,    SDL_GAMEPAD_BUTTON_RIGHT_STICK,
            SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
            SDL_GAMEPAD_BUTTON_DPAD_UP,       SDL_GAMEPAD_BUTTON_DPAD_DOWN,
            SDL_GAMEPAD_BUTTON_DPAD_LEFT,     SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
        static_assert(std::size(buttons) == std::size_t(Pad::count));
        PadState state;
        for (std::size_t i = 0; i < std::size(buttons); ++i)
            state.buttons[i] = SDL_GetGamepadButton(gamepad, buttons[i]);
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

    ~Impl() {
        close_joystick();
        SDL_DestroyAudioStream(audio);
        SDL_DestroyTexture(texture);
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
    SDL_SetAppMetadata("JetFighter", nullptr, nullptr);
    if (options.vr)
        VrHeadset::prepare_video();
    checked(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD));
    impl_->square = options.square_pixels;
    impl_->joystick_name = options.joystick;
    impl_->fullscreen = options.fullscreen;
    if (options.native) {
#ifdef JF2_GLES // Such processors are slow, but have several cores.
        impl_->threaded = true;
#else
        impl_->threaded = options.threaded || options.vr;
#endif
        GlPresenterOptions gl;
        gl.gles = options.gles;
        gl.stereo = options.stereo;
        gl.vr = options.vr;
        gl.simulated_head = options.simulated_head;
        gl.fullscreen = options.fullscreen;
        gl.square_pixels = options.square_pixels;
        gl.width = options.width ? options.width : options.stereo ? 1600 : 960;
        gl.height = options.height                            ? options.height
                    : options.square_pixels || options.stereo ? 600
                                                              : 720;
        impl_->native = std::make_unique<GlPresenter>(gl);
        impl_->window = impl_->native->window();
    } else
        checked(SDL_CreateWindowAndRenderer("JetFighter", options.width ? options.width : 960,
                                            options.height          ? options.height
                                            : options.square_pixels ? 600
                                                                    : 720,
                                            SDL_WINDOW_RESIZABLE |
                                                (options.fullscreen ? SDL_WINDOW_FULLSCREEN : 0),
                                            &impl_->window, &impl_->renderer));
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
}

SdlHost::~SdlHost() = default;

bool SdlHost::poll(Machine &machine) {
    auto &s = *impl_;
    auto release_all = [&] {
        for (auto code : s.held)
            machine.key(code, false);
        s.held.clear();
    };
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_QUIT:
            return false;
        case SDL_EVENT_KEY_DOWN:
            if (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT)) {
                if (!event.key.repeat) {
                    s.fullscreen = !s.fullscreen;
                    SDL_SetWindowFullscreen(s.window, s.fullscreen);
                }
                break;
            }
            if (VrHeadset *headset = s.native ? s.native->headset() : nullptr;
                headset && event.key.scancode == SDL_SCANCODE_R &&
                (event.key.mod & SDL_KMOD_CTRL)) {
                headset->recenter();
                break;
            }
            // Repeats pass through: PC keyboards repeat make codes as well.
            if (const auto code = scancode(event.key.scancode)) {
                machine.key(code, true);
                s.held.insert(code);
            }
            break;
        case SDL_EVENT_KEY_UP:
            if (const auto code = scancode(event.key.scancode); s.held.erase(code))
                machine.key(code, false);
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            release_all();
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
    if (s.native && s.native->headset() && s.native->headset()->exit_requested())
        return false;
    if (s.gamepad) {
        s.player.update(machine, s.read_gamepad(), Vga::frame_us / 1e6);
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

void SdlHost::present(Machine &machine, const Scene *scene,
                      std::chrono::steady_clock::time_point due) {
    auto &s = *impl_;
    if (s.native) {
        if (s.threaded) {
            s.native->show(machine, scene, due);
            return;
        }
        s.native->draw(machine, scene);
        s.native->swap();
        return;
    }
    const auto image = machine.pixels();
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
    checked(SDL_UpdateTexture(s.texture, nullptr, image.data(), s.width * 4));
    SDL_SetRenderDrawColor(s.renderer, 0, 0, 0, 255);
    checked(SDL_RenderClear(s.renderer));
    checked(SDL_RenderTexture(s.renderer, s.texture, nullptr, nullptr));
    checked(SDL_RenderPresent(s.renderer));
}

} // namespace jf2
