// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace jf2 {

// The files of savestates: when they were made, a small picture, and what
// Machine::snapshot() returned, compressed. All functions throw a runtime_error whose
// text is for the player.

struct SaveInfo {
    static constexpr int width = 160, height = 120;
    std::int64_t time = 0;              // since 1970
    std::vector<std::uint32_t> picture; // XRGB
    std::string problem;                // why it cannot be used, or empty
};

// Of files of a game, to know its savestates by. before is the one of what precedes.
std::uint32_t checksum(std::span<const std::uint8_t> data, std::uint32_t before = 0);

void write_savestate(const std::filesystem::path &path, std::uint32_t game, std::int64_t time,
                     std::vector<std::uint32_t> picture, std::span<const std::uint8_t> state);
// Nothing if there is no such file.
std::optional<SaveInfo> read_save_info(const std::filesystem::path &path);
std::vector<std::uint8_t> read_savestate(const std::filesystem::path &path, std::uint32_t game);

} // namespace jf2
