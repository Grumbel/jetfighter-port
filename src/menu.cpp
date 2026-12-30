// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "menu.hpp"
#include "menu_canvas.hpp"
#include "menu_font.hpp"
#include <algorithm>
#include <array>
#include <numeric>
#include <utility>

namespace jf2 {
namespace {

using namespace menu_canvas;
constexpr int card_width = 700, header_height = 58, footer_height = 46, padding = 14, margin = 28;
constexpr int most_rows = 10; // that are shown at once
// Around the card and the boxes with help.
constexpr int edge = 16, gap = 24, bracket = 8;
constexpr int box_padding = 12, box_header = 34, line_height = 21, row_gap = 3;

// A stealth fighter from above, flying to the right, about 60 pixels long.
void fighter(Canvas &canvas, float x, float y, Color c) {
    static constexpr std::array<Point, 13> half{{{30, 0},
                                                 {20, -3},
                                                 {12, -5},
                                                 {-7, -20},
                                                 {-14, -20},
                                                 {-12, -7},
                                                 {-17, -7},
                                                 {-24, -14},
                                                 {-29, -14},
                                                 {-27, -4},
                                                 {-22, -4},
                                                 {-22, -1},
                                                 {-25, 0}}};
    std::vector<Point> outline;
    for (const Point &p : half)
        outline.push_back({x + p.x, y + p.y});
    for (std::size_t i = half.size() - 1; i-- > 1;)
        outline.push_back({x + half[i].x, y - half[i].y});
    canvas.polygon(outline, c);
    canvas.line({x + 13, y}, {x + 20, y}, 2.5f, header_bottom); // canopy
}

// Keys on the left, what they do on the right, in columns of about the same height.
struct BoxLayout {
    int column = 0, height = 0;    // the width of a column; of all
    std::vector<int> lines;        // of text in each row
    std::vector<std::size_t> ends; // the rows after each column
    std::vector<int> keys;         // the width of the keys in each column
};

BoxLayout measure(const HelpBox &box, int width, int columns) {
    std::vector<std::uint32_t> none;
    Canvas canvas(none, 0, 0, 0);
    const auto &font = menu_font::small::FONT;
    BoxLayout l;
    l.column = (width - 2 * box_padding - (columns - 1) * gap) / columns;
    const std::size_t count = box.rows.size();
    std::vector<int> heights;
    // How wide the keys are and how high the text is depends on the columns.
    const auto fill = [&] {
        l.keys.clear();
        l.lines.clear();
        heights.clear();
        int highest = 0;
        std::size_t i = 0;
        for (const std::size_t end : l.ends) {
            int keys = 0, all = 0;
            for (std::size_t k = i; k < end; ++k)
                keys = std::max(keys, Canvas::flow_width(font, box.rows[k].keys));
            l.keys.push_back(keys ? keys + 10 : 0);
            for (; i < end; ++i) {
                const HelpBox::Row &row = box.rows[i];
                const int room = l.column - (row.keys.empty() ? 0 : l.keys.back());
                l.lines.push_back(canvas.flow(0, 0, room, line_height, font, row.text, 0, {}));
                heights.push_back(l.lines.back() * line_height + row_gap + (row.heading ? 6 : 0));
                all += heights.back();
            }
            highest = std::max(highest, all);
        }
        l.height = box_header + 6 + highest + box_padding;
    };
    l.ends = {count};
    fill();
    for (int pass = 0; pass < 2 && columns > 1; ++pass) {
        const int all = std::accumulate(heights.begin(), heights.end(), 0);
        // The lowest columns that hold all of them.
        for (int most = std::max(all / columns, *std::ranges::max_element(heights));; ++most) {
            l.ends.clear();
            int at = 0;
            for (std::size_t i = 0; i < count; ++i) {
                if (at + heights[i] > most) {
                    l.ends.push_back(i);
                    at = 0;
                }
                at += heights[i];
            }
            l.ends.push_back(count);
            if (int(l.ends.size()) <= columns)
                break;
        }
        fill();
    }
    return l;
}

void draw_box(Canvas &canvas, const HelpBox &box, const BoxLayout &l, int x, int y, int width,
              int height, const std::string &faces) {
    const auto &font = menu_font::small::FONT;
    canvas.bar(x, y, width, height, card_top, card_bottom);
    canvas.outline(x, y, width, height, frame);
    canvas.brackets(x, y, width, height, 12, 2, dim_phosphor);
    canvas.flow(x + box_padding, y + 2, width, box_header - 2, font, box.title, phosphor, faces);
    canvas.bar(x + box_padding, y + box_header, width - 2 * box_padding, 1, frame);
    std::size_t row = 0;
    for (std::size_t column = 0; column < l.ends.size(); ++column) {
        const int left = x + box_padding + int(column) * (l.column + gap);
        int top = y + box_header + 6;
        for (; row < l.ends[column]; ++row) {
            const HelpBox::Row &r = box.rows[row];
            const int indent = r.keys.empty() ? 0 : l.keys[column];
            top += r.heading ? 6 : 0;
            canvas.flow(left, top, l.column, line_height, font, r.keys, bright_text, faces);
            canvas.flow(left + indent, top, l.column - indent, line_height, font, r.text,
                        r.heading ? amber : text_color, faces);
            top += l.lines[row] * line_height + row_gap;
        }
    }
}

void draw_header(Canvas &canvas, int card_left, int top, const std::string &title) {
    canvas.bar(card_left, top, card_width, header_height, header_top, header_bottom);
    canvas.bar(card_left, top + header_height - 2, card_width, 2, phosphor);
    canvas.text(card_left + margin, top, header_height, 18, menu_font::title::FONT, title,
                bright_text);
    // The heading tape, with the fighter on its way along it.
    const int right = card_left + card_width - margin, left = right - 250;
    for (int x = left, i = 0; x <= right; x += 10, ++i) {
        const float fade = float(x - left) / float(right - left);
        const int size = i % 5 ? 5 : 11;
        canvas.bar(x, top + header_height - 6 - size, 1, size, faded(dim_phosphor, 0.2f + fade));
    }
    fighter(canvas, float(right - 34), float(top) + 25, phosphor);
    for (int i = 0; i < 90; ++i) // its trail
        canvas.bar(right - 66 - i, top + 24, 1, 2, faded(amber, 0.8f * (1 - float(i) / 90)));
}

} // namespace

void Menu::push(MenuPage page) {
    stack_.push_back(std::move(page));
    message.clear();
}

void Menu::stop_listening() {
    on_button = {};
    on_key = {};
}

void Menu::replace(MenuPage page) {
    page.at = std::min(stack_.back().at, page.items.size() - 1);
    page.first = stack_.back().first;
    stack_.back() = std::move(page);
}

void Menu::pop() {
    if (open())
        stack_.pop_back();
}

void Menu::key(Key key) {
    if (!open())
        return;
    answered = std::exchange(message, {});
    MenuPage &page = stack_.back();
    const std::size_t count = page.items.size();
    if (key == Key::up)
        page.at = (page.at + count - 1) % count;
    else if (key == Key::down)
        page.at = (page.at + 1) % count;
    else if (key == Key::back)
        pop();
    else
        act(key);
    if (!open())
        return;
    MenuPage &now = stack_.back(); // may be another one
    now.first = std::clamp(now.first, now.at < most_rows ? 0 : now.at - most_rows + 1, now.at);
}

void Menu::act(Key key) {
    // A copy, for the action may close this page.
    const MenuItem item = stack_.back().items[stack_.back().at];
    if (key == Key::clear) {
        if (item.clear)
            item.clear();
    } else if (item.change)
        item.change(key == Key::left ? -1 : 1);
    else if (item.select && key == Key::select)
        item.select();
}

Menu::Layout Menu::layout() const {
    const auto &items = stack_.back().items;
    const std::size_t shown = std::min(items.size(), std::size_t(most_rows));
    const int row = shown > 7 ? 34 : 40;
    int rows = int(shown) * row;
    if (std::ranges::any_of(items, [](const MenuItem &i) { return !i.picture.empty(); }))
        rows = std::max(rows, shown_height + 8);
    const int all = header_height + padding + rows + padding + footer_height;
    int with_box = all;
    const HelpBox &box = boxes[HelpBox::below];
    if (!room.apart && !box.rows.empty()) {
        const auto [width, columns] = below_box();
        with_box += bracket + bracket + 6 + measure(box, width, columns).height;
    }
    const int top = std::max((room.height - with_box) / 2, bracket + 4);
    return {(room.width - card_width) / 2, top, row, all, shown, top + all + 2 * bracket + 6};
}

std::pair<int, int> Menu::below_box() const {
    return room.sides ? std::pair(card_width + 2 * bracket, 3)
                      : std::pair(std::min(room.width - 2 * edge, 1000), 4);
}

std::size_t Menu::item_at(double x, double y) const {
    const Layout l = layout();
    const MenuPage &page = stack_.back();
    const double row = (y - l.top - header_height - padding) / l.row;
    if (x < l.left || x >= l.left + card_width || row < 0 || row >= double(l.shown))
        return page.items.size();
    return page.first + std::size_t(row);
}

void Menu::point(double x, double y) {
    if (!open())
        return;
    if (const std::size_t item = item_at(x, y); item < stack_.back().items.size())
        stack_.back().at = item;
}

void Menu::click(double x, double y) {
    if (!open() || item_at(x, y) >= stack_.back().items.size())
        return;
    point(x, y);
    key(Key::select);
}

// All that is seen, to notice a change. A page keeps its pictures.
std::string Menu::contents() const {
    const MenuPage &page = stack_.back();
    std::string all = page.title + '\n' + message + '\n' + help + '\n' + faces;
    for (const std::size_t number :
         {page.at, page.first, std::size_t(room.width), std::size_t(room.height),
          std::size_t(room.sides), std::size_t(room.below), std::size_t(room.apart)})
        all += '\n' + std::to_string(number);
    for (const HelpBox &box : boxes) {
        all += '\n' + box.title;
        for (const HelpBox::Row &row : box.rows)
            all += '\n' + row.keys + '\t' + row.text;
    }
    for (const MenuItem &item : page.items)
        all += '\n' + item.text + '\n' + (item.value ? item.value() : "");
    return all;
}

void Menu::draw_boxes(menu_canvas::Canvas &canvas, const Layout &l, MenuPicture &picture) const {
    const HelpBox &left = boxes[HelpBox::left], &right = boxes[HelpBox::right],
                  &below = boxes[HelpBox::below];
    if (room.apart) {
        // As large as they need to be.
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].rows.empty())
                continue;
            const int width = i == HelpBox::below ? 800 : 360;
            const auto measured = measure(boxes[i], width, i == HelpBox::below ? 3 : 1);
            auto own = std::make_shared<MenuPicture>();
            own->width = width;
            own->height = measured.height;
            Canvas its(own->pixels, own->width, own->height, 0);
            draw_box(its, boxes[i], measured, 0, 0, width, measured.height, faces);
            picture.apart[i] = std::move(own);
        }
        return;
    }
    if (!below.rows.empty()) {
        const auto [width, columns] = below_box();
        const auto measured = measure(below, width, columns);
        draw_box(canvas, below, measured, (room.width - width) / 2, l.below, width, measured.height,
                 faces);
    }
    if (left.rows.empty() || right.rows.empty())
        return;
    const int width = std::min(l.left - bracket - gap / 2 - edge, 420);
    const auto one = measure(left, width, 1), other = measure(right, width, 1);
    const int height = std::max(one.height, other.height), top = (room.height - height) / 2;
    draw_box(canvas, left, one, edge, top, width, height, faces);
    draw_box(canvas, right, other, room.width - edge - width, top, width, height, faces);
}

