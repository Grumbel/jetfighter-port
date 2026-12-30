// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "keyboard.hpp"
#include <cctype>
#include <string>

namespace jf2 {
namespace {
constexpr char plain[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
constexpr char shifted[] = "\0\033!@#$%^&*()_+\b\0QWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
constexpr char keypad[] = "789-456+1230.";
static_assert(sizeof plain == 0x3b && sizeof shifted == 0x3b);
} // namespace

std::uint16_t bios_key(std::uint8_t scan, bool extended, const Shifts &s) {
    if (scan >= 0x3b && scan <= 0x44) {
        const unsigned base = s.alt ? 0x68 : s.ctrl ? 0x5e : s.shift ? 0x54 : 0x3b;
        return (base + scan - 0x3b) << 8;
    }
    if (scan == 0x57 || scan == 0x58)
        return ((s.alt ? 0x8b : s.ctrl ? 0x89 : s.shift ? 0x87 : 0x85) + scan - 0x57) << 8;
    if (scan >= 0x47 && scan <= 0x53) {
        const char digit = keypad[scan - 0x47];
        if (digit == '-' || digit == '+')
            return (scan << 8) | (s.alt || s.ctrl ? 0 : digit);
        if (!extended && s.num != s.shift)
            return (scan << 8) | digit;
        if (s.alt)
            return extended ? (scan + 0x50) << 8 : 0;
        if (s.ctrl) {
            constexpr std::uint8_t codes[]{0x77, 0x8d, 0x84, 0,    0x73, 0x8f, 0x74,
                                           0,    0x75, 0x91, 0x76, 0x92, 0x93};
            return codes[scan - 0x47] << 8;
        }
        return scan == 0x4c ? 0 : scan << 8;
    }
    if (scan >= sizeof plain - 1)
        return 0;
    if (extended && scan == 0x35)
        return s.alt ? 0xa400 : 0x352f;
    char c = (s.shift ? shifted : plain)[scan];
    if (scan == 0x0f)
        return s.alt ? 0 : s.ctrl ? 0x9400 : s.shift ? 0x0f00 : 0x0f09;
    if (!c)
        return 0;
    const bool letter = std::isalpha(static_cast<unsigned char>(c));
    if (s.alt) {
        if (letter)
            return scan << 8;
        if (scan >= 2 && scan <= 0x0d)
            return (scan + 0x76) << 8;
        return scan == 0x39 ? 0x3920 : 0;
    }
    if (s.ctrl) {
        if (letter)
            return (scan << 8) | (c & 31);
        switch (scan) {
        case 0x01:
            return 0x011b;
        case 0x03:
            return 0x0300;
        case 0x07:
            return 0x071e;
        case 0x0c:
            return 0x0c1f;
        case 0x0e:
            return 0x0e7f;
        case 0x1a:
            return 0x1a1b;
        case 0x1b:
            return 0x1b1d;
        case 0x1c:
            return 0x1c0a;
        case 0x2b:
            return 0x2b1c;
        case 0x39:
            return 0x3920;
        default:
            return 0;
        }
    }
    if (letter && s.caps)
        c ^= 0x20;
    return (scan << 8) | static_cast<unsigned char>(c);
}

std::optional<std::uint16_t> key_by_name(std::string_view name) {
    std::string key;
    for (char c : name)
        key += char(std::tolower(static_cast<unsigned char>(c)));
    if (key.size() == 1)
        for (unsigned scan = 1; scan < sizeof plain - 1; ++scan)
            if (plain[scan] == key[0] && scan != 0x37)
                return scan;
    if (key.size() >= 2 && key[0] == 'f' && std::isdigit(static_cast<unsigned char>(key[1]))) {
        const int n = std::stoi(key.substr(1));
        if (n >= 1 && n <= 10)
            return 0x3a + n;
        if (n == 11 || n == 12)
            return 0x57 + n - 11;
    }
    if (key.size() == 3 && key.starts_with("kp"))
        for (unsigned i = 0; i < 13; ++i)
            if (keypad[i] == key[2])
                return 0x47 + i;
    struct Named {
        std::string_view name;
        std::uint16_t code;
    };
    constexpr Named names[]{
        {"esc", 1},         {"escape", 1},      {"enter", 0x1c},     {"return", 0x1c},
        {"space", 0x39},    {"tab", 0x0f},      {"backspace", 0x0e}, {"ctrl", 0x1d},
        {"shift", 0x2a},    {"rshift", 0x36},   {"alt", 0x38},       {"caps", 0x3a},
        {"up", 0xe048},     {"down", 0xe050},   {"left", 0xe04b},    {"right", 0xe04d},
        {"home", 0xe047},   {"end", 0xe04f},    {"pageup", 0xe049},  {"pagedown", 0xe051},
        {"insert", 0xe052}, {"delete", 0xe053}, {"kpenter", 0xe01c}, {"kp/", 0xe035},
        {"kp*", 0x37},      {"rctrl", 0xe01d},  {"ralt", 0xe038}};
    for (const auto &entry : names)
        if (entry.name == key)
            return entry.code;
    return std::nullopt;
}

std::string key_name(std::uint16_t code) {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> all;
        for (char c = '!'; c <= '~'; ++c)
            if (c < 'A' || c > 'Z')
                all.emplace_back(1, c);
        for (int n = 1; n <= 12; ++n)
            all.push_back("f" + std::to_string(n));
        for (const char c : std::string_view("789-456+1230./*"))
            all.push_back(std::string("kp") + c);
        for (const char *name :
             {"esc",    "enter",    "space",  "tab",    "backspace", "ctrl",  "shift", "rshift",
              "alt",    "caps",     "up",     "down",   "left",      "right", "home",  "end",
              "pageup", "pagedown", "insert", "delete", "kpenter",   "rctrl", "ralt"})
            all.emplace_back(name);
        return all;
    }();
    for (const std::string &name : names)
        if (key_by_name(name) == code)
            return name;
    return {};
}

std::string key_label(std::uint16_t code) {
    std::string name = key_name(code);
    if (name.size() > 2 && name.starts_with("kp"))
        return "Num " + (name == "kpenter" ? "Enter" : name.substr(2));
    if (name == "pageup" || name == "pagedown")
        return name == "pageup" ? "PgUp" : "PgDn";
    if (name == "rctrl" || name == "ralt" || name == "rshift")
        return name == "rctrl" ? "Right Ctrl" : name == "ralt" ? "Right Alt" : "Right Shift";
    if (!name.empty())
        name[0] = char(std::toupper(static_cast<unsigned char>(name[0])));
    return name;
}

bool bindable(std::uint16_t code) {
    return code != 0x01 && code != 0x58 && !key_name(code).empty();
}

} // namespace jf2
