// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headset_wear.hpp"

#if defined(JF2_OPENVR) && !defined(_WIN32)
#include <cerrno>
#include <climits>
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <openvr/openvr.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace jf2 {
namespace {
// What the other process writes, a byte for each change.
constexpr unsigned char known = 1, has_sensor = 2, on = 4;
} // namespace

HeadsetWear::HeadsetWear(const std::string &runtime) {
    if (runtime.find("SteamVR") == runtime.npos)
        return;
    char program[PATH_MAX];
    const ssize_t length = ::readlink("/proc/self/exe", program, sizeof program - 1);
    int ends[2];
    if (length < 0 || ::pipe2(ends, O_CLOEXEC))
        return;
    program[length] = 0;
    std::string option = openvr_wear_option;
    char *arguments[] = {program, option.data(), nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO);
    pid_t process = 0;
    const bool started = !::posix_spawn(&process, program, &actions, nullptr, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(ends[1]);
    if (!started) {
        ::close(ends[0]);
        return;
    }
    pipe_ = ends[0];
    process_ = process;
    ::fcntl(pipe_, F_SETFL, O_NONBLOCK);
}

HeadsetWear::~HeadsetWear() { end(); }

void HeadsetWear::end() {
    if (process_ > 0) {
        ::kill(process_, SIGTERM);
        ::waitpid(process_, nullptr, 0);
    }
    if (pipe_ >= 0)
        ::close(pipe_);
    pipe_ = -1;
    process_ = 0;
    worn_.reset();
}

std::optional<bool> HeadsetWear::worn() {
    unsigned char state = 0;
    while (pipe_ >= 0) {
        const ssize_t got = ::read(pipe_, &state, 1);
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0 && errno == EAGAIN)
            break;
        if (got != 1) {
            end(); // it has, for SteamVR did or is of another kind
            break;
        }
        covered_once_ |= (state & has_sensor) && (state & on);
        if (!(state & known) || ((state & has_sensor) && !covered_once_))
            worn_.reset();
        else
            worn_ = state & on;
    }
    return worn_;
}

int report_headset_wear() {
    const pid_t parent = ::getppid();
    // See vr_headset.cpp.
    for (const char *library : {"libuuid.so.1", "libGL.so.1", "libEGL.so.1", "libvulkan.so.1"})
        dlopen(library, RTLD_NOW | RTLD_GLOBAL);
    vr::EVRInitError failed = vr::VRInitError_None;
    vr::IVRSystem *const system = vr::VR_Init(&failed, vr::VRApplication_Background);
    if (failed != vr::VRInitError_None || !system)
        return 1;
    constexpr auto headset = vr::k_unTrackedDeviceIndex_Hmd;
    for (unsigned char last = 0xff; ::getppid() == parent; ::usleep(20000)) {
        bool quit = false;
        for (vr::VREvent_t event; system->PollNextEvent(&event, sizeof event);)
            quit |= event.eventType == vr::VREvent_Quit;
        if (quit)
            break;
        unsigned char state = 0;
        vr::ETrackedPropertyError error = vr::TrackedProp_Success;
        const bool sensor = system->GetBoolTrackedDeviceProperty(
            headset, vr::Prop_ContainsProximitySensor_Bool, &error);
        if (error == vr::TrackedProp_Success && sensor) {
            vr::VRControllerState_t buttons{};
            state = known | has_sensor;
            if (system->GetControllerState(headset, &buttons, sizeof buttons) &&
                (buttons.ulButtonPressed & vr::ButtonMaskFromId(vr::k_EButton_ProximitySensor)))
                state |= on;
        } else if (error == vr::TrackedProp_Success) {
            const auto activity = system->GetTrackedDeviceActivityLevel(headset);
            if (activity != vr::k_EDeviceActivityLevel_Unknown)
                state = known | (activity == vr::k_EDeviceActivityLevel_Standby ? 0 : on);
        }
        if (state != last && ::write(STDOUT_FILENO, &state, 1) != 1)
            break;
        last = state;
    }
    vr::VR_Shutdown();
    return 0;
}

} // namespace jf2

#else

namespace jf2 {
HeadsetWear::HeadsetWear(const std::string &) {}
HeadsetWear::~HeadsetWear() = default;
void HeadsetWear::end() {}
std::optional<bool> HeadsetWear::worn() { return worn_; }
int report_headset_wear() { return 1; }
} // namespace jf2

#endif