std::shared_ptr<const MenuPicture> Menu::draw() {
    if (!open())
        return nullptr;
    std::string now = contents();
    if (picture_ && now == shown_)
        return picture_;
    shown_ = std::move(now);

    auto result = std::make_shared<MenuPicture>();
    result->width = room.width;
    result->height = room.height;
    Canvas canvas(result->pixels, room.width, room.height, scrim);
    const MenuPage &page = stack_.back();
    const Layout l = layout();
    const int card_left = l.left;
    draw_boxes(canvas, l, *result);
    canvas.bar(card_left, l.top, card_width, l.height, card_top, card_bottom);
    canvas.outline(card_left - 1, l.top - 1, card_width + 2, l.height + 2, frame);
    canvas.brackets(card_left - 8, l.top - 8, card_width + 16, l.height + 16, 26, 2, phosphor);
    draw_header(canvas, card_left, l.top, page.title);

    const bool pictures =
        std::ranges::any_of(page.items, [](const MenuItem &i) { return !i.picture.empty(); });
    const int list = l.top + header_height + padding;
    const int right = card_left + card_width - margin - (pictures ? shown_width + 28 : 0);
    const auto &font = menu_font::body::FONT;
    for (std::size_t i = page.first; i < page.first + l.shown; ++i) {
        const MenuItem &item = page.items[i];
        const int y = list + int(i - page.first) * l.row;
        const bool at = i == page.at;
        if (at) {
            const int x = card_left + 12, w = right + 14 - x;
            canvas.bar(x, y + 2, w, l.row - 4, row_top, row_bottom);
            canvas.brackets(x, y + 2, w, l.row - 4, 9, 2, phosphor);
        }
        canvas.text(card_left + margin, y, l.row, 15, font, item.text,
                    at ? bright_text : text_color);
        if (item.value) {
            const std::string value = item.value();
            int x = right - Canvas::flow_width(font, value);
            const float middle = float(y) + float(l.row) / 2;
            const Color arrow = at ? amber : dim_phosphor;
            if (item.change) {
                x -= 20;
                for (const auto [tip, way] :
                     {std::pair(float(right) - 2, 1.0f), std::pair(float(x) - 16, -1.0f)}) {
                    canvas.line({tip, middle}, {tip - 5 * way, middle - 6}, 2, arrow);
                    canvas.line({tip, middle}, {tip - 5 * way, middle + 6}, 2, arrow);
                }
            }
            canvas.flow(x, y, 1000, l.row, font, value, at ? amber : quiet_text, faces);
        }
        if (at && !item.picture.empty()) {
            const int x = card_left + card_width - margin - shown_width;
            canvas.picture(x, list + 4, item.picture);
            canvas.brackets(x - 5, list - 1, shown_width + 10, shown_height + 10, 16, 2, phosphor);
        }
    }

    if (page.items.size() > l.shown) { // where in the list this is
        const int track = int(l.shown) * l.row, count = int(page.items.size());
        const int x = card_left + card_width - 7;
        canvas.bar(x, list, 3, track, frame);
        canvas.bar(x, list + int(page.first) * track / count, 3, int(l.shown) * track / count,
                   phosphor);
    }

    const int footer = l.top + l.height - footer_height;
    canvas.bar(card_left + margin, footer, card_width - 2 * margin, 1, frame);
    canvas.flow(card_left + margin, footer, 1000, footer_height, font,
                !message.empty()    ? message
                : page.help.empty() ? help
                                    : page.help,
                message.empty() ? quiet_text : amber, faces);
    return picture_ = std::move(result);
}

} // namespace jf2
