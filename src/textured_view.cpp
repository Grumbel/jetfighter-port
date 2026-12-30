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
const char *vertex_source = R"(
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
const char *fragment_source = R"(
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
const char *sky_vertex_source = R"(
layout(location = 0) in vec2 a_position;
uniform mat4 u_direction; // from clip space
out vec3 v_direction;
void main() {
    vec4 far = u_direction * vec4(a_position, 1.0, 1.0);
    v_direction = far.xyz;
    gl_Position = vec4(a_position, 0.0, 1.0);
}
)";
const char *sky_fragment_source = R"(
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
const char *overlay_vertex_source = R"(
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_color;
uniform mat4 u_place;
out vec4 v_color;
void main() {
    gl_Position = u_place * vec4(a_position, 0.0, 1.0);
    v_color = a_color;
}
)";
const char *overlay_fragment_source = R"(
in vec4 v_color;
out vec4 COLOR;
void main() {
    COLOR = v_color;
}
)";
const char *stroke_vertex_source = R"(
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec2 a_local;
layout(location = 2) in vec2 a_params;
layout(location = 3) in vec4 a_color;
uniform mat4 u_place;
out vec2 v_local;
out vec2 v_params;
out vec4 v_color;
void main() {
    gl_Position = u_place * vec4(a_position, 0.0, 1.0);
    v_local = a_local;
    v_params = a_params;
    v_color = a_color;
}
)";
const char *stroke_fragment_source = R"(
in vec2 v_local;
in vec2 v_params;
in vec4 v_color;
out vec4 COLOR;
void main() {
    float dx = max(abs(v_local.x) - v_params.x, 0.0);
    float d = length(vec2(dx, v_local.y));
    float aa = max(fwidth(d), 0.65);
    float cov = clamp((v_params.y - d) / aa + 0.5, 0.0, 1.0);
    if (cov <= 0.0)
        discard;
    COLOR = vec4(v_color.rgb, v_color.a * cov);
}
)";
const char *blit_vertex_source = R"(
layout(location = 0) in vec2 a_position;
out vec2 v_texel;
void main() {
    v_texel = a_position * 0.5 + 0.5;
    gl_Position = vec4(a_position, 0.0, 1.0);
}
)";
const char *blit_fragment_source = R"(
in vec2 v_texel;
uniform sampler2D u_texture;
out vec4 COLOR;
void main() {
    COLOR = texture(u_texture, v_texel);
}
)";
constexpr float max_anisotropy = 8;
} // namespace

struct TexturedView::Impl {
    GlFunctions gl;
    unsigned program = 0, sky_program = 0, overlay_program = 0, stroke_program = 0,
             blit_program = 0, array = 0, buffer = 0, corners = 0, overlay_buffer = 0,
             stroke_buffer = 0, fbo = 0, base_texture = 0;
    struct OverlayVertex {
        float x, y;
        std::uint8_t r, g, b, a;
    };
    struct StrokeVertex {
        float x, y;
        float u, v;
        float half_len, half_w;
        std::uint8_t r, g, b, a;
    };
    std::vector<OverlayVertex> overlay_vertices;
    std::vector<StrokeVertex> stroke_vertices;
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

