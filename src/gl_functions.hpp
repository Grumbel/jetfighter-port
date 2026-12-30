// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "gl_view.hpp"
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

// The few functions used are the ones OpenGL 3.3 core and OpenGL ES 2.0
// share, plus a few that the core profile and OpenGL ES 3.0 have.
// Declaring them here keeps the build free of a loader library.

namespace jf2 {

inline constexpr unsigned GL_POINTS = 0, GL_LINES = 1, GL_TRIANGLES = 4;
inline constexpr unsigned GL_STENCIL_BUFFER_BIT = 0x400, GL_STENCIL_TEST = 0xb90;
inline constexpr unsigned GL_EQUAL = 0x202, GL_KEEP = 0x1e00, GL_INCR = 0x1e02;
inline constexpr unsigned GL_DEPTH_BUFFER_BIT = 0x100, GL_COLOR_BUFFER_BIT = 0x4000;
inline constexpr unsigned GL_LEQUAL = 0x203, GL_DEPTH_TEST = 0xb71, GL_SCISSOR_TEST = 0xc11;
inline constexpr unsigned GL_UNSIGNED_BYTE = 0x1401, GL_FLOAT = 0x1406, GL_RGBA = 0x1908;
inline constexpr unsigned GL_ARRAY_BUFFER = 0x8892, GL_STREAM_DRAW = 0x88e0;
inline constexpr unsigned GL_STATIC_DRAW = 0x88e4;
inline constexpr unsigned GL_FRAGMENT_SHADER = 0x8b30, GL_VERTEX_SHADER = 0x8b31;
inline constexpr unsigned GL_COMPILE_STATUS = 0x8b81, GL_LINK_STATUS = 0x8b82;
inline constexpr unsigned GL_PROGRAM_POINT_SIZE = 0x8642;
inline constexpr unsigned GL_TRIANGLE_STRIP = 5, GL_TEXTURE_2D = 0xde1, GL_NEAREST = 0x2600;
inline constexpr unsigned GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801;
inline constexpr unsigned GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803;
inline constexpr unsigned GL_CLAMP_TO_EDGE = 0x812f, GL_TEXTURE0 = 0x84c0;
inline constexpr unsigned GL_BLEND = 0xbe2, GL_ONE = 1, GL_SRC_ALPHA = 0x302,
                          GL_ONE_MINUS_SRC_ALPHA = 0x303;
inline constexpr unsigned GL_CULL_FACE = 0xb44, GL_CW = 0x900, GL_REPEAT = 0x2901;
inline constexpr unsigned GL_LINEAR = 0x2601, GL_LINEAR_MIPMAP_LINEAR = 0x2703;
inline constexpr unsigned GL_TEXTURE_MAX_ANISOTROPY = 0x84fe, GL_FRONT_AND_BACK = 0x408;
inline constexpr unsigned GL_VERSION = 0x1f02;
inline constexpr unsigned GL_LINE = 0x1b01, GL_FILL = 0x1b02;
inline constexpr unsigned GL_FRAMEBUFFER = 0x8d40, GL_COLOR_ATTACHMENT0 = 0x8ce0;

struct GlFunctions {
#define JF2_GL_FUNCTIONS(F)                                                                        \
    F(void, Viewport, int, int, int, int)                                                          \
    F(void, Scissor, int, int, int, int)                                                           \
    F(void, Enable, unsigned)                                                                      \
    F(void, Disable, unsigned)                                                                     \
    F(void, DepthFunc, unsigned)                                                                   \
    F(void, ClearStencil, int)                                                                     \
    F(void, StencilFunc, unsigned, int, unsigned)                                                  \
    F(void, StencilOp, unsigned, unsigned, unsigned)                                               \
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
    F(void, Uniform1i, int, int)                                                                   \
    F(void, Uniform1fv, int, int, const float *)                                                   \
    F(void, BlendFunc, unsigned, unsigned)                                                         \
    F(void, FrontFace, unsigned)                                                                   \
    F(void, GenerateMipmap, unsigned)                                                              \
    F(const unsigned char *, GetString, unsigned)                                                  \
    F(unsigned, GetError)                                                                          \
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
    F(void, BindVertexArray, unsigned)                                                             \
    F(void, GenFramebuffers, int, unsigned *)                                                      \
    F(void, DeleteFramebuffers, int, const unsigned *)                                             \
    F(void, BindFramebuffer, unsigned, unsigned)                                                   \
    F(void, FramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int)
#define JF2_GL_DECLARE(result, name, ...) result (*name)(__VA_ARGS__) = nullptr;
    JF2_GL_FUNCTIONS(JF2_GL_DECLARE)
    JF2_GL_CORE_FUNCTIONS(JF2_GL_DECLARE)
#undef JF2_GL_DECLARE

    void (*PolygonMode)(unsigned, unsigned) = nullptr; // not in OpenGL ES
    const bool gles;

    // With OpenGL ES 2.0, those that need more are null.
    GlFunctions(GlLoader loader, bool with_es) : gles(with_es) {
#define JF2_GL_LOAD(result, name, ...)                                                             \
    name = reinterpret_cast<decltype(name)>(loader("gl" #name));                                   \
    if (!name)                                                                                     \
        throw std::runtime_error("OpenGL function gl" #name " is missing");
        JF2_GL_FUNCTIONS(JF2_GL_LOAD)
        // SDL may return functions that the context does not have.
        const auto version = reinterpret_cast<const char *>(GetString(GL_VERSION));
        if (gles && version && std::string_view(version).starts_with("OpenGL ES 2"))
            return;
        JF2_GL_CORE_FUNCTIONS(JF2_GL_LOAD)
        if (!gles)
            PolygonMode = reinterpret_cast<decltype(PolygonMode)>(loader("glPolygonMode"));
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

    // From one text for OpenGL 3.3 core and OpenGL ES 2.0, which say IN, OUT, SAMPLE and
    // COLOR. With SMOOTH there is fwidth().
    unsigned link(const char *vertex_text, const char *fragment_text,
                  std::span<const char *const> attributes) {
        const std::string core = "#version 330 core\n", es = "#version 100\n";
        const std::string vertex = gles ? es + "#define IN attribute\n#define OUT varying\n"
                                        : core + "#define IN in\n#define OUT out\n";
        const std::string fragment =
            gles
                ? es + "precision mediump float;\n#define IN varying\n#define COLOR gl_FragColor\n"
                       "#define SAMPLE texture2D\n"
                : core + "#define SMOOTH\n#define IN in\n#define SAMPLE texture\nout vec4 COLOR;\n";
        const unsigned v = compile(GL_VERTEX_SHADER, vertex + vertex_text);
        const unsigned f = compile(GL_FRAGMENT_SHADER, fragment + fragment_text);
        const unsigned program = CreateProgram();
        AttachShader(program, v);
        AttachShader(program, f);
        for (unsigned i = 0; i < attributes.size(); ++i)
            BindAttribLocation(program, i, attributes[i]);
        LinkProgram(program);
        int ok = 0;
        GetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
            throw std::runtime_error("shader program does not link");
        DeleteShader(v);
        DeleteShader(f);
        return program;
    }
};

} // namespace jf2
