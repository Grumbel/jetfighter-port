// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gl_view.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>

// The few functions used are the ones OpenGL 3.3 core and OpenGL ES 2.0
// share, plus vertex array objects, which only the core profile requires.
// Declaring them here keeps the build free of a loader library.

namespace jf2 {
namespace {
constexpr unsigned GL_POINTS = 0, GL_LINES = 1, GL_TRIANGLES = 4;
constexpr unsigned GL_DEPTH_BUFFER_BIT = 0x100, GL_COLOR_BUFFER_BIT = 0x4000;
constexpr unsigned GL_LEQUAL = 0x203, GL_DEPTH_TEST = 0xb71, GL_SCISSOR_TEST = 0xc11;
constexpr unsigned GL_UNSIGNED_BYTE = 0x1401, GL_FLOAT = 0x1406, GL_RGBA = 0x1908;
constexpr unsigned GL_ARRAY_BUFFER = 0x8892, GL_STREAM_DRAW = 0x88e0;
constexpr unsigned GL_FRAGMENT_SHADER = 0x8b30, GL_VERTEX_SHADER = 0x8b31;
constexpr unsigned GL_COMPILE_STATUS = 0x8b81, GL_LINK_STATUS = 0x8b82;
constexpr unsigned GL_PROGRAM_POINT_SIZE = 0x8642;
constexpr unsigned GL_TRIANGLE_STRIP = 5, GL_TEXTURE_2D = 0xde1, GL_NEAREST = 0x2600;
constexpr unsigned GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801;
constexpr unsigned GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803;
constexpr unsigned GL_CLAMP_TO_EDGE = 0x812f, GL_TEXTURE0 = 0x84c0;

const char *vertex_source = R"(
IN vec3 a_position;
IN float a_size;
IN vec4 a_color;
IN float a_order;
uniform mat4 u_matrix;
uniform float u_point;
uniform float u_bias;
OUT vec4 v_color;
OUT vec3 v_place;
void main() {
    v_place = a_position;
    gl_Position = u_matrix * vec4(a_position, 1.0);
    gl_Position.z -= u_bias * a_order * gl_Position.w;
    gl_PointSize = max(1.0, a_size * u_point);
    v_color = a_color;
}
)";
const char *fragment_source = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#endif
IN vec4 v_color; // alpha 0: with haze
IN vec3 v_place;
uniform vec3 u_haze_color;
uniform vec2 u_haze[16]; // from this tangent of the elevation on, this much
void main() {
    float haze = 0.0;
    if (v_color.a < 0.5) {
        float tangent = v_place.y / max(length(v_place.xz), 0.001);
        for (int i = 0; i < 16; ++i)
            if (tangent > u_haze[i].x)
                haze = u_haze[i].y;
    }
    COLOR = vec4(mix(v_color.rgb, u_haze_color, haze), 1.0);
}
)";
const char *picture_vertex_source = R"(
IN vec2 a_position;
uniform mat4 u_place;
OUT vec2 v_place;
void main() {
    v_place = vec2(a_position.x + 1.0, 1.0 - a_position.y) * 0.5;
    gl_Position = u_place * vec4(a_position, 0.0, 1.0);
}
)";
const char *picture_fragment_source = R"(
IN vec2 v_place;
uniform sampler2D u_picture;
void main() {
    vec4 color = SAMPLE(u_picture, v_place);
    if (color.a < 0.5)
        discard;
    COLOR = color;
}
)";
} // namespace

