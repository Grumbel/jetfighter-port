// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace jf2 {

// Velocity's 1991 flight programs (JetFighter I's EDATA.EXE and the floppy
// builds of JetFighter II) are COM files that start with EB 33 90. They
// decrypt themselves by executing bytes a 386 has already fetched: a store
// does not replace those bytes. Returns the plaintext, the same length, or
// nullopt when this is not that stub.
std::optional<std::vector<std::uint8_t>>
decrypt_prefetch_stub(std::span<const std::uint8_t> image);

} // namespace jf2
