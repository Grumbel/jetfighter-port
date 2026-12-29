// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "third_scene.hpp"
#include "hud_font.hpp"
#include "hud_ladder.hpp"
#include "jetfighter3.hpp"
#include "machine.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <unicorn/unicorn.h>

namespace jf2::third {
namespace {

// Where the simulator has its code and data. All of it is relative to base, as the
// program sees it.
struct Places {
    std::uint32_t base;

    // Places in the code.
    std::uint32_t draw_world; // sky and ground are done
    // The world is complete with what it had put off, such as the shine on the edges of
    // the head-up display's glass. Displays and texts follow.
    std::uint32_t world_done;
    std::uint32_t frame_done; // the picture is complete
    // Lens flare, head-up display, and what follows that with the state of the aircraft.
    std::uint32_t lens_flare;
    std::uint32_t lens_flare_end;
    std::uint32_t hud_begin;
    std::uint32_t hud_end;
    std::uint32_t outside_hud_begin;
    std::uint32_t outside_hud_end;
    std::uint32_t status_begin;
    std::uint32_t status_end;
    // The displays in the cockpit. The last one is the call for a circle.
    std::uint32_t mfd_begin;
    std::uint32_t mfd_end;
    std::uint32_t mfd_fill_rect;
    std::uint32_t mfd_circle;
    std::uint32_t mfd_circle_ret;
    std::uint32_t mfd_clip; // left, top, right, bottom (4 dwords)
    // 2D overlay drawing routines and their return addresses.
    std::uint32_t hud_sprite;
    std::uint32_t hud_sprite_ret;
    std::uint32_t hud_circle;
    std::uint32_t hud_circle_ret;
    std::uint32_t hud_circle_cx;
    std::uint32_t hud_circle_cy;
    std::uint32_t hud_circle_steps;
    // The pitch ladder: a rung, with its degrees in BX, and the call that draws its number.
    std::uint32_t ladder_rung;
    std::uint32_t ladder_rung_ret;
    std::uint32_t ladder_number;
    std::uint32_t ladder_number_end;
    std::uint32_t ladder_matrix;
    std::uint32_t ladder_matrix_scales; // z: eye_scale_ahead
    std::uint32_t ladder_point;
    std::uint32_t velocity_mark;
    std::uint32_t eye_angles; // pitch, heading, roll
    std::uint32_t eye_scale_ahead;
    std::uint32_t line_window; // right, left, bottom, top
    std::uint32_t view_half;
    std::uint32_t view_zoom;
    std::uint32_t view_shift;
    std::uint32_t view_last_row;
    std::uint32_t view_drop;
    std::uint32_t pixel_raw;
    std::uint32_t pixel_raw_ret;
    // After its additions and clip checks, so that AX and BX stay updated for callers, such
    // as the heading's lubber line and vertical alignment markers.
    std::uint32_t pixel_off;
    std::uint32_t pixel_off_ok_ret;
    std::uint32_t tick_2px;
    std::uint32_t tick_2px_ret;
    std::uint32_t dot_2px;
    std::uint32_t dot_2px_ret;
    std::uint32_t line_2d_a;
    std::uint32_t line_2d;
    std::uint32_t line_2d_ret;
    std::uint32_t draw_text;
    std::uint32_t draw_text_ret;
    // Its routines that draw with corners that are already seen from the eye.
    std::uint32_t draw_line;
    std::uint32_t draw_dot;
    std::uint32_t draw_disc;
    std::array<std::uint32_t, 2> draw_sprite; // before calls: whole, a sixteenth
    std::uint32_t draw_moon;                  // a call
    // The calls of them for things in the air, whose corners have the same unit.
    std::array<std::uint32_t, 4> lines_in_air;
    std::array<std::uint32_t, 1> dots_in_air;
    std::array<std::uint32_t, 2> discs_in_air;
    std::uint32_t disc_of_sun;
    std::uint32_t draw_stars;
    // Scan converters, each with the epilogue that clears the texture and reports success.
    std::array<std::uint32_t, 3> fills;
    std::array<std::uint32_t, 3> fills_done;

    // Places in the data.
    std::uint32_t objects;
    std::uint32_t pilots;
    std::uint32_t pilot_size;
    std::uint32_t carrier_object; // stands in for attached parts
    std::uint32_t position_offsets;
    std::uint32_t attached_parts;
    std::uint32_t stretch;
    std::uint32_t models_at;
    std::uint32_t parts_shown;
    std::uint32_t outside_view;
    std::uint32_t look_angles;
    std::uint32_t shaken;
    std::uint32_t nose_shown;
    std::uint32_t textures_at;
    std::uint32_t haze_base;
    std::uint32_t haze_scale;
    std::uint32_t haze_table;
    std::uint32_t own_object;
    std::uint32_t eye_place;
    std::uint32_t eye_units;
    std::uint32_t rows;
    std::uint32_t shared_state;
    std::uint32_t static_objects;
    std::uint32_t view_matrix;
    std::uint32_t models_of_types;
    std::uint32_t sunlight;
    std::uint32_t clear_palette; // without glare, 6 bits
    std::uint32_t view_left;     // right, top, bottom follow
    std::uint32_t corners_at;
    std::uint32_t texture_in_use;
    std::uint32_t color_in_use;
    std::uint32_t cloud_table;
    std::uint32_t cloud_height;
    std::uint32_t cloud_size;
    std::uint32_t clouds_shown;
    std::uint32_t clouds_hidden;
    std::uint32_t visibility;
    std::uint32_t most_visibility;
    std::uint32_t stars;
    std::uint32_t stars_end;
    // Quarters of the terrain with airports, those of the open one, and what all runways
    // are made of: three lists of pieces, and the materials of those.
    std::uint32_t slots;
    std::uint32_t common_airport;
    std::array<std::uint32_t, 4> pieces;
    std::uint32_t materials;
    std::uint32_t characters;
    std::uint32_t unstretch;
    std::uint32_t lamp_colors;
    std::uint32_t running_colors;
    std::uint32_t angles;
    std::uint32_t sky_textures_at;
    std::uint32_t flare_count;
    std::uint32_t flare_corners;
    std::uint32_t flare_amount;
    std::uint32_t font_hi;
    std::uint32_t font_first; // character
    std::uint32_t font_mode;
    std::uint32_t text_bg;
    std::uint32_t text_count;
    std::array<std::uint32_t, 2> line_color_adds; // 0: has none
    std::uint32_t offscreen_flag;
    std::uint32_t defer_flag;
    // Where the eye is in models, by type and by class of types. 0: see eye_in().
    std::uint32_t eyes_of_types;
    std::uint32_t eyes_of_classes;

