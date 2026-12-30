// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vr_headset.hpp"
#include "headset_wear.hpp"
#include "platform.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <stdexcept>
#include <utility>
#include <vector>

#ifdef JF2_OPENXR
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
// After it.
#include <unknwn.h>
#define XR_USE_PLATFORM_WIN32
#else
// What the graphics bindings need of the platforms' headers. The handles come
// from the current context.
struct _XDisplay;
using Display = _XDisplay;
using GLXFBConfig = struct __GLXFBConfigRec *;
using GLXDrawable = unsigned long;
using GLXContext = struct __GLXcontextRec *;
using EGLDisplay = void *;
using EGLConfig = void *;
using EGLContext = void *;
using EGLenum = unsigned int;
#define XR_USE_PLATFORM_XLIB
#define XR_USE_PLATFORM_EGL
#endif
#define XR_USE_GRAPHICS_API_OPENGL
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#ifndef _WIN32
#include <dlfcn.h>
#endif
#endif

namespace jf2 {
namespace {
constexpr unsigned GL_COLOR_BUFFER_BIT = 0x4000, GL_SCISSOR_TEST = 0xc11, GL_TEXTURE_2D = 0xde1;
constexpr unsigned GL_UNSIGNED_BYTE = 0x1401, GL_RGBA = 0x1908, GL_RGBA8 = 0x8058;
constexpr unsigned GL_NEAREST = 0x2600, GL_LINEAR = 0x2601, GL_TEXTURE_MIN_FILTER = 0x2801;
constexpr unsigned GL_READ_FRAMEBUFFER = 0x8ca8, GL_DRAW_FRAMEBUFFER = 0x8ca9;
constexpr unsigned GL_FRAMEBUFFER = 0x8d40, GL_RENDERBUFFER = 0x8d41, GL_MAX_SAMPLES = 0x8d57;
constexpr unsigned GL_COLOR_ATTACHMENT0 = 0x8ce0, GL_FRAMEBUFFER_COMPLETE = 0x8cd5;
constexpr unsigned GL_DEPTH_STENCIL_ATTACHMENT = 0x821a, GL_DEPTH24_STENCIL8 = 0x88f0;
constexpr unsigned GL_FRAMEBUFFER_SRGB = 0x8db9;
[[maybe_unused]] constexpr unsigned GL_SRGB8_ALPHA8 = 0x8c43;

struct Gl {
#define JF2_VR_FUNCTIONS(F)                                                                        \
    F(void, GenFramebuffers, int, unsigned *)                                                      \
    F(void, DeleteFramebuffers, int, const unsigned *)                                             \
    F(void, BindFramebuffer, unsigned, unsigned)                                                   \
    F(void, FramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int)                     \
    F(void, FramebufferRenderbuffer, unsigned, unsigned, unsigned, unsigned)                       \
    F(unsigned, CheckFramebufferStatus, unsigned)                                                  \
    F(void, GenRenderbuffers, int, unsigned *)                                                     \
    F(void, DeleteRenderbuffers, int, const unsigned *)                                            \
    F(void, BindRenderbuffer, unsigned, unsigned)                                                  \
    F(void, RenderbufferStorageMultisample, unsigned, int, unsigned, int, int)                     \
    F(void, BlitFramebuffer, int, int, int, int, int, int, int, int, unsigned, unsigned)           \
    F(void, GenTextures, int, unsigned *)                                                          \
    F(void, DeleteTextures, int, const unsigned *)                                                 \
    F(void, BindTexture, unsigned, unsigned)                                                       \
    F(void, TexImage2D, unsigned, int, int, int, int, int, unsigned, unsigned, const void *)       \
    F(void, TexParameteri, unsigned, unsigned, int)                                                \
    F(void, GetIntegerv, unsigned, int *)                                                          \
    F(void, Disable, unsigned)                                                                     \
    F(void, ClearColor, float, float, float, float)                                                \
    F(void, Clear, unsigned)
#define JF2_VR_DECLARE(result, name, ...) result (*name)(__VA_ARGS__) = nullptr;
    JF2_VR_FUNCTIONS(JF2_VR_DECLARE)
#undef JF2_VR_DECLARE
    explicit Gl(GlLoader loader) {
#define JF2_VR_LOAD(result, name, ...)                                                             \
    name = reinterpret_cast<decltype(name)>(loader("gl" #name));                                   \
    if (!name)                                                                                     \
        throw std::runtime_error("OpenGL function gl" #name " is missing");
        JF2_VR_FUNCTIONS(JF2_VR_LOAD)
#undef JF2_VR_LOAD
    }
};

#ifdef JF2_OPENXR
#ifdef _WIN32
// SDL loads opengl32.dll, and so does the driver.
template <typename F> F library_function(const char *name) {
    const HMODULE library = GetModuleHandleA("opengl32.dll");
    return library ? reinterpret_cast<F>(reinterpret_cast<void *>(GetProcAddress(library, name)))
                   : nullptr;
}

bool current_wgl(XrGraphicsBindingOpenGLWin32KHR &b) {
    const auto context = library_function<HGLRC(WINAPI *)()>("wglGetCurrentContext");
    const auto device = library_function<HDC(WINAPI *)()>("wglGetCurrentDC");
    if (!context || !device || !context())
        return false;
    b.hDC = device();
    b.hGLRC = context();
    return true;
}
#else
// A function of the library that made the current context. SDL loads it for
// itself, so it is not among the program's own symbols.
template <typename F> F library_function(const char *name) {
    void *found = dlsym(RTLD_DEFAULT, name);
    for (const char *library : {"libGLX.so.0", "libGL.so.1", "libEGL.so.1"})
        if (!found)
            if (void *handle = dlopen(library, RTLD_LAZY | RTLD_NOLOAD)) {
                found = dlsym(handle, name);
                dlclose(handle); // SDL keeps it
            }
    return reinterpret_cast<F>(found);
}

bool current_glx(XrGraphicsBindingOpenGLXlibKHR &b) {
    const auto context = library_function<GLXContext (*)()>("glXGetCurrentContext");
    const auto display = library_function<Display *(*)()>("glXGetCurrentDisplay");
    const auto drawable = library_function<GLXDrawable (*)()>("glXGetCurrentDrawable");
    if (!context || !display || !drawable || !context())
        return false;
    b.glxContext = context();
    b.xDisplay = display();
    b.glxDrawable = drawable();
    const auto query =
        library_function<int (*)(Display *, GLXContext, int, int *)>("glXQueryContext");
    const auto choose =
        library_function<GLXFBConfig *(*)(Display *, int, const int *, int *)>("glXChooseFBConfig");
    const auto attribute =
        library_function<int (*)(Display *, GLXFBConfig, int, int *)>("glXGetFBConfigAttrib");
    constexpr int fbconfig_id = 0x8013, screen_number = 0x800c, visual_id = 0x800b;
    int id = 0, screen = 0, count = 0, visual = 0;
    if (query && choose && !query(b.xDisplay, b.glxContext, fbconfig_id, &id) &&
        !query(b.xDisplay, b.glxContext, screen_number, &screen)) {
        const int wanted[] = {fbconfig_id, id, 0};
        GLXFBConfig *list = choose(b.xDisplay, screen, wanted, &count); // tiny, kept
        if (list && count > 0) {
            b.glxFBConfig = list[0];
            if (attribute && !attribute(b.xDisplay, b.glxFBConfig, visual_id, &visual))
                b.visualid = std::uint32_t(visual);
        }
    }
    return true;
}

bool current_egl(XrGraphicsBindingEGLMNDX &b) {
    const auto context = library_function<EGLContext (*)()>("eglGetCurrentContext");
    const auto display = library_function<EGLDisplay (*)()>("eglGetCurrentDisplay");
    const auto loader = library_function<PFN_xrEglGetProcAddressMNDX>("eglGetProcAddress");
    if (!context || !display || !loader || !context())
        return false;
    b.context = context();
    b.display = display();
    b.getProcAddress = loader;
    const auto query =
        library_function<unsigned (*)(EGLDisplay, EGLContext, int, int *)>("eglQueryContext");
    const auto choose =
        library_function<unsigned (*)(EGLDisplay, const int *, EGLConfig *, int, int *)>(
            "eglChooseConfig");
    constexpr int config_id = 0x3028, none = 0x3038;
    int id = 0, count = 0;
    if (query && choose && query(b.display, b.context, config_id, &id)) {
        const int wanted[] = {config_id, id, none};
        choose(b.display, wanted, &b.config, 1, &count);
    }
    return true;
}
#endif

Vec3 vec(const XrVector3f &v) { return {v.x, v.y, v.z}; }
Quaternion quaternion(const XrQuaternionf &q) { return {q.x, q.y, q.z, q.w}; }
#endif
} // namespace

struct VrHeadset::Impl {
    Gl gl;
    std::optional<SimulatedHead> simulated;
    std::string description;
    Seat seat;
    bool recenter = false, follows_wearer = false;
    int samples = 0;

    struct Eye {
        int width = 0, height = 0;
        // Drawn into the multisampled buffer, then copied to the texture and
        // from there to the headset and the window.
        unsigned drawn = 0, drawn_color = 0, drawn_depth = 0, finished = 0, texture = 0;
#ifdef JF2_OPENXR
        XrSwapchain chain = XR_NULL_HANDLE;
        std::vector<XrSwapchainImageOpenGLKHR> images;
        unsigned target = 0;
#endif
    };
    std::array<Eye, 2> eyes;

    explicit Impl(GlLoader loader) : gl(loader) {}
    ~Impl() {
#ifdef JF2_OPENXR
        if (session != XR_NULL_HANDLE)
            xrDestroySession(session); // and what belongs to it
        if (instance != XR_NULL_HANDLE)
            xrDestroyInstance(instance);
#endif
        for (Eye &e : eyes) {
            for (const unsigned framebuffer : {e.drawn, e.finished})
                gl.DeleteFramebuffers(1, &framebuffer);
            gl.DeleteRenderbuffers(1, &e.drawn_color);
            gl.DeleteRenderbuffers(1, &e.drawn_depth);
            gl.DeleteTextures(1, &e.texture);
#ifdef JF2_OPENXR
            gl.DeleteFramebuffers(1, &e.target);
#endif
        }
    }

    void make_eye(Eye &e, int width, int height) {
        e.width = width;
        e.height = height;
        gl.GenTextures(1, &e.texture);
        gl.BindTexture(GL_TEXTURE_2D, e.texture);
        gl.TexImage2D(GL_TEXTURE_2D, 0, int(GL_RGBA8), width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                      nullptr);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, int(GL_LINEAR));
        gl.GenFramebuffers(1, &e.finished);
        gl.BindFramebuffer(GL_FRAMEBUFFER, e.finished);
        gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e.texture, 0);
        bool complete = gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl.GenRenderbuffers(1, &e.drawn_color);
        gl.BindRenderbuffer(GL_RENDERBUFFER, e.drawn_color);
        gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
        gl.GenRenderbuffers(1, &e.drawn_depth);
        gl.BindRenderbuffer(GL_RENDERBUFFER, e.drawn_depth);
        gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, width,
                                          height);
        gl.GenFramebuffers(1, &e.drawn);
        gl.BindFramebuffer(GL_FRAMEBUFFER, e.drawn);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER,
                                   e.drawn_color);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                                   e.drawn_depth);
        complete &= gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!complete)
            throw std::runtime_error("cannot make the framebuffers for the headset");
    }