struct GlView::Gl {
#define JF2_GL_FUNCTIONS(F)                                                                        \
    F(void, Viewport, int, int, int, int)                                                          \
    F(void, Scissor, int, int, int, int)                                                           \
    F(void, Enable, unsigned)                                                                      \
    F(void, Disable, unsigned)                                                                     \
    F(void, DepthFunc, unsigned)                                                                   \
    F(void, DepthMask, unsigned char)                                                              \
    F(void, ClearColor, float, float, float, float)                                                \
    F(void, Clear, unsigned)                                                                       \
    F(void, LineWidth, float)                                                                      \
    F(unsigned, CreateShader, unsigned)                                                            \
    F(void, ShaderSource, unsigned, int, const char *const *, const int *)                         \
    F(void, CompileShader, unsigned)                                                               \
    F(void, GetShaderiv, unsigned, unsigned, int *)                                                \
    F(void, GetShaderInfoLog, unsigned, int, int *, char *)                                        \
    F(void, DeleteShader, unsigned)                                                                \
    F(unsigned, CreateProgram)                                                                     \
    F(void, AttachShader, unsigned, unsigned)                                                      \
    F(void, BindAttribLocation, unsigned, unsigned, const char *)                                  \
    F(void, LinkProgram, unsigned)                                                                 \
    F(void, GetProgramiv, unsigned, unsigned, int *)                                               \
    F(void, DeleteProgram, unsigned)                                                               \
    F(void, UseProgram, unsigned)                                                                  \
    F(int, GetUniformLocation, unsigned, const char *)                                             \
    F(void, UniformMatrix4fv, int, int, unsigned char, const float *)                              \
    F(void, Uniform1f, int, float)                                                                 \
    F(void, Uniform2fv, int, int, const float *)                                                   \
    F(void, Uniform3fv, int, int, const float *)                                                   \
    F(void, GenBuffers, int, unsigned *)                                                           \
    F(void, DeleteBuffers, int, const unsigned *)                                                  \
    F(void, BindBuffer, unsigned, unsigned)                                                        \
    F(void, BufferData, unsigned, std::ptrdiff_t, const void *, unsigned)                          \
    F(void, EnableVertexAttribArray, unsigned)                                                     \
    F(void, VertexAttribPointer, unsigned, int, unsigned, unsigned char, int, const void *)        \
    F(void, DrawArrays, unsigned, int, int)                                                        \
    F(void, DisableVertexAttribArray, unsigned)                                                    \
    F(void, GenTextures, int, unsigned *)                                                          \
    F(void, DeleteTextures, int, const unsigned *)                                                 \
    F(void, ActiveTexture, unsigned)                                                               \
    F(void, BindTexture, unsigned, unsigned)                                                       \
    F(void, TexParameteri, unsigned, unsigned, int)                                                \
    F(void, TexImage2D, unsigned, int, int, int, int, int, unsigned, unsigned, const void *)       \
    F(void, ReadPixels, int, int, int, int, unsigned, unsigned, void *)
#define JF2_GL_CORE_FUNCTIONS(F)                                                                   \
    F(void, GenVertexArrays, int, unsigned *)                                                      \
    F(void, DeleteVertexArrays, int, const unsigned *)                                             \
    F(void, BindVertexArray, unsigned)
#define JF2_GL_DECLARE(result, name, ...) result (*name)(__VA_ARGS__) = nullptr;
    JF2_GL_FUNCTIONS(JF2_GL_DECLARE)
    JF2_GL_CORE_FUNCTIONS(JF2_GL_DECLARE)
#undef JF2_GL_DECLARE