    // Fields of a moving object.
    std::uint32_t model_of;
    std::uint32_t roll_of;
    std::uint32_t type_of;
    std::uint32_t engine_of;
    std::uint32_t choices_of;
    std::uint32_t axes_of;
    std::uint32_t positions_of;
    // Fields of a standing object.
    std::uint32_t place_of_static;
    std::uint32_t variant_of_static;
};
// JF3X.EXE is always loaded at the start of the memory for DPMI programs, and has
// segments that begin there.
constexpr Places jetfighter3{
    .base = Dpmi::heap,
    .draw_world = 0x23631,
    .world_done = 0x236ed,
    .frame_done = 0x23773,
    .lens_flare = 0x7446b,
    .lens_flare_end = 0x74513,
    .hud_begin = 0x22eb5,
    .hud_end = 0x22eba,
    .outside_hud_begin = 0x22eda,
    .outside_hud_end = 0x22ee4,
    .status_begin = 0x22f27,
    .status_end = 0x22f31,
    .mfd_begin = 0x2352e,
    .mfd_end = 0x23533,
    .mfd_fill_rect = 0x1e078,
    .mfd_circle = 0x29769,
    .mfd_circle_ret = 0x299ad,
    .mfd_clip = 0x918a4,
    .hud_sprite = 0x192e7,
    .hud_sprite_ret = 0x19317,
    .hud_circle = 0x1ae9a,
    .hud_circle_ret = 0x1af74,
    .hud_circle_cx = 0x8803e,
    .hud_circle_cy = 0x88040,
    .hud_circle_steps = 0x8804a,
    .ladder_rung = 0x195b3,
    .ladder_rung_ret = 0x19694,
    .ladder_number = 0x19750,
    .ladder_number_end = 0x19755,
    .ladder_matrix = 0x1c576e,
    .ladder_matrix_scales = 0x1c7a14,
    .ladder_point = 0x8807c,
    .velocity_mark = 0x8805e,
    .eye_angles = 0x1c58ea,
    .eye_scale_ahead = 0x1c58b8,
    .line_window = 0xf636c,
    .view_half = 0x1c74e8,
    .view_zoom = 0x1c74e0,
    .view_shift = 0x1c74f8,
    .view_last_row = 0x1c74e4,
    .view_drop = 0x1c7500,
    .pixel_raw = 0x6cb76,
    .pixel_raw_ret = 0x6cba0,
    .pixel_off = 0x6cad4,
    .pixel_off_ok_ret = 0x6cb6f,
    .tick_2px = 0x6c9c7,
    .tick_2px_ret = 0x6c9dc,
    .dot_2px = 0x6ca1a,
    .dot_2px_ret = 0x6ca9f,
    .line_2d_a = 0x6e02f,
    .line_2d = 0x6e03a,
    .line_2d_ret = 0x6e09a,
    .draw_text = 0x6d30c,
    .draw_text_ret = 0x6d3b6,
    .draw_line = 0x3bba4,
    .draw_dot = 0x3b744,
    .draw_disc = 0x3b694,
    .draw_sprite = {0x2f6f4, 0x2f81b},
    .draw_moon = 0x74231,
    .lines_in_air = {0x2f4d8, 0x30616, 0x308cb, 0x37b35},
    .dots_in_air = {0x30669},
    .discs_in_air = {0x306e7, 0x30706},
    .disc_of_sun = 0x74410,
    .draw_stars = 0x74099,
    .fills = {0x3d2fc, 0x570d2, 0x59179},
    .fills_done = {0x3d599, 0x57296, 0x59353},
    .objects = 0x98220,
    .pilots = 0xa8e20,
    .pilot_size = 0xfc,
    .carrier_object = 0xa8620,
    .position_offsets = 0xb7bfc,
    .attached_parts = 0xb870c,
    .stretch = 0xfaea8,
    .models_at = 0xfb084,
    .parts_shown = 0x11b4c0,
    .outside_view = 0x1c7cfe,
    .look_angles = 0x106cd2,
    .shaken = 0xc2408,
    .nose_shown = 0xc2769,
    .textures_at = 0xfb04c,
    .haze_base = 0x11d754,
    .haze_scale = 0x11d7d4,
    .haze_table = 0x124e78,
    .own_object = 0x1b8160,
    .eye_place = 0x1b81c0,
    .eye_units = 0x1b81cc,
    .rows = 0x1b7538,
    .shared_state = 0x1b7d58,
    .static_objects = 0x1c447c,
    .view_matrix = 0x1c5824,
    .models_of_types = 0x1c7d78,
    .sunlight = 0x248174,
    .clear_palette = 0x11e5b2,
    .view_left = 0x248084,
    .corners_at = 0x228000,
    .texture_in_use = 0x26e838,
    .color_in_use = 0x1b817c,
    .cloud_table = 0x134e78,
    .cloud_height = 0x1b81e8,
    .cloud_size = 0x117968,
    .clouds_shown = 0x1b5a82,
    .clouds_hidden = 0x1c7cff,
    .visibility = 0x11d7ec,
    .most_visibility = 0x11d7e0,
    .stars = 0x1b34b0,
    .stars_end = 0x1b5a74,
    .slots = 0x106b58,
    .common_airport = 0xfb034,
    .pieces = {0x26ee44, 0x26f024, 0x26f024, 0x26e920},
    .materials = 0x26f428,
    .characters = 0x26f604,
    .unstretch = 0xfaeac,
    .lamp_colors = 0x11d878,
    .running_colors = 0x247f18,
    .angles = 0x1ca890,
    .sky_textures_at = 0xfb054,
    .flare_count = 0x247d80,
    .flare_corners = 0x247d82,
    .flare_amount = 0x1b337c,
    .font_hi = 0xfba02,
    .font_first = 0x20,
    .font_mode = 0x11e5b1,
    .text_bg = 0x1c7d00,
    .text_count = 0x26e803,
    .line_color_adds = {0x26e800, 0x26e801},
    .offscreen_flag = 0x26e7fc,
    .defer_flag = 0x11e5ae,
    .eyes_of_types = 0,
    .eyes_of_classes = 0,
    .model_of = 0x3c,
    .roll_of = 0x44,
    .type_of = 0x4c,
    .engine_of = 0x4f,
    .choices_of = 0xda,
    .axes_of = 0xe8,
    .positions_of = 0x274,
    .place_of_static = 8,
    .variant_of_static = 0x3b,
};
// JFFBX.DAT is made of the same sources. DOS/4GW loads it, always to the same place as
// it finds the same machine, and it has addresses from 0.
constexpr Places full_burn{
    .base = 0,
    .draw_world = 0x10e0807,
    .world_done = 0x10e0916,
    .frame_done = 0x10e0a08,
    .lens_flare = 0x1172828,
    .lens_flare_end = 0x1172900,
    .hud_begin = 0x10dfeac,
    .hud_end = 0x10dfeb1,
    .outside_hud_begin = 0x10dfefb,
    .outside_hud_end = 0x10dff0a,
    .status_begin = 0x10dffc0,
    .status_end = 0x10dffdb,
    .mfd_begin = 0x10e0691,
    .mfd_end = 0x10e0696,
    .mfd_fill_rect = 0x1105bbe,
    .mfd_circle = 0x110874f,
    .mfd_circle_ret = 0x1108a1d,
    .mfd_clip = 0x11a9614,
    .hud_sprite = 0x10fff8c,
    .hud_sprite_ret = 0x10fffde,
    .hud_circle = 0x1101d13,
    .hud_circle_ret = 0x1101df1,
    .hud_circle_cx = 0x11a46c6,
    .hud_circle_cy = 0x11a46c8,
    .hud_circle_steps = 0x11a46d2,
    .ladder_rung = 0x1100282,
    .ladder_rung_ret = 0x1100367,
    .ladder_number = 0x1100445,
    .ladder_number_end = 0x110044a,
    .ladder_matrix = 0x134ca6a,
    .ladder_matrix_scales = 0x13515ca,
    .ladder_point = 0x11a4754,
    .velocity_mark = 0x11a4736,
    .eye_angles = 0x134cc0c,
    .eye_scale_ahead = 0x134cbd8,
    .line_window = 0x1213a30,
    .view_half = 0x1350f58,
    .view_zoom = 0x1350f50,
    .view_shift = 0x1350f68,
    .view_last_row = 0x1350f54,
    .view_drop = 0x1350f70,
    .pixel_raw = 0x11467b8,
    .pixel_raw_ret = 0x11467e2,
    .pixel_off = 0x114670d,
    .pixel_off_ok_ret = 0x11467a8,
    .tick_2px = 0x11465a0,
    .tick_2px_ret = 0x11465b5,
    .dot_2px = 0x1146653,
    .dot_2px_ret = 0x11466d8,
    .line_2d_a = 0x114826e,
    .line_2d = 0x1148279,
    .line_2d_ret = 0x11482d9,
    .draw_text = 0x1146f60,
    .draw_text_ret = 0x114700d,
    .draw_line = 0x11443c8,
    .draw_dot = 0x1143f1d,
    .draw_disc = 0x1143d04,
    .draw_sprite = {0x11394f0, 0x113969d},
    .draw_moon = 0x117258b,
    .lines_in_air = {0x11391d7, 0x1138418, 0x1138784, 0x1111c82},
    .dots_in_air = {0x11384ce},
    .discs_in_air = {0x1138563, 0x1138582},
    .disc_of_sun = 0x117278f,
    .draw_stars = 0x11722e9,
    .fills = {0x114de32, 0x11677c7, 0x1169b0b},
    .fills_done = {0x114e165, 0x11679e3, 0x1169d0f},
    .objects = 0x12f820c,
    .pilots = 0x13096ac,
    .pilot_size = 0x2e0,
    .carrier_object = 0x1308a0c,
    .position_offsets = 0x132cbd0,
    .attached_parts = 0x132d9ac,
    .stretch = 0x11d4f68,
    .models_at = 0x119fca0,
    .parts_shown = 0x134fe1c,
    .outside_view = 0x1351900,
    .look_angles = 0x11ca392,
    .shaken = 0x11ab798,
    .nose_shown = 0x11abb2a,
    .textures_at = 0x119fc68,
    .haze_base = 0x11c90b4,
    .haze_scale = 0x11c913c,
    .haze_table = 0x12179f4,
    .own_object = 0x133ad30,
    .eye_place = 0x133adac,
    .eye_units = 0x133adb8,
    .rows = 0x133a108,
    .shared_state = 0x133a928,
    .static_objects = 0x134b140,
    .view_matrix = 0x134cb44,
    .models_of_types = 0x1351990,
    .sunlight = 0x13da2cc,
    .clear_palette = 0x11d66e6,
    .view_left = 0x13da1d8,
    .corners_at = 0x13b2454,
    .texture_in_use = 0x1400968,
    .color_in_use = 0x133ad54,
    .cloud_table = 0x12279f4,
    .cloud_height = 0x133add4,
    .cloud_size = 0x11c3a84,
    .clouds_shown = 0x12f56c6,
    .clouds_hidden = 0x1351901,
    .visibility = 0x11c9144,
    .most_visibility = 0x11ac604,
    .stars = 0x12f30d8,
    .stars_end = 0x12f569c,
    .slots = 0x11ca218,
    .common_airport = 0x119fc50,
    .pieces = {0x1400f84, 0x1401164, 0x1401164, 0x1400a60},
    .materials = 0x1401568,
    .characters = 0x1401744,
    .unstretch = 0x11d4f6c,
    .lamp_colors = 0x11ca51c,
    .running_colors = 0x13da06c,
    .angles = 0x1354cdc,
    .sky_textures_at = 0x119fc70,
    .flare_count = 0x13d9ed4,
    .flare_corners = 0x13d9ed6,
    .flare_amount = 0x12f2ef0,
    .font_hi = 0x11a0fda,
    .font_first = 0,
    .font_mode = 0x11d66e5,
    .text_bg = 0x1351902,
    .text_count = 0x1400965,
    .line_color_adds = {0, 0},
    .offscreen_flag = 0x1400962,
    .defer_flag = 0x11d66e2,
    .eyes_of_types = 0x132db7c,
    .eyes_of_classes = 0x132dbf0,
    .model_of = 0x3c,
    .roll_of = 0x60,
    .type_of = 0x74,
    .engine_of = 0x16f,
    .choices_of = 0x112,
    .axes_of = 0x120,
    .positions_of = 0x2ac,
    .place_of_static = 0xc,
    .variant_of_static = 0x3b,
};

constexpr std::uint32_t object_size = 0x400, object_count = 64;
constexpr std::uint32_t corner_size = 0x40, most_stars = 1024;
constexpr std::uint32_t slot_size = 0x20, piece_size = 0x20, material_size = 0x20;
constexpr std::uint32_t lamps = 0x950, lamp_size = 0x30;

constexpr int fine_tiles = 1, coarse_tiles = 4; // to all sides of the one below
constexpr std::uint8_t lining_color = 0x13;     // a dark gray
constexpr double head_size = 0.6;               // in units, from the eye
constexpr double object_range = 60000;
constexpr double lamp_width = 0.004;         // as a tangent, to see them from afar
constexpr std::uint8_t horizon_color = 0x39; // those before it are above
constexpr double picture_middle = 160;
constexpr double corner_unit = 0x4000;
constexpr double sky_distance = 1e5; // of the sun, which has only a direction
constexpr int cloud_tiles = 4;       // to all sides
constexpr std::uint32_t cloud_texture = Assets::live_texture | 0xffff;

class Memory {
  public:
    Memory(std::span<const std::uint8_t> memory, std::uint32_t base)
        : data_(memory.subspan(base)) {}
    template <typename T> T get(std::uint32_t at) const {
        T value{};
        if (at <= data_.size() && data_.size() - at >= sizeof value)
            std::memcpy(&value, data_.data() + at, sizeof value);
        return value;
    }
    std::uint8_t u8(std::uint32_t at) const { return get<std::uint8_t>(at); }
    std::uint16_t u16(std::uint32_t at) const { return get<std::uint16_t>(at); }
    int s16(std::uint32_t at) const { return get<std::int16_t>(at); }
    std::uint32_t u32(std::uint32_t at) const { return get<std::uint32_t>(at); }
    int s32(std::uint32_t at) const { return get<std::int32_t>(at); }
    Vec3 vector(std::uint32_t at, double unit) const {
        return {s32(at) / unit, s32(at + 4) / unit, s32(at + 8) / unit};
    }

    std::span<const std::uint8_t> part(std::uint32_t at, std::size_t size) const {
        return at <= data_.size() && size <= data_.size() - at ? data_.subspan(at, size)
                                                               : std::span<const std::uint8_t>{};
    }

  private:
    std::span<const std::uint8_t> data_;
};
constexpr double matrix_unit = 0x4000, place_unit = 256;

bool is_among(std::span<const std::uint32_t> all, std::uint32_t one) {
    return std::ranges::find(all, one) != all.end();
}
} // namespace

struct Capture::Impl : Places {
    Machine &machine;
    std::shared_ptr<Assets> assets;
    const Tile sea = open_sea();
    bool watching = false;
    bool drawing_world = false;
    bool in_flare = false;
    bool in_hud = false;
    bool in_mfd = false;
    int world_top = 0, world_bottom = 0; // rows of the last picture with the world
    // What the displays in the cockpit show, by the texture that each of them is.
    struct Display {
        Overlay overlay;
        std::shared_ptr<const Overlay> snapshot;
        bool changed = true;
    };
    std::map<std::uint32_t, Display> displays;
    std::uint32_t display_rows = 0; // the pixels of the one that is drawn, and which it is
    Display *display = nullptr;
    std::shared_ptr<Scene> building, pending, complete;
    Overlay flares, hud;
    struct PixelDot {
        int x, y;
        std::array<std::uint8_t, 4> color;
    };
    std::vector<PixelDot> hud_dots;
    std::array<float, 2> text_shift{}; // what the original has rounded off its place
    mutable bool visible = false;
    std::uint64_t number = 0;
    std::vector<std::string> problems;
    bool head_turns = false;
    Palette palette{};
    Palette dac_palette{};

    // Something in the air that the simulator has just drawn.
    struct Mark {
        enum Kind { line, dot, sprite, sun, moon } kind;
        std::array<Vec3, 4> corners; // from the eye, with the axes of the world
        std::array<std::array<float, 2>, 4> texels{};
        double radius = 0; // in units
        std::uint8_t color = 0;
        std::uint16_t texture = 0;
    };
    std::vector<Mark> marks;
    bool starry = false;

    // The land around a tile, from the south-west corner of that. It is most of a
    // picture, and stays the same until the eye leaves the tile.
    struct Land {
        int x = 0, z = 0;
        double stretch = 0;
        std::shared_ptr<const TexturedList> list;
    } land;
    // Textures in the simulator's memory, and what became of them.
    struct Live {
        std::vector<std::uint8_t> pixels;
        Palette palette{};
        std::shared_ptr<const TextureImage> image;
    };
    std::map<std::uint32_t, Live> live;
    struct Clouds {
        std::vector<std::uint8_t> pixels, table;
        Palette raw{}, palette{};
        Rgb tint{};
        std::shared_ptr<const TextureImage> image;
    } cloudy;

    Impl(Machine &m, const std::filesystem::path &cd)
        : Places(jetfighter3), machine(m), assets(std::make_shared<Assets>(cd)) {}

    Memory view() const { return {machine.memory(), base}; }

    const Model *model_at(const Memory &memory, std::uint32_t pointer) const {
        const std::uint32_t base = pointer - memory.u32(models_at);
        for (const Model &model : assets->models.all())
            if (model.base && model.base == base)
                return &model;
        return nullptr;
    }

    static unsigned level_for(const Model &model, double distance, double zoom) {
        // The original's levels were made for 320 pixels.
        constexpr double finer = 5;
        unsigned level = 0;
        while (level + 1 < model.levels.size() &&
               model.levels[level].distance < distance * zoom / finer)
            ++level;
        return level;
    }

    // The simulator dazzles, or fades to black, by a mixture of all colors with
    // one. That comes last for a picture, so it is taken out of the palette here.
    void read_palette(const Memory &memory, Air &air) {
        for (unsigned i = 0; i < 256; ++i) {
            const auto c = machine.vga().dac(std::uint8_t(i));
            const bool wide = machine.vga().svga() && machine.vga().svga_state().dac_bits == 8;
            for (unsigned k = 0; k < 3; ++k)
                palette[i][k] = wide ? c[k] : std::uint8_t(c[k] << 2 | c[k] >> 4);
        }
        dac_palette = palette;
        Palette clear;
        for (std::uint32_t i = 0; i < 256; ++i)
            for (std::uint32_t k = 0; k < 3; ++k) {
                const unsigned c = memory.u8(clear_palette + 3 * i + k) & 63;
                clear[i][k] = std::uint8_t(c << 2 | c >> 4);
            }
        constexpr std::size_t first = 0x10, last = 0xd0;
        std::array<double, 3> kept{}, added{};
        for (std::size_t k = 0; k < 3; ++k) {
            double n = 0, x = 0, y = 0, xx = 0, xy = 0;
            for (std::size_t i = first; i < last; ++i) {
                const double from = clear[i][k], to = palette[i][k];
                n += 1, x += from, y += to, xx += from * from, xy += from * to;
            }
            const double spread = n * xx - x * x;
            if (spread <= 0)
                return;
            kept[k] = (n * xy - x * y) / spread;
            added[k] = (y - kept[k] * x) / n;
            if (kept[k] < 0.05 || kept[k] > 1.1)
                return;
        }
        // Some entries change by themselves.
        constexpr double same = 12;
        for (std::size_t i = 0; i < 256; ++i)
            for (std::size_t k = 0; k < 3; ++k) {
                const double c = std::clamp((palette[i][k] - added[k]) / kept[k], 0.0, 255.0);
                palette[i][k] = std::abs(c - clear[i][k]) * kept[k] < same ? clear[i][k]
                                                                           : std::uint8_t(c + 0.5);
            }
        for (std::size_t k = 0; k < 3; ++k) {
            air.kept[k] = float(kept[k]);
            air.added[k] = float(added[k] / 255);
        }
    }