#ifdef JF2_OPENXR
    XrInstance instance = XR_NULL_HANDLE;
    XrSession session = XR_NULL_HANDLE;
    XrSpace space = XR_NULL_HANDLE;
    XrEnvironmentBlendMode blend = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    bool running = false, exit_requested = false;
    XrSessionState session_state = XR_SESSION_STATE_UNKNOWN;
    std::optional<HeadsetWear> wear;   // of SteamVR
    std::optional<bool> user_presence; // of others that tell

    bool worn() {
        if (const auto known = wear->worn())
            return *known;
        return user_presence.value_or(session_state == XR_SESSION_STATE_VISIBLE ||
                                      session_state == XR_SESSION_STATE_FOCUSED);
    }
    XrTime display_time = 0;
    std::array<XrView, 2> views{};

    void check(XrResult result, const char *what) const {
        if (XR_SUCCEEDED(result))
            return;
        char name[XR_MAX_RESULT_STRING_SIZE] = {};
        if (instance == XR_NULL_HANDLE || XR_FAILED(xrResultToString(instance, result, name)))
            std::snprintf(name, sizeof name, "error %d", int(result));
        throw std::runtime_error(std::string("OpenXR: ") + what + ": " + name);
    }

    void connect() {
#ifdef _WIN32
        XrGraphicsBindingOpenGLWin32KHR wgl{XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR};
        if (!current_wgl(wgl))
            throw std::runtime_error("the window has no OpenGL context of Windows");
        const void *const binding = &wgl;
        const char *const platform = "WGL";
#else
        XrGraphicsBindingOpenGLXlibKHR glx{XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR};
        XrGraphicsBindingEGLMNDX egl{XR_TYPE_GRAPHICS_BINDING_EGL_MNDX};
        const bool use_glx = current_glx(glx);
        if (!use_glx && !current_egl(egl))
            throw std::runtime_error("the window's OpenGL context is neither GLX nor EGL");

        // SteamVR's runtime looks for these by name and does not find them on
        // NixOS, but takes what is loaded already. The Nix package has them on
        // this program's search path. Elsewhere this does no harm.
        for (const char *library : {"libuuid.so.1", "libGL.so.1", "libEGL.so.1", "libvulkan.so.1"})
            dlopen(library, RTLD_NOW | RTLD_GLOBAL);
        const void *const binding = use_glx ? static_cast<const void *>(&glx) : &egl;
        const char *const platform = use_glx ? "GLX" : "EGL";
#endif

        std::uint32_t count = 0;
        if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr)))
            throw std::runtime_error("no OpenXR runtime is active; start SteamVR, Monado or "
                                     "WiVRn, or set XR_RUNTIME_JSON");
        std::vector<XrExtensionProperties> extensions(count, {XR_TYPE_EXTENSION_PROPERTIES});
        check(xrEnumerateInstanceExtensionProperties(nullptr, count, &count, extensions.data()),
              "extensions");
        const auto has = [&](const char *name) {
            return std::any_of(extensions.begin(), extensions.end(),
                               [&](const auto &e) { return !std::strcmp(e.extensionName, name); });
        };
        std::vector<const char *> enabled{XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
        if (!has(enabled[0]))
            throw std::runtime_error("the OpenXR runtime does not support OpenGL");
#ifndef _WIN32
        if (!use_glx) {
            enabled.push_back(XR_MNDX_EGL_ENABLE_EXTENSION_NAME);
            if (!has(enabled[1]))
                throw std::runtime_error("the OpenXR runtime does not support EGL, which the "
                                         "window uses; try SDL_VIDEODRIVER=x11");
        }
#endif
        const bool knows_presence = has(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
        if (knows_presence)
            enabled.push_back(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
        XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
        std::snprintf(create.applicationInfo.applicationName, XR_MAX_APPLICATION_NAME_SIZE,
                      "JetFighter");
        create.applicationInfo.applicationVersion = 1;
        create.applicationInfo.apiVersion = XR_API_VERSION_1_0;
        create.enabledExtensionCount = std::uint32_t(enabled.size());
        create.enabledExtensionNames = enabled.data();
        const XrResult created = xrCreateInstance(&create, &instance);
        if (created == XR_ERROR_RUNTIME_FAILURE || created == XR_ERROR_RUNTIME_UNAVAILABLE)
            throw std::runtime_error("the OpenXR runtime is not running");
        check(created, "cannot start the runtime");
        XrInstanceProperties runtime{XR_TYPE_INSTANCE_PROPERTIES};
        xrGetInstanceProperties(instance, &runtime);

        XrSystemGetInfo wanted{XR_TYPE_SYSTEM_GET_INFO};
        wanted.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId system = XR_NULL_SYSTEM_ID;
        const XrResult found = xrGetSystem(instance, &wanted, &system);
        if (found == XR_ERROR_FORM_FACTOR_UNAVAILABLE)
            throw std::runtime_error(std::string("no headset is connected to ") +
                                     runtime.runtimeName);
        check(found, "headset");
        XrSystemUserPresencePropertiesEXT presence{XR_TYPE_SYSTEM_USER_PRESENCE_PROPERTIES_EXT};
        XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES};
        if (knows_presence)
            properties.next = &presence;
        xrGetSystemProperties(instance, system, &properties);
        if (knows_presence && presence.supportsUserPresence)
            user_presence = true; // until it tells otherwise

        // Has to be asked before there may be a session.
        PFN_xrGetOpenGLGraphicsRequirementsKHR requirements = nullptr;
        check(xrGetInstanceProcAddr(instance, "xrGetOpenGLGraphicsRequirementsKHR",
                                    reinterpret_cast<PFN_xrVoidFunction *>(&requirements)),
              "OpenGL requirements");
        XrGraphicsRequirementsOpenGLKHR needed{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
        check(requirements(instance, system, &needed), "OpenGL requirements");

        constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        std::array<XrViewConfigurationView, 2> sizes{
            {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}}};
        check(xrEnumerateViewConfigurationViews(instance, system, stereo, 2, &count, sizes.data()),
              "views of the eyes");
        std::array<XrEnvironmentBlendMode, 8> modes{};
        if (XR_SUCCEEDED(xrEnumerateEnvironmentBlendModes(instance, system, stereo, modes.size(),
                                                          &count, modes.data())) &&
            count)
            blend = modes[0];

        XrSessionCreateInfo start{XR_TYPE_SESSION_CREATE_INFO};
        start.next = binding;
        start.systemId = system;
        check(xrCreateSession(instance, &start, &session), "session");
        XrReferenceSpaceCreateInfo local{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        local.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        local.poseInReferenceSpace.orientation.w = 1;
        check(xrCreateReferenceSpace(session, &local, &space), "space");

        check(xrEnumerateSwapchainFormats(session, 0, &count, nullptr), "formats");
        std::vector<std::int64_t> formats(count);
        check(xrEnumerateSwapchainFormats(session, count, &count, formats.data()), "formats");
        if (formats.empty())
            throw std::runtime_error("OpenXR: no picture formats");
        // The palette holds sRGB values, which are written as they are.
        std::int64_t format = formats[0];
        for (const unsigned preferred : {GL_RGBA8, GL_SRGB8_ALPHA8})
            if (std::count(formats.begin(), formats.end(), std::int64_t(preferred)))
                format = preferred;
        if (format != GL_SRGB8_ALPHA8)
            SDL_Log("The OpenXR runtime has no sRGB pictures; colors may be too bright");

        for (std::size_t i = 0; i < 2; ++i) {
            Eye &e = eyes[i];
            XrSwapchainCreateInfo chain{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            chain.usageFlags =
                XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
            chain.format = format;
            chain.sampleCount = chain.faceCount = chain.arraySize = chain.mipCount = 1;
            chain.width = sizes[i].recommendedImageRectWidth;
            chain.height = sizes[i].recommendedImageRectHeight;
            check(xrCreateSwapchain(session, &chain, &e.chain), "pictures");
            check(xrEnumerateSwapchainImages(e.chain, 0, &count, nullptr), "pictures");
            e.images.assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR});
            check(xrEnumerateSwapchainImages(
                      e.chain, count, &count,
                      reinterpret_cast<XrSwapchainImageBaseHeader *>(e.images.data())),
                  "pictures");
            gl.GenFramebuffers(1, &e.target);
            make_eye(e, int(chain.width), int(chain.height));
        }
        description = std::string(runtime.runtimeName) + ", " + properties.systemName + ", " +
                      std::to_string(eyes[0].width) + "x" + std::to_string(eyes[0].height) +
                      " per eye, " + platform;
        wear.emplace(runtime.runtimeName);
    }

    void poll() {
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
        for (;; event = {XR_TYPE_EVENT_DATA_BUFFER}) {
            const XrResult result = xrPollEvent(instance, &event);
            exit_requested |= XR_FAILED(result); // it has crashed or was ended
            if (result != XR_SUCCESS)
                break;
            if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
                exit_requested = true;
            // The player has recentered with the means of the runtime.
            if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING &&
                reinterpret_cast<const XrEventDataReferenceSpaceChangePending &>(event)
                        .referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) {
                seat = {};
                recenter = false;
            }
            if (event.type == XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT)
                user_presence = reinterpret_cast<const XrEventDataUserPresenceChangedEXT &>(event)
                                    .isUserPresent;
            if (event.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
                continue;
            session_state = reinterpret_cast<const XrEventDataSessionStateChanged &>(event).state;
            switch (session_state) {
            case XR_SESSION_STATE_READY: {
                XrSessionBeginInfo start{XR_TYPE_SESSION_BEGIN_INFO};
                start.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                running = XR_SUCCEEDED(xrBeginSession(session, &start));
                break;
            }
            case XR_SESSION_STATE_STOPPING:
                running = false;
                xrEndSession(session);
                break;
            case XR_SESSION_STATE_EXITING:
            case XR_SESSION_STATE_LOSS_PENDING:
                exit_requested = true;
                break;
            default:
                break;
            }
        }
        if (exit_requested)
            running = false;
    }

    bool locate(std::array<EyeView, 2> &out) {
        poll();
        if (!running)
            return false;
        XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState state{XR_TYPE_FRAME_STATE};
        XrFrameBeginInfo start{XR_TYPE_FRAME_BEGIN_INFO};
        if (XR_FAILED(xrWaitFrame(session, &wait, &state)) ||
            XR_FAILED(xrBeginFrame(session, &start))) {
            running = false; // no longer paced; poll() tells whether this is the end
            return false;
        }
        display_time = state.predictedDisplayTime;
        XrViewLocateInfo where{XR_TYPE_VIEW_LOCATE_INFO};
        where.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        where.displayTime = display_time;
        where.space = space;
        XrViewState known{XR_TYPE_VIEW_STATE};
        views = {{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}}};
        std::uint32_t count = 0;
        if (!state.shouldRender || (follows_wearer && !worn()) ||
            XR_FAILED(xrLocateViews(session, &where, &known, 2, &count, views.data())) ||
            count != 2 || !(known.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT)) {
            finish(false);
            return false;
        }
        const std::array<Quaternion, 2> turned{quaternion(views[0].pose.orientation),
                                               quaternion(views[1].pose.orientation)};
        std::array<Vec3, 2> places{vec(views[0].pose.position), vec(views[1].pose.position)};
        const Vec3 middle = (places[0] + places[1]) * 0.5;
        const bool placed = known.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT;
        if (!placed)
            for (Vec3 &p : places)
                p = p - middle + seat.origin;
        if (std::exchange(recenter, false)) {
            seat.look_ahead(turned[0]);
            if (placed)
                seat.origin = middle;
        }
        seat.place(places, turned, out);
        for (std::size_t i = 0; i < 2; ++i) {
            const XrFovf &f = views[i].fov;
            out[i].left = std::tan(f.angleLeft);
            out[i].right = std::tan(f.angleRight);
            out[i].down = std::tan(f.angleDown);
            out[i].up_tangent = std::tan(f.angleUp);
        }
        return true;
    }

    void deliver(Eye &e) { // the finished picture, which is bound for reading
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        std::uint32_t index = 0;
        if (XR_FAILED(xrAcquireSwapchainImage(e.chain, &acquire, &index)))
            return;
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = XR_INFINITE_DURATION;
        if (XR_SUCCEEDED(xrWaitSwapchainImage(e.chain, &wait))) {
            gl.BindFramebuffer(GL_READ_FRAMEBUFFER, e.finished);
            gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, e.target);
            gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                    e.images[index].image, 0);
            gl.BlitFramebuffer(0, 0, e.width, e.height, 0, 0, e.width, e.height,
                               GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }
        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xrReleaseSwapchainImage(e.chain, &release);
    }

    void finish(bool drawn) {
        std::array<XrCompositionLayerProjectionView, 2> pictures{
            {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
             {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}}};
        for (std::size_t i = 0; i < 2; ++i) {
            pictures[i].pose = views[i].pose;
            pictures[i].fov = views[i].fov;
            pictures[i].subImage.swapchain = eyes[i].chain;
            pictures[i].subImage.imageRect.extent = {eyes[i].width, eyes[i].height};
        }
        XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        layer.space = space;
        layer.viewCount = 2;
        layer.views = pictures.data();
        const auto *layers = reinterpret_cast<const XrCompositionLayerBaseHeader *>(&layer);
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime = display_time;
        end.environmentBlendMode = blend;
        end.layerCount = drawn;
        end.layers = drawn ? &layers : nullptr;
        xrEndFrame(session, &end);
    }
