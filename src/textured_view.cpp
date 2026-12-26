// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "textured_view.hpp"
#include "gl_functions.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace jf2 {
namespace {

// The world reaches from the instruments before the eyes to mountains 200 km away.
// No usual depth buffer can tell things apart over all of that; the logarithm of the
// distance can.
const char *vertex_source = R"(#version 330 core
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_texel;
layout(location = 2) in vec4 a_color;
uniform mat4 u_view;
uniform mat4 u_projection;
uniform float u_texture_size;
uniform float u_point; // pixels at a distance of 1 for a size of 1
out vec4 v_color;
out vec2 v_texel;
out vec3 v_place;
out float v_depth;
void main() {
    vec4 eye = u_view * vec4(a_position, 1.0);
    gl_Position = u_projection * eye;
    v_place = eye.xyz;
    v_depth = gl_Position.w;
    v_texel = a_texel / u_texture_size;
    v_color = a_color;
    gl_PointSize = max(1.5, 2.0 * a_texel.x * u_point / max(gl_Position.w, 0.001));
}
)";
const char *fragment_source = R"(#version 330 core
in vec4 v_color;
in vec2 v_texel;
in vec3 v_place;
in float v_depth;
uniform sampler2D u_texture;
uniform int u_kind; // 0: color, 1: texture, 2: texture with holes, 3: glow, 4: point, 5: glass,
                    // 6: color without haze, 7: texture without haze,
                    // 8: cloud
uniform float u_nearer;
uniform float u_haze[64];
uniform float u_haze_distance;
uniform vec3 u_haze_color;
uniform vec3 u_kept;
uniform vec3 u_added;
out vec4 COLOR;
void main() {
    vec4 color = v_color;
    if (u_kind == 5 || u_kind == 6) {
        // glass, whose color has its own transparency
    } else if (u_kind == 4) {
        vec2 at = gl_PointCoord * 2.0 - 1.0;
        if (dot(at, at) > 1.0)
            discard;
    } else if (u_kind != 0)
        color *= texture(u_texture, v_texel);
    if (u_kind == 2 && color.a < 0.5)
        discard;
    if (u_kind == 6 || u_kind == 7) {
        COLOR = vec4(color.rgb * u_kept + u_added, color.a);
        gl_FragDepth = 1.0;
        return;
    }
    float step = min(length(v_place) / u_haze_distance, 1.0) * 63.0;
    int low = int(step);
    float haze = mix(u_haze[low], u_haze[min(low + 1, 63)], fract(step));
    if (u_kind == 8)
        haze = 0.0;
    COLOR = vec4(mix(color.rgb, u_haze_color, haze) * u_kept + u_added, u_kind == 3 || u_kind == 5 || u_kind == 8 ? color.a * (1.0 - haze) : 1.0);
    gl_FragDepth = log2(max(v_depth * u_nearer, 0.0) * 16.0 + 1.0) / 32.0;
}
)";
const char *sky_vertex_source = R"(#version 330 core
layout(location = 0) in vec2 a_position;
uniform mat4 u_direction; // from clip space
out vec3 v_direction;
void main() {
    vec4 far = u_direction * vec4(a_position, 1.0, 1.0);
    v_direction = far.xyz;
    gl_Position = vec4(a_position, 0.0, 1.0);
}
)";
const char *sky_fragment_source = R"(#version 330 core
in vec3 v_direction;
uniform vec3 u_haze_color;
uniform vec3 u_ground;
uniform vec3 u_sky[10];
uniform float u_tangent;
uniform vec3 u_kept;
uniform vec3 u_added;
out vec4 COLOR;
void main() {
    float tangent = v_direction.y / max(length(v_direction.xz), 0.0001);
    float step = clamp(tangent / u_tangent, 0.0, 1.0) * 9.0;
    int low = int(step);
    vec3 color = tangent < 0.0 ? mix(u_haze_color, u_ground, min(-tangent * 8.0, 1.0))
                               : mix(u_sky[low], u_sky[min(low + 1, 9)], fract(step));
    COLOR = vec4(color * u_kept + u_added, 1.0);
}
)";
constexpr float max_anisotropy = 8;
} // namespace