    // From the units along the axes of the view to the world.
    Vec3 out_of_view(const Memory &memory, const Vec3 &seen) const {
        Vec3 place;
        const std::array<double, 3> along{seen.x, seen.y, seen.z};
        for (std::uint32_t i = 0; i < 3; ++i) {
            const Vec3 axis = memory.vector(view_matrix + 12 * i, matrix_unit);
            if (const double square = dot(axis, axis); square > 0)
                place = place + axis * (along[i] / square);
        }
        return place;
    }
    std::uint32_t call_of_routine(const Memory &memory) const {
        const std::uint32_t after = memory.u32(machine.wide_register(UC_X86_REG_ESP));
        // Full Burn has some calls through pointers, which are longer.
        const bool long_call = memory.u8(after - 5) != 0xe8 && memory.u16(after - 6) == 0x15ff;
        return after - (long_call ? 6 : 5);
    }
    std::uint8_t line_color_add(const Memory &memory) const {
        std::uint8_t sum = 0;
        for (const std::uint32_t at : line_color_adds)
            sum = std::uint8_t(sum + (at ? memory.u8(at) : 0));
        return sum;
    }
    // The address in JetFighter III of a table for the head-up display. Full Burn has the
    // same ones, and that of the velocity vector twice.
    std::uint32_t sprite_of(std::uint32_t table) const {
        if (base)
            return table;
        switch (table) {
        case 0x11a4aec:
        case 0x11a4cc4:
            return 0x88414;
        case 0x11a4b90:
        case 0x11a4d68:
            return 0x884b8;
        case 0x11a4e9c:
            return 0x887c4;
        }
        return table >= 0x11a4f24 && table <= 0x11a5600 ? table - 0x111c708 : 0;
    }
    void add_corners(Mark::Kind kind, std::uint32_t count, double unit) {
        const Memory memory = view();
        Mark mark{.kind = kind, .corners = {}};
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint32_t at = corners_at + corner_size * i;
            mark.corners[i] = out_of_view(memory, memory.vector(at, unit));
            mark.texels[i] = {float(memory.s32(at + 0x1c) / double(0x1000000)),
                              float(memory.s32(at + 0x20) / double(0x1000000))};
        }
        mark.color = memory.u8(color_in_use);
        mark.texture = memory.u16(texture_in_use);
        marks.push_back(mark);
    }
    void add_round(Mark::Kind kind, double pixels) {
        const Memory memory = view();
        const auto value = [&](int id) { return std::int32_t(machine.wide_register(id)); };
        const Vec3 seen{value(UC_X86_REG_EAX) / corner_unit, value(UC_X86_REG_EBX) / corner_unit,
                        value(UC_X86_REG_EDX) / corner_unit};
        Mark mark{.kind = kind, .corners = {}};
        mark.corners[0] = out_of_view(memory, seen);
        // The picture has the tangents of the view times a half of its width.
        const Vec3 right = memory.vector(view_matrix, matrix_unit),
                   ahead = memory.vector(view_matrix + 24, matrix_unit);
        if (length(right) > 0)
            mark.radius = pixels * length(mark.corners[0]) / picture_middle_of(machine.vga()) *
                          length(ahead) / length(right);
        mark.color = memory.u8(color_in_use);
        marks.push_back(mark);
    }

    static void quad(TexturedList &list, const TexturedList::Batch &batch,
                     const std::array<TexturedVertex, 4> &corners) {
        auto &out = list.triangles[batch];
        for (const std::size_t i : {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2}) // from both sides
            out.push_back(corners[i]);
    }
    static TexturedVertex vertex(const Vec3 &at, double u, double v, const Rgb &c,
                                 std::uint8_t alpha = 255) {
        return {float(-at.x), float(at.y), float(at.z), float(u), float(v),
                c[0],         c[1],        c[2],        alpha};
    }

