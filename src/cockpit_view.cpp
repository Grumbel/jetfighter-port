// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cockpit_view.hpp"
#include "gl_functions.hpp"
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace jf2 {
namespace {
const char *vertex_source = R"(
IN vec3 a_position;
IN vec3 a_normal;
IN vec4 a_color;
IN vec2 a_texel;
uniform mat4 u_matrix;
uniform mat4 u_part;
OUT vec3 v_place;
OUT vec3 v_normal;
OUT vec4 v_color;
OUT vec2 v_texel;
void main() {
    vec4 place = u_part * vec4(a_position, 1.0);
    gl_Position = u_matrix * place;
    v_place = place.xyz;
    v_normal = a_normal;
    v_color = a_color;
    v_texel = a_texel;
}
)";
const char *fragment_source = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#endif
IN vec3 v_place;
IN vec3 v_normal;
IN vec4 v_color; // alpha 0: a place of the picture
IN vec2 v_texel;
uniform sampler2D u_picture;
uniform vec3 u_eye;
uniform vec3 u_ambient;
uniform vec3 u_sun;
uniform float u_opacity;
void main() {
    if (v_color.a < 0.5) {
        vec2 texel = v_texel;
#ifdef SMOOTH
        // Sharp pixels, whose edges are as wide as one of the screen.
        vec2 seam = floor(texel + 0.5);
        texel = seam + clamp((texel - seam) / max(fwidth(texel), 0.0001), -0.5, 0.5);
#endif
        COLOR = vec4(SAMPLE(u_picture, texel / vec2(320.0, 200.0)).rgb, 1.0);
        return;
    }
    vec3 color = v_color.rgb;
    if (v_texel.x >= 0.0) {
        // Two grays in turn, as the original paints its metal.
        vec2 wave = sin(v_texel * 3.14159265);
        float grain = clamp(wave.x * wave.y * 3.0, -1.0, 1.0);
#ifdef SMOOTH
        vec2 size = fwidth(v_texel);
        grain *= clamp(1.6 - 2.0 * max(size.x, size.y), 0.0, 1.0);
#endif
        color *= 1.0 + 0.11 * grain;
    }
#ifdef SMOOTH
    else {
        // Rough paint, as long as its grains are larger than a pixel.
        vec3 cell = v_place * 700.0;
        vec3 size = fwidth(cell);
        float rough = fract(sin(dot(floor(cell), vec3(12.9898, 78.233, 37.719))) * 43758.5453);
        color *= 1.0 + 0.06 * (rough - 0.5) * clamp(1.5 - max(size.x, max(size.y, size.z)), 0.0, 1.0);
    }
#endif
    vec3 normal = normalize(v_normal), to_eye = normalize(u_eye - v_place);
    if (dot(normal, to_eye) < 0.0)
        normal = -normal;
    vec3 light = u_ambient * (0.75 + 0.25 * normal.y) + vec3(max(dot(normal, u_sun), 0.0));
    vec3 seen = color * light;
    if (v_texel.y < -1.5) {
        // The bright sky and the sun on the metal.
        vec3 mirrored = reflect(-to_eye, normal);
        float sky = smoothstep(0.35, 0.95, mirrored.y);
        float sun = pow(max(dot(mirrored, normalize(u_sun + vec3(0.0, 0.0001, 0.0))), 0.0), 24.0);
        seen += color * u_ambient * sky * 0.45 + vec3(sun * length(u_sun) * 0.35);
    }
    COLOR = vec4(min(seen, 1.0), u_opacity);
}
)";
constexpr Mat4 unmoved{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
} // namespace

struct CockpitView::Gl : GlFunctions {
    struct Part {
        unsigned buffer = 0;
        int count = 0;
    };
    Part hull, round, flat, seat, stick, throttle, glass;
    unsigned program = 0, array = 0, texture = 0;
    int u_matrix = -1, u_part = -1, u_eye = -1, u_ambient = -1, u_sun = -1, u_opacity = -1;
    std::vector<std::uint8_t> texels;