    Impl(GlLoader loader, bool gles) : gl(loader, gles) {
        if (!gl.GenVertexArrays || !gl.GenFramebuffers)
            throw std::runtime_error("textures need OpenGL ES 3.0");
        program = link(vertex_source, fragment_source);
        sky_program = link(sky_vertex_source, sky_fragment_source);
        overlay_program = link(overlay_vertex_source, overlay_fragment_source);
        stroke_program = link(stroke_vertex_source, stroke_fragment_source);
        blit_program = link(blit_vertex_source, blit_fragment_source);
        gl.GenVertexArrays(1, &array);
        gl.BindVertexArray(array);
        gl.GenBuffers(1, &buffer);
        gl.GenBuffers(1, &corners);
        gl.GenBuffers(1, &overlay_buffer);
        gl.GenBuffers(1, &stroke_buffer);
        gl.GenFramebuffers(1, &fbo);
        gl.GenTextures(1, &base_texture);
        if (!gles)
            gl.Enable(GL_PROGRAM_POINT_SIZE);
    }
    ~Impl() {
        forget();
        for (const Piece &piece : pieces)
            gl.DeleteBuffers(1, &piece.buffer);
        gl.DeleteTextures(1, &base_texture);
        gl.DeleteFramebuffers(1, &fbo);
        gl.DeleteBuffers(1, &stroke_buffer);
        gl.DeleteBuffers(1, &overlay_buffer);
        gl.DeleteBuffers(1, &buffer);
        gl.DeleteBuffers(1, &corners);
        gl.DeleteVertexArrays(1, &array);
        gl.DeleteProgram(blit_program);
        gl.DeleteProgram(stroke_program);
        gl.DeleteProgram(overlay_program);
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
        const std::string version = gl.gles ? "#version 300 es\nprecision highp float;\n"
                                              "precision highp int;\n"
                                            : "#version 330 core\n";
        const unsigned v = gl.compile(GL_VERTEX_SHADER, version + vertex);
        const unsigned f = gl.compile(GL_FRAGMENT_SHADER, version + fragment);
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

TexturedView::TexturedView(GlLoader loader, bool gles)
    : impl_(std::make_unique<Impl>(loader, gles)) {}
TexturedView::~TexturedView() = default;

void TexturedView::textures(Source source) {
    impl_->forget();
    impl_->source = std::move(source);
}

void TexturedView::replace(std::uint32_t texture, const TextureImage &image) {
    impl_->load(texture, image);
}

void TexturedView::composite(std::uint32_t number, const TextureImage &base, const Overlay &overlay,
                             int scale) {
    if (base.size <= 0 || scale < 1) {
        replace(number, base);
        return;
    }
    Impl &s = *impl_;
    GlFunctions &gl = s.gl;
    const int target_size = std::min(base.size * scale, 2048);
    Impl::Uploaded &dst = s.textures[number];
    if (!dst.name)
        gl.GenTextures(1, &dst.name);
    dst.size = base.size; // UV coordinates in the model stay in base texels
    gl.BindTexture(GL_TEXTURE_2D, dst.name);
    gl.TexImage2D(GL_TEXTURE_2D, 0, int(GL_RGBA), target_size, target_size, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, nullptr);
    const int wrap = int(base.repeats ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, int(GL_LINEAR_MIPMAP_LINEAR));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, int(GL_LINEAR));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, int(max_anisotropy));

    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D, s.base_texture);
    gl.TexImage2D(GL_TEXTURE_2D, 0, int(GL_RGBA), base.size, base.size, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, base.pixels.data());
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, int(GL_CLAMP_TO_EDGE));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, int(GL_CLAMP_TO_EDGE));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, int(GL_NEAREST));
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, int(GL_NEAREST));

    gl.BindFramebuffer(GL_FRAMEBUFFER, s.fbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst.name, 0);
    gl.Viewport(0, 0, target_size, target_size);
    gl.Disable(GL_SCISSOR_TEST);
    gl.Disable(GL_DEPTH_TEST);
    gl.Disable(GL_CULL_FACE);
    gl.Disable(GL_BLEND);
    gl.UseProgram(s.blit_program);
    gl.Uniform1i(gl.GetUniformLocation(s.blit_program, "u_texture"), 0);
    gl.BindVertexArray(s.array);
    static constexpr float square[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    gl.BindBuffer(GL_ARRAY_BUFFER, s.corners);
    gl.BufferData(GL_ARRAY_BUFFER, sizeof square, square, GL_STREAM_DRAW);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, GL_FLOAT, false, 0, nullptr);
    gl.DisableVertexAttribArray(1);
    gl.DisableVertexAttribArray(2);
    gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // Flip Y so overlay row 0 aligns with base pixel row 0 (texture v = 0).
    static constexpr Mat4 flip_y{1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    draw_overlay(0, 0, target_size, target_size, overlay, false, true, flip_y, 0.38f);

    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.BindTexture(GL_TEXTURE_2D, dst.name);
    gl.GenerateMipmap(GL_TEXTURE_2D);
    gl.GetError();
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
    if (gl.PolygonMode)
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
    if (gl.PolygonMode)
        gl.PolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gl.Disable(GL_CULL_FACE);
    gl.Disable(GL_DEPTH_TEST);
}