struct TexturedView::Impl {
    GlFunctions gl;
    unsigned program = 0, sky_program = 0, array = 0, buffer = 0, corners = 0;
    Source source;
    struct Uploaded {
        unsigned name = 0;
        int size = 1;
    };
    std::map<std::uint32_t, Uploaded> textures;
    struct Range {
        TexturedList::Batch batch;
        unsigned mode = GL_TRIANGLES;
        int first = 0, count = 0;
        std::size_t source = 0; // 0: the list, otherwise a piece, from 1 on
    };
    std::vector<Range> ranges;
    struct Piece {
        std::shared_ptr<const TexturedList> list;
        unsigned buffer = 0;
        std::vector<Range> ranges;
    };
    std::vector<Piece> pieces;
    std::vector<TexturedVertex> vertices;
    bool smooth = true;

    explicit Impl(GlLoader loader) : gl(loader, false) {
        program = link(vertex_source, fragment_source);
        sky_program = link(sky_vertex_source, sky_fragment_source);
        gl.GenVertexArrays(1, &array);
        gl.BindVertexArray(array);
        gl.GenBuffers(1, &buffer);
        gl.GenBuffers(1, &corners);
        gl.Enable(GL_PROGRAM_POINT_SIZE);
    }
    ~Impl() {
        forget();
        for (const Piece &piece : pieces)
            gl.DeleteBuffers(1, &piece.buffer);
        gl.DeleteBuffers(1, &buffer);
        gl.DeleteBuffers(1, &corners);
        gl.DeleteVertexArrays(1, &array);
        gl.DeleteProgram(program);
        gl.DeleteProgram(sky_program);
    }
    void forget() {
        for (auto &[number, texture] : textures)
            if (texture.name)
                gl.DeleteTextures(1, &texture.name);
        textures.clear();
    }
    unsigned link(const char *vertex, const char *fragment) {
        const unsigned v = gl.compile(GL_VERTEX_SHADER, vertex);
        const unsigned f = gl.compile(GL_FRAGMENT_SHADER, fragment);
        const unsigned p = gl.CreateProgram();
        gl.AttachShader(p, v);
        gl.AttachShader(p, f);
        gl.LinkProgram(p);
        int ok = 0;
        gl.GetProgramiv(p, GL_LINK_STATUS, &ok);
        gl.DeleteShader(v);
        gl.DeleteShader(f);
        if (!ok)
            throw std::runtime_error("shader program does not link");
        return p;
    }
    std::vector<Range> fill(unsigned into, const TexturedList &list, unsigned usage) {
        std::vector<Range> filled;
        vertices.clear();
        const auto add = [&](const TexturedList::Batch &batch, unsigned mode,
                             const std::vector<TexturedVertex> &more) {
            if (more.empty())
                return;
            filled.push_back({batch, mode, int(vertices.size()), int(more.size()), 0});
            vertices.insert(vertices.end(), more.begin(), more.end());
        };
        for (const auto &[batch, triangles] : list.triangles)
            add(batch, GL_TRIANGLES, triangles);
        add({}, GL_LINES, list.lines);
        add({}, GL_POINTS, list.points);
        gl.BindBuffer(GL_ARRAY_BUFFER, into);
        gl.BufferData(GL_ARRAY_BUFFER, std::ptrdiff_t(vertices.size() * sizeof(TexturedVertex)),
                      vertices.data(), usage);
        return filled;
    }
    int uniform(const char *name) { return gl.GetUniformLocation(program, name); }

    const Uploaded &texture(std::uint32_t number) {
        const auto found = textures.find(number);
        if (found != textures.end())
            return found->second;
        return load(number, source ? source(number) : TextureImage{});
    }

