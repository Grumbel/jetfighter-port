// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gl_view.hpp"
#include <cmath>
#include <cstddef>
#include <numbers>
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

const char *vertex_source = R"(
IN vec3 a_position;
IN float a_size;
IN vec4 a_color;
IN float a_order;
uniform mat4 u_matrix;
uniform float u_point;
uniform float u_bias;
OUT vec4 v_color;
void main() {
    gl_Position = u_matrix * vec4(a_position, 1.0);
    gl_Position.z -= u_bias * a_order * gl_Position.w;
    gl_PointSize = max(1.0, a_size * u_point);
    v_color = a_color;
}
)";
const char *fragment_source = R"(
IN vec4 v_color;
void main() { COLOR = v_color; }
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
    F(void, GenBuffers, int, unsigned *)                                                           \
    F(void, DeleteBuffers, int, const unsigned *)                                                  \
    F(void, BindBuffer, unsigned, unsigned)                                                        \
    F(void, BufferData, unsigned, std::ptrdiff_t, const void *, unsigned)                          \
    F(void, EnableVertexAttribArray, unsigned)                                                     \
    F(void, VertexAttribPointer, unsigned, int, unsigned, unsigned char, int, const void *)        \
    F(void, DrawArrays, unsigned, int, int)                                                        \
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

GlView::GlView(GlLoader loader, bool gles) : gl_(new Gl(loader, gles)), gles_(gles) {
    const std::string core = "#version 330 core\n", es = "#version 100\n";
    const std::string vertex = gles ? es + "#define IN attribute\n#define OUT varying\n"
                                    : core + "#define IN in\n#define OUT out\n";
    const std::string fragment =
        gles ? es + "precision mediump float;\n#define IN varying\n#define COLOR gl_FragColor\n"
             : core + "#define IN in\nout vec4 COLOR;\n";
    const unsigned v = gl_->compile(GL_VERTEX_SHADER, vertex + vertex_source);
    const unsigned f = gl_->compile(GL_FRAGMENT_SHADER, fragment + fragment_source);
    program_ = gl_->CreateProgram();
    gl_->AttachShader(program_, v);
    gl_->AttachShader(program_, f);
    const char *attributes[] = {"a_position", "a_size", "a_color", "a_order"};
    for (unsigned i = 0; i < 4; ++i)
        gl_->BindAttribLocation(program_, i, attributes[i]);
    gl_->LinkProgram(program_);
    int ok = 0;
    gl_->GetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok)
        throw std::runtime_error("shader program does not link");
    gl_->DeleteShader(v);
    gl_->DeleteShader(f);
    u_matrix_ = gl_->GetUniformLocation(program_, "u_matrix");
    u_point_ = gl_->GetUniformLocation(program_, "u_point");
    u_bias_ = gl_->GetUniformLocation(program_, "u_bias");
    if (!gles_) {
        gl_->GenVertexArrays(1, &array_);
        gl_->BindVertexArray(array_);
        gl_->Enable(GL_PROGRAM_POINT_SIZE);
    }
    gl_->GenBuffers(1, &buffer_);
}

GlView::~GlView() {
    gl_->DeleteBuffers(1, &buffer_);
    if (!gles_)
        gl_->DeleteVertexArrays(1, &array_);
    gl_->DeleteProgram(program_);
    delete gl_;
}

void GlView::clear(int x, int y, int width, int height, std::array<float, 3> color) {
    gl_->Enable(GL_SCISSOR_TEST);
    gl_->Scissor(x, y, width, height);
    gl_->DepthMask(1);
    gl_->ClearColor(color[0], color[1], color[2], 1);
    gl_->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void GlView::add(unsigned mode, std::span<const Vertex> vertices) {
    if (batches_.empty() || batches_.back().mode != mode)
        batches_.push_back({mode, int(vertices_.size()), 0});
    vertices_.insert(vertices_.end(), vertices.begin(), vertices.end());
    batches_.back().count += int(vertices.size());
}

void GlView::upload(const DrawList &list, bool wireframe) {
    vertices_.clear();
    batches_.clear();
    std::uint32_t order = 0;
    for (const Primitive &p : list.primitives) {
        const auto &rgb = palette_[p.color];
        const auto vertex = [&](const Vec3 &v) {
            return Vertex{float(v.x), float(v.y), float(v.z), p.size,      rgb[0],
                          rgb[1],     rgb[2],     255,        float(order)};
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
            break;
        case Primitive::disc: {
            // Without the eye's direction here, three crossed octagons stand
            // in for a ball.
            constexpr unsigned corners = 12;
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
