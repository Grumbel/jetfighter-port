// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>

// What Windows and browsers do in another way than Linux.
namespace jf2::platform {

// The memory of the guest: zeroed pages, of which those never used cost nothing.
// With the translator (src/jit.c) they are part of all that a 32-bit address can
// reach, with the frame buffer at its place. Accesses to anything else fail there.
class GuestMemory {
  public:
    GuestMemory(std::size_t size, std::uint32_t frame_address, std::size_t frame_size);
    ~GuestMemory();
    GuestMemory(const GuestMemory &) = delete;
    GuestMemory &operator=(const GuestMemory &) = delete;
    std::uint8_t *main() const { return main_; }
    std::uint8_t *frame() const { return frame_; }

  private:
    std::size_t size_, frame_size_;
    std::uint8_t *main_ = nullptr, *frame_ = nullptr;
};

std::tm local_time(std::time_t when);
std::time_t modified(const std::filesystem::path &path); // throws filesystem_error

// A descriptor for the functions of unistd.h, or -1 and errno. The files are binary.
enum class Open { read, change, create };
int open_file(const std::filesystem::path &path, Open how);

// Where the games' own writes go, or an empty path if the environment does not tell.
std::filesystem::path state_directory();
// The same for the settings of the port.
std::filesystem::path config_directory();
// Other places for this run.
void set_state_directory(const std::filesystem::path &path);
void set_config_directory(const std::filesystem::path &path);
// Both, and where they come from.
void show_directories(std::FILE *out);

} // namespace jf2::platform
