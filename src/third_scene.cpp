// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "third_scene.hpp"
#include "machine.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace jf2::third {
namespace {

// JF3X.EXE is always loaded here. Everything below is relative to this.
constexpr std::uint32_t program = Dpmi::heap;

// Places in its code.
constexpr std::uint32_t draw_world = 0x23631; // sky and ground are done
constexpr std::uint32_t world_done = 0x236e3; // instruments and texts follow
constexpr std::uint32_t frame_done = 0x23773; // the picture is complete
constexpr std::uint8_t signature[]{0xe8, 0xf7, 0x01, 0x04, 0x00, 0xf6, 0x05, 0x13, 0x75, 0x1b,
                                   0x00, 0xff, 0x75, 0x05, 0xe8, 0x75, 0x18, 0x05, 0x00};

// Places in its data.
constexpr std::uint32_t objects = 0x98220, object_size = 0x400, object_count = 64;
constexpr std::uint32_t pilots = 0xa8e20, pilot_size = 0xfc;
constexpr std::uint32_t carrier_object = 0xa8620; // stands in for attached parts
constexpr std::uint32_t position_offsets = 0xb7bfc, attached_parts = 0xb870c;
constexpr std::uint32_t stretch = 0xfaea8, models_at = 0xfb084;
constexpr std::uint32_t parts_shown = 0x11b4c0;
constexpr std::uint32_t outside_view = 0x1c7cfe;
constexpr std::uint32_t look_angles = 0x106cd2, shaken = 0xc2408;
constexpr std::uint32_t nose_shown = 0xc2769;
constexpr std::uint32_t textures_at = 0xfb04c;
constexpr std::uint32_t haze_base = 0x11d754, haze_scale = 0x11d7d4, haze_table = 0x124e78;
constexpr std::uint32_t own_object = 0x1b8160, eye_place = 0x1b81c0, eye_units = 0x1b81cc;
constexpr std::uint32_t rows = 0x1b7538, shared_state = 0x1b7d58;
constexpr std::uint32_t static_objects = 0x1c447c, view_matrix = 0x1c5824;
constexpr std::uint32_t models_of_types = 0x1c7d78, sunlight = 0x248174;
constexpr std::uint32_t view_left = 0x248084; // right, top, bottom follow

constexpr int fine_tiles = 1, coarse_tiles = 4; // to all sides of the one below
constexpr double object_range = 60000;
constexpr std::uint8_t sky_color = 0x30; // the highest; 39 is at the horizon
constexpr double picture_middle = 160;

class Memory {
  public:
    explicit Memory(std::span<const std::uint8_t> memory) : data_(memory.subspan(program)) {}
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
} // namespace

struct Capture::Impl {
    Machine &machine;
    std::shared_ptr<Assets> assets;
    const Tile sea = open_sea();
    bool watching = false;
    std::shared_ptr<Scene> building, complete;
    mutable bool visible = false;
    std::uint64_t number = 0;
    std::vector<std::string> problems;
    bool head_turns = false;
    Palette palette{};

    Impl(Machine &m, const std::filesystem::path &cd)
        : machine(m), assets(std::make_shared<Assets>(cd)) {}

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

    void read_palette() {
        for (unsigned i = 0; i < 256; ++i) {
            const auto c = machine.vga().dac(std::uint8_t(i));
            const bool wide = machine.vga().svga() && machine.vga().svga_state().dac_bits == 8;
            for (unsigned k = 0; k < 3; ++k)
                palette[i][k] = wide ? c[k] : std::uint8_t(c[k] << 2 | c[k] >> 4);
        }
    }

    // The original's table of what each color becomes in the distance is close
    // to a mixture with one color, which works for any color.
    Air air(const Memory &memory, const Palette &raw) const {
        Air a;
        constexpr unsigned first = 0x40, last = 0xd0;
        const auto hazy = [&](unsigned color, unsigned column) {
            return raw[memory.u8(haze_table + color * 256 + column)];
        };
        std::array<double, 3> middle{};
        for (unsigned c = first; c < last; ++c)
            for (std::size_t k = 0; k < 3; ++k)
                middle[k] += palette[c][k] / double(last - first);
        for (unsigned step = 0; step < Air::steps; ++step) {
            const unsigned column = step * 255 / (Air::steps - 1);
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
            a.amount[step] = float(1 - std::clamp(all > 0 ? with / all : 1.0, 0.0, 1.0));
            if (step == Air::steps - 1)
                for (std::size_t k = 0; k < 3; ++k)
                    a.colors[0][k] = float(mean[k] / 255);
        }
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
        a.colors[2] = a.colors[0];
        for (std::size_t k = 0; k < 3; ++k)
            a.colors[1][k] = raw[sky_color][k] / 255.0f;
        a.visible_sky = true;
        return a;
    }