    void in_the_air(const Palette &raw, TexturedList &list) const {
        constexpr double thin = 0.25 / picture_middle; // as wide as half a pixel of 320
        for (const Mark &mark : marks) {
            const Rgb color = raw[mark.color];
            const Vec3 &middle = mark.corners[0];
            switch (mark.kind) {
            case Mark::line: {
                const Vec3 &end = mark.corners[1];
                const Vec3 aside = cross(end - middle, middle);
                if (length(aside) <= 0)
                    break;
                const Vec3 side = normalize(aside) * thin;
                const Vec3 a = side * length(middle), b = side * length(end);
                quad(list, {},
                     {vertex(middle - a, 0, 0, color), vertex(middle + a, 0, 0, color),
                      vertex(end + b, 0, 0, color), vertex(end - b, 0, 0, color)});
                break;
            }
            case Mark::dot:
                list.points.push_back(vertex(middle, mark.radius, 0, color));
                break;
            case Mark::sprite: {
                const std::uint32_t number = Assets::thing_texture | mark.texture;
                const double size =
                    mark.texture < assets->things.size() ? assets->things[mark.texture].size : 0;
                if (size <= 0)
                    break;
                std::array<TexturedVertex, 4> corners{};
                for (std::size_t i = 0; i < 4; ++i)
                    corners[i] = vertex(mark.corners[i], mark.texels[i][0] * size,
                                        mark.texels[i][1] * size, {255, 255, 255});
                quad(list, {TexturedList::holes, number}, corners);
                break;
            }
            case Mark::sun: {
                if (length(middle) <= 0)
                    break;
                const Vec3 to = normalize(middle);
                const Vec3 aside = normalize(
                               cross(std::abs(to.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, to)),
                           above = cross(to, aside);
                const double radius = mark.radius / length(middle) * sky_distance;
                const auto rim = [&](int step) {
                    const double angle = step * std::numbers::pi / 24;
                    return vertex(to * sky_distance +
                                      (aside * std::cos(angle) + above * std::sin(angle)) * radius,
                                  0, 0, color);
                };
                for (int step = 0; step < 48; step += 2)
                    quad(list, {TexturedList::beyond, 0},
                         {vertex(to * sky_distance, 0, 0, color), rim(step), rim(step + 1),
                          rim(step + 2)});
                break;
            }
            case Mark::moon: {
                const std::uint32_t number = Assets::thing_texture | mark.texture;
                const double size =
                    mark.texture < assets->things.size() ? assets->things[mark.texture].size : 0;
                std::array<TexturedVertex, 4> corners{};
                for (std::size_t i = 0; i < 4; ++i)
                    corners[i] = vertex(mark.corners[i], mark.texels[i][0] * size,
                                        mark.texels[i][1] * size, {255, 255, 255});
                if (size > 0 && length(middle) > 0)
                    quad(list, {TexturedList::beyond, number}, corners);
                break;
            }
            }
        }
    }

    void sky_at_night(const Memory &memory, const Palette &raw, TexturedList &list) const {
        const std::uint32_t end = std::min(memory.u32(stars_end), stars + 16 * most_stars);
        constexpr double half = 0.35 / picture_middle * sky_distance;
        for (std::uint32_t at = stars; starry && at < end; at += 16) {
            const Vec3 direction = memory.vector(at, 1);
            if (direction.y < 0 || length(direction) <= 0)
                continue;
            const Vec3 to = normalize(direction);
            const Vec3 aside = normalize(cross(std::abs(to.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0},
                                               to)) *
                               half,
                       above = cross(to, aside), middle = to * sky_distance;
            const Rgb color = raw[memory.u8(at + 12)];
            quad(list, {TexturedList::beyond, 0},
                 {vertex(middle - aside, 0, 0, color), vertex(middle + above, 0, 0, color),
                  vertex(middle + aside, 0, 0, color), vertex(middle - above, 0, 0, color)});
        }
    }

    // A layer of clouds is one texture again and again.
    void clouds(const Memory &memory, const Palette &raw, const Vec3 &eye, Picture &picture) {
        const double size = memory.s32(cloud_size);
        const std::uint32_t directory = memory.u32(sky_textures_at);
        if (!memory.u8(clouds_shown) || memory.u8(clouds_hidden) || size <= 0 || !directory ||
            memory.s32(visibility) >= memory.s32(most_visibility))
            return;
        Texture texture = texture_in_memory(memory, directory, 2);
        if (!texture.size)
            return;
        const auto table = memory.part(cloud_table, 0x10000);
        if (!cloudy.image || cloudy.pixels != texture.pixels || cloudy.raw != raw ||
            cloudy.palette != palette || !std::ranges::equal(cloudy.table, table)) {
            const auto [amounts, color] = mixture<256>(memory, raw, cloud_table);
            auto image = std::make_shared<TextureImage>();
            image->size = texture.size;
            for (const std::uint8_t pixel : texture.pixels)
                for (const int v : {255, 255, 255, int(amounts[pixel] * 255)})
                    image->pixels.push_back(std::uint8_t(v));
            cloudy = {std::move(texture.pixels),
                      {table.begin(), table.end()},
                      raw,
                      palette,
                      {std::uint8_t(color[0]), std::uint8_t(color[1]), std::uint8_t(color[2])},
                      std::move(image)};
        }
        picture.live[cloud_texture] = cloudy.image;
        const Rgb tint = cloudy.tint;
        const double x = -std::fmod(eye.x, size), z = -std::fmod(eye.z, size),
                     y = memory.s32(cloud_height) / place_unit - eye.y, texels = texture.size;
        for (int row = -cloud_tiles; row <= cloud_tiles; ++row)
            for (int column = -cloud_tiles; column <= cloud_tiles; ++column) {
                const double x0 = x + column * size, z0 = z + row * size;
                quad(picture.list, {TexturedList::cloud, cloud_texture},
                     {vertex({x0, y, z0}, 0, 0, tint), vertex({x0 + size, y, z0}, texels, 0, tint),
                      vertex({x0 + size, y, z0 + size}, texels, texels, tint),
                      vertex({x0, y, z0 + size}, 0, texels, tint)});
            }
    }

    // The original's tables of what each color becomes behind some air are close
    // to a mixture with one color, which works for any color. The amounts of it in
    // evenly spaced columns, and the color from 0 to 255.
    template <unsigned steps>
    std::pair<std::array<double, steps>, std::array<double, 3>>
    mixture(const Memory &memory, const Palette &raw, std::uint32_t table) const {
        std::pair<std::array<double, steps>, std::array<double, 3>> result{};
        constexpr unsigned first = 0x40, last = 0xd0;
        const auto hazy = [&](unsigned color, unsigned column) {
            return raw[memory.u8(table + color * 256 + column)];
        };
        std::array<double, 3> middle{};
        for (unsigned c = first; c < last; ++c)
            for (std::size_t k = 0; k < 3; ++k)
                middle[k] += palette[c][k] / double(last - first);
        for (unsigned step = 0; step < steps; ++step) {
            const unsigned column = step * 255 / (steps - 1);
            double with = 0, all = 0;
            std::array<double, 3> mean{};
            for (unsigned c = first; c < last; ++c)
                for (std::size_t k = 0; k < 3; ++k)
                    mean[k] += hazy(c, column)[k] / double(last - first);
            for (unsigned c = first; c < last; ++c)
                for (std::size_t k = 0; k < 3; ++k) {
                    const double from = palette[c][k] - middle[k];
                    with += from * (hazy(c, column)[k] - mean[k]);
                    all += from * from;
                }
            result.first[step] = 1 - std::clamp(all > 0 ? with / all : 1.0, 0.0, 1.0);
            result.second = mean; // of the last one in the end
        }
        return result;
    }

    Air air(const Memory &memory, const Palette &raw, const Air &dazzled) const {
        Air a = dazzled;
        const auto [amounts, horizon] = mixture<Air::steps>(memory, raw, haze_table);
        std::ranges::transform(amounts, a.amount.begin(), [](double v) { return float(v); });
        for (std::size_t k = 0; k < 3; ++k)
            a.haze[k] = float(horizon[k] / 255);
        // Columns count from a distance that depends on the height of the eye.
        const double scale = std::max(memory.s32(haze_scale), 1) / 65536.0;
        const double base = memory.s32(haze_base) * scale / 255 * (Air::steps - 1);
        // The original takes twice the longer side and once the shorter one for it.
        constexpr double rough = 2.1;
        a.distance = 255 / scale / rough;
        std::array<float, Air::steps> moved{};
        for (int step = 0; step < Air::steps; ++step) {
            const double at = std::clamp(step + base, 0.0, double(Air::steps - 1));
            const int low = std::min(int(at), Air::steps - 2);
            moved[std::size_t(step)] =
                float(a.amount[std::size_t(low)] +
                      (a.amount[std::size_t(low + 1)] - a.amount[std::size_t(low)]) * (at - low));
        }
        // The last tiles vanish.
        for (int step = 0; step < Air::steps; ++step) {
            const double far =
                step * a.distance / (Air::steps - 1) / (Tile::size * (coarse_tiles - 0.5) * 0.8);
            const double gone = std::clamp((far - 0.7) / 0.3, 0.0, 1.0);
            moved[std::size_t(step)] = float(std::max(double(moved[std::size_t(step)]), gone));
        }
        a.amount = moved;
        a.ground = a.haze;
        for (std::size_t i = 0; i < a.sky.size(); ++i)
            for (std::size_t k = 0; k < 3; ++k)
                a.sky[i][k] = raw[horizon_color - i][k] / 255.0f;
        a.visible_sky = true;
        return a;
    }

    Pose pose_of(const Memory &memory, std::uint32_t object, std::uint32_t positions) const {
        Pose pose;
        pose.choice = [this, &memory, object](unsigned i) {
            return i < 32 ? unsigned(memory.u8(object + choices_of + i)) : 0u;
        };
        pose.inside = memory.u32(own_object) == object && !memory.u8(outside_view);
        pose.nose = memory.u8(nose_shown) != 0;
        pose.position = [this, &memory, positions](unsigned i) {
            const std::uint32_t offset = i < 256 ? memory.u32(position_offsets + 4 * i) : 0;
            return offset < object_size ? memory.s16(positions + offset) : 0;
        };
        return pose;
    }

    // Where the original has the eye in a model it draws from inside.
    Vec3 eye_in(const Memory &memory, unsigned type) const {
        constexpr double unit = 128;
        if (eyes_of_types) {
            for (const auto &[table, wanted] :
                 {std::pair{eyes_of_types, type}, std::pair{eyes_of_classes, type >> 8}})
                for (std::uint32_t at = table; memory.s32(at) != -1; at += 16)
                    if (memory.u32(at) == wanted)
                        return {0, memory.s32(at + 8) / unit, memory.s32(at + 12) / unit};
            return {};
        }
        switch (type) {
        case 0x200: // F-14
            return {0, 0xe8 / unit, 0x800 / unit};
        case 0x203: // F-22
            return {0, 0x200 / unit, 0x89a / unit};
        }
        switch (type >> 8) {
        case 5: // on the ejection seat
            return {0, 0x100 / unit, -0x30 / unit};
        case 0xa: // on the parachute
            return {0, 0xd8 / unit, 0x38 / unit};
        }
        return {0, 0x1a4 / unit, 0x710 / unit};
    }

    // The head leans to where it looks. A headset does that by itself.
    Vec3 lean(const Memory &memory, unsigned type) const {
        if (head_turns)
            return {};
        constexpr int circle = full_circle;
        const auto turned = [&](int angle) { // from straight ahead, up to a quarter
            angle = ((angle + circle / 2) % circle + circle) % circle - circle / 2;
            return std::clamp(angle, -circle / 4, circle / 4) * 2 * std::numbers::pi / circle;
        };
        const double yaw = turned(memory.s16(look_angles) + memory.s16(shaken));
        const int pitch = memory.u16(look_angles + 2);
        double aside = -std::sin(yaw) * (type >> 8 == 0xa ? 8 : 16) * 4;
        if (pitch >= circle / 2)
            aside *= std::cos(turned(pitch + memory.s16(shaken + 2) + memory.s16(shaken + 4)));
        return Vec3{aside + memory.s16(shaken - 4), double(memory.s16(shaken - 2)),
                    std::cos(yaw) * 12 * 4} *
               (1.0 / 128);
    }

    struct Ground {
        bool found = false;
        Vec3 place, normal;
    };
    // Where light through a place, seen from the eye, meets the ground.
    Ground below(const Vec3 &world, double cosine, const Vec3 &from, const Vec3 &light) const {
        Ground result;
        if (light.y > -0.05)
            return result;
        // Not much higher than the lowest ground there can be under the place.
        const Vec3 lowest = from + light * ((world.y + from.y) / -light.y);
        double nearest = 1e30;
        const auto tile_of = [](double units) { return int(std::floor(units / Tile::size)); };
        std::array<int, 2> seen_x{}, seen_z{};
        int seen = 0;
        for (const Vec3 &end : {from, lowest}) {
            const int x = tile_of(world.x + end.x / cosine), z = tile_of(world.z + end.z);
            if (seen && seen_x[0] == x && seen_z[0] == z)
                continue;
            seen_x[std::size_t(seen)] = x;
            seen_z[std::size_t(seen++)] = z;
            const auto tile = assets->tile(x, z, true);
            const Vec3 corner{(x * Tile::size - world.x) * cosine, -world.y,
                              z * Tile::size - world.z};
            for (const Triangle &t : (tile ? *tile : sea).triangles) {
                const auto place = [&](std::size_t i) {
                    return corner + Vec3{t.corners[i].x * cosine, t.corners[i].y, t.corners[i].z};
                };
                const Vec3 a = place(0), ab = place(1) - a, ac = place(2) - a;
                const Vec3 p = cross(light, ac);
                const double scale = dot(ab, p);
                if (std::abs(scale) < 1e-9)
                    continue;
                const Vec3 s = from - a, q = cross(s, ab);
                const double u = dot(s, p) / scale, v = dot(light, q) / scale,
                             way = dot(ac, q) / scale;
                if (u < 0 || v < 0 || u + v > 1 || way < 0 || way >= nearest)
                    continue;
                nearest = way;
                result.found = true;
                result.place = from + light * way;
                result.normal = normalize(cross(ab, ac));
                if (result.normal.y < 0)
                    result.normal = result.normal * -1;
            }
        }
        return result;
    }

    void moving(const Memory &memory, const Painter &painter, const Vec3 &eye, const Vec3 &world,
                double cosine, double zoom, Scene &scene, std::vector<Picture::Piece> &pieces) {
        const std::uint32_t own = memory.u32(own_object);
        for (std::uint32_t i = 0; i < object_count; ++i) {
            const std::uint32_t at = objects + i * object_size;
            if (!(memory.u8(at) & 0x40))
                continue;
            const Model *model = model_at(memory, memory.u32(at + model_of));
            if (!model)
                continue;
            Placement where;
            where.position = memory.vector(at + 0x10, place_unit) - eye;
            where.position.x *= cosine;
            where.right = memory.vector(at + axes_of, matrix_unit);
            where.up = memory.vector(at + axes_of + 12, matrix_unit);
            where.forward = memory.vector(at + axes_of + 24, matrix_unit);
            const double distance = length(where.position);
            if (distance > object_range)
                continue;
            const bool from_seat = at == own && !memory.u8(outside_view),
                       inside = from_seat && memory.u8(at + 7) & 2;
            if (from_seat)
                scene.in_seat = true;
            if (from_seat && !inside) // without the cockpit
                continue;
            if (inside) {
                const unsigned type = memory.u16(at + type_of);
                where.position = where.turned(eye_in(memory, type) + lean(memory, type)) * -1;
            }
            const auto whole_list = std::make_shared<TexturedList>();
            TexturedList &list = *whole_list;
            pieces.push_back({whole_list, i + 1, where, inside});
            Painter lit = painter;
            // Of the engines, from where the afterburner starts.
            lit.flame = std::clamp((memory.u8(at + engine_of) - 0x50) / double(0x28), 0.0, 1.0);
            const Pose pose = pose_of(memory, at, at + positions_of);
            const Mesh mesh = assets->models.decode(
                *model, inside ? 0 : level_for(*model, distance, zoom), pose, &problems);
            lit.mesh(mesh, where, inside ? Assets::live_texture : Assets::thing_texture, list);
            // The original's pilot cannot look at the floor, where there is none.
            if (inside && head_turns) {
                Pose whole = pose;
                whole.inside = false;
                Painter::lining(assets->models.decode(*model, 0, whole, &problems), where,
                                palette[lining_color], list);
            }
            if (!from_seat && distance * zoom < 4000)
                if (const auto [found, ground, normal] =
                        below(world, cosine, where.position, painter.sunlight);
                    found) {
                    // It moves over the ground, but does not turn.
                    const auto shadow = std::make_shared<TexturedList>();
                    painter.shadow(mesh, where, ground, normal, *shadow);
                    pieces.push_back({shadow, object_count + i + 1, {.position = ground}, false});
                }
            if (distance * zoom < 4000)
                attached(memory, lit, i, where, inside, zoom, list);
        }
    }

    Texture texture_in_memory(const Memory &memory, std::uint32_t directory,
                              std::uint32_t index) const {
        Texture texture;
        const std::uint32_t at = directory + memory.u32(directory + 8 * (index - 1));
        const int size = memory.u16(at + 12) + 1;
        if (size > 1024 || size & (size - 1))
            return texture;
        texture.size = size;
        texture.pixels.resize(std::size_t(size) * std::size_t(size));
        for (int row = 0; row < size; ++row)
            std::ranges::copy(
                memory.part(memory.u32(at + 16 + 4 * std::uint32_t(row)), std::size_t(size)),
                texture.pixels.begin() + std::ptrdiff_t(row) * size);
        return texture;
    }

    // The textures of the cockpit as they are in memory, see Picture::live.
    void live_textures(const Memory &memory, const Palette &raw, Picture &picture) {
        const std::uint32_t directory = memory.u32(textures_at);
        for (const Picture::Piece &piece : picture.pieces)
            for (const auto &[batch, vertices] : piece.list->triangles) {
                const std::uint32_t number = batch.texture, index = number & 0xffff;
                if (!(number & Assets::live_texture) || vertices.empty() || !directory || !index ||
                    index >= assets->things.size() || picture.live.contains(number))
                    continue;
                Texture texture = texture_in_memory(memory, directory, index);
                if (texture.size != assets->things[index].size)
                    texture = assets->things[index];
                Live &known = live[number];
                if (!known.image || known.pixels != texture.pixels || known.palette != raw) {
                    known.image =
                        std::make_shared<TextureImage>(Assets::image(texture, number, raw));
                    known.pixels = std::move(texture.pixels);
                    known.palette = raw;
                }
                picture.live[number] = known.image;
            }
    }

    // Canopy, seat, pilot and weapons.
    void attached(const Memory &memory, const Painter &painter, std::uint32_t slot,
                  const Placement &of, bool inside, double zoom, TexturedList &list) {
        const std::uint32_t at = objects + slot * object_size;
        const std::uint16_t type = memory.u16(at + type_of);
        std::uint32_t entry = 0;
        for (std::uint32_t i = attached_parts; memory.u32(i) != 0xffffffff && !entry; i += 8)
            if (memory.u32(i) == type)
                entry = memory.u32(i + 4);
        if (!entry)
            return;
        for (std::uint32_t i = 0; i < 32 && memory.s32(entry) != -1; ++i, entry += 24) {
            // JetFighter III goes by the order, Full Burn has a number for each.
            const std::uint32_t number = base ? i : memory.u32(entry) & 31;
            if (!memory.u8(parts_shown + slot * 32 + number))
                continue;
            const std::uint32_t part = memory.u32(entry + 4), pointer = memory.u32(entry + 8);
            const bool crew = part == 0x50b || part == 0xa00;
            if (!pointer || (crew && !(memory.u8(at) & 1)))
                continue;
            const Model *model = model_at(memory, memory.u32(pointer));
            if (!model)
                continue;
            Placement where = of;
            where.position = of.out(memory.vector(entry + 12, place_unit));
            Pose pose = pose_of(memory, carrier_object,
                                part == 0xa00 ? pilots + slot * pilot_size + 4 +
                                                    (!base && number == 5 ? 0x170 : 0)
                                              : carrier_object + positions_of);
            pose.inside = inside;
            Mesh mesh = assets->models.decode(
                *model, inside ? 0 : level_for(*model, length(where.position), zoom), pose,
                &problems);
            // What a pilot wears on the head is not to be seen from there.
            if (crew && inside && head_turns)
                std::erase_if(mesh.triangles, [&](const Triangle &t) {
                    return std::ranges::any_of(t.corners, [&](const Corner &c) {
                        return length(where.out({c.x, c.y, c.z})) < head_size;
                    });
                });
            painter.mesh(mesh, where, Assets::thing_texture, list);
        }
    }

    void standing(const Memory &memory, const Painter &painter, const Vec3 &eye, double cosine,
                  double zoom, TexturedList &list) {
        const Pose pose = shared_pose(memory);
        for (std::uint32_t i = 0; i < 1024; ++i) {
            const std::uint32_t at = memory.u32(static_objects + 4 * i);
            if (!at)
                break;
            const std::uint16_t type = memory.u16(at + 0x80);
            if (type > 0xbc)
                continue;
            const Model *model =
                model_at(memory, memory.u32(models_of_types + type * 16u +
                                            (memory.u8(at + variant_of_static) & 3) * 4u));
            if (!model)
                continue;
            Vec3 position = memory.vector(at + place_of_static, place_unit) - eye;
            position.x *= cosine;
            const double distance = length(position);
            if (distance < object_range)
                painter.mesh(assets->models.decode(*model, level_for(*model, distance, zoom), pose,
                                                   &problems),
                             upright(position, memory.u16(at + 0x13c)), Assets::thing_texture,
                             list);
        }
    }

    Pose shared_pose(const Memory &memory) const {
        Pose pose;
        pose.choice = [this, &memory](unsigned i) {
            return i < 256 ? memory.u32(shared_state + 4 * i) : 0;
        };
        pose.position = [this, &memory](unsigned i) {
            return i < 256 ? memory.s16(shared_state + 4 * i) : 0;
        };
        return pose;
    }

    void ground(const Memory &memory, const Painter &painter, const Vec3 &eye, double cosine,
                double zoom, Picture &picture) {
        const auto tile_of = [](double units) { return int(std::floor(units / Tile::size)); };
        const int middle_x = tile_of(eye.x), middle_z = tile_of(eye.z);
        TexturedList &list = picture.list;
        const bool known =
            land.list && land.x == middle_x && land.z == middle_z && land.stretch == cosine;
        const auto painted = known ? nullptr : std::make_shared<TexturedList>();
        const Pose pose = shared_pose(memory);
        for (int z = middle_z - coarse_tiles; z <= middle_z + coarse_tiles; ++z)
            for (int x = middle_x - coarse_tiles; x <= middle_x + coarse_tiles; ++x) {
                const bool fine =
                    std::max(std::abs(x - middle_x), std::abs(z - middle_z)) <= fine_tiles;
                const auto tile = assets->tile(x, z, fine);
                const Vec3 corner{(x * Tile::size - eye.x) * cosine, -eye.y,
                                  z * Tile::size - eye.z};
                if (painted)
                    painter.land(
                        tile ? *tile : sea,
                        {(x - middle_x) * Tile::size * cosine, 0, (z - middle_z) * Tile::size},
                        cosine, *painted);
                if (!tile || !fine)
                    continue;
                for (const Tile::Object &o : tile->objects) {
                    const Vec3 at = corner + Vec3{o.x * cosine, o.y, o.z};
                    const double distance = length(at);
                    if (!o.general || distance > object_range)
                        continue;
                    if (o.box)
                        painter.mesh(build_box(*o.box), upright(at, o.heading),
                                     Assets::thing_texture, list);
                    else if (const Model *model = assets->object(o.type, o.variant))
                        painter.mesh(assets->models.decode(*model,
                                                           level_for(*model, distance, zoom), pose,
                                                           &problems),
                                     upright(at, o.heading), Assets::thing_texture, list);
                }
            }
        if (painted)
            land = {middle_x, middle_z, cosine, painted};
        picture.pieces.push_back({land.list,
                                  0,
                                  {.position = {(middle_x * Tile::size - eye.x) * cosine, -eye.y,
                                                middle_z * Tile::size - eye.z}},
                                  false});
    }

    void airports(const Memory &memory, const Painter &painter, const Vec3 &eye, double cosine,
                  const Vec3 &ahead, TexturedList &list) const {
        for (std::uint32_t i = 0; i < 4; ++i) {
            const std::uint32_t slot = slots + slot_size * i, flags = memory.u16(slot + 0x1c);
            if (!(flags & 1))
                continue;
            const std::uint32_t file = memory.u32(flags & 0x20 ? memory.u32(common_airport) : slot);
            const Vec3 corner{memory.s16(slot + 0x18) * Tile::size, 0,
                              memory.s16(slot + 0x1a) * Tile::size};
            const std::uint32_t runways = file + memory.u32(file + 4);
            for (std::uint32_t r = 0; file && r < 256; ++r) {
                const int offset = memory.s32(runways + 4 * r);
                if (offset < 0)
                    break;
                runway(memory, painter, runways + std::uint32_t(offset), corner - eye, cosine,
                       ahead, list);
            }
        }
    }
    void runway(const Memory &memory, const Painter &painter, std::uint32_t at, const Vec3 &corner,
                double cosine, const Vec3 &ahead, TexturedList &list) const {
        const Vec3 from{memory.s32(at + 0x14) / place_unit, 0, memory.s32(at + 0x18) / place_unit},
            to{memory.s32(at + 0x1c) / place_unit, 0, memory.s32(at + 0x20) / place_unit};
        const Vec3 middle = (from + to) * 0.5;
        // It has its true shape, not that of a map.
        const double widened = memory.s32(unstretch) / 65536.0;
        const auto place = [&](std::uint32_t where) {
            Vec3 v = memory.vector(where, place_unit);
            v.x = (v.x - middle.x) * widened + middle.x;
            v = v + corner;
            v.x *= cosine;
            return v;
        };
        const Vec3 center{(middle.x + corner.x) * cosine, corner.y, middle.z + corner.z};
        if (length(center) > object_range)
            return;

        const std::uint32_t first = pieces[std::min<int>(memory.u8(at + 0x39), 3)];
        for (std::uint32_t i = 0; i < 64; ++i) {
            const std::uint32_t piece = first + piece_size * i;
            if (memory.s32(piece) == -1)
                break;
            const std::uint32_t offset = memory.u32(piece + 0x18), kind = memory.u32(piece + 0x1c),
                                corners = at + offset;
            // The surfaces before both ends are not everywhere.
            if ((memory.u16(corners) & 1) || (offset == 0x60 && !memory.u16(at + 0x44)) ||
                (offset == 0x4d8 && !memory.u16(at + 0x54)))
                continue;
            std::uint32_t material = materials + material_size * kind;
            if (memory.s32(material) < 0) // a digit or letter
                material = characters + material_size * memory.u16(corners + 2);
            const std::uint32_t texture = memory.u32(material);
            if (texture == 0 || texture >= assets->things.size())
                continue;
            const double size = assets->things[texture].size;
            const auto texel = [&](std::uint32_t where) {
                return memory.s32(where) / double(0x1000000) * size;
            };
            const double u0 = texel(material + 4), v0 = texel(material + 8),
                         u1 = texel(material + 12),
                         v1 = texel(kind == 2 ? at + 0x3c : material + 16);
            // All lies in one plane. Nearer to the eye it looks the same and wins.
            const double nearer = 1 - 0.0005 * (kind <= 2 ? 1 : kind == 3 ? 2 : 3);
            const auto point = [&](std::uint32_t number, double u, double v) {
                return vertex(place(corners + 4 + 12 * number) * nearer, u, v, {255, 255, 255});
            };
            quad(list, {TexturedList::decal, Assets::thing_texture | texture},
                 {point(0, u0, v0), point(1, u1, v0), point(2, u1, v1), point(3, u0, v1)});
        }

        const bool backwards = dot(ahead, to - from) < 0;
        for (std::uint32_t i = 0; i < 256; ++i) {
            const std::uint32_t row = at + lamps + lamp_size * i;
            const int least = memory.s32(row), count = memory.s32(row + 0x1c);
            if (least == -1)
                break;
            if (count <= 0 || count > 1024)
                continue;
            const Vec3 begin = place(row + 4), end = place(row + 16);
            const Vec3 half = (begin + end) * 0.5;
            const double distance = std::hypot(half.x, half.z);
            const int far = distance < 3072 ? 0 : distance < 4096 ? 1 : distance < 10240 ? 2 : 3;
            const unsigned flags = memory.u16(row + 0x2c);
            if (least < far)
                continue;
            const bool other = (flags & 2) && (backwards != bool(flags & 1));
            std::uint32_t color = memory.u8(lamp_colors + memory.u8(row + (other ? 0x28 : 0x24)));
            if (flags & 8) { // red for those who come in too low
                const double steep =
                    std::abs(begin.y) * 256 / std::max(std::hypot(begin.x, begin.z), 1.0);
                color = steep < 256 && memory.s16(angles + 2 * std::uint32_t(steep)) < 0x140 ? 0xd3
                                                                                             : 0xd6;
            }
            const int steps = std::max(count >> std::min({far, count >> 3, 3}), 1);
            for (int n = 0; n <= steps; ++n) {
                std::uint32_t shown = color;
                if ((flags & 4) && n == memory.s32(row + 0x20)) // the one that runs
                    shown = memory.u8(running_colors + (other ? 6 : 0xd6));
                const Vec3 lamp = begin + (end - begin) * (double(n) / steps);
                // As in the original, they are to be seen from afar.
                list.points.push_back(vertex(lamp, std::max(0.3, length(lamp) * lamp_width), 0,
                                             painter.palette[shown & 0xff]));
            }
        }
    }

    void build() {
        const Memory memory = view();
        auto scene = std::make_shared<Scene>();
        scene->valid = true;
        scene->number = ++number;
        const Vec3 right = memory.vector(view_matrix, matrix_unit),
                   up = memory.vector(view_matrix + 12, matrix_unit),
                   forward = memory.vector(view_matrix + 24, matrix_unit);
        const double ahead = length(forward);
        if (length(right) <= 0 || length(up) <= 0 || ahead <= 0)
            return;
        // The world is mirrored to be right-handed.
        const auto axis = [](const Vec3 &v) { return normalize({-v.x, v.y, v.z}); };
        scene->right_to_left = axis(right) * -1;
        scene->up = axis(up);
        scene->forward = axis(forward);
        const Vga &vga = machine.vga();
        // Of the lines of the mode, it may use only the first ones.
        const int height = vga.height(),
                  used = memory.s32(view_left + 8) + memory.s32(view_left + 12) + 1,
                  lines = used > height / 2 && used < height ? used : height;
        scene->rows = 200 * lines / height;
        scene->tan_side = ahead / length(right) * (vga.width() / 2.0) / picture_middle_of(vga);
        scene->tan_up = ahead / length(up) * (lines / 2.0) / picture_middle_of(vga);

        auto picture = std::make_shared<Picture>();
        Air dazzled;
        read_palette(memory, dazzled);
        // Instruments have some of the colors for themselves. The first column of
        // the haze has the world without those.
        const Palette raw = palette;
        for (unsigned i = 0; i < 256; ++i)
            palette[i] = raw[memory.u8(haze_table + 256 * i)];
        picture->palette = palette;
        picture->assets = assets;
        picture->air = air(memory, raw, dazzled);
        Painter painter(palette);
        if (const Vec3 light = memory.vector(sunlight, matrix_unit); length(light) > 0.5)
            painter.sunlight = normalize(light);
        // Two notations of the same place: from the corner of all cells around, and in
        // the world.
        const Vec3 eye = memory.vector(eye_place, place_unit);
        const Vec3 world{memory.s32(eye_units) + eye.x - std::floor(eye.x), eye.y,
                         memory.s32(eye_units + 4) + eye.z - std::floor(eye.z)};
        const double cosine = memory.s32(stretch) / 65536.0;
        // Beyond the 75 degrees of the original's usual view.
        const double zoom = scene->tan_side / 0.72;
        picture->eye = world;
        picture->stretch = cosine;
        picture->outside = memory.u8(outside_view) != 0;
        ground(memory, painter, world, cosine, zoom, *picture);
        airports(memory, painter, world, cosine, forward, picture->list);
        standing(memory, painter, eye, cosine, zoom, picture->list);
        moving(memory, painter, eye, world, cosine, zoom, *scene, picture->pieces);
        sky_at_night(memory, raw, picture->list);
        in_the_air(raw, picture->list);
        live_textures(memory, raw, *picture);
        for (auto &[texture, shown] : displays)
            if (picture->live.contains(texture)) {
                if (shown.changed || !shown.snapshot)
                    shown.snapshot = std::make_shared<Overlay>(shown.overlay);
                shown.changed = false;
                picture->live_overlays[texture] = shown.snapshot;
            }
        clouds(memory, raw, eye, *picture);
        scene->height = eye.y;
        picture->time = double(machine.precise_us()) / 1e6;
        scene->third = std::move(picture);
        building = std::move(scene);
    }
    static double picture_middle_of(const Vga &vga) { return picture_middle * vga.width() / 320.0; }

    std::array<std::uint8_t, 4> dac_rgba(std::uint8_t index, std::uint8_t alpha = 255) const {
        const auto c = machine.vga().dac(index);
        const bool wide = machine.vga().svga() && machine.vga().svga_state().dac_bits == 8;
        return {wide ? c[0] : std::uint8_t(c[0] << 2 | c[0] >> 4),
                wide ? c[1] : std::uint8_t(c[1] << 2 | c[1] >> 4),
                wide ? c[2] : std::uint8_t(c[2] << 2 | c[2] >> 4), alpha};
    }

    bool hud_active(const Memory &memory) const {
        return in_hud && !drawing_world && !memory.u8(offscreen_flag) && !memory.u8(defer_flag);
    }

    bool mfd_active(const Memory &memory) const {
        return in_mfd && !drawing_world && !memory.u8(offscreen_flag) && !memory.u8(defer_flag);
    }

    // The display that is drawn. The table of rows has its texture in place of the screen.
    Overlay *display_overlay(const Memory &memory) {
        if (!mfd_active(memory))
            return nullptr;
        const std::uint32_t pixels = memory.u32(rows);
        if (!display || display_rows != pixels) {
            display = nullptr;
            const std::uint32_t directory = memory.u32(textures_at);
            for (std::uint32_t i = 1; directory && i < assets->things.size() && !display; ++i) {
                const std::uint32_t at = directory + memory.u32(directory + 8 * (i - 1));
                const int size = memory.u16(at + 12) + 1;
                if (size < 128 || size > 1024 || memory.u32(at + 16) != pixels)
                    continue;
                display = &displays[Assets::live_texture | i];
                display->overlay.width = display->overlay.height = size;
            }
            display_rows = pixels;
        }
        if (!display)
            return nullptr;
        display->changed = true;
        return &display->overlay;
    }

    Overlay *target_overlay(const Memory &memory) {
        if (Overlay *const overlay = display_overlay(memory))
            return overlay;
        if (hud_active(memory))
            return &hud;
        return nullptr;
    }

    static void erase_rect(Overlay &ov, float x0, float y0, float x1, float y1) {
        std::erase_if(ov.rects, [&](const Overlay::Rect &r) {
            const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
            return cx >= x0 && cx < x1 && cy >= y0 && cy < y1;
        });
        std::erase_if(ov.lines, [&](const Overlay::Line &l) {
            const float cx = (l.x0 + l.x1) * 0.5f, cy = (l.y0 + l.y1) * 0.5f;
            return cx >= x0 && cx < x1 && cy >= y0 && cy < y1;
        });
    }

    void add_flare() {
        const Memory memory = view();
        const unsigned count = memory.u8(flare_count);
        if (count < 3 || count > 16)
            return;
        Overlay::Polygon poly;
        poly.corners.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            const float x = float(memory.u16(flare_corners + 4 * i));
            const float y = float(memory.u16(flare_corners + 4 * i + 2));
            poly.corners.push_back({x, y});
        }
        const unsigned amount = memory.u8(flare_amount);
        // Approximate the haze-table blend of column `amount` over the frame's DAC palette.
        const auto blend = mixture<Air::steps>(memory, dac_palette, haze_table);
        const double step = amount * double(Air::steps - 1) / 255.0;
        const std::size_t low = std::min(std::size_t(step), std::size_t(Air::steps - 2));
        const double alpha = std::clamp(
            blend.first[low] + (blend.first[low + 1] - blend.first[low]) * (step - low), 0.0, 1.0);
        poly.color = {std::uint8_t(std::clamp(blend.second[0], 0.0, 255.0)),
                      std::uint8_t(std::clamp(blend.second[1], 0.0, 255.0)),
                      std::uint8_t(std::clamp(blend.second[2], 0.0, 255.0)),
                      std::uint8_t(alpha * 255.0)};
        flares.width = machine.vga().width();
        flares.height = machine.vga().height();
        flares.polygons.push_back(std::move(poly));
    }

