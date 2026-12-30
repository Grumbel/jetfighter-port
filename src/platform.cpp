// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform.hpp"
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <new>
#include <sys/stat.h>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <sys/mman.h>
#endif

namespace fs = std::filesystem;
namespace jf2::platform {
namespace {

#ifndef JF2_JIT
std::uint8_t *pages(std::size_t size) {
#ifdef _WIN32
    void *const found = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#elif defined(__EMSCRIPTEN__)
    void *const found = std::calloc(size, 1);
#else
    void *found = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (found == MAP_FAILED)
        found = nullptr;
#endif
    if (!found)
        throw std::bad_alloc();
    return static_cast<std::uint8_t *>(found);
}

void release(std::uint8_t *pages, [[maybe_unused]] std::size_t size) {
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#elif defined(__EMSCRIPTEN__)
    std::free(pages);
#else
    ::munmap(pages, size);
#endif
}
#else
// The longest access may begin at the last address.
constexpr std::size_t reach = (std::size_t(1) << 32) + 65536;
#endif

} // namespace

#ifdef JF2_JIT
GuestMemory::GuestMemory(std::size_t size, std::uint32_t frame_address, std::size_t frame_size)
    : size_(size), frame_size_(frame_size) {
    void *const all = ::mmap(nullptr, reach, PROT_NONE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (all == MAP_FAILED)
        throw std::bad_alloc();
    main_ = static_cast<std::uint8_t *>(all);
    frame_ = main_ + frame_address;
    if (::mprotect(main_, size_, PROT_READ | PROT_WRITE) ||
        ::mprotect(frame_, frame_size_, PROT_READ | PROT_WRITE)) {
        ::munmap(main_, reach);
        throw std::bad_alloc();
    }
}

GuestMemory::~GuestMemory() { ::munmap(main_, reach); }
#else
GuestMemory::GuestMemory(std::size_t size, std::uint32_t, std::size_t frame_size)
    : size_(size), frame_size_(frame_size), main_(pages(size)) {
    try {
        frame_ = pages(frame_size);
    } catch (...) {
        release(main_, size_);
        throw;
    }
}

GuestMemory::~GuestMemory() {
    release(frame_, frame_size_);
    release(main_, size_);
}
#endif

std::tm local_time(std::time_t when) {
    std::tm result{};
#ifdef _WIN32
    ::localtime_s(&result, &when);
#else
    ::localtime_r(&when, &result);
#endif
    return result;
}

std::time_t modified(const fs::path &path) {
#ifdef _WIN32
    struct _stat64 info{};
    const int failed = ::_wstat64(path.c_str(), &info);
#else
    struct stat info{};
    const int failed = ::stat(path.c_str(), &info);
#endif
    if (failed)
        throw fs::filesystem_error("stat", path, {errno, std::generic_category()});
    return info.st_mtime;
}

int open_file(const fs::path &path, Open how) {
    int flags = how == Open::read ? O_RDONLY : how == Open::change ? O_RDWR
                                                                   : O_RDWR | O_CREAT | O_TRUNC;
#ifdef _WIN32
    return ::_wopen(path.c_str(), flags | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
#else
    return ::open(path.c_str(), flags | O_CLOEXEC, 0644);
#endif
}

namespace {
fs::path user_directory(const char *xdg, const char *windows, const char *below_home) {
    const auto variable = [](const char *name) -> const char * {
        const char *const value = std::getenv(name);
        return value && *value ? value : nullptr;
    };
    if (const char *const directory = variable(xdg))
        return fs::path(directory) / "jetfighter123";
#ifdef _WIN32
    (void)below_home;
    if (const char *const directory = variable(windows))
        return fs::path(directory) / "jetfighter123";
#else
    (void)windows;
    if (const char *const home = variable("HOME"))
        return fs::path(home) / below_home / "jetfighter123";
#endif
    return {};
}
} // namespace

fs::path state_directory() {
    return user_directory("XDG_STATE_HOME", "LOCALAPPDATA", ".local/state");
}

fs::path config_directory() { return user_directory("XDG_CONFIG_HOME", "APPDATA", ".config"); }

} // namespace jf2::platform