    Gl(GlLoader loader, bool gles) {
#define JF2_GL_LOAD(result, name, ...)                                                             \
    name = reinterpret_cast<decltype(name)>(loader("gl" #name));                                   \
    if (!name)                                                                                     \
        throw std::runtime_error("OpenGL function gl" #name " is missing");
        JF2_GL_FUNCTIONS(JF2_GL_LOAD)
        if (!gles) {
            JF2_GL_CORE_FUNCTIONS(JF2_GL_LOAD)
        }
#undef JF2_GL_LOAD
    }

    unsigned compile(unsigned type, const std::string &source) {
        const unsigned shader = CreateShader(type);
        const char *text = source.c_str();
        ShaderSource(shader, 1, &text, nullptr);
        CompileShader(shader);
        int ok = 0;
        GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024]{};
            GetShaderInfoLog(shader, sizeof log, nullptr, log);
            throw std::runtime_error(std::string("shader: ") + log);
        }
        return shader;
    }
};

unsigned GlView::link(const char *vertex_text, const char *fragment_text,
                      std::span<const char *const> attributes) {
    const std::string core = "#version 330 core\n", es = "#version 100\n";
    const std::string vertex = gles_ ? es + "#define IN attribute\n#define OUT varying\n"
                                     : core + "#define IN in\n#define OUT out\n";
    const std::string fragment =
        gles_ ? es + "precision mediump float;\n#define IN varying\n#define COLOR gl_FragColor\n"
                     "#define SAMPLE texture2D\n"
              : core + "#define IN in\n#define SAMPLE texture\nout vec4 COLOR;\n";
    const unsigned v = gl_->compile(GL_VERTEX_SHADER, vertex + vertex_text);
    const unsigned f = gl_->compile(GL_FRAGMENT_SHADER, fragment + fragment_text);
    const unsigned program = gl_->CreateProgram();
    gl_->AttachShader(program, v);
    gl_->AttachShader(program, f);
    for (unsigned i = 0; i < attributes.size(); ++i)
        gl_->BindAttribLocation(program, i, attributes[i]);
    gl_->LinkProgram(program);
    int ok = 0;
    gl_->GetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
        throw std::runtime_error("shader program does not link");
    gl_->DeleteShader(v);
    gl_->DeleteShader(f);
    return program;
}

GlView::GlView(GlLoader loader, bool gles) : gl_(new Gl(loader, gles)), gles_(gles) {
    const char *const attributes[] = {"a_position", "a_size", "a_color", "a_order"};
    program_ = link(vertex_source, fragment_source, attributes);
    picture_program_ = link(picture_vertex_source, picture_fragment_source, {attributes, 1});
    u_matrix_ = gl_->GetUniformLocation(program_, "u_matrix");
    u_point_ = gl_->GetUniformLocation(program_, "u_point");
    u_bias_ = gl_->GetUniformLocation(program_, "u_bias");
    u_haze_ = gl_->GetUniformLocation(program_, "u_haze");
    u_haze_color_ = gl_->GetUniformLocation(program_, "u_haze_color");
    u_place_ = gl_->GetUniformLocation(picture_program_, "u_place");
    if (!gles_) {
        gl_->GenVertexArrays(1, &array_);
        gl_->BindVertexArray(array_);
        gl_->Enable(GL_PROGRAM_POINT_SIZE);
    }
    gl_->GenBuffers(1, &buffer_);
    gl_->GenBuffers(1, &corners_);
    gl_->GenTextures(1, &texture_);
    gl_->BindTexture(GL_TEXTURE_2D, texture_);
    gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl_->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

GlView::~GlView() {
    gl_->DeleteBuffers(1, &buffer_);
    gl_->DeleteBuffers(1, &corners_);
    if (!gles_)
        gl_->DeleteVertexArrays(1, &array_);
    gl_->DeleteProgram(program_);
    gl_->DeleteProgram(picture_program_);
    gl_->DeleteTextures(1, &texture_);
    delete gl_;
}

void GlView::clear(int x, int y, int width, int height, std::array<float, 3> color) {
    gl_->Enable(GL_SCISSOR_TEST);
    gl_->Scissor(x, y, width, height);
    gl_->DepthMask(1);
    gl_->ClearColor(color[0], color[1], color[2], 1);
    gl_->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void GlView::haze(std::array<std::uint8_t, 3> color, std::span<const HazeBand> bands) {
    for (std::size_t c = 0; c < 3; ++c)
        haze_color_[c] = float(color[c]) / 255;
    haze_.fill(1e9f); // never reached
    for (std::size_t i = 0; i < std::min(bands.size(), haze_.size() / 2); ++i) {
        haze_[2 * i] = float(bands[i].tangent);
        haze_[2 * i + 1] = float(bands[i].amount);
    }
}

void GlView::add(unsigned mode, std::span<const Vertex> vertices) {
    if (batches_.empty() || batches_.back().mode != mode)
        batches_.push_back({mode, int(vertices_.size()), 0});
    vertices_.insert(vertices_.end(), vertices.begin(), vertices.end());
    batches_.back().count += int(vertices.size());
}

// The ends of the line that is all to be seen of a polygon from its plane.
static std::optional<std::pair<Vec3, Vec3>> edge_on(std::span<const Vec3> v, const Vec3 &eye) {
    constexpr double pixel = 0.001; // about one in a window of usual size
    const Vec3 normal = cross(v[1] - v[0], v[2] - v[0]);
    const double size = length(normal);
    if (size == 0)
        return {};
    const double height = std::abs(dot(v[0] - eye, normal)) / size;
    for (const Vec3 &corner : v)
        if (height >= pixel * length(corner - eye))
            return {};
    std::pair<Vec3, Vec3> ends{v[0], v[1]};
    double widest = 2;
    for (std::size_t i = 0; i < v.size(); ++i)
        for (std::size_t j = i + 1; j < v.size(); ++j)
            if (const double cosine = dot(normalize(v[i] - eye), normalize(v[j] - eye));
                cosine < widest) {
                widest = cosine;
                ends = {v[i], v[j]};
            }
    return ends;
}

void GlView::upload(const DrawList &list, bool wireframe, const Vec3 *eye) {
    vertices_.clear();
    batches_.clear();
    std::uint32_t order = 0;
    for (const Primitive &p : list.primitives) {
        const auto &rgb = palette_[p.color];
        const std::uint8_t alpha = p.hazy ? 0 : 255;
        const auto vertex = [&](const Vec3 &v) {
            return Vertex{float(v.x), float(v.y), float(v.z), p.size,      rgb[0],
                          rgb[1],     rgb[2],     alpha,      float(order)};
        };
        const Vec3 *v = list.vertices.data() + p.first;
        ++order;
        switch (p.kind) {
        case Primitive::point: {
            const Vertex a[] = {vertex(v[0])};
            add(GL_POINTS, a);
            break;
        }
        case Primitive::line: {
            const Vertex a[] = {vertex(v[0]), vertex(v[1])};
            add(GL_LINES, a);
            break;
        }
        case Primitive::polygon:
            if (wireframe) {
                for (unsigned i = 0; i < p.count; ++i) {
                    const Vertex a[] = {vertex(v[i]), vertex(v[(i + 1) % p.count])};
                    add(GL_LINES, a);
                }
            } else
                for (unsigned i = 2; i < p.count; ++i) {
                    const Vertex a[] = {vertex(v[0]), vertex(v[i - 1]), vertex(v[i])};
                    add(GL_TRIANGLES, a);
                }
            if (const auto ends = eye && !wireframe && p.count >= 3 ? edge_on({v, p.count}, *eye)
                                                                    : std::nullopt) {
                const Vertex a[] = {vertex(ends->first), vertex(ends->second)};
                add(GL_LINES, a);
            }
            break;
        case Primitive::disc: {
            // Without the eye's direction here, three crossed circles stand in
            // for a ball. Smoke can fill the picture, so they need many corners.
            constexpr unsigned corners = 40;
            for (unsigned plane = 0; plane < 3; ++plane) {
                Vec3 rim[corners];
                for (unsigned i = 0; i < corners; ++i) {
                    const double t = 2 * std::numbers::pi * i / corners;
                    const double c = std::cos(t) * p.size, s = std::sin(t) * p.size;
                    rim[i] = v[0] + (plane == 0   ? Vec3{c, s, 0}
                                     : plane == 1 ? Vec3{0, c, s}
                                                  : Vec3{s, 0, c});
                }
                for (unsigned i = 2; i < corners; ++i) {
                    const Vertex a[] = {vertex(rim[0]), vertex(rim[i - 1]), vertex(rim[i])};
                    add(GL_TRIANGLES, a);
                }
            }
            break;
        }
        }
    }
    gl_->BindBuffer(GL_ARRAY_BUFFER, buffer_);
    gl_->BufferData(GL_ARRAY_BUFFER, std::ptrdiff_t(vertices_.size() * sizeof(Vertex)),
                    vertices_.data(), GL_STREAM_DRAW);
}

void GlView::draw(int x, int y, int width, int height, const Mat4 &matrix, const Options &options) {
    gl_->Viewport(x, y, width, height);
    gl_->Enable(GL_SCISSOR_TEST);
    gl_->Scissor(x, y, width, height);
    if (options.depth_test) {
        gl_->Enable(GL_DEPTH_TEST);
        gl_->DepthFunc(GL_LEQUAL);
    } else
        gl_->Disable(GL_DEPTH_TEST);
    gl_->LineWidth(gles_ ? options.line_width : 1.0f); // wide lines are gone from core
    gl_->UseProgram(program_);
    gl_->UniformMatrix4fv(u_matrix_, 1, 0, matrix.data());
    gl_->Uniform1f(u_point_, options.point_scale);
    gl_->Uniform2fv(u_haze_, int(haze_.size() / 2), haze_.data());
    gl_->Uniform3fv(u_haze_color_, 1, haze_color_.data());
    gl_->Uniform1f(u_bias_, options.depth_test ? 4e-7f : 0.0f);
    if (!gles_)
        gl_->BindVertexArray(array_);
    gl_->BindBuffer(GL_ARRAY_BUFFER, buffer_);
    const auto attribute = [&](unsigned index, int size, unsigned type, bool normalized,
                               std::size_t offset) {
        gl_->EnableVertexAttribArray(index);
        gl_->VertexAttribPointer(index, size, type, normalized, sizeof(Vertex),
                                 reinterpret_cast<const void *>(offset));
    };
    attribute(0, 3, GL_FLOAT, false, offsetof(Vertex, x));
    attribute(1, 1, GL_FLOAT, false, offsetof(Vertex, size));
    attribute(2, 4, GL_UNSIGNED_BYTE, true, offsetof(Vertex, r));
    attribute(3, 1, GL_FLOAT, false, offsetof(Vertex, order));
    for (const Batch &batch : batches_)
        gl_->DrawArrays(batch.mode, batch.first, batch.count);
}

void GlView::draw_picture(int x, int y, int width, int height,
                          std::span<const std::uint32_t> pixels, std::span<const std::uint8_t> hole,
                          int columns, int rows, const Mat4 &place) {
    const std::size_t count = std::size_t(columns) * std::size_t(rows);
    if (pixels.size() < count || (!hole.empty() && hole.size() < count))
        throw std::invalid_argument("the picture is too small");
    texels_.resize(count * 4);
    for (std::size_t i = 0; i < count; ++i) {
        texels_[4 * i] = std::uint8_t(pixels[i] >> 16);
        texels_[4 * i + 1] = std::uint8_t(pixels[i] >> 8);
        texels_[4 * i + 2] = std::uint8_t(pixels[i]);
        texels_[4 * i + 3] = !hole.empty() && hole[i] ? 0 : 255;
    }
    gl_->Viewport(x, y, width, height);
    gl_->Enable(GL_SCISSOR_TEST);
    gl_->Scissor(x, y, width, height);
    gl_->Disable(GL_DEPTH_TEST);
    gl_->UseProgram(picture_program_); // its sampler is at texture unit 0
    gl_->UniformMatrix4fv(u_place_, 1, 0, place.data());
    gl_->ActiveTexture(GL_TEXTURE0);
    gl_->BindTexture(GL_TEXTURE_2D, texture_);
    gl_->TexImage2D(GL_TEXTURE_2D, 0, int(GL_RGBA), columns, rows, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                    texels_.data());
    if (!gles_)
        gl_->BindVertexArray(array_);
    static constexpr float corners[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    gl_->BindBuffer(GL_ARRAY_BUFFER, corners_);
    gl_->BufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STREAM_DRAW);
    gl_->EnableVertexAttribArray(0);
    gl_->VertexAttribPointer(0, 2, GL_FLOAT, 0, 0, nullptr);
    for (unsigned i = 1; i < 4; ++i)
        gl_->DisableVertexAttribArray(i);
    gl_->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

std::vector<std::uint32_t> GlView::read_pixels(int width, int height) {
    std::vector<std::uint8_t> bytes(std::size_t(width) * std::size_t(height) * 4);
    gl_->ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, bytes.data());
    std::vector<std::uint32_t> pixels(std::size_t(width) * std::size_t(height));
    for (int row = 0; row < height; ++row)
        for (int column = 0; column < width; ++column) {
            const std::uint8_t *c = &bytes[std::size_t((height - 1 - row) * width + column) * 4];
            pixels[std::size_t(row * width + column)] =
                std::uint32_t(c[0]) << 16 | std::uint32_t(c[1]) << 8 | c[2];
        }
    return pixels;
}

Mat4 look_along(const Vec3 &eye, const Vec3 &forward, const Vec3 &up) {
    const Vec3 f = normalize(forward), l = normalize(cross(up, f)), u = cross(f, l);
    // x to the left and z forward becomes x right and z backward.
    const auto row = [&](const Vec3 &a, double sign, int i, Mat4 &m) {
        m[std::size_t(i)] = float(sign * a.x);
        m[std::size_t(4 + i)] = float(sign * a.y);
        m[std::size_t(8 + i)] = float(sign * a.z);
        m[std::size_t(12 + i)] = float(-sign * dot(a, eye));
    };
    Mat4 m{};
    row(l, -1, 0, m);
    row(u, 1, 1, m);
    row(f, -1, 2, m);
    m[15] = 1;
    return m;
}

Mat4 projection(double left, double right, double down, double up, double near_plane) {
    Mat4 m{};
    m[0] = float(2 / (right - left));
    m[5] = float(2 / (up - down));
    m[8] = float((right + left) / (right - left));
    m[9] = float((up + down) / (up - down));
    m[10] = -1;
    m[11] = -1;
    m[14] = float(-2 * near_plane);
    return m;
}

Mat4 multiply(const Mat4 &a, const Mat4 &b) {
    Mat4 m{};
    for (std::size_t c = 0; c < 4; ++c)
        for (std::size_t r = 0; r < 4; ++r)
            for (std::size_t k = 0; k < 4; ++k)
                m[4 * c + r] += a[4 * k + r] * b[4 * c + k];
    return m;
}

} // namespace jf2
