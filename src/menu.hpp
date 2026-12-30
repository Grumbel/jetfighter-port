// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "controls.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace jf2 {
namespace menu_canvas {
class Canvas;
}

struct MenuItem {
    std::string text;
    std::function<std::string()> value = {}; // shown on the right; may have tokens for buttons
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
    std::string help = {}; // in the last line, if not that of the menu
    std::size_t first = 0; // that is shown, of a long list
};

// Beside or below the menu, in smaller letters.
struct HelpBox {
    enum Place { left, right, below };
    struct Row {
        std::string keys; // tokens for buttons or keys, in a column of their own
        std::string text; // which may have them too
        bool heading = false;
    };
    std::string title;
    std::vector<Row> rows; // without any there is no box
};

// The size of the menu's picture, and which boxes with help have a place.
struct MenuRoom {
    int width = 960, height = 720;
    bool sides = false, below = false;
    bool apart = false; // they are not in the picture, but have their own
};

// What is drawn over the game. Its edges stand for all that is around it.
struct MenuPicture {
    int width = 0, height = 0;
    std::vector<std::uint32_t> pixels;                         // ARGB, premultiplied
    std::array<std::shared_ptr<const MenuPicture>, 3> apart{}; // by HelpBox::Place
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

    // While one of these is set, the next button or key goes there and nowhere else.
    std::function<void(PadButton)> on_button;
    std::function<void(std::uint16_t)> on_key;
    bool listening() const { return on_button || on_key; }
    void stop_listening();

    MenuRoom room;
    std::array<HelpBox, 3> boxes;
    std::string faces = "ABXY"; // the letters on these buttons, see Canvas::flow()

    std::string message;  // instead of the help in the last line, until the next key
    std::string answered; // the message that the last key was pressed at
    std::string help;

    // The same one as long as it looks the same: drawing is slow on a handheld.
    std::shared_ptr<const MenuPicture> draw();

  private:
    struct Layout {
        int left, top, row, height;
        std::size_t shown; // rows
        int below;         // top of the box there
    };
    Layout layout() const;
    // The item there, or as many as there are.
    std::size_t item_at(double x, double y) const;
    std::string contents() const;
    std::pair<int, int> below_box() const; // its width and columns
    void draw_boxes(menu_canvas::Canvas &canvas, const Layout &l, MenuPicture &picture) const;
    void act(Key key);

    std::vector<MenuPage> stack_;
    std::string shown_; // contents() of picture_
    std::shared_ptr<const MenuPicture> picture_;
};

} // namespace jf2