    const Uploaded &load(std::uint32_t number, const TextureImage &image) {
        Uploaded &texture = textures[number];
        if (!texture.name)
            gl.GenTextures(1, &texture.name);
        gl.BindTexture(GL_TEXTURE_2D, texture.name);
        const std::uint8_t gray[] = {128, 128, 128, 255}; // for a texture that is missing
        const bool exists = image.size > 0;
        texture.size = exists ? image.size : 1;
        gl.TexImage2D(GL_TEXTURE_2D, 0, int(GL_RGBA), texture.size, texture.size, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, exists ? image.pixels.data() : gray);
        gl.GenerateMipmap(GL_TEXTURE_2D);
        const int wrap = int(image.repeats ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, int(GL_LINEAR_MIPMAP_LINEAR));
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, int(GL_LINEAR));
        // An extension that every card has. Elsewhere this is an error without effect.
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, int(max_anisotropy));
        gl.GetError();
        return texture;
    }

    void sky(const Mat4 &projection, const Mat4 &view, const Air &air) {
        // Back through the lens, then through the turn of the head.
        const double left = (projection[8] - 1) / projection[0],
                     right = (projection[8] + 1) / projection[0],
                     down = (projection[9] - 1) / projection[5],
                     up = (projection[9] + 1) / projection[5];
        Mat4 back{};
        for (std::size_t row = 0; row < 3; ++row) {
            // The view's rows are the eye's axes.
            const double x = view[4 * row], y = view[4 * row + 1], z = view[4 * row + 2];
            back[row] = float(x * (right - left) / 2);
            back[4 + row] = float(y * (up - down) / 2);
            back[12 + row] = float(x * (right + left) / 2 + y * (up + down) / 2 - z);
        }
        back[15] = 1;
        gl.Disable(GL_DEPTH_TEST);
        gl.UseProgram(sky_program);
        gl.UniformMatrix4fv(gl.GetUniformLocation(sky_program, "u_direction"), 1, 0, back.data());
        gl.Uniform3fv(gl.GetUniformLocation(sky_program, "u_haze_color"), 1, air.haze.data());
        gl.Uniform3fv(gl.GetUniformLocation(sky_program, "u_ground"), 1, air.ground.data());
        gl.Uniform3fv(gl.GetUniformLocation(sky_program, "u_sky"), int(air.sky.size()),
                      air.sky[0].data());
        gl.Uniform1f(gl.GetUniformLocation(sky_program, "u_tangent"), float(air.sky_tangent));
        gl.Uniform3fv(gl.GetUniformLocation(sky_program, "u_kept"), 1, air.kept.data());
        gl.Uniform3fv(gl.GetUniformLocation(sky_program, "u_added"), 1, air.added.data());
        static constexpr float square[] = {-1, -1, 1, -1, -1, 1, 1, 1};
        gl.BindBuffer(GL_ARRAY_BUFFER, corners);
        gl.BufferData(GL_ARRAY_BUFFER, sizeof square, square, GL_STREAM_DRAW);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, 0, 0, nullptr);
        gl.DisableVertexAttribArray(1);
        gl.DisableVertexAttribArray(2);
        gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
};

TexturedView::TexturedView(GlLoader loader) : impl_(std::make_unique<Impl>(loader)) {}
TexturedView::~TexturedView() = default;

void TexturedView::textures(Source source) {
    impl_->forget();
    impl_->source = std::move(source);
}

void TexturedView::replace(std::uint32_t texture, const TextureImage &image) {
    impl_->load(texture, image);
}

void TexturedView::upload(const TexturedList &list, const Pieces &pieces) {
    Impl &s = *impl_;
    std::vector<Impl::Piece> now;
    for (const auto &piece : pieces) {
        const auto known = std::ranges::find(s.pieces, piece, &Impl::Piece::list);
        if (known != s.pieces.end()) {
            now.push_back(std::move(*known));
            s.pieces.erase(known);
        } else
            now.push_back({piece, 0, {}});
    }
    // New ones take the buffers of those that are gone.
    for (Impl::Piece &piece : now) {
        if (piece.buffer)
            continue;
        if (s.pieces.empty())
            s.gl.GenBuffers(1, &piece.buffer);
        else {
            piece.buffer = s.pieces.back().buffer;
            s.pieces.pop_back();
        }
        piece.ranges = s.fill(piece.buffer, *piece.list, GL_STREAM_DRAW);
    }
    for (const Impl::Piece &piece : s.pieces)
        s.gl.DeleteBuffers(1, &piece.buffer);
    s.pieces = std::move(now);

    s.ranges = s.fill(s.buffer, list, GL_STREAM_DRAW);
    for (std::size_t i = 0; i < s.pieces.size(); ++i)
        for (Impl::Range range : s.pieces[i].ranges) {
            range.source = i + 1;
            s.ranges.push_back(range);
        }
    // By layer, what mixes last.
    const auto order = [](const Impl::Range &range) {
        const int when = range.mode == GL_LINES                      ? 1
                         : range.mode == GL_POINTS                   ? 2
                         : range.batch.layer >= TexturedList::shadow ? 3
                                                                     : 0;
        return std::pair(when, range.batch);
    };
    std::ranges::stable_sort(s.ranges, {}, order);
}