    Pose pose_of(const Memory &memory, std::uint32_t object, std::uint32_t positions) const {
        Pose pose;
        pose.choice = [&memory, object](unsigned i) {
            return i < 32 ? unsigned(memory.u8(object + 0xda + i)) : 0u;
        };
        pose.inside = memory.u32(own_object) == object && !memory.u8(outside_view);
        pose.nose = memory.u8(nose_shown) != 0;
        pose.position = [&memory, positions](unsigned i) {
            const std::uint32_t offset = i < 256 ? memory.u32(position_offsets + 4 * i) : 0;
            return offset < object_size ? memory.s16(positions + offset) : 0;
        };
        return pose;
    }

    // Where the original has the eye in a model it draws from inside.
    static Vec3 eye_in(unsigned type) {
        constexpr double unit = 128;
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

    void moving(const Memory &memory, const Painter &painter, const Vec3 &eye, double cosine,
                double zoom, Scene &scene, TexturedList &list) {
        const std::uint32_t own = memory.u32(own_object);
        for (std::uint32_t i = 0; i < object_count; ++i) {
            const std::uint32_t at = objects + i * object_size;
            if (!(memory.u8(at) & 0x40))
                continue;
            const Model *model = model_at(memory, memory.u32(at + 0x3c));
            if (!model)
                continue;
            Placement where;
            where.position = memory.vector(at + 0x10, place_unit) - eye;
            where.position.x *= cosine;
            where.right = memory.vector(at + 0xe8, matrix_unit);
            where.up = memory.vector(at + 0xf4, matrix_unit);
            where.forward = memory.vector(at + 0x100, matrix_unit);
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
                const unsigned type = memory.u16(at + 0x4c);
                where.position = where.turned(eye_in(type) + lean(memory, type)) * -1;
            }
            Painter lit = painter;
            // Of the engines, from where the afterburner starts.
            lit.flame = std::clamp((memory.u8(at + 0x4f) - 0x50) / double(0x28), 0.0, 1.0);
            const Pose pose = pose_of(memory, at, at + 0x274);
            lit.mesh(assets->models.decode(*model, inside ? 0 : level_for(*model, distance, zoom),
                                           pose, &problems),
                     where, inside ? Assets::live_texture : Assets::thing_texture, list);
            if (distance * zoom < 4000)
                attached(memory, lit, i, where, inside, zoom, list);
        }
    }

    // The textures of the cockpit as they are in memory, see Picture::live.
    void live_textures(const Memory &memory, const Palette &raw, Picture &picture) const {
        for (const auto &[batch, vertices] : picture.list.triangles) {
            const std::uint32_t number = batch.texture;
            if (!(number & Assets::live_texture) || vertices.empty())
                continue;
            const std::uint32_t directory = memory.u32(textures_at), index = number & 0xffff;
            if (!directory || !index || index >= assets->things.size())
                continue;
            Texture texture = assets->things[index];
            const std::uint32_t at = directory + memory.u32(directory + 8 * (index - 1));
            const int size = texture.size;
            if (size && memory.u16(at + 12) + 1 == size)
                for (int row = 0; row < size; ++row) {
                    const auto from = memory.part(memory.u32(at + 16 + 4 * std::uint32_t(row)),
                                                  std::size_t(size));
                    std::ranges::copy(from, texture.pixels.begin() + std::ptrdiff_t(row) * size);
                }
            picture.live[number] = Assets::image(texture, number, raw);
        }
    }

    // Canopy, seat, pilot and weapons.
    void attached(const Memory &memory, const Painter &painter, std::uint32_t slot,
                  const Placement &of, bool inside, double zoom, TexturedList &list) {
        const std::uint32_t at = objects + slot * object_size;
        const std::uint16_t type = memory.u16(at + 0x4c);
        std::uint32_t entry = 0;
        for (std::uint32_t i = attached_parts; memory.u32(i) != 0xffffffff && !entry; i += 8)
            if (memory.u32(i) == type)
                entry = memory.u32(i + 4);
        if (!entry)
            return;
        for (std::uint32_t i = 0; i < 32 && memory.s32(entry) != -1; ++i, entry += 24) {
            if (!memory.u8(parts_shown + slot * 32 + i))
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
                                part == 0xa00 ? pilots + slot * pilot_size - 0x270 + 0x274
                                              : carrier_object + 0x274);
            pose.inside = inside;
            painter.mesh(assets->models.decode(
                             *model, inside ? 0 : level_for(*model, length(where.position), zoom),
                             pose, &problems),
                         where, Assets::thing_texture, list);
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
            const Model *model = model_at(
                memory, memory.u32(models_of_types + type * 16u + (memory.u8(at + 0x3b) & 3) * 4u));
            if (!model)
                continue;
            Vec3 position = memory.vector(at + 8, place_unit) - eye;
            position.x *= cosine;
            const double distance = length(position);
            if (distance < object_range)
                painter.mesh(assets->models.decode(*model, level_for(*model, distance, zoom), pose,
                                                   &problems),
                             upright(position, memory.u16(at + 0x13c)), Assets::thing_texture,
                             list);
        }
    }

