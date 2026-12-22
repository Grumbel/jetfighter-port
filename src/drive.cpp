// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "drive.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace jf2 {
namespace {

std::string upper(std::string_view text) {
    std::string result(text);
    for (auto &c : result)
        c = char(std::toupper(static_cast<unsigned char>(c)));
    return result;
}

fs::path find_in(const fs::path &directory, const std::string &name) {
    if (directory.empty())
        return {};
    std::error_code error;
    for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
        if (upper(it->path().filename().string()) == name && it->is_regular_file(error))
            return it->path();
    return {};
}

[[noreturn]] void fail() {
    const unsigned code = errno == ENOENT ? 2 : errno == EEXIST ? 80 : errno == EMFILE ? 4 : 5;
    throw DosError(code, "host file operation failed");
}

DirEntry describe(const fs::path &path) {
    struct stat info{};
    if (::stat(path.c_str(), &info))
        fail();
    std::tm when{};
    ::localtime_r(&info.st_mtime, &when);
    DirEntry entry;
    entry.name = upper(path.filename().string());
    entry.size = std::uint32_t(info.st_size);
    entry.time = (when.tm_hour << 11) | (when.tm_min << 5) | (when.tm_sec / 2);
    entry.date = (std::max(0, when.tm_year - 80) << 9) | ((when.tm_mon + 1) << 5) | when.tm_mday;
    return entry;
}

} // namespace

bool wildcard_match(std::string_view pattern, std::string_view name) {
    auto expand = [](std::string_view text) {
        std::string result;
        const auto dot = text.rfind('.');
        const std::string_view parts[2]{text.substr(0, dot),
                                        dot == text.npos ? "" : text.substr(dot + 1)};
        for (unsigned part = 0; part < 2; ++part) {
            const std::size_t width = part ? 3 : 8;
            std::string field;
            for (char c : parts[part]) {
                if (c == '*') {
                    field.append(width - std::min(width, field.size()), '?');
                    break;
                }
                field += c;
            }
            field.resize(width, ' ');
            result += field;
        }
        return result;
    };
    const auto a = expand(pattern), b = expand(name);
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i] != '?' && a[i] != b[i])
            return false;
    return true;
}

Drive::Drive(fs::path game, fs::path state) : game_(std::move(game)), state_(std::move(state)) {
    if (!fs::is_directory(game_))
        throw std::runtime_error("not a game directory: " + game_.string());
    if (!state_.empty())
        fs::create_directories(state_);
}

std::string Drive::normalize(std::string_view path) {
    if (path.size() >= 2 && path[1] == ':') {
        if (std::toupper(static_cast<unsigned char>(path[0])) != 'C')
            throw DosError(3, "drive is not present");
        path.remove_prefix(2);
    }
    // The install directory is both the root and the current directory.
    std::string name = upper(path);
    std::replace(name.begin(), name.end(), '/', '\\');
    while (name.starts_with("\\") || name.starts_with(".\\"))
        name.erase(0, name[0] == '.' ? 2 : 1);
    if (name.starts_with("JF2\\"))
        name.erase(0, 4);
    if (name.find('\\') != name.npos || name.starts_with(".."))
        throw DosError(3, "path not found");
    if (name.empty())
        throw DosError(2, "empty file name");
    if (name.ends_with('.'))
        name.pop_back();
    return name;
}

fs::path Drive::find(const std::string &name) const {
    if (auto path = find_in(state_, name); !path.empty())
        return path;
    return removed_.contains(name) ? fs::path{} : find_in(game_, name);
}

fs::path Drive::writable(const std::string &name) const {
    if (state_.empty())
        throw DosError(5, "drive is read-only");
    if (auto path = find_in(state_, name); !path.empty())
        return path;
    return state_ / name;
}

bool Drive::exists(std::string_view path) const { return !find(normalize(path)).empty(); }

std::vector<std::uint8_t> Drive::load(std::string_view dos_path) const {
    const auto path = find(normalize(dos_path));
    if (path.empty())
        throw DosError(2, "file not found: " + std::string(dos_path));
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), {});
    if (!in)
        throw DosError(5, "cannot read " + path.string());
    return data;
}

DirEntry Drive::stat(std::string_view dos_path) const {
    const auto path = find(normalize(dos_path));
    if (path.empty())
        throw DosError(2, "file not found");
    return describe(path);
}

std::vector<DirEntry> Drive::list(std::string_view dos_pattern) const {
    const auto pattern = normalize(dos_pattern);
    std::map<std::string, DirEntry> found;
    for (const auto &directory : {state_, game_}) {
        if (directory.empty())
            continue;
        for (const auto &item : fs::directory_iterator(directory)) {
            const auto name = upper(item.path().filename().string());
            if (!item.is_regular_file() || !wildcard_match(pattern, name) ||
                (directory == game_ && removed_.contains(name)))
                continue;
            found.try_emplace(name, describe(item.path()));
        }
    }
    std::vector<DirEntry> result;
    for (auto &[name, entry] : found)
        result.push_back(std::move(entry));
    return result;
}

int Drive::open(std::string_view dos_path, unsigned access) {
    const auto name = normalize(dos_path);
    auto path = find(name);
    if (path.empty())
        throw DosError(2, "file not found: " + name);
    access &= 7;
    if (access) {
        const auto target = writable(name);
        if (target != path) {
            fs::copy_file(path, target);
            fs::permissions(target, fs::perms::owner_write, fs::perm_options::add);
            path = target;
        }
    }
    const int fd = ::open(path.c_str(), (access ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    if (fd < 0)
        fail();
    return fd;
}

int Drive::create(std::string_view dos_path, bool exclusive) {
    const auto name = normalize(dos_path);
    if (exclusive && !find(name).empty())
        throw DosError(80, "file exists");
    const int fd = ::open(writable(name).c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        fail();
    return fd;
}

void Drive::remove(std::string_view dos_path) {
    const auto name = normalize(dos_path);
    if (find(name).empty())
        throw DosError(2, "file not found");
    if (const auto path = writable(name); fs::exists(path))
        fs::remove(path);
    removed_.insert(name);
}

void Drive::rename(std::string_view from, std::string_view to) {
    const auto source = normalize(from), target = normalize(to);
    const auto path = find(source);
    if (path.empty())
        throw DosError(2, "file not found");
    if (!find(target).empty())
        throw DosError(5, "target exists");
    fs::copy_file(path, writable(target));
    remove(source);
}

} // namespace jf2
