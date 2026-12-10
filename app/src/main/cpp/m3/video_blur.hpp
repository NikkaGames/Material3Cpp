#pragma once

#include <m3/vid_hdr.hpp>
#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace m3::detail {

// Map the decoder's bottom-up coded texture to upright, top-down coordinates.
// The same mapping takes upright coordinates back to the coded surface.
inline constexpr char blur_uv[] = R"(
vec2 upright_uv(vec2 p, int turn) {
    if (turn == 90) return p.yx;
    if (turn == 180) return vec2(1.0 - p.x, p.y);
    if (turn == 270) return 1.0 - p.yx;
    if (turn == 0) return vec2(p.x, 1.0 - p.y);
    return p;
}
)";

struct VideoBand {
    float w = 0, h = 0;
    std::array<GLfloat, 3> top{}, bottom{};
    std::array<GLfloat, 2> center{.5f, .5f};
    std::array<GLfloat, 4> axes{1, 0, 0, 1};
    std::array<GLfloat, 2> crop_at{};
    std::array<GLfloat, 4> crop_uv{1, 0, 0, 1};
};

inline constexpr char frame_uv[] = R"(
uniform vec2 fit_span, fit_center, crop_at;
uniform mat2 fit_axes, crop_uv;
uniform vec3 fit_top, fit_bottom;
vec3 frame_read(vec2 p, int turn) {
    p = crop_at + crop_uv * p;
    vec2 at = (fit_axes * (p - fit_center)) / fit_span + vec2(0.5);
    if (any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0))))
        return mix(fit_top, fit_bottom, p.y);
    return video_sdr(texture(source, (transform * vec4(upright_uv(at, turn), 0.0, 1.0)).xy).rgb);
}
)";

class VideoBlur {
public:
    // The caller owns viewport, blend, and framebuffer state around the pass.
    GLuint draw(GLuint src, int width, int height, const GLfloat* matrix = nullptr,
                int turn = -1, GLenum target = GL_TEXTURE_2D, GLuint under = 0, const VideoBand* band = nullptr,
                VidHdr hdr = VidHdr::Off) {
        if (!band && (turn == 90 || turn == 270)) std::swap(width, height);
        const float ratio = float(width) / height;
        // Telegram's story filter uses a 324-texel image with the video's
        // aspect ratio, then filters it twice before the mask composite.
        const int w = std::max(1, int(std::lround(std::sqrt(324 * ratio))));
        const int h = std::max(1, int(std::lround(std::sqrt(324 / ratio))));
        if (!program.name) init(program, false);
        if (matrix && !oes.name) init(oes, true);
        glActiveTexture(GL_TEXTURE0);
        if (w != low_w || h != low_h) alloc(w, h);

        glBindVertexArray(0);
        glViewport(0, 0, w, h);
        pass(matrix ? oes : program, src, frames[0], .5f * w / width, .5f * h / height, turn,
             matrix, target, under, band, hdr);
        pass(program, textures[0], frames[1], 1.f / w, 1.f / h, -1);
        pass(program, textures[1], frames[0], 1.f / w, 1.f / h, -1);
        return textures[0];
    }

    void release(bool current) {
        if (current) {
            glDeleteProgram(program.name);
            glDeleteProgram(oes.name);
            glDeleteTextures(2, textures.data());
            glDeleteFramebuffers(2, frames.data());
        }
        program = oes = {};
        textures = frames = {};
        low_w = low_h = 0;
    }

private:
    struct Program {
        GLuint name = 0;
        GLint pitch = -1, turn = -1, matrix = -1, under = -1, span = -1, top = -1, bottom = -1;
        GLint center = -1, axes = -1, crop_at = -1, crop_uv = -1, hdr = -1;
    } program, oes;
    std::array<GLuint, 2> textures{}, frames{};
    int low_w = 0, low_h = 0;