    Gl(GlLoader loader, bool with_es) : GlFunctions(loader, with_es) {
        const char *const attributes[] = {"a_position", "a_normal", "a_color", "a_texel"};
        program = link(vertex_source, fragment_source, attributes);
        u_matrix = GetUniformLocation(program, "u_matrix");
        u_part = GetUniformLocation(program, "u_part");
        u_eye = GetUniformLocation(program, "u_eye");
        u_ambient = GetUniformLocation(program, "u_ambient");
        u_sun = GetUniformLocation(program, "u_sun");
        u_opacity = GetUniformLocation(program, "u_opacity");
        if (GenVertexArrays)
            GenVertexArrays(1, &array);
        fill(hull, cockpit::hull());
        fill(round, cockpit::instruments(cockpit::Panel::round));
        fill(flat, cockpit::instruments(cockpit::Panel::flat));
        fill(seat, cockpit::seat());
        fill(stick, cockpit::stick());
        fill(throttle, cockpit::throttle());
        fill(glass, cockpit::glass());
        GenTextures(1, &texture);
        BindTexture(GL_TEXTURE_2D, texture);
        // Without the shader's smooth edges the pixels stay square this way.
        const int filter = int(gles ? GL_NEAREST : GL_LINEAR);
        TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, int(GL_CLAMP_TO_EDGE));
        TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, int(GL_CLAMP_TO_EDGE));
    }
    ~Gl() {
        for (const Part *part : {&hull, &round, &flat, &seat, &stick, &throttle, &glass})
            DeleteBuffers(1, &part->buffer);
        if (array)
            DeleteVertexArrays(1, &array);
        DeleteTextures(1, &texture);
        DeleteProgram(program);
    }
    void fill(Part &part, const cockpit::Mesh &mesh) {
        GenBuffers(1, &part.buffer);
        BindBuffer(GL_ARRAY_BUFFER, part.buffer);
        BufferData(GL_ARRAY_BUFFER, std::ptrdiff_t(mesh.size() * sizeof(cockpit::Vertex)),
                   mesh.data(), GL_STATIC_DRAW);
        part.count = int(mesh.size());
    }
    void draw(const Part &part, const Mat4 &place = unmoved) {
        using cockpit::Vertex;
        UniformMatrix4fv(u_part, 1, 0, place.data());
        BindBuffer(GL_ARRAY_BUFFER, part.buffer);
        const auto attribute = [&](unsigned index, int size, unsigned type, bool normalized,
                                   std::size_t offset) {
            EnableVertexAttribArray(index);
            VertexAttribPointer(index, size, type, normalized, sizeof(Vertex),
                                reinterpret_cast<const void *>(offset));
        };
        attribute(0, 3, GL_FLOAT, false, offsetof(Vertex, x));
        attribute(1, 3, GL_FLOAT, false, offsetof(Vertex, normal_x));
        attribute(2, 4, GL_UNSIGNED_BYTE, true, offsetof(Vertex, r));
        attribute(3, 2, GL_FLOAT, false, offsetof(Vertex, column));
        DrawArrays(GL_TRIANGLES, 0, part.count);
    }
};

CockpitView::CockpitView(GlLoader loader, bool gles) : gl_(std::make_unique<Gl>(loader, gles)) {
    picture(std::vector<std::uint32_t>(std::size_t(columns * rows)));
}

CockpitView::~CockpitView() = default;

void CockpitView::picture(std::span<const std::uint32_t> pixels) {
    const auto count = std::size_t(columns * rows);
    if (pixels.size() < count)
        throw std::invalid_argument("the picture is too small");
    auto &texels = gl_->texels;
    texels.resize(count * 4);
    for (std::size_t i = 0; i < count; ++i) {
        for (unsigned k = 0; k < 3; ++k)
            texels[4 * i + k] = std::uint8_t(pixels[i] >> (16 - 8 * k));
        texels[4 * i + 3] = 255;
    }
    gl_->ActiveTexture(GL_TEXTURE0);
    gl_->BindTexture(GL_TEXTURE_2D, gl_->texture);
    gl_->TexImage2D(GL_TEXTURE_2D, 0, int(GL_RGBA), columns, rows, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                    texels.data());
}

void CockpitView::draw(int x, int y, int width, int height, const Mat4 &matrix, const Vec3 &eye,
                       const Look &look) {
    Gl &gl = *gl_;
    gl.Viewport(x, y, width, height);
    gl.Enable(GL_SCISSOR_TEST);
    gl.Scissor(x, y, width, height);
    gl.DepthMask(1);
    gl.Clear(GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LEQUAL);
    gl.UseProgram(gl.program); // its sampler is at texture unit 0
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D, gl.texture);
    if (gl.array)
        gl.BindVertexArray(gl.array);
    const auto vector = [&](int uniform, const Vec3 &v) {
        const float value[] = {float(v.x), float(v.y), float(v.z)};
        gl.Uniform3fv(uniform, 1, value);
    };
    gl.UniformMatrix4fv(gl.u_matrix, 1, 0, matrix.data());
    vector(gl.u_eye, eye);
    vector(gl.u_sun, look.sun);
    gl.Uniform3fv(gl.u_ambient, 1, look.ambient.data());
    gl.Uniform1f(gl.u_opacity, 1);
    gl.draw(gl.hull);
    gl.draw(look.panel == cockpit::Panel::flat ? gl.flat : gl.round);
    if (look.seat)
        gl.draw(gl.seat);
    gl.draw(gl.stick, cockpit::stick_place(look.roll, look.pitch));
    gl.draw(gl.throttle, cockpit::throttle_place(look.throttle));
    gl.Enable(GL_BLEND);
    gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl.Uniform1f(gl.u_opacity, 0.06f);
    gl.draw(gl.glass);
    gl.Disable(GL_BLEND);
    gl.Disable(GL_DEPTH_TEST);
}

} // namespace jf2
