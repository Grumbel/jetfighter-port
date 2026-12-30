// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace jf2 {

class StateIo;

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
    template <class Io> void state(Io &io) { io(name, attributes, size, time, date); }
};

// The guest's drives. The game directory is only ever read; files opened for
// writing are copied to the state directory first, and the state copy then
// hides the original. Without a state directory the drive is read-only.
//
// JetFighter I and II see drive C: as one flat directory. JetFighter III has
// directories: the game is in C:\JF3, and its CD is drive D:. Full Burn is in
// C:\JFFB and has four CDs. Each gets a drive, but the label is only looked for in
// D:, so the CDs trade places.
class Drive {
  public:
    Drive(std::filesystem::path game, std::filesystem::path state);
    // With directories, and the files of a CD.
    Drive(std::filesystem::path game, std::filesystem::path state, std::filesystem::path cd);
    struct Cd {
        std::filesystem::path files;
        std::string label;
    };
    // The same with the name of the directory on C: and any CDs, from D: on.
    Drive(std::filesystem::path game, std::filesystem::path state, std::string home,
          std::vector<Cd> cds);

    static std::string normalize(std::string_view dos_path);
    // What a path means to this drive, for comparing: the bare name without
    // directories, and with them the full path including the drive.
    std::string resolve(std::string_view dos_path) const;
    std::string full_name(std::string_view dos_path) const; // with drive and directory
    bool has_directories() const { return tree_; }

    // Drives are counted from 0, A:. Only C: and those of the CDs exist.
    unsigned current() const { return current_; }
    void select(unsigned drive);
    bool present(unsigned drive) const { return drive == 2 || is_cd(drive); }
    bool is_cd(unsigned drive) const { return drive > 2 && drive - 3 < cds_.size(); }
    unsigned cd_count() const { return unsigned(cds_.size()); }
    const std::string &label(unsigned drive) const { return cds_.at(drive - 3).label; }
    // Puts the CD with this label into drive D:, and the one there into its drive.
    void insert(std::string_view label);
    // The drive that a path means.
    unsigned drive_of(std::string_view dos_path) const;
    // The current directory without drive and leading backslash.
    std::string directory(unsigned drive) const;
    void change_directory(std::string_view dos_path);

    bool exists(std::string_view dos_path) const;
    std::vector<std::uint8_t> load(std::string_view dos_path) const;
    DirEntry stat(std::string_view dos_path) const;
    std::vector<DirEntry> list(std::string_view pattern) const;
    void remove(std::string_view dos_path);
    void rename(std::string_view from, std::string_view to);

    // What the program knows of the drives, but not their files.
    void state(StateIo &io);

    // Host file descriptors, owned by the caller.
    int open(std::string_view dos_path, unsigned access);
    int create(std::string_view dos_path, bool exclusive);

  private:
    std::filesystem::path find(const std::string &name) const; // empty if absent
    std::filesystem::path writable(const std::string &name) const;
    // For drives with directories: where a resolved name is below one of the
    // host directories. Listings of the game and the CD are kept.
    std::filesystem::path descend(const std::filesystem::path &root, std::string_view rest,
                                  bool keep) const;
    std::filesystem::path locate(const std::string &name) const; // also a directory
    // The rest of a resolved name below the game's directory, if it is there.
    std::optional<std::string_view> below_home(std::string_view name) const;
    std::filesystem::path game_, state_;
    std::string home_; // "C:\\JF3"
    std::vector<Cd> cds_;
    bool tree_ = false;
    unsigned current_ = 2;
    std::vector<std::string> directories_; // of C: and the CDs
    using Listing = std::map<std::string, std::filesystem::path>;
    mutable std::map<std::string, Listing> listings_;
    std::set<std::string> removed_;
};

// A file or directory by its name in any case, or an empty path.
std::filesystem::path find_file(const std::filesystem::path &directory, std::string_view name);

bool wildcard_match(std::string_view pattern, std::string_view name);

} // namespace jf2
