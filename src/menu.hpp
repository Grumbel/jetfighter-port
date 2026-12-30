// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace jf2 {

struct MenuItem {
    std::string text;
    std::function<std::string()> value = {}; // shown on the right
    std::function<void(int)> change = {};    // left (-1) or right (1), which select() is too
    std::function<void()> select = {};
    std::function<void()> clear = {}; // the Delete key
    // Shown while selected, of Menu::picture_width by picture_height, XRGB. May be empty.
    std::vector<std::uint32_t> picture = {};
};

struct MenuPage {
    std::string title;
    std::vector<MenuItem> items;
    std::size_t at = 0;
};

// What is drawn over the game. Its edges stand for all that is around it.
struct MenuPicture {
    static constexpr int width = 960, height = 720;
    std::vector<std::uint32_t> pixels; // ARGB, premultiplied
};

// The port's own menu: a stack of pages with items, in the look of a head-up display.
class Menu {
  public:
    static constexpr int picture_width = 160, picture_height = 120;
    enum class Key { up, down, left, right, select, back, clear };

    bool open() const { return !stack_.empty(); }
    const std::string &title() const { return stack_.back().title; } // if open
    void push(MenuPage page);
    // The same page with other items.
    void replace(MenuPage page);
    void pop();
    void close() { stack_.clear(); }
    void key(Key key);
    // The mouse, in the picture's coordinates.
    void point(double x, double y);
    void click(double x, double y);

    std::string message;  // instead of the help in the last line, until the next key
    std::string answered; // the message that the last key was pressed at
    std::string help;

    // The same one as long as it looks the same: drawing is slow on a handheld.
    std::shared_ptr<const MenuPicture> draw();

  private:
    struct Layout {
        int top, row, height;
    };
    Layout layout() const;
    std::string contents() const;
    void act(Key key);

    std::vector<MenuPage> stack_;
    std::string shown_; // contents() of picture_
    std::shared_ptr<const MenuPicture> picture_;
};

} // namespace jf2