    // Converts raw single-pixel HUD plots (velocity vector circle, waterline
    // bars, vertical/horizontal ticks, gun pipper) into clean connected vector
    // strokes of uniform HUD line weight rather than fat 320x200 pixel blocks.
    static void coalesce_dots(const std::vector<PixelDot> &dots, Overlay &out) {
        if (dots.empty())
            return;
        // Deduplicate exact (x, y, color) dots.
        std::vector<PixelDot> pts;
        pts.reserve(dots.size());
        for (const PixelDot &d : dots) {
            const bool dup = std::ranges::any_of(pts, [&](const PixelDot &p) {
                return p.x == d.x && p.y == d.y && p.color == d.color;
            });
            if (!dup)
                pts.push_back(d);
        }
        const std::size_t n = pts.size();
        std::vector<bool> connected(n, false);
        const auto find_at = [&](int x, int y, const std::array<std::uint8_t, 4> &c) -> int {
            for (std::size_t i = 0; i < n; ++i)
                if (pts[i].x == x && pts[i].y == y && pts[i].color == c)
                    return int(i);
            return -1;
        };
        // 1. Connect cardinal (horizontal/vertical) neighbors into strokes.
        for (std::size_t i = 0; i < n; ++i) {
            const auto &p = pts[i];
            for (const auto [dx, dy] : std::array<std::pair<int, int>, 2>{{{1, 0}, {0, 1}}}) {
                const int j = find_at(p.x + dx, p.y + dy, p.color);
                if (j >= 0) {
                    connected[i] = connected[std::size_t(j)] = true;
                    out.lines.push_back({float(p.x) + 0.5f, float(p.y) + 0.5f,
                                         float(pts[std::size_t(j)].x) + 0.5f,
                                         float(pts[std::size_t(j)].y) + 0.5f, p.color, 1.0f});
                }
            }
        }
        // 2. Connect 45-degree diagonal neighbors only where no cardinal corner
        //    already bridges them (turns pixel circles into smooth closed rings).
        for (std::size_t i = 0; i < n; ++i) {
            const auto &p = pts[i];
            for (const int dx : {-1, 1}) {
                const int j = find_at(p.x + dx, p.y + 1, p.color);
                if (j >= 0 && find_at(p.x + dx, p.y, p.color) < 0 &&
                    find_at(p.x, p.y + 1, p.color) < 0) {
                    connected[i] = connected[std::size_t(j)] = true;
                    out.lines.push_back({float(p.x) + 0.5f, float(p.y) + 0.5f,
                                         float(pts[std::size_t(j)].x) + 0.5f,
                                         float(pts[std::size_t(j)].y) + 0.5f, p.color, 1.0f});
                }
            }
        }
        // 3. Emit isolated dots (e.g. tape ticks) as crisp uniform dots.
        for (std::size_t i = 0; i < n; ++i)
            if (!connected[i])
                out.lines.push_back({float(pts[i].x) + 0.5f, float(pts[i].y) + 0.5f,
                                     float(pts[i].x) + 0.5f, float(pts[i].y) + 0.5f, pts[i].color,
                                     1.0f});
    }

