// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "drive.hpp"
#include "platform.hpp"
#include "state_io.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <ctime>
#include <fstream>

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
    std::error_code error;
    const auto size = fs::is_directory(path, error) ? 0 : fs::file_size(path, error);
    if (error)
        throw DosError(5, "host file operation failed");
    const std::tm when = platform::local_time(platform::modified(path));
    DirEntry entry;
    entry.name = upper(path.filename().string());
    entry.size = std::uint32_t(size);
    entry.time = (when.tm_hour << 11) | (when.tm_min << 5) | (when.tm_sec / 2);
    entry.date = (std::max(0, when.tm_year - 80) << 9) | ((when.tm_mon + 1) << 5) | when.tm_mday;
    return entry;
}

// Whether a program can know a file by this name. The state directory also has some
// that are the port's own.
bool is_dos_name(std::string_view name) {
    const auto dot = std::min(name.rfind('.'), name.size());
    return dot <= 8 && name.size() - dot <= 4;
}

} // namespace

fs::path find_file(const fs::path &directory, std::string_view name) {
    std::error_code error;
    for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
        if (upper(it->path().filename().string()) == upper(name))
            return it->path();
    return {};
}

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

Drive::Drive(fs::path game, fs::path state, fs::path cd)
    : Drive(std::move(game), std::move(state), "JF3", {{std::move(cd), "JETFIGHTER3"}}) {}

Drive::Drive(fs::path game, fs::path state, std::string home, std::vector<Cd> cds)
    : Drive(std::move(game), std::move(state)) {
    cds_ = std::move(cds);
    for (const Cd &cd : cds_)
        if (!fs::is_directory(cd.files))
            throw std::runtime_error("not a CD directory: " + cd.files.string());
    tree_ = true;
    directories_.assign(1 + cds_.size(), {});
    directories_[0] = home;
    home_ = "C:\\" + home;
}

void Drive::insert(std::string_view label) {
    const auto cd = std::ranges::find(cds_, label, &Cd::label);
    if (cd != cds_.end())
        std::iter_swap(cds_.begin(), cd);
}

unsigned Drive::drive_of(std::string_view path) const {
    if (path.size() < 2 || path[1] != ':')
        return current_;
    return unsigned(std::toupper(static_cast<unsigned char>(path[0]))) - 'A';
}

std::optional<std::string_view> Drive::below_home(std::string_view name) const {
    if (!name.starts_with(home_))
        return {};
    name.remove_prefix(home_.size());
    if (!name.empty() && name[0] != '\\')
        return {};
    return name.substr(name.empty() ? 0 : 1);
}

std::string Drive::resolve(std::string_view path) const {
    if (!tree_)
        return normalize(path);
    const unsigned drive = drive_of(path);
    if (path.size() >= 2 && path[1] == ':')
        path.remove_prefix(2);
    if (!present(drive))
        throw DosError(3, "drive is not present");
    std::string text = upper(path);
    std::replace(text.begin(), text.end(), '/', '\\');
    if (!text.starts_with('\\'))
        text = directories_[drive - 2] + '\\' + text;
    std::vector<std::string> parts;
    for (std::size_t at = 0; at <= text.size();) {
        const auto end = std::min(text.find('\\', at), text.size());
        std::string part = text.substr(at, end - at);
        at = end + 1;
        if (part == "..") {
            if (parts.empty())
                throw DosError(3, "path not found");
            parts.pop_back();
            continue;
        }
        while (part.ends_with('.') || part.ends_with(' '))
            part.pop_back();
        if (!part.empty())
            parts.push_back(std::move(part));
    }
    std::string name{char('A' + drive), ':'};
    for (const auto &part : parts)
        name += '\\' + part;
    return name;
}

std::string Drive::full_name(std::string_view path) const {
    return tree_ ? resolve(path) : "C:\\" + normalize(path);
}

void Drive::select(unsigned drive) {
    if (present(drive))
        current_ = drive;
}

std::string Drive::directory(unsigned drive) const {
    if (!present(drive))
        throw DosError(15, "drive is not present");
    return tree_ ? directories_[drive - 2] : std::string();
}

void Drive::change_directory(std::string_view dos_path) {
    if (!tree_)
        return;
    const auto name = resolve(dos_path);
    if (name != "C:" && !fs::is_directory(locate(name)))
        throw DosError(3, "path not found");
    directories_[name[0] - 'C'] = name.size() > 3 ? name.substr(3) : "";
}

fs::path Drive::descend(const fs::path &root, std::string_view rest, bool keep) const {
    fs::path at = root;
    while (!rest.empty() && !at.empty()) {
        const auto end = std::min(rest.find('\\'), rest.size());
        const std::string part(rest.substr(0, end));
        rest.remove_prefix(std::min(end + 1, rest.size()));
        auto kept = keep ? listings_.find(at.string()) : listings_.end();
        Listing fresh;
        if (kept == listings_.end()) {
            std::error_code error;
            for (fs::directory_iterator it(at, error), last; !error && it != last;
                 it.increment(error))
                fresh.emplace(upper(it->path().filename().string()), it->path());
            if (keep)
                kept = listings_.emplace(at.string(), std::move(fresh)).first;
        }
        const Listing &listing = keep ? kept->second : fresh;
        const auto found = listing.find(part);
        at = found == listing.end() ? fs::path{} : found->second;
    }
    return at;
}