void TexturedView::draw(int x, int y, int width, int height, const Mat4 &projection,
                        const Mat4 &view, const Air &air, const Options &options,
                        std::span<const Mat4> places) {
    Impl &s = *impl_;
    GlFunctions &gl = s.gl;
    gl.Viewport(x, y, width, height);
    gl.Enable(GL_SCISSOR_TEST);
    gl.Scissor(x, y, width, height);
    gl.BindVertexArray(s.array);
    if (air.visible_sky)
        s.sky(projection, view, air);

    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LEQUAL);
    gl.Enable(GL_CULL_FACE);
    gl.FrontFace(GL_CW);
    gl.PolygonMode(GL_FRONT_AND_BACK, options.wireframe ? GL_LINE : GL_FILL);
    gl.UseProgram(s.program);
    gl.UniformMatrix4fv(s.uniform("u_projection"), 1, 0, projection.data());
    gl.Uniform1f(s.uniform("u_point"), projection[5] * float(height) / 2);
    gl.Uniform1fv(s.uniform("u_haze"), Air::steps, air.amount.data());
    gl.Uniform1f(s.uniform("u_haze_distance"), float(air.distance));
    gl.Uniform3fv(s.uniform("u_haze_color"), 1, air.haze.data());
    gl.Uniform3fv(s.uniform("u_kept"), 1, air.kept.data());
    gl.Uniform3fv(s.uniform("u_added"), 1, air.added.data());
    gl.Uniform1i(s.uniform("u_texture"), 0);
    const int u_kind = s.uniform("u_kind"), u_size = s.uniform("u_texture_size"),
              u_nearer = s.uniform("u_nearer"), u_view = s.uniform("u_view");
    const auto attribute = [&](unsigned index, int size, unsigned type, bool normalized,
                               std::size_t offset) {
        gl.EnableVertexAttribArray(index);
        gl.VertexAttribPointer(index, size, type, normalized, sizeof(TexturedVertex),
                               reinterpret_cast<const void *>(offset));
    };
    const auto choose = [&](std::size_t source) {
        const bool placed = source > 0 && source <= places.size();
        gl.UniformMatrix4fv(u_view, 1, 0,
                            (placed ? multiply(view, places[source - 1]) : view).data());
        gl.BindBuffer(GL_ARRAY_BUFFER, source ? s.pieces[source - 1].buffer : s.buffer);
        attribute(0, 3, GL_FLOAT, false, offsetof(TexturedVertex, x));
        attribute(1, 2, GL_FLOAT, false, offsetof(TexturedVertex, u));
        attribute(2, 4, GL_UNSIGNED_BYTE, true, offsetof(TexturedVertex, r));
    };
    std::optional<std::size_t> chosen;
    bool shadowed = false;
    gl.ActiveTexture(GL_TEXTURE0);
    for (const Impl::Range &range : s.ranges) {
        const TexturedList::Layer layer = range.batch.layer;
        if (chosen != range.source) {
            choose(range.source);
            chosen = range.source;
        }
        const bool textured = range.batch.texture != 0;
        int size = 1;
        if (textured) {
            const Impl::Uploaded &texture = s.texture(range.batch.texture);
            size = texture.size;
            gl.BindTexture(GL_TEXTURE_2D, texture.name);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                             int(options.smooth ? GL_LINEAR : GL_NEAREST));
        }
        gl.Uniform1f(u_size, float(size));
        gl.Uniform1i(u_kind,
                     range.mode == GL_POINTS         ? 4
                     : layer == TexturedList::beyond ? (textured ? 7 : 6)
                     : layer == TexturedList::shadow || (layer == TexturedList::glow && !textured)
                         ? 5
                     : !textured                    ? 0
                     : layer == TexturedList::solid ? 1
                     : layer == TexturedList::glow  ? 3
                     : layer == TexturedList::cloud ? 8
                                                    : 2);
        // A thousandth of the distance; the logarithm makes that the same everywhere.
        gl.Uniform1f(u_nearer, layer == TexturedList::decal    ? 0.999f
                               : layer == TexturedList::shadow ? 0.995f
                                                               : 1.0f);
        const bool once = layer == TexturedList::shadow;
        const bool mixes = layer >= TexturedList::shadow || layer == TexturedList::beyond;
        if (mixes) {
            gl.Enable(GL_BLEND);
            gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            gl.DepthMask(0);
        }
        if (once) {
            if (!shadowed) { // for all of them
                gl.ClearStencil(0);
                gl.Clear(GL_STENCIL_BUFFER_BIT);
                shadowed = true;
            }
            gl.Enable(GL_STENCIL_TEST);
            gl.StencilFunc(GL_EQUAL, 0, 0xff);
            gl.StencilOp(GL_KEEP, GL_KEEP, GL_INCR);
        }
        gl.DrawArrays(range.mode, range.first, range.count);
        if (once)
            gl.Disable(GL_STENCIL_TEST);
        if (mixes) {
            gl.Disable(GL_BLEND);
            gl.DepthMask(1);
        }
    }
    gl.PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gl.Disable(GL_CULL_FACE);
    gl.Disable(GL_DEPTH_TEST);
}

} // namespace jf2