    static void init(Program& result, bool external) {
        constexpr char vertex[] = R"(#version 300 es
out vec2 uv;
void main() {
    uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
)";
        constexpr char fragment[] = R"(
vec3 read_at(vec2 p) {
    p = clamp(p, 0.0, 1.0);
    vec2 at = upright_uv(p, turn);
#ifdef VIDEO_OES
    bool framed = fit_span.x > 0.0;
    vec3 video = framed ? frame_read(p, turn) : video_sdr(texture(source, (transform * vec4(at, 0.0, 1.0)).xy).rgb);
    if (has_under) {
        vec4 base = texture(underlay, framed ? upright_uv(p, 0) : at);
        video = base.rgb + video * (1.0 - base.a);
    }
    return video;
#else
    vec3 video = texture(source, at).rgb;
    if (has_under) {
        vec4 base = texture(underlay, vec2(p.x, 1.0 - p.y));
        video = base.rgb + video * (1.0 - base.a);
    }
    return video;
#endif
}
void main() {
    vec3 color = vec3(0.0);
    for (int y = -2; y < 2; ++y)
        for (int x = -2; x < 2; ++x)
            color += read_at(uv + vec2(x, y) * pitch);
    result = vec4(color * 0.0625, 1.0);
}
)";
        constexpr char uniforms[] = R"(
precision highp float;
uniform highp SOURCE source;
#ifdef VIDEO_OES
uniform mat4 transform;
#endif
uniform sampler2D underlay;
uniform bool has_under;
uniform vec2 pitch;
uniform int turn;
in vec2 uv;
out vec4 result;
)";
        const char* define = external ?
            "#extension GL_OES_EGL_image_external_essl3 : require\n#define SOURCE samplerExternalOES\n#define VIDEO_OES\n" :
            "#define SOURCE sampler2D\n";
        const char* vert[]{vertex};
        const char* frag[]{"#version 300 es\n", define, uniforms, blur_uv, external ? hdr_sdr : "",
                           external ? frame_uv : "", fragment};
        const auto name = glCreateProgram();
        const auto attach = [name](GLenum kind, const char* const* text, int count) {
            const auto shader = glCreateShader(kind);
            glShaderSource(shader, count, text, nullptr);
            glCompileShader(shader);
            GLint ok = 0;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
            if (ok) glAttachShader(name, shader);
            glDeleteShader(shader);
            return ok != 0;
        };
        if (attach(GL_VERTEX_SHADER, vert, 1) && attach(GL_FRAGMENT_SHADER, frag, 7))
            glLinkProgram(name);
        GLint linked = 0;
        glGetProgramiv(name, GL_LINK_STATUS, &linked);
        if (!linked) {
            glDeleteProgram(name);
            throw std::runtime_error("video_blur_shader");
        }
        result = {name, glGetUniformLocation(name, "pitch"), glGetUniformLocation(name, "turn"),
                  glGetUniformLocation(name, "transform"), glGetUniformLocation(name, "has_under"),
                  glGetUniformLocation(name, "fit_span"), glGetUniformLocation(name, "fit_top"),
                  glGetUniformLocation(name, "fit_bottom"), glGetUniformLocation(name, "fit_center"),
                  glGetUniformLocation(name, "fit_axes"), glGetUniformLocation(name, "crop_at"),
                  glGetUniformLocation(name, "crop_uv"), glGetUniformLocation(name, "video_hdr")};
        glUseProgram(name);
        glUniform1i(glGetUniformLocation(name, "underlay"), 4);
    }

    void alloc(int w, int h) {
        if (!textures[0]) {
            glGenTextures(2, textures.data());
            glGenFramebuffers(2, frames.data());
        }
        for (std::size_t i = 0; i < textures.size(); ++i) {
            glBindTexture(GL_TEXTURE_2D, textures[i]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, frames[i]);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[i], 0);
            if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("video_blur_framebuffer");
        }
        low_w = w;
        low_h = h;
    }

    static void pass(const Program& prog, GLuint tex, GLuint frame, float x, float y, int turn,
                     const GLfloat* matrix = nullptr, GLenum target = GL_TEXTURE_2D, GLuint under = 0,
                     const VideoBand* band = nullptr, VidHdr hdr = VidHdr::Off) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, frame);
        glUseProgram(prog.name);
        glUniform2f(prog.pitch, x, y);
        glUniform1i(prog.turn, turn);
        glUniform1i(prog.under, under != 0);
        if (matrix) {
            glUniform1i(prog.hdr, int(hdr));
            glUniformMatrix4fv(prog.matrix, 1, GL_FALSE, matrix);
            glUniform2f(prog.span, band ? band->w : 0.f, band ? band->h : 0.f);
            if (band) {
                glUniform3fv(prog.top, 1, band->top.data());
                glUniform3fv(prog.bottom, 1, band->bottom.data());
                glUniform2fv(prog.center, 1, band->center.data());
                glUniformMatrix2fv(prog.axes, 1, GL_FALSE, band->axes.data());
                glUniform2fv(prog.crop_at, 1, band->crop_at.data());
                glUniformMatrix2fv(prog.crop_uv, 1, GL_FALSE, band->crop_uv.data());
            }
        }
        if (under) {
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, under);
            glActiveTexture(GL_TEXTURE0);
        }
        glBindTexture(target, tex);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
};

} // namespace m3::detail