fs::path Drive::locate(const std::string &name) const {
    if (const unsigned drive = drive_of(name); is_cd(drive))
        return descend(cds_[drive - 3].files,
                       std::string_view(name).substr(std::min<std::size_t>(3, name.size())), true);
    const auto rest = below_home(name);
    if (!rest)
        return {};
    if (!state_.empty())
        if (auto path = descend(state_, *rest, false); !path.empty())
            return path;
    return removed_.contains(name) ? fs::path{} : descend(game_, *rest, true);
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
    if (tree_) {
        auto path = locate(name);
        return fs::is_regular_file(path) ? path : fs::path{};
    }
    if (auto path = find_in(state_, name); !path.empty())
        return path;
    return removed_.contains(name) ? fs::path{} : find_in(game_, name);
}

fs::path Drive::writable(const std::string &name) const {
    if (state_.empty())
        throw DosError(5, "drive is read-only");
    if (tree_) {
        const auto below = below_home(name);
        if (!below || below->empty())
            throw DosError(5, "drive is read-only");
        const std::string rest(*below);
        if (auto path = descend(state_, rest, false); !path.empty())
            return path;
        // Only directories that the game has.
        const auto slash = rest.rfind('\\');
        if (slash == rest.npos)
            return state_ / rest;
        if (locate(home_ + '\\' + rest.substr(0, slash)).empty())
            throw DosError(3, "path not found");
        fs::path directory = state_;
        for (std::string_view left(rest.data(), slash); !left.empty();) {
            const auto end = std::min(left.find('\\'), left.size());
            const std::string part(left.substr(0, end));
            const auto found = descend(directory, part, false);
            directory = found.empty() ? directory / part : found;
            left.remove_prefix(std::min(end + 1, left.size()));
        }
        fs::create_directories(directory);
        return directory / rest.substr(slash + 1);
    }
    if (auto path = find_in(state_, name); !path.empty())
        return path;
    return state_ / name;
}

bool Drive::exists(std::string_view path) const { return !find(resolve(path)).empty(); }

std::vector<std::uint8_t> Drive::load(std::string_view dos_path) const {
    const auto path = find(resolve(dos_path));
    if (path.empty())
        throw DosError(2, "file not found: " + std::string(dos_path));
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), {});
    if (!in)
        throw DosError(5, "cannot read " + path.string());
    return data;
}

DirEntry Drive::stat(std::string_view dos_path) const {
    const auto path = find(resolve(dos_path));
    if (path.empty())
        throw DosError(2, "file not found");
    return describe(path);
}

std::vector<DirEntry> Drive::list(std::string_view dos_pattern) const {
    const auto pattern = resolve(dos_pattern);
    std::map<std::string, DirEntry> found;
    if (tree_) {
        const auto slash = pattern.rfind('\\');
        const auto directory = pattern.substr(0, std::min(slash, pattern.size()));
        const auto files = slash == pattern.npos ? "" : pattern.substr(slash + 1);
        const auto rest = below_home(directory);
        std::vector<fs::path> places;
        if (rest) {
            if (!state_.empty())
                places.push_back(descend(state_, *rest, false));
            places.push_back(descend(game_, *rest, true));
        } else if (is_cd(drive_of(directory)))
            places.push_back(locate(directory));
        for (const auto &place : places) {
            if (place.empty())
                continue;
            for (const auto &item : fs::directory_iterator(place)) {
                const auto name = upper(item.path().filename().string());
                if (!wildcard_match(files, name) || removed_.contains(directory + '\\' + name) ||
                    (&place == &places[0] && !state_.empty() && rest && !is_dos_name(name)))
                    continue;
                auto entry = describe(item.path());
                if (item.is_directory())
                    entry.attributes = 0x10, entry.size = 0;
                found.try_emplace(name, entry);
            }
        }
    }
    for (const auto &directory : {state_, game_}) {
        if (directory.empty() || tree_)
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

void Drive::state(StateIo &io) {
    std::vector<std::string> labels; // of the CDs, in the order of their drives
    for (const Cd &cd : cds_)
        labels.push_back(cd.label);
    io(current_, directories_, removed_, labels);
    if (!io.loading())
        return;
    if (labels.size() != cds_.size() || directories_.size() != (tree_ ? 1 + cds_.size() : 0))
        throw std::runtime_error("the savestate is from a game with other CDs");
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const auto cd = std::find_if(cds_.begin() + std::ptrdiff_t(i), cds_.end(),
                                     [&](const Cd &c) { return c.label == labels[i]; });
        if (cd == cds_.end())
            throw std::runtime_error("the savestate is from a game with other CDs");
        std::iter_swap(cds_.begin() + std::ptrdiff_t(i), cd);
    }
}

int Drive::open(std::string_view dos_path, unsigned access) {
    const auto name = resolve(dos_path);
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
    const int fd = platform::open_file(path, access ? platform::Open::change : platform::Open::read);
    if (fd < 0)
        fail();
    return fd;
}

int Drive::create(std::string_view dos_path, bool exclusive) {
    const auto name = resolve(dos_path);
    if (exclusive && !find(name).empty())
        throw DosError(80, "file exists");
    const int fd = platform::open_file(writable(name), platform::Open::create);
    if (fd < 0)
        fail();
    return fd;
}

void Drive::remove(std::string_view dos_path) {
    const auto name = resolve(dos_path);
    if (find(name).empty())
        throw DosError(2, "file not found");
    if (const auto path = writable(name); fs::exists(path))
        fs::remove(path);
    removed_.insert(name);
}

void Drive::rename(std::string_view from, std::string_view to) {
    const auto source = resolve(from), target = resolve(to);
    const auto path = find(source);
    if (path.empty())
        throw DosError(2, "file not found");
    if (!find(target).empty())
        throw DosError(5, "target exists");
    fs::copy_file(path, writable(target));
    remove(source);
}

} // namespace jf2
