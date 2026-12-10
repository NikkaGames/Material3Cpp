#pragma once

#include "android_tex.hpp"
#include <m3/canvas.hpp>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace demo {

class TexFeed {
    struct FrameTex final : m3::ImageTex {
        GLuint value = 0;
        std::uint32_t name() const override { return value; }
    };
public:
    void create(const JniEnv& jni) {
        glGenTextures(1, &external);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, external);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
        texture.open(jni, external);
    }

    jobject source() const { return texture.source(); }
    std::int64_t stamp() const { return last_stamp; }

    m3::ImageBitmap sample(int width, int height, int turn, bool mirrored = false,
                           void (*orient)(float (&)[16]) = nullptr,
                           std::optional<m3::detail::VidHdr> hdr = {}) {
        GLfloat uv[16];
        const auto stamp = texture.sample(last_stamp, uv);
        if (stamp == last_stamp) return image;
        if (orient) orient(uv);

        if (!program) create_program();
        if (width != wide || height != high) {
            drop_target();
            create_target(width, height);
            wide = width;
            high = height;
        }
        // The next canvas begin resets viewport, blend, and draw state. Save
        // framebuffer binding to preserve an offscreen host's render target.
        GLint saved = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &saved);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, image.width(), image.height());
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glUseProgram(program);
        glUniformMatrix4fv(matrix_uniform, 1, GL_FALSE, uv);
        if (turn != angle) {
            glUniform1i(turn_uniform, turn);
            angle = turn;
        }
        if (mirrored != mirror) {
            glUniform1i(flip_uniform, mirrored);
            mirror = mirrored;
        }
        if (hdr) glUniform1i(hdr_uniform, int(texture.hdr(*hdr)));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, external);
        glBindVertexArray(0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, saved);
        last_stamp = stamp;
        return image;
    }

    void clear_gl(bool current) {
        if (current) {
            glDeleteTextures(1, &external);
            drop_target();
            glDeleteProgram(program);
        }
        if (target) target->value = 0;
        target.reset();
        image = {};
        external = framebuffer = program = 0;
        last_stamp = 0;
        wide = high = angle = 0;
        mirror = false;
    }
    void clear(bool current) {
        texture.reset();
        clear_gl(current);
    }
    ~TexFeed() { clear(false); }
private:
    SurfTex texture;
    std::int64_t last_stamp = 0;
    GLuint external = 0, framebuffer = 0, program = 0;
    GLint matrix_uniform = -1, turn_uniform = -1, flip_uniform = -1, hdr_uniform = -1;
    int wide = 0, high = 0, angle = 0;
    bool mirror = false;
    std::shared_ptr<FrameTex> target;
    m3::ImageBitmap image;

    static GLuint shader(GLenum type, const char* source) {
        const auto name = glCreateShader(type);
        glShaderSource(name, 1, &source, nullptr);
        glCompileShader(name);
        GLint compiled;
        glGetShaderiv(name, GL_COMPILE_STATUS, &compiled);
        if (!compiled) { glDeleteShader(name); throw std::runtime_error("video_shader_compile"); }
        return name;
    }

    void create_program() {
        const char vertex[] = R"(#version 300 es
uniform mat4 transform;
uniform int turn;
uniform bool mirror;
out vec2 tex;
void main() {
    vec2 uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    if (mirror) uv.x = 1.0 - uv.x;
    if (turn == 90) uv = vec2(uv.y, 1.0 - uv.x);
    else if (turn == 180) uv = 1.0 - uv;
    else if (turn == 270) uv = vec2(1.0 - uv.y, uv.x);
    tex = (transform * vec4(uv.x, 1.0 - uv.y, 0.0, 1.0)).xy;
})";
        const auto fragment = std::string(R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision highp float;
in vec2 tex;
uniform highp samplerExternalOES video;
out vec4 color;
)") + m3::detail::hdr_sdr + R"(
void main() { color = vec4(video_sdr(texture(video, tex).rgb), 1.0); }
)";
        program = glCreateProgram();
        const auto attach = [&](GLenum type, const char* source) {
            const auto name = shader(type, source);
            glAttachShader(program, name);
            glDeleteShader(name);
        };
        attach(GL_VERTEX_SHADER, vertex);
        attach(GL_FRAGMENT_SHADER, fragment.c_str());
        glLinkProgram(program);
        GLint linked = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (!linked) throw std::runtime_error("video_shader_link");
        matrix_uniform = glGetUniformLocation(program, "transform");
        turn_uniform = glGetUniformLocation(program, "turn");
        flip_uniform = glGetUniformLocation(program, "mirror");
        hdr_uniform = glGetUniformLocation(program, "video_hdr");
    }
    void drop_target() {
        if (target) {
            glDeleteTextures(1, &target->value);
            target->value = 0;
        }
        glDeleteFramebuffers(1, &framebuffer);
        framebuffer = 0;
        image = {};
    }
    void create_target(int width, int height) {
        GLint max_texture = 0, saved = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
        if (max_texture < 1) throw std::runtime_error("video_texture_limit");
        const int cap = std::min(max_texture, 1920), side = std::max(width, height);
        if (side > cap) {
            width = std::max(1, width * cap / side);
            height = std::max(1, height * cap / side);
        }
        target = std::make_shared<FrameTex>();
        glGenTextures(1, &target->value);
        glBindTexture(GL_TEXTURE_2D, target->value);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &framebuffer);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &saved);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target->value, 0);
        const auto status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, saved);
        if (status != GL_FRAMEBUFFER_COMPLETE) throw std::runtime_error("video_framebuffer");
        image = m3::ImageBitmap::from_tex(width, height, target);
    }
};
} // namespace demo