    void add_overlay_text() {
        const Memory memory = view();
        Overlay *out = target_overlay(memory);
        if (!out)
            return;
        const bool is_mfd = out != &hud;
        const int count = memory.u8(text_count);
        if (count <= 0)
            return;
        const int mode = memory.u8(font_mode);
        const int gw = mode == 2 ? 8 : 4;
        const int gh = mode == 2 ? 12 : 6;
        const int y_scale = mode == 2 ? 16 : 8;
        const int x_scale = mode == 2 ? 2 : 1;
        const int x0 = std::int16_t(machine.wide_register(UC_X86_REG_ECX) & 0xffff);
        const int dx0 = std::int16_t(machine.wide_register(UC_X86_REG_EDX) & 0xffff);
        const int y0 = std::int16_t(machine.wide_register(UC_X86_REG_EDI) & 0xffff);
        const std::uint32_t text_at = machine.wide_register(UC_X86_REG_EBP);
        const std::uint32_t off_at = machine.wide_register(UC_X86_REG_ESI);
        const auto fg = dac_rgba(memory.u8(color_in_use));
        const std::uint8_t bg_index = memory.u8(text_bg);
        const bool transp = bg_index == 0xff;
        const auto bg = dac_rgba(bg_index);
        const int vw = is_mfd ? out->width : machine.vga().width();
        const int vh = is_mfd ? out->height : machine.vga().height();
        out->width = vw;
        out->height = vh;
        // Inset inside each cell with MIL-STD-1787 fighter-HUD proportions
        // (~0.62 aspect ratio in square 640x480 and MFD coordinates, matching
        // the tall slender appearance of 320x200 4:3 text without crowding).
        const float pad_x = mode == 2 ? 1.25f : 0.45f;
        const float glyph_w = mode == 2 ? 5.3f : 2.9f;
        const float pad_y = mode == 2 ? 0.9f : 0.6f;
        const float glyph_h = mode == 2 ? 8.6f : 4.6f;
        const float stroke_weight = is_mfd ? 0.85f : 0.82f;
        for (int i = 0; i < count; ++i) {
            const std::int8_t ch = std::int8_t(memory.u8(text_at + std::uint32_t(i)));
            if (ch <= 0)
                break;
            // Each entry in esi is (cell * 8px X offset, sub-column X offset).
            const int gx = x0 + dx0 + int(memory.u8(off_at + 2 * std::uint32_t(i))) * y_scale +
                           int(memory.u8(off_at + 2 * std::uint32_t(i) + 1)) * x_scale;
            const int gy = y0;
            if (gy < 0 || gy + gh > vh || gx < 0 || gx + gw > vw)
                continue;
            if (is_mfd && !transp)
                erase_rect(*out, float(gx), float(gy), float(gx + gw), float(gy + gh));
            if (!transp)
                out->rects.push_back({float(gx), float(gy), float(gw), float(gh), bg});
            if (emit_hud_glyph(*out, char(ch), float(gx) + pad_x + text_shift[0],
                               float(gy) + pad_y + text_shift[1], glyph_w, glyph_h, fg,
                               stroke_weight))
                continue;
            // Fallback for any symbol outside the stroke font: use JF3's 8x12
            // high-resolution font table scaled cleanly into the cell.
            const int idx = int(std::uint8_t(ch)) - int(font_first);
            if (idx < 0 || std::uint8_t(ch) < 0x20 || std::uint8_t(ch) >= 0x80)
                continue;
            const std::uint32_t glyph = font_hi + memory.u16(font_hi + 2 * std::uint32_t(idx));
            const float sx = float(gw) / 8.0f, sy = float(gh) / 12.0f;
            for (int r = 0; r < 12; ++r) {
                const std::uint8_t bits = memory.u8(glyph + std::uint32_t(r));
                int c = 0;
                while (c < 8) {
                    if (!(bits & (0x80u >> c))) {
                        ++c;
                        continue;
                    }
                    const int start = c;
                    while (c < 8 && (bits & (0x80u >> c)))
                        ++c;
                    out->rects.push_back({float(gx) + float(start) * sx, float(gy) + float(r) * sy,
                                          float(c - start) * sx, sy, fg});
                }
            }
        }
    }

    // Replaces JF3's pixel-plotted HUD sprites (velocity vector, heading bug
    // triangles, waypoint chevrons, and vertical marker ticks) with crisp
    // high-resolution vector geometry. Returns false for any unknown table.
    bool add_hud_sprite() {
        const Memory memory = view();
        if (!hud_active(memory))
            return false;
        const int vw = machine.vga().width(), vh = machine.vga().height();
        if (vw <= 0 || vh <= 0)
            return false;
        hud.width = vw;
        hud.height = vh;
        const float cx = float(std::int16_t(machine.wide_register(UC_X86_REG_EAX) & 0xffff)) + 0.5f;
        const float cy = float(std::int16_t(machine.wide_register(UC_X86_REG_EBX) & 0xffff)) + 0.5f;
        const std::uint32_t table = machine.wide_register(UC_X86_REG_ESI);
        const auto color = dac_rgba(memory.u8(color_in_use));
        // Full Burn has a shadow behind each one, which suits only coarse pixels.
        if (!base && memory.u8(color_in_use) == 0)
            return sprite_of(table) != 0;
        const float pixel_aspect = (float(vw) / float(vh)) / (4.0f / 3.0f);
        const auto emit_poly = [&](std::initializer_list<std::array<float, 2>> pts) {
            Overlay::Polygon poly;
            poly.color = color;
            poly.corners.assign(pts.begin(), pts.end());
            hud.shapes.push_back(poly);
            // Thin anti-aliased perimeter stroke for crisp edges at any resolution.
            for (std::size_t i = 0; i < poly.corners.size(); ++i) {
                const auto &a = poly.corners[i];
                const auto &b = poly.corners[(i + 1) % poly.corners.size()];
                hud.lines.push_back({a[0], a[1], b[0], b[1], color, 0.45f});
            }
        };
        const auto emit_chevron = [&](std::array<float, 2> tip, std::array<float, 2> left_tip,
                                      std::array<float, 2> notch, std::array<float, 2> right_tip) {
            hud.shapes.push_back({{tip, left_tip, notch}, color});
            hud.shapes.push_back({{tip, notch, right_tip}, color});
            const std::array<std::array<float, 2>, 4> ring = {tip, left_tip, notch, right_tip};
            for (std::size_t i = 0; i < 4; ++i) {
                const auto &a = ring[i];
                const auto &b = ring[(i + 1) % 4];
                hud.lines.push_back({a[0], a[1], b[0], b[1], color, 0.45f});
            }
        };
        switch (sprite_of(table)) {
        case 0x88414: // Velocity vector (320x200)
        case 0x884b8: // Velocity vector (640x480)
        {
            const bool hi = sprite_of(table) == 0x884b8;
            const float ry = hi ? 4.2f : 2.1f;
            const float rx = ry * pixel_aspect;
            const float wing = hi ? 9.5f : 5.4f;
            const float fin = hi ? 8.2f : 4.2f;
            constexpr int segments = 32;
            for (int i = 0; i < segments; ++i) {
                const double a0 = i * 2.0 * std::numbers::pi / segments;
                const double a1 = (i + 1) * 2.0 * std::numbers::pi / segments;
                hud.lines.push_back({cx + float(std::cos(a0)) * rx, cy + float(std::sin(a0)) * ry,
                                     cx + float(std::cos(a1)) * rx, cy + float(std::sin(a1)) * ry,
                                     color, 1.0f});
            }
            hud.lines.push_back({cx - wing, cy, cx - rx, cy, color, 1.0f});
            hud.lines.push_back({cx + rx, cy, cx + wing, cy, color, 1.0f});
            hud.lines.push_back({cx, cy - ry, cx, cy - fin, color, 1.0f});
            return true;
        }
        case 0x88874: // Left-pointing solid triangle (320x200)
        case 0x88958: // Left-pointing solid triangle (640x480)
        {
            const bool hi = sprite_of(table) == 0x88958;
            const float w = hi ? 4.4f : 2.4f, h = hi ? 8.2f : 4.1f;
            emit_poly({{cx - w, cy + h * 0.5f}, {cx, cy}, {cx, cy + h}});
            return true;
        }
        case 0x888c0: // Right-pointing solid triangle (320x200)
        case 0x88a24: // Right-pointing solid triangle (640x480)
        {
            const bool hi = sprite_of(table) == 0x88a24;
            const float w = hi ? 4.4f : 2.4f, h = hi ? 8.2f : 4.1f;
            emit_poly({{cx + w, cy + h * 0.5f}, {cx, cy}, {cx, cy + h}});
            return true;
        }
        case 0x8890c: // Up-pointing solid triangle (320x200)
        case 0x88af0: // Up-pointing solid triangle (640x480)
        {
            const bool hi = sprite_of(table) == 0x88af0;
            const float hw = hi ? 4.2f : 2.3f, h = hi ? 4.2f : 2.2f;
            emit_poly({{cx, cy}, {cx - hw, cy + h}, {cx + hw, cy + h}});
            return true;
        }
        case 0x88bbc: // Left-pointing waypoint chevron (320x200)
        case 0x88d00: // Left-pointing waypoint chevron (640x480)
        {
            const bool hi = sprite_of(table) == 0x88d00;
            const float w = hi ? 5.2f : 3.0f, h = hi ? 9.5f : 5.5f, y0 = cy - 1.0f;
            const float ym = y0 + h * 0.5f;
            emit_chevron({cx - w, ym}, {cx, y0}, {cx - w * 0.35f, ym}, {cx, y0 + h});
            return true;
        }
        case 0x88c28: // Right-pointing waypoint chevron (320x200)
        case 0x88dfc: // Right-pointing waypoint chevron (640x480)
        {
            const bool hi = sprite_of(table) == 0x88dfc;
            const float w = hi ? 5.2f : 3.0f, h = hi ? 9.5f : 5.5f, y0 = cy - 1.0f;
            const float ym = y0 + h * 0.5f;
            emit_chevron({cx + w, ym}, {cx, y0}, {cx + w * 0.35f, ym}, {cx, y0 + h});
            return true;
        }
        case 0x88c94: // Up-pointing waypoint chevron (320x200)
        case 0x88ef8: // Up-pointing waypoint chevron (640x480)
        {
            const bool hi = sprite_of(table) == 0x88ef8;
            const float hw = hi ? 5.0f : 3.0f, h = hi ? 5.0f : 3.0f;
            emit_chevron({cx, cy}, {cx - hw, cy + h}, {cx, cy + h * 0.65f}, {cx + hw, cy + h});
            return true;
        }
        case 0x887c4:
            hud.lines.push_back({cx + 1.0f, cy, cx + 1.0f, cy + 3.0f, color, 1.0f});
            return true;
        case 0x887e8:
            hud.lines.push_back({cx + 1.0f, cy, cx + 1.0f, cy + 5.0f, color, 1.0f});
            return true;
        case 0x8881c:
            hud.lines.push_back({cx, cy, cx, cy + 3.0f, color, 1.0f});
            return true;
        case 0x88840:
            hud.lines.push_back({cx, cy, cx, cy + 5.0f, color, 1.0f});
            return true;
        default:
            return false;
        }
    }

