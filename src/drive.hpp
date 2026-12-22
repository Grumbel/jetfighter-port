// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace jf2 {

struct DosError : std::runtime_error {
    DosError(unsigned dos_code, const std::string &what)
        : std::runtime_error(what), code(dos_code) {}
    unsigned code;
};

struct DirEntry {
    std::string name; // 8.3, upper case
    std::uint8_t attributes = 0x20;
    std::uint32_t size = 0;
    std::uint16_t time = 0, date = 0;
};

// Drive C: as one flat directory. The game directory is only ever read; files
// opened for writing are copied to the state directory first, and the state
// copy then hides the original. Without a state directory the drive is
// read-only.
class Drive {
  public:
    Drive(std::filesystem::path game, std::filesystem::path state);

    static std::string normalize(std::string_view dos_path);
    bool exists(std::string_view dos_path) const;
    std::vector<std::uint8_t> load(std::string_view dos_path) const;
    DirEntry stat(std::string_view dos_path) const;
    std::vector<DirEntry> list(std::string_view pattern) const;
    void remove(std::string_view dos_path);
    void rename(std::string_view from, std::string_view to);

    // Host file descriptors, owned by the caller.
    int open(std::string_view dos_path, unsigned access);
    int create(std::string_view dos_path, bool exclusive);

  private:
    std::filesystem::path find(const std::string &name) const; // empty if absent
    std::filesystem::path writable(const std::string &name) const;
    std::filesystem::path game_, state_;
    std::set<std::string> removed_;
};

bool wildcard_match(std::string_view pattern, std::string_view name);

} // namespace jf2