#endif
};

bool VrHeadset::supported() {
#ifdef JF2_OPENXR
    return true;
#else
    return false;
#endif
}

void VrHeadset::prepare_video() {
#ifndef _WIN32
    // SteamVR takes GLX contexts only. SDL_VIDEODRIVER still has its say.
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");
#endif
}

bool VrHeadset::configured() {
#if !defined(JF2_OPENXR)
    return false;
#elif defined(_WIN32)
    return true;
#else
    if (std::getenv("XR_RUNTIME_JSON"))
        return true;
    // Where the loader looks, see the specification of OpenXR's loader.
    std::vector<std::filesystem::path> places{platform::config_directory().parent_path(),
                                              "/etc/xdg", "/etc", "/usr/local/etc"};
    if (const char *const system = std::getenv("XDG_CONFIG_DIRS")) {
        const std::string list = system;
        for (std::size_t from = 0, to; from < list.size(); from = to + 1) {
            to = std::min(list.find(':', from), list.size());
            places.emplace_back(list.substr(from, to - from));
        }
    }
    std::error_code ignored;
    return std::ranges::any_of(places, [&](const std::filesystem::path &place) {
        for (const char *const name :
             {"active_runtime.json", "active_runtime.x86_64.json", "active_runtime.aarch64.json"})
            if (std::filesystem::exists(place / "openxr/1" / name, ignored))
                return true;
        return false;
    });
#endif
}