    // Replaces JF3's pixel-plotted HUD reticles/arcs (0x1ae08) with smooth
    // aspect-corrected vector circles/arcs.
    bool add_hud_circle() {
        const Memory memory = view();
        if (!hud_active(memory))
            return false;
        const int vw = machine.vga().width(), vh = machine.vga().height();
        if (vw <= 0 || vh <= 0)
            return false;
        const std::uint32_t table = machine.wide_register(UC_X86_REG_ESI);
        int max_x = 0, max_y = 0, q_count = 0;
        for (; q_count < 64; ++q_count) {
            const std::int8_t b0 = std::int8_t(memory.u8(table + std::uint32_t(2 * q_count)));
            if (b0 < 0)
                break;
            const int dy = int(std::uint8_t(b0));
            const int dx = int(memory.u8(table + std::uint32_t(2 * q_count + 1)));
            max_y = std::max(max_y, dy);
            max_x = std::max(max_x, dx);
        }
        if (q_count == 0 || max_y == 0)
            return false;
        const float cx = float(memory.s16(hud_circle_cx)) + 0.5f;
        const float cy = float(memory.s16(hud_circle_cy));
        const int steps = int(memory.u8(hud_circle_steps)) + 1;
        const double frac = std::clamp(double(steps) / double(4 * q_count), 0.0, 1.0);
        const float pixel_aspect = (float(vw) / float(vh)) / (4.0f / 3.0f);
        const float ry = float(max_y);
        const float rx = std::max(float(max_x), ry * pixel_aspect);
        const auto color = dac_rgba(memory.u8(color_in_use));
        hud.width = vw;
        hud.height = vh;
        const int segments = std::max(1, int(std::ceil(48.0 * frac)));
        const double total_angle = 2.0 * std::numbers::pi * frac;
        for (int i = 0; i < segments; ++i) {
            const double a0 = -std::numbers::pi * 0.5 + total_angle * double(i) / segments;
            const double a1 = -std::numbers::pi * 0.5 + total_angle * double(i + 1) / segments;
            hud.lines.push_back({cx + float(std::cos(a0)) * rx, cy + float(std::sin(a0)) * ry,
                                 cx + float(std::cos(a1)) * rx, cy + float(std::sin(a1)) * ry,
                                 color, 1.0f});
        }
        return true;
    }

    // The pitch ladder as the simulator (19319) would have it with exact numbers.
    HudLadder ladder(const Memory &memory) const {
        constexpr double turn = 2 * std::numbers::pi / 0x7080;
        const std::array<double, 3> scales{double(memory.s16(ladder_matrix_scales)),
                                           double(memory.s16(ladder_matrix_scales + 2)),
                                           double(memory.s16(eye_scale_ahead))};
        HudLadder l;
        l.view = HudLadder::matrix(memory.u16(eye_angles) * turn, memory.u16(eye_angles + 4) * turn,
                                   scales);
        // The one in use has whole numbers. Go with it should it be from other angles.
        std::array<std::array<double, 3>, 3> used{};
        bool same = true;
        for (std::uint32_t i = 0; i < 9; ++i) {
            used[i / 3][i % 3] = memory.s16(ladder_matrix + 2 * i);
            same = same && std::abs(used[i / 3][i % 3] - l.view[i / 3][i % 3]) < 3;
        }
        if (!same)
            l.view = used;
        const int half = memory.s16(view_half);
        l.zoom = memory.u16(view_zoom) / 2.0;
        l.middle = {half + memory.s16(view_shift) + 0.5,
                    memory.s16(view_last_row) - half + memory.s16(view_drop) + 0.5};
        const double roll = memory.u16(memory.u32(own_object) + roll_of) * turn;
        l.offset = HudLadder::sideways({memory.s16(velocity_mark) + 0.5 - l.middle[0],
                                        memory.s16(velocity_mark + 2) + 0.5 - l.middle[1]},
                                       {std::sin(roll) * scales[0], std::cos(roll) * scales[1]});
        l.low = {double(memory.s16(line_window + 2)), double(memory.s16(line_window + 6))};
        l.high = {memory.s16(line_window) + 1.0, memory.s16(line_window + 4) + 1.0};
        return l;
    }

    bool add_ladder_rung() {
        const Memory memory = view();
        if (!hud_active(memory))
            return false;
        hud.width = machine.vga().width();
        hud.height = machine.vga().height();
        const auto color = dac_rgba(std::uint8_t(memory.u8(color_in_use) + line_color_add(memory)));
        const int degrees = std::int16_t(machine.wide_register(UC_X86_REG_EBX) & 0xffff);
        for (const auto &[from, to] : ladder(memory).rung(degrees))
            hud.lines.push_back(
                {float(from[0]), float(from[1]), float(to[0]), float(to[1]), color});
        return true;
    }

    // Keeps the number of a rung at the same distance from that.
    void shift_ladder_number() {
        const Memory memory = view();
        text_shift = {};
        if (!hud_active(memory))
            return;
        const auto at = ladder(memory).project(
            memory.s16(ladder_point), memory.s16(ladder_point + 2), memory.s16(ladder_point + 4));
        if (!at)
            return;
        const std::array<int, 2> used{std::int16_t(machine.wide_register(UC_X86_REG_EAX) & 0xffff),
                                      std::int16_t(machine.wide_register(UC_X86_REG_EBX) & 0xffff)};
        for (std::size_t i = 0; i < 2; ++i)
            text_shift[i] = float((*at)[i] - 0.5 - 3 - used[i]);
    }

    void add_mfd_circle() {
        const Memory memory = view();
        const int cx = std::int32_t(machine.wide_register(UC_X86_REG_EAX));
        const int cy = std::int32_t(machine.wide_register(UC_X86_REG_EBX));
        const int radius = std::int32_t(machine.wide_register(UC_X86_REG_ECX));
        if (radius <= 10 || radius >= 512)
            return;
        Overlay *const out = display_overlay(memory);
        if (!out)
            return;
        const int left = memory.s32(mfd_clip), top = memory.s32(mfd_clip + 4),
                  right = memory.s32(mfd_clip + 8), bottom = memory.s32(mfd_clip + 12);
        const auto color = dac_rgba(memory.u8(color_in_use));
        constexpr int segments = 64;
        const auto in_bounds = [&](float x, float y) {
            return x >= float(left) && x <= float(right) && y >= float(top) && y <= float(bottom);
        };
        for (int i = 0; i < segments; ++i) {
            const double a0 = i * 2.0 * std::numbers::pi / segments;
            const double a1 = (i + 1) * 2.0 * std::numbers::pi / segments;
            const float x0 = float(cx + 0.5 + std::cos(a0) * radius);
            const float y0 = float(cy + 0.5 + std::sin(a0) * radius);
            const float x1 = float(cx + 0.5 + std::cos(a1) * radius);
            const float y1 = float(cy + 0.5 + std::sin(a1) * radius);
            if (in_bounds(x0, y0) && in_bounds(x1, y1))
                out->lines.push_back({x0, y0, x1, y1, color});
        }
    }

    // Takes the original's view of the world out of the picture it is drawing.
    void clear_world() {
        const Memory memory = view();
        const auto all = machine.writable_memory();
        const int left = std::max(memory.s32(view_left), 0), right = memory.s32(view_left + 4),
                  top = std::max(memory.s32(view_left + 8), 0), bottom = memory.s32(view_left + 12);
        if (right < left || right - left >= 1280 || bottom >= 1024)
            return;
        for (int row = top; row <= bottom; ++row) {
            const std::size_t at =
                std::size_t(base) + memory.u32(rows + 4 * std::uint32_t(row)) + std::size_t(left);
            const std::size_t size = std::size_t(right - left) + 1;
            if (at < all.size() && size <= all.size() - at)
                std::fill_n(all.begin() + std::ptrdiff_t(at), size, Picture::world_color);
        }
    }
};

Capture::Capture(Machine &machine, const std::filesystem::path &cd)
    : impl_(std::make_unique<Impl>(machine, cd)) {}
Capture::~Capture() {
    if (impl_->watching)
        impl_->machine.clear_watches();
}