void TexturedView::draw_overlay(int x, int y, int width, int height, const Overlay &overlay,
                                bool flares, bool hud, const Mat4 &place, float min_half_px) {
    if (overlay.width <= 0 || overlay.height <= 0 || width <= 0 || height <= 0)
        return;
    const bool has_flares = flares && !overlay.polygons.empty();
    const bool has_hud =
        hud && (!overlay.rects.empty() || !overlay.shapes.empty() || !overlay.lines.empty());
    if (!has_flares && !has_hud)
        return;
    Impl &s = *impl_;
    GlFunctions &gl = s.gl;
    const float sx = 2.0f / float(overlay.width), sy = 2.0f / float(overlay.height);
    const auto ndc_x = [&](float px) { return px * sx - 1.0f; };
    const auto ndc_y = [&](float py) { return 1.0f - py * sy; };
    const auto push = [&](float px, float py, const std::array<std::uint8_t, 4> &c) {
        s.overlay_vertices.push_back({ndc_x(px), ndc_y(py), c[0], c[1], c[2], c[3]});
    };
    const auto push_polygons = [&](const std::vector<Overlay::Polygon> &polys) {
        for (const Overlay::Polygon &poly : polys) {
            if (poly.corners.size() < 3)
                continue;
            for (std::size_t i = 2; i < poly.corners.size(); ++i) {
                push(poly.corners[0][0], poly.corners[0][1], poly.color);
                push(poly.corners[i - 1][0], poly.corners[i - 1][1], poly.color);
                push(poly.corners[i][0], poly.corners[i][1], poly.color);
            }
        }
    };
    s.overlay_vertices.clear();
    s.stroke_vertices.clear();
    if (has_flares)
        push_polygons(overlay.polygons);
    if (has_hud) {
        push_polygons(overlay.shapes);
        for (const Overlay::Rect &r : overlay.rects) {
            const float x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
            push(x0, y0, r.color);
            push(x1, y0, r.color);
            push(x1, y1, r.color);
            push(x0, y0, r.color);
            push(x1, y1, r.color);
            push(x0, y1, r.color);
        }
        // Compute vector strokes in square output-pixel space (width x height)
        // with analytical capsule-SDF anti-aliasing so diagonal lines, rings,
        // ticks, and stroke-font glyphs have uniform crisp thickness at any
        // resolution or aspect ratio.
        const float px_x = float(width) / float(overlay.width);
        const float px_y = float(height) / float(overlay.height);
        const float base_half_px =
            min_half_px > 0.0f
                ? std::max(min_half_px * px_y, 0.85f)
                : std::clamp(float(height) / 900.0f, 0.70f, 1.65f);
        const float feather = 1.0f;
        const auto push_stroke = [&](float px, float py, float u, float v, float half_len,
                                     float half_w, const std::array<std::uint8_t, 4> &c) {
            s.stroke_vertices.push_back({px * (2.0f / float(width)) - 1.0f,
                                         1.0f - py * (2.0f / float(height)), u, v, half_len,
                                         half_w, c[0], c[1], c[2], c[3]});
        };
        for (const Overlay::Line &line : overlay.lines) {
            const float x0 = line.x0 * px_x, y0 = line.y0 * px_y;
            const float x1 = line.x1 * px_x, y1 = line.y1 * px_y;
            const float dx = x1 - x0, dy = y1 - y0;
            const float len = std::hypot(dx, dy);
            const float half_len = len * 0.5f;
            const float half_w = std::max(base_half_px * line.weight, 0.55f);
            const float pad = half_w + feather;
            const float tx = len > 1e-4f ? dx / len : 1.0f;
            const float ty = len > 1e-4f ? dy / len : 0.0f;
            const float nx = -ty, ny = tx;
            const float mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
            const float u_ext = half_len + pad;
            const float ax = mx - tx * u_ext, ay = my - ty * u_ext;
            const float bx = mx + tx * u_ext, by = my + ty * u_ext;
            push_stroke(ax - nx * pad, ay - ny * pad, -u_ext, -pad, half_len, half_w, line.color);
            push_stroke(ax + nx * pad, ay + ny * pad, -u_ext, pad, half_len, half_w, line.color);
            push_stroke(bx + nx * pad, by + ny * pad, u_ext, pad, half_len, half_w, line.color);
            push_stroke(ax - nx * pad, ay - ny * pad, -u_ext, -pad, half_len, half_w, line.color);
            push_stroke(bx + nx * pad, by + ny * pad, u_ext, pad, half_len, half_w, line.color);
            push_stroke(bx - nx * pad, by - ny * pad, u_ext, -pad, half_len, half_w, line.color);
        }
    }
    if (s.overlay_vertices.empty() && s.stroke_vertices.empty())
        return;
    gl.Viewport(x, y, width, height);
    gl.Enable(GL_SCISSOR_TEST);
    gl.Scissor(x, y, width, height);
    gl.Disable(GL_DEPTH_TEST);
    gl.Disable(GL_CULL_FACE);
    gl.Enable(GL_BLEND);
    gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl.BindVertexArray(s.array);
    if (!s.overlay_vertices.empty()) {
        gl.UseProgram(s.overlay_program);
        gl.UniformMatrix4fv(gl.GetUniformLocation(s.overlay_program, "u_place"), 1, 0,
                            place.data());
        gl.BindBuffer(GL_ARRAY_BUFFER, s.overlay_buffer);
        gl.BufferData(GL_ARRAY_BUFFER,
                      std::ptrdiff_t(s.overlay_vertices.size() * sizeof(Impl::OverlayVertex)),
                      s.overlay_vertices.data(), GL_STREAM_DRAW);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, false, sizeof(Impl::OverlayVertex),
                               reinterpret_cast<const void *>(offsetof(Impl::OverlayVertex, x)));
        gl.EnableVertexAttribArray(1);
        gl.VertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, true, sizeof(Impl::OverlayVertex),
                               reinterpret_cast<const void *>(offsetof(Impl::OverlayVertex, r)));
        gl.DisableVertexAttribArray(2);
        gl.DisableVertexAttribArray(3);
        gl.DrawArrays(GL_TRIANGLES, 0, int(s.overlay_vertices.size()));
    }
    if (!s.stroke_vertices.empty()) {
        gl.UseProgram(s.stroke_program);
        gl.UniformMatrix4fv(gl.GetUniformLocation(s.stroke_program, "u_place"), 1, 0, place.data());
        gl.BindBuffer(GL_ARRAY_BUFFER, s.stroke_buffer);
        gl.BufferData(GL_ARRAY_BUFFER,
                      std::ptrdiff_t(s.stroke_vertices.size() * sizeof(Impl::StrokeVertex)),
                      s.stroke_vertices.data(), GL_STREAM_DRAW);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, false, sizeof(Impl::StrokeVertex),
                               reinterpret_cast<const void *>(offsetof(Impl::StrokeVertex, x)));
        gl.EnableVertexAttribArray(1);
        gl.VertexAttribPointer(1, 2, GL_FLOAT, false, sizeof(Impl::StrokeVertex),
                               reinterpret_cast<const void *>(offsetof(Impl::StrokeVertex, u)));
        gl.EnableVertexAttribArray(2);
        gl.VertexAttribPointer(
            2, 2, GL_FLOAT, false, sizeof(Impl::StrokeVertex),
            reinterpret_cast<const void *>(offsetof(Impl::StrokeVertex, half_len)));
        gl.EnableVertexAttribArray(3);
        gl.VertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, true, sizeof(Impl::StrokeVertex),
                               reinterpret_cast<const void *>(offsetof(Impl::StrokeVertex, r)));
        gl.DrawArrays(GL_TRIANGLES, 0, int(s.stroke_vertices.size()));
        gl.DisableVertexAttribArray(3);
    }
    gl.Disable(GL_BLEND);
}

} // namespace jf2