VrHeadset::VrHeadset(GlLoader loader, const std::optional<SimulatedHead> &simulated)
    : impl_(std::make_unique<Impl>(loader)) {
    Impl &s = *impl_;
    s.simulated = simulated;
    s.gl.GetIntegerv(GL_MAX_SAMPLES, &s.samples);
    s.samples = std::min(s.samples, 4);
    if (simulated) {
        for (auto &eye : s.eyes)
            s.make_eye(eye, 960, 960);
        s.description = "simulated";
        return;
    }
#ifdef JF2_OPENXR
    s.connect();
#else
    throw std::runtime_error("built without OpenXR; --vr needs its loader");
#endif
}

VrHeadset::~VrHeadset() = default;

std::string VrHeadset::description() const { return impl_->description; }

bool VrHeadset::begin(std::array<EyeView, 2> &eyes) {
    Impl &s = *impl_;
    for (std::size_t i = 0; i < 2; ++i) {
        eyes[i].width = s.eyes[i].width;
        eyes[i].height = s.eyes[i].height;
    }
    if (s.simulated) {
        constexpr double degree = std::numbers::pi / 180;
        const Quaternion head = head_turned(s.simulated->yaw * degree, s.simulated->pitch * degree,
                                            s.simulated->roll * degree);
        const Vec3 right = rotate(head, {s.simulated->eye_distance / 2000, 0, 0});
        s.seat.place({right * -1, right}, {head, head}, eyes);
        for (EyeView &e : eyes) {
            e.right = e.up_tangent = std::tan(s.simulated->field / 2 * degree);
            e.left = e.down = -e.right;
        }
        return true;
    }
#ifdef JF2_OPENXR
    return s.locate(eyes);
#else
    return false;
#endif
}