void Capture::update() {
    Impl &s = *impl_;
    s.head_turns = head_turns;
    const auto memory = s.machine.memory();
    const auto simulator = third_simulator(memory);
    const bool running = simulator.has_value();
    if (running && !s.watching) {
        static_cast<Places &>(s) = simulator->full_burn ? full_burn : jetfighter3;
        s.machine.watch(s.base + s.draw_world, [&s] {
            s.drawing_world = true;
            s.marks.clear();
            s.flares.clear();
        });
        // Keep clipping, projection and the polygon counts. In the three scan
        // converters, go straight to the epilogue that clears the texture and
        // reports success. Only the world clear_world() will erase qualifies.
        const Memory data = s.view();
        for (std::size_t i = 0; i < s.fills.size(); ++i) {
            const std::uint32_t begin = s.fills[i], end = s.fills_done[i];
            if (data.u32(end) == 0x05c766f9 && data.u32(end + 4) == s.texture_in_use)
                s.machine.watch(s.base + begin, [&s, i, end] {
                    if (i == 0 && s.in_flare) {
                        s.add_flare();
                        s.machine.resume_at(end);
                    } else if (s.drawing_world)
                        s.machine.resume_at(end);
                });
        }
        s.machine.watch(s.base + s.lens_flare, [&s] { s.in_flare = true; });
        s.machine.watch(s.base + s.lens_flare_end, [&s] { s.in_flare = false; });
        s.machine.watch(s.base + s.hud_begin, [&s] { s.in_hud = true; });
        s.machine.watch(s.base + s.hud_end, [&s] { s.in_hud = false; });
        s.machine.watch(s.base + s.outside_hud_begin, [&s] { s.in_hud = true; });
        s.machine.watch(s.base + s.outside_hud_end, [&s] { s.in_hud = false; });
        s.machine.watch(s.base + s.status_begin, [&s] { s.in_hud = true; });
        s.machine.watch(s.base + s.status_end, [&s] {
            s.in_hud = false;
            if (s.pending) {
                auto pic = std::make_shared<Picture>(*s.pending->third);
                pic->overlay.width = s.machine.vga().width();
                pic->overlay.height = s.machine.vga().height();
                pic->overlay.polygons = std::move(s.flares.polygons);
                pic->overlay.shapes = std::move(s.hud.shapes);
                pic->overlay.rects = std::move(s.hud.rects);
                pic->overlay.lines = std::move(s.hud.lines);
                s.coalesce_dots(s.hud_dots, pic->overlay);
                s.flares.clear();
                s.hud.clear();
                s.hud_dots.clear();
                s.pending->third = std::move(pic);
                s.complete = std::move(s.pending);
            }
        });
        s.machine.watch(s.base + s.mfd_begin, [&s] {
            if (s.view().u8(s.outside_view))
                return;
            s.display = nullptr;
            s.in_mfd = true;
        });
        s.machine.watch(s.base + s.mfd_end, [&s] { s.in_mfd = false; });
        s.machine.watch(s.base + s.mfd_fill_rect, [&s] {
            const Memory mem = s.view();
            Overlay *const out = s.display_overlay(mem);
            if (!out)
                return;
            const int x0 = std::int16_t(s.machine.wide_register(UC_X86_REG_EAX) & 0xffff);
            const int x1 = std::int16_t(s.machine.wide_register(UC_X86_REG_EBX) & 0xffff);
            const int y0 = std::int16_t(s.machine.wide_register(UC_X86_REG_ECX) & 0xffff);
            const int y1 = std::int16_t(s.machine.wide_register(UC_X86_REG_EDX) & 0xffff);
            if (x1 >= x0 && y1 >= y0)
                s.erase_rect(*out, float(x0), float(y0), float(x1 + 1), float(y1 + 1));
        });
        s.machine.watch(s.base + s.mfd_circle, [&s] {
            const Memory mem = s.view();
            if (!s.mfd_active(mem))
                return;
            s.add_mfd_circle();
            s.machine.resume_at(s.mfd_circle_ret);
        });
        s.machine.watch(s.base + s.hud_sprite, [&s] {
            if (s.add_hud_sprite())
                s.machine.resume_at(s.hud_sprite_ret);
        });
        s.machine.watch(s.base + s.hud_circle, [&s] {
            if (s.add_hud_circle())
                s.machine.resume_at(s.hud_circle_ret);
        });
        s.machine.watch(s.base + s.ladder_rung, [&s] {
            if (s.add_ladder_rung())
                s.machine.resume_at(s.ladder_rung_ret);
        });
        s.machine.watch(s.base + s.ladder_number, [&s] { s.shift_ladder_number(); });
        s.machine.watch(s.base + s.ladder_number_end, [&s] { s.text_shift = {}; });
        s.machine.watch(s.base + s.pixel_raw, [&s] {
            const Memory mem = s.view();
            Overlay *out = s.target_overlay(mem);
            if (!out)
                return;
            const int x = std::int16_t(s.machine.wide_register(UC_X86_REG_EAX) & 0xffff);
            const int y = std::int16_t(s.machine.wide_register(UC_X86_REG_EBX) & 0xffff);
            const int bottom = out != &s.hud ? out->height - 1 : mem.s32(s.view_left + 12);
            if (y < 0 || y > bottom)
                return;
            const auto rgba = s.dac_rgba(mem.u8(s.color_in_use));
            if (out == &s.hud) {
                const int vw = s.machine.vga().width(), vh = s.machine.vga().height();
                out->width = vw;
                out->height = vh;
                const std::uint32_t from = s.call_of_routine(mem);
                const float scale = float(vw) / 320.0f;
                if (from == 0x19ebc || from == 0x19f31) {
                    // Airspeed / altitude tape minor tick -> crisp short horizontal dash.
                    const float half = 0.5f * scale;
                    out->lines.push_back({float(x) + 0.5f - half, float(y) + 0.5f,
                                          float(x) + 0.5f + half, float(y) + 0.5f, rgba, 0.9f});
                } else if (from == 0x19feb || from == 0x1a06d) {
                    // Heading tape minor tick -> crisp short vertical tick.
                    const float len = 0.9f * scale;
                    out->lines.push_back({float(x) + 0.5f, float(y) + 0.5f - len, float(x) + 0.5f,
                                          float(y) + 0.5f, rgba, 0.9f});
                } else if (from == 0x19ff2 || from == 0x1a074) {
                    // Heading tape major tick (first pixel of 2px pair) -> crisp tall tick.
                    const float len = 2.0f * scale;
                    out->lines.push_back({float(x) + 0.5f, float(y) + 0.5f - len, float(x) + 0.5f,
                                          float(y) + 0.5f, rgba, 1.0f});
                } else if (from == 0x19f89 || from == 0x1a000 || from == 0x1a084) {
                    // Second pixel of heading tape major tick (already emitted above).
                } else {
                    s.hud_dots.push_back({x, y, rgba});
                }
            } else {
                out->lines.push_back(
                    {float(x) + 0.5f, float(y) + 0.5f, float(x) + 0.5f, float(y) + 0.5f, rgba});
            }
            s.machine.resume_at(s.pixel_raw_ret);
        });
        s.machine.watch(s.base + s.pixel_off, [&s] {
            const Memory mem = s.view();
            Overlay *out = s.target_overlay(mem);
            if (!out)
                return;
            // AX and BX already include off_x/off_y and passed the routine's clip checks.
            const int x = std::int16_t(s.machine.wide_register(UC_X86_REG_EAX) & 0xffff);
            const int y = std::int16_t(s.machine.wide_register(UC_X86_REG_EBX) & 0xffff);
            const auto rgba = s.dac_rgba(mem.u8(s.color_in_use));
            if (out == &s.hud) {
                const int vw = s.machine.vga().width(), vh = s.machine.vga().height();
                out->width = vw;
                out->height = vh;
                const std::uint32_t from = s.call_of_routine(mem);
                if (from == 0x19f77) {
                    // Heading tape center major tick (followed by 0x19f84 one row up).
                    const float len = 2.0f * (float(vw) / 320.0f);
                    out->lines.push_back({float(x) + 0.5f, float(y) + 0.5f - len, float(x) + 0.5f,
                                          float(y) + 0.5f, rgba, 1.0f});
                } else {
                    s.hud_dots.push_back({x, y, rgba});
                }
            } else {
                out->lines.push_back(
                    {float(x) + 0.5f, float(y) + 0.5f, float(x) + 0.5f, float(y) + 0.5f, rgba});
            }
            s.machine.resume_at(s.pixel_off_ok_ret);
        });
        s.machine.watch(s.base + s.tick_2px, [&s] {
            const Memory mem = s.view();
            Overlay *out = s.target_overlay(mem);
            if (!out)
                return;
            const int x = std::int16_t(s.machine.wide_register(UC_X86_REG_EAX) & 0xffff);
            const int y = std::int16_t(s.machine.wide_register(UC_X86_REG_EBX) & 0xffff);
            const int bottom = mem.s16(s.view_left + 12);
            if (x < 0 || x >= mem.s16(s.view_left + 4) || y < 0 || y > bottom)
                return;
            const auto rgba = s.dac_rgba(mem.u8(s.color_in_use));
            if (out == &s.hud) {
                out->width = s.machine.vga().width();
                out->height = s.machine.vga().height();
                s.hud_dots.push_back({x, y, rgba});
                if (y + 1 < bottom)
                    s.hud_dots.push_back({x, y + 1, rgba});
            } else {
                const float y1 = y + 1 < bottom ? float(y) + 1.5f : float(y) + 0.5f;
                out->lines.push_back({float(x) + 0.5f, float(y) + 0.5f, float(x) + 0.5f, y1, rgba});
            }
            s.machine.resume_at(s.tick_2px_ret);
        });
        s.machine.watch(s.base + s.dot_2px, [&s] {
            const Memory mem = s.view();
            Overlay *out = s.target_overlay(mem);
            if (!out)
                return;
            const int x = std::int16_t(s.machine.wide_register(UC_X86_REG_EAX) & 0xffff);
            const int y = std::int16_t(s.machine.wide_register(UC_X86_REG_EBX) & 0xffff);
            if (x < 0 || x > mem.s16(s.view_left + 4) || y < 0 || y > mem.s16(s.view_left + 12))
                return;
            const auto rgba = s.dac_rgba(mem.u8(s.color_in_use));
            if (out == &s.hud) {
                const int vw = s.machine.vga().width(), vh = s.machine.vga().height();
                out->width = vw;
                out->height = vh;
                const std::uint32_t from = s.call_of_routine(mem);
                if (from == 0x19e67 || from == 0x19eca || from == 0x19f3f) {
                    // Airspeed / altitude tape major tick -> crisp longer horizontal dash.
                    const float len = 2.0f * (float(vw) / 320.0f);
                    out->lines.push_back({float(x) + 0.5f, float(y) + 0.5f, float(x) + 0.5f + len,
                                          float(y) + 0.5f, rgba, 1.0f});
                } else {
                    s.hud_dots.push_back({x, y, rgba});
                    s.hud_dots.push_back({x + 1, y, rgba});
                }
            } else {
                out->lines.push_back(
                    {float(x) + 0.5f, float(y) + 0.5f, float(x) + 1.5f, float(y) + 0.5f, rgba});
            }
            s.machine.resume_at(s.dot_2px_ret);
        });
        const auto record_line = [&s] {
            const Memory mem = s.view();
            Overlay *out = s.target_overlay(mem);
            if (!out)
                return;
            const int x0 = std::int16_t(s.machine.wide_register(UC_X86_REG_EAX) & 0xffff);
            const int y0 = std::int16_t(s.machine.wide_register(UC_X86_REG_EBX) & 0xffff);
            const int x1 = std::int16_t(s.machine.wide_register(UC_X86_REG_ECX) & 0xffff);
            const int y1 = std::int16_t(s.machine.wide_register(UC_X86_REG_EDX) & 0xffff);
            const std::uint8_t color = std::uint8_t(mem.u8(s.color_in_use) + s.line_color_add(mem));
            if (out == &s.hud) {
                out->width = s.machine.vga().width();
                out->height = s.machine.vga().height();
            }
            out->lines.push_back({float(x0) + 0.5f, float(y0) + 0.5f, float(x1) + 0.5f,
                                  float(y1) + 0.5f, s.dac_rgba(color)});
            s.machine.resume_at(s.line_2d_ret);
        };
        s.machine.watch(s.base + s.line_2d_a, record_line);
        s.machine.watch(s.base + s.line_2d, record_line);
        s.machine.watch(s.base + s.draw_text, [&s] {
            const Memory mem = s.view();
            if (!s.hud_active(mem) && !s.mfd_active(mem))
                return;
            // Messages above and below the view stay in the original's picture.
            const int row = std::int16_t(s.machine.wide_register(UC_X86_REG_EDI) & 0xffff);
            if (!s.mfd_active(mem) && (row < s.world_top || row > s.world_bottom))
                return;
            s.add_overlay_text();
            s.machine.resume_at(s.draw_text_ret);
        });
        s.machine.watch(s.base + s.draw_stars, [&s] { s.starry = true; });
        const auto calls = [&s](std::uint32_t routine, std::span<const std::uint32_t> from,
                                auto add) {
            s.machine.watch(s.base + routine, [&s, from, add] {
                if (is_among(from, s.call_of_routine(s.view())))
                    add();
            });
        };
        const auto pixels = [&s] { return s.machine.wide_register(UC_X86_REG_EDI) & 0xffff; };
        calls(s.draw_line, s.lines_in_air,
              [&s] { s.add_corners(Impl::Mark::line, 2, corner_unit); });
        calls(s.draw_dot, s.dots_in_air, [&s] { s.add_round(Impl::Mark::dot, 0.5); });
        s.machine.watch(s.base + s.draw_disc, [&s, pixels] {
            const std::uint32_t from = s.call_of_routine(s.view());
            if (from == s.disc_of_sun)
                s.add_round(Impl::Mark::sun, pixels());
            else if (is_among(s.discs_in_air, from))
                s.add_round(Impl::Mark::dot, pixels());
        });
        for (const std::uint32_t call : s.draw_sprite)
            s.machine.watch(s.base + call,
                            [&s] { s.add_corners(Impl::Mark::sprite, 4, corner_unit); });
        s.machine.watch(s.base + s.draw_moon,
                        [&s] { s.add_corners(Impl::Mark::moon, 4, corner_unit); });
        s.machine.watch(s.base + s.world_done, [&s] {
            s.drawing_world = false;
            s.build();
            s.starry = false; // comes first, with the sky
            // For a message, the simulator widens the view.
            const Memory mem = s.view();
            s.world_top = mem.s32(s.view_left + 8);
            s.world_bottom = mem.s32(s.view_left + 12);
            if (s.building)
                s.clear_world();
        });
        s.machine.watch(s.base + s.frame_done, [&s] {
            s.in_flare = false;
            s.hud.clear();
            s.hud_dots.clear();
            if (s.building)
                s.pending = std::move(s.building);
            s.building.reset();
        });
        s.watching = true;
    } else if (!running && s.watching) {
        s.machine.clear_watches();
        s.watching = false;
        s.drawing_world = false;
        s.in_flare = false;
        s.in_hud = false;
        s.in_mfd = false;
        s.display = nullptr;
        s.displays.clear();
        s.flares.clear();
        s.hud.clear();
        s.hud_dots.clear();
        s.text_shift = {};
        s.building.reset();
        s.pending.reset();
        s.complete.reset();
    }
    // Menus and maps have no pixel of the world.
    s.visible = false;
    if (s.complete) {
        const auto colors = s.machine.vga().indices();
        s.visible =
            std::ranges::count(colors, Picture::world_color) > std::ptrdiff_t(colors.size() / 100);
    }
}

const Scene *Capture::shown() const { return impl_->visible ? impl_->complete.get() : nullptr; }

std::vector<std::string> Capture::take_problems() {
    auto problems = std::move(impl_->problems);
    impl_->problems.clear();
    std::ranges::sort(problems);
    problems.erase(std::unique(problems.begin(), problems.end()), problems.end());
    return problems;
}

} // namespace jf2::third