    static Pose shared_pose(const Memory &memory) {
        Pose pose;
        pose.choice = [&memory](unsigned i) {
            return i < 256 ? memory.u32(shared_state + 4 * i) : 0;
        };
        pose.position = [&memory](unsigned i) {
            return i < 256 ? memory.s16(shared_state + 4 * i) : 0;
        };
        return pose;
    }

    void ground(const Memory &memory, const Painter &painter, const Vec3 &eye, double cosine,
                double zoom, TexturedList &list) {
        const auto tile_of = [](double units) { return int(std::floor(units / Tile::size)); };
        const int middle_x = tile_of(eye.x), middle_z = tile_of(eye.z);
        const Pose pose = shared_pose(memory);
        for (int z = middle_z - coarse_tiles; z <= middle_z + coarse_tiles; ++z)
            for (int x = middle_x - coarse_tiles; x <= middle_x + coarse_tiles; ++x) {
                const bool fine =
                    std::max(std::abs(x - middle_x), std::abs(z - middle_z)) <= fine_tiles;
                const auto tile = assets->tile(x, z, fine);
                const Vec3 corner{(x * Tile::size - eye.x) * cosine, -eye.y,
                                  z * Tile::size - eye.z};
                painter.land(tile ? *tile : sea, corner, cosine, list);
                if (!tile || !fine)
                    continue;
                for (const Tile::Object &o : tile->objects) {
                    const Vec3 at = corner + Vec3{o.x * cosine, o.y, o.z};
                    const double distance = length(at);
                    if (!o.general || distance > object_range)
                        continue;
                    if (const Model *model = assets->object(o.type, o.variant))
                        painter.mesh(assets->models.decode(*model,
                                                           level_for(*model, distance, zoom), pose,
                                                           &problems),
                                     upright(at, o.heading), Assets::thing_texture, list);
                }
            }
    }

    void build() {
        const Memory memory(machine.memory());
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
        scene->rows = 200;
        scene->tan_side = ahead / length(right) * (vga.width() / 2.0) / picture_middle_of(vga);
        scene->tan_up = ahead / length(up) * (vga.height() / 2.0) / picture_middle_of(vga);

        auto picture = std::make_shared<Picture>();
        read_palette();
        // Instruments have some of the colors for themselves. The first column of
        // the haze has the world without those.
        const Palette raw = palette;
        for (unsigned i = 0; i < 256; ++i)
            palette[i] = raw[memory.u8(haze_table + 256 * i)];
        picture->palette = palette;
        picture->assets = assets;
        picture->air = air(memory, raw);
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
        ground(memory, painter, world, cosine, zoom, picture->list);
        standing(memory, painter, eye, cosine, zoom, picture->list);
        moving(memory, painter, eye, cosine, zoom, *scene, picture->list);
        live_textures(memory, raw, *picture);
        scene->height = eye.y;
        scene->third = std::move(picture);
        building = std::move(scene);
    }
    static double picture_middle_of(const Vga &vga) { return picture_middle * vga.width() / 320.0; }

    // Takes the original's view of the world out of the picture it is drawing.
    void clear_world() {
        const Memory memory(machine.memory());
        const auto all = machine.writable_memory();
        const int left = std::max(memory.s32(view_left), 0), right = memory.s32(view_left + 4),
                  top = std::max(memory.s32(view_left + 8), 0), bottom = memory.s32(view_left + 12);
        if (right < left || right - left >= 1280 || bottom >= 1024)
            return;
        for (int row = top; row <= bottom; ++row) {
            const std::size_t at = std::size_t(program) +
                                   memory.u32(rows + 4 * std::uint32_t(row)) + std::size_t(left);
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
    const bool running = memory.size() > program + draw_world + sizeof signature &&
                         std::equal(std::begin(signature), std::end(signature),
                                    memory.begin() + program + draw_world);
    if (running && !s.watching) {
        s.machine.watch(program + world_done, [&s] {
            s.build();
            if (s.building)
                s.clear_world();
        });
        s.machine.watch(program + frame_done, [&s] {
            if (s.building)
                s.complete = std::move(s.building);
            s.building.reset();
        });
        s.watching = true;
    } else if (!running && s.watching) {
        s.machine.clear_watches();
        s.watching = false;
        s.building.reset();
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