void VrHeadset::begin_eye(int eye) {
    const Impl &s = *impl_;
    s.gl.BindFramebuffer(GL_FRAMEBUFFER, s.eyes[std::size_t(eye)].drawn);
    s.gl.Disable(GL_FRAMEBUFFER_SRGB);
}

void VrHeadset::end_eye(int eye) {
    Impl &s = *impl_;
    auto &e = s.eyes[std::size_t(eye)];
    s.gl.Disable(GL_SCISSOR_TEST);
    s.gl.BindFramebuffer(GL_READ_FRAMEBUFFER, e.drawn);
    s.gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, e.finished);
    s.gl.BlitFramebuffer(0, 0, e.width, e.height, 0, 0, e.width, e.height, GL_COLOR_BUFFER_BIT,
                         GL_NEAREST);
#ifdef JF2_OPENXR
    if (!s.simulated)
        s.deliver(e);
#endif
    s.gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
}

void VrHeadset::end() {
#ifdef JF2_OPENXR
    if (!impl_->simulated)
        impl_->finish(true);
#endif
}

void VrHeadset::mirror(int width, int height) {
    const Impl &s = *impl_;
    const Gl &gl = s.gl;
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    gl.Disable(GL_SCISSOR_TEST);
    gl.ClearColor(0, 0, 0, 1);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    if (s.simulated) {
        for (int i = 0; i < 2; ++i) {
            const auto &e = s.eyes[std::size_t(i)];
            const int half = width / 2;
            const double scale = std::min(double(half) / e.width, double(height) / e.height);
            const int w = int(e.width * scale), h = int(e.height * scale);
            const int x = i * half + (half - w) / 2, y = (height - h) / 2;
            gl.BindFramebuffer(GL_READ_FRAMEBUFFER, e.finished);
            gl.BlitFramebuffer(0, 0, e.width, e.height, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT,
                               GL_LINEAR);
        }
    } else {
        const auto &e = s.eyes[0];
        const double scale = std::max(double(width) / e.width, double(height) / e.height);
        const int w = std::min(e.width, int(width / scale)),
                  h = std::min(e.height, int(height / scale));
        const int x = (e.width - w) / 2, y = (e.height - h) / 2;
        gl.BindFramebuffer(GL_READ_FRAMEBUFFER, e.finished);
        gl.BlitFramebuffer(x, y, x + w, y + h, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool VrHeadset::paced() const {
#ifdef JF2_OPENXR
    return impl_->running;
#else
    return false;
#endif
}

bool VrHeadset::exit_requested() const {
#ifdef JF2_OPENXR
    return impl_->exit_requested;
#else
    return false;
#endif
}

void VrHeadset::follow_wearer(bool follow) { impl_->follows_wearer = follow; }

void VrHeadset::recenter() { impl_->recenter = true; }

} // namespace jf2
