#include <m3/gl.hpp>
#include <m3/emo_paint.hpp>
#include <m3/text_utf.hpp>
#include <m3/video_blur.hpp>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <hb-ft.h>
#include <hb-ot.h>
#include <SheenBidi/SheenBidi.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_MODULE_H
#include FT_SIZES_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <limits>
#include <list>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

namespace m3 {
namespace {

constexpr int atlas_px = 2048;
constexpr float font_px = 64;
constexpr std::size_t batch_max = 512 * 6;
constexpr std::size_t cache_max = 2 * 1024 * 1024;
constexpr std::size_t image_cache_max = 64 * 1024 * 1024;
constexpr int gradient_max_stops = 8;
constexpr int gauss_pairs = 128;
constexpr int flat_min_px = 250000;
constexpr std::size_t memo_max = 8;
// Window regions one frame may copy ahead for later backdrops.
constexpr std::size_t grab_max = 4;

// FNV-1a over draw inputs. Structs are added field by field so padding
// bytes never reach the hash.
struct DrawHash {
    std::uint64_t value = 0xcbf29ce484222325ull;

    void bytes(const void* data, std::size_t size) {
        const auto* at = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; i++) {
            value ^= at[i];
            value *= 0x100000001b3ull;
        }
    }
    template <class T>
    DrawHash& add(T item) {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "add struct fields individually");
        bytes(&item, sizeof item);
        return *this;
    }
    DrawHash& add(Vec2 at) { return add(at.x).add(at.y); }
    DrawHash& add(Rect box) { return add(box.x).add(box.y).add(box.w).add(box.h); }
    DrawHash& add(Color ink) { return add(ink.r).add(ink.g).add(ink.b).add(ink.a); }
    DrawHash& add(const std::array<float, 4>& list) {
        for (float item : list) {
            add(item);
        }
        return *this;
    }
    DrawHash& add(const std::string& text) {
        add(text.size());
        bytes(text.data(), text.size());
        return *this;
    }
};
constexpr std::array<int, static_cast<std::size_t>(IconName::Count)> icon_cps{{
    0xe88a, 0xe71c, 0xe5c4, 0xe518, 0xe51c,
    0xe5ca, 0xe5cd, 0xe8f0, 0xe145, 0xe5d4,
    0xe87d, 0xe5d2, 0xe8b6, 0xe5cf, 0xe88e, 0xe8b8,
    0xe149, 0xe226, 0xe14b, 0xe0b0, 0xe0b1, 0xef49, 0xe0b7, 0xe5cc,
    0xf08a, 0xe92e, 0xe877, 0xe3c9, 0xea22, 0xe0bf, 0xe7ef, 0xf233,
    0xe157, 0xe897, 0xe9ba, 0xe029, 0xe02b, 0xe7f4, 0xe7f6, 0xe40a,
    0xe7fd, 0xe7fe, 0xe412, 0xe413, 0xe80b, 0xf10d, 0xe15e, 0xe163,
    0xef76, 0xe04f, 0xe050, 0xe5d5, 0xe2c4,
}};

const char* vert_src = R"glsl(#version 300 es
uniform vec2 u_view;
uniform vec4 u_quad_box;
uniform vec4 u_quad_uv;
uniform vec4 u_turn;
uniform float u_mirror;
uniform mediump int u_mode;
out highp vec2 v_pos;
out highp vec2 v_uv;
void main() {
    const vec2 corners[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(0, 1),
                                   vec2(0, 1), vec2(1, 0), vec2(1, 1));
    vec2 corner = corners[gl_VertexID];
    v_pos = mix(u_quad_box.xy, u_quad_box.zw, corner);
    v_uv = mix(u_quad_uv.xy, u_quad_uv.zw, corner);
    if (u_mode == 14) {
        vec2 local = v_pos - u_turn.xy;
        float depth = 1.0 + local.x * u_turn.w;
        vec2 pivot = vec2(2.0 * u_turn.x / u_view.x - 1.0, 1.0 - 2.0 * u_turn.y / u_view.y);
        vec2 projected = local * vec2(2.0 * u_turn.z / u_view.x, -2.0 / u_view.y);
        gl_Position = vec4(pivot * depth + projected, 0.0, depth);
        return;
    }
    if (u_mode == 16 || u_mode == 17) {
        vec2 local = v_pos - u_turn.xy;
        local.y += (v_pos.x - u_quad_box.x) * u_mirror * (1.0 - u_mirror);
        local.x *= 1.0 - 2.0 * u_mirror;
        v_pos = u_turn.xy + vec2(u_turn.z * local.x - u_turn.w * local.y,
                                u_turn.w * local.x + u_turn.z * local.y);
    }
    gl_Position = vec4(v_pos.x * 2.0 / u_view.x - 1.0,
                       1.0 - v_pos.y * 2.0 / u_view.y, 0.0, 1.0);
}
)glsl";

const char* frag_src = R"glsl(#version 300 es
precision highp float;
in vec2 v_pos;
in vec2 v_uv;
uniform vec4 u_rect;
uniform vec4 u_turn;
uniform vec4 u_quad_uv;
uniform vec4 u_color;
uniform vec2 u_a;
uniform vec2 u_b;
uniform vec4 u_corners;
uniform vec4 u_stops[8];
uniform float u_stop_positions[8];
uniform int u_stop_count;
uniform float u_width;
uniform mediump int u_mode;
uniform sampler2D u_tex;
out vec4 frag_color;
float rounded_box(vec2 p, vec4 box, float radius) {
    vec2 half_size = box.zw * 0.5;
    float r = clamp(radius, 0.0, min(half_size.x, half_size.y));
    vec2 q = abs(p - box.xy - half_size) - half_size + r;
    return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - r;
}
vec4 layer_px(ivec2 at, ivec2 last) {
    vec4 rgba = texelFetch(u_tex, clamp(at, ivec2(0), last), 0);
    return vec4(rgba.rgb * rgba.a, rgba.a);
}
void main() {
    if (u_mode == 19) {
        frag_color = texelFetch(u_tex, ivec2(gl_FragCoord.xy), 0);
        return;
    }
    if (u_mode == 16) {
        ivec2 size = textureSize(u_tex, 0);
        vec2 texel = v_uv * vec2(size) - 0.5;
        ivec2 at = ivec2(floor(texel));
        ivec2 last = size - 1;
        vec2 part = fract(texel);
        vec4 top = mix(layer_px(at, last), layer_px(at + ivec2(1, 0), last), part.x);
        vec4 bot = mix(layer_px(at + ivec2(0, 1), last), layer_px(at + ivec2(1, 1), last), part.x);
        vec4 rgba = mix(top, bot, part.y);
        frag_color = vec4(rgba.rgb / max(rgba.a, 0.0000001), rgba.a) * u_color;
        return;
    }
    if (u_mode == 14 || u_mode == 15) {
        frag_color = texture(u_tex, v_uv) * u_color;
        return;
    }
    if (u_mode == 17) {
        vec2 delta = v_pos - u_turn.xy;
        vec2 local = vec2(dot(delta, u_turn.zw), dot(delta, vec2(-u_turn.w, u_turn.z)));
        float dist = rounded_box(local, u_rect, u_corners.x);
        float aa = max(fwidth(dist), 0.0001);
        float mask = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist);
        vec2 uv = (u_turn.xy + delta / u_width - u_a) / u_b;
        if (u_corners.y > 0.5) uv.y = 1.0 - uv.y;
        bool inside = all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0)));
        frag_color = vec4(inside ? texture(u_tex, uv).rgb : vec3(0.0), mask * u_color.a);
        return;
    }
    if (u_mode == 18) {
        vec2 p = v_pos - u_rect.xy - u_rect.zw * 0.5;
        float r = length(p);
        float outer = min(u_rect.z, u_rect.w) * 0.5;
        float dist = max(r - outer, outer - u_width - r);
        if (u_a.y < 6.265732) {
            float end = u_a.x + u_a.y;
            float first = dot(p, vec2(sin(u_a.x), -cos(u_a.x)));
            float last = dot(p, vec2(-sin(end), cos(end)));
            dist = max(dist, u_a.y <= 3.141593 ? max(first, last) : min(first, last));
        }
        float aa = max(fwidth(dist), 0.0001);
        float mask = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist);
        vec4 ink = mix(u_corners, u_color, clamp((r / u_b.x - 0.3) / 0.7, 0.0, 1.0));
        frag_color = vec4(ink.rgb, ink.a * mask);
        return;
    }
    float alpha;
    if (u_mode == 4) {
        // Keep linear samples and derivative helper lanes inside this glyph.
        vec2 half_texel = 0.5 / vec2(textureSize(u_tex, 0));
        vec2 uv = clamp(v_uv, u_quad_uv.xy + half_texel, u_quad_uv.zw - half_texel);
        float value = texture(u_tex, uv).r;
        float aa = max(fwidth(value), 1.0 / 255.0);
        alpha = smoothstep(128.0 / 255.0 - aa * 0.5,
                           128.0 / 255.0 + aa * 0.5, value);
    } else if (u_mode == 7 || u_mode == 8 || u_mode == 9 || u_mode == 10 || u_mode == 11 || u_mode == 12) {
        vec2 mid = u_rect.xy + u_rect.zw * 0.5;
        float radius = v_pos.y < mid.y ? (v_pos.x < mid.x ? u_corners.x : u_corners.y)
                                      : (v_pos.x < mid.x ? u_corners.w : u_corners.z);
        float dist = rounded_box(v_pos, u_rect, radius);
        if (u_mode == 11) dist = max(dist, -dist - u_width);
        float aa = max(fwidth(dist), 0.0001);
        float coverage = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist);
        if (u_mode == 8 || u_mode == 10 || u_mode == 12) {
            vec4 pixel = texture(u_tex, v_uv);
            if (u_mode == 10)
                coverage *= 1.0 - smoothstep(u_width - 1.5, u_width + 1.5, length(v_pos - u_a));
            if (u_mode == 12) {
                vec2 grid = (v_pos - u_rect.xy) / 5.0;
                vec2 cell = floor(grid);
                vec3 seed = fract(sin(vec3(dot(cell, vec2(27.13, 57.83))) + vec3(0.0, 2.0, 5.0)) * 43758.5453);
                vec2 center = vec2(0.2) + 0.6 * seed.xy;
                float dot_alpha = 1.0 - smoothstep(0.06, 0.17, length(fract(grid) - center));
                float light = 0.20 + 0.25 * sin(u_width * 2.8 + seed.z * 6.283);
                float glow = dot_alpha * abs(light);
                pixel.rgb = mix(pixel.rgb * 0.88, vec3(1.0), glow);
                pixel.a = max(pixel.a, glow);
            }
            frag_color = vec4(pixel.rgb * u_color.rgb, pixel.a * u_color.a * coverage);
            return;
        }
        vec2 delta = u_b - u_a;
        float length2 = dot(delta, delta);
        float t = u_mode == 9 ? clamp(length(v_pos - u_a) / max(u_width, 0.0001), 0.0, 1.0) :
            length2 > 0.0 ? clamp(dot(v_pos - u_a, delta) / length2, 0.0, 1.0) : 0.0;
        vec4 color = u_stops[0];
        for (int i = 1; i < 8; ++i) {
            if (i >= u_stop_count) break;
            float lo = u_stop_positions[i - 1];
            float hi = u_stop_positions[i];
            if (t <= hi || i == u_stop_count - 1) {
                float part = hi > lo ? clamp((t - lo) / (hi - lo), 0.0, 1.0) : 1.0;
                color = mix(u_stops[i - 1], u_stops[i], part);
                break;
            }
        }
        frag_color = vec4(color.rgb * u_color.rgb, color.a * u_color.a * coverage);
        return;
    } else {
        vec2 mid = u_rect.xy + u_rect.zw * 0.5;
        float radius = v_pos.y < mid.y ? (v_pos.x < mid.x ? u_corners.x : u_corners.y)
                                      : (v_pos.x < mid.x ? u_corners.w : u_corners.z);
        float dist = rounded_box(v_pos, u_rect, radius);
        if (u_mode == 1) dist = max(dist, -dist - u_width);
        if (u_mode == 2) dist = max(dist, length(v_pos - u_a) - u_width);
        if (u_mode == 3) {
            vec2 seg = u_b - u_a;
            float t = clamp(dot(v_pos - u_a, seg) / max(dot(seg, seg), 0.00001), 0.0, 1.0);
            dist = length(v_pos - u_a - seg * t) - u_width * 0.5;
        }
        if (u_mode == 6) {
            const float tau = 6.28318530718;
            vec2 p = v_pos - mid;
            float r = max(0.0, (min(u_rect.z, u_rect.w) - u_width) * 0.5);
            float angle = mod(atan(p.y, p.x) - u_a.x + tau * 2.0, tau);
            dist = abs(length(p) - r) - u_width * 0.5;
            if (angle > u_a.y && u_a.y < tau - 0.0001) {
                vec2 first = r * vec2(cos(u_a.x), sin(u_a.x));
                vec2 last = r * vec2(cos(u_a.x + u_a.y), sin(u_a.x + u_a.y));
                dist = min(length(p - first), length(p - last)) - u_width * 0.5;
            }
        }
        if (u_mode == 20) {
            vec2 p = v_pos - mid;
            float r = (min(u_rect.z, u_rect.w) - u_width) * 0.5;
            float edge = length(p) - r;
            float aa = max(fwidth(edge), 0.0001) * 0.5;
            float mask = 1.0 - smoothstep(-aa, aa, abs(edge) - u_width * 0.5);
            if (mask > 0.0) {
                const float tau = 6.28318530718;
                float phase = fract(atan(p.y, p.x) * (u_a.x / tau) + 0.75);
                float cut = (abs(phase - 0.5) - 0.25) * (tau * r / u_a.x);
                mask *= 1.0 - smoothstep(-aa, aa, cut);
            }
            frag_color = vec4(u_color.rgb, u_color.a * mask);
            return;
        }
        if (u_mode == 5) {
            // Gaussian coverage of the occluder falls to one half at its edge.
            float x = dist / max(u_width, 0.0001);
            float t = 1.0 / (1.0 + 0.2316419 * abs(x));
            float tail = 0.39894228 * exp(-0.5 * x * x) * t *
                (0.31938153 + t * (-0.35656378 + t *
                (1.78147794 + t * (-1.82125598 + t * 1.33027443))));
            alpha = x >= 0.0 ? tail : 1.0 - tail;
        } else {
            float aa = max(fwidth(dist), 0.0001);
            alpha = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist);
        }
    }
    frag_color = vec4(u_color.rgb, u_color.a * alpha);
}
)glsl";

const char* text_vert_src = R"glsl(#version 300 es
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_ink;
layout(location = 3) in float a_bucket;
uniform vec2 u_view;
uniform vec4 u_gamma[8];
out highp vec2 v_uv;
flat out highp vec4 v_ink;
flat out highp vec4 v_gamma;
void main() {
    v_uv = a_uv;
    v_ink = a_ink;
    v_gamma = u_gamma[int(a_bucket)];
    gl_Position = vec4(a_pos.x * 2.0 / u_view.x - 1.0,
                       1.0 - a_pos.y * 2.0 / u_view.y, 0.0, 1.0);
}
)glsl";

const char* text_frag_src = R"glsl(#version 300 es
precision highp float;
in vec2 v_uv;
flat in vec4 v_ink;
flat in vec4 v_gamma;
uniform sampler2D u_tex;
out vec4 frag_color;
void main() {
    if (v_uv.y < 0.0) {
        frag_color = vec4(v_ink.rgb, v_ink.a * v_uv.x);
        return;
    }
    // Pixel-aligned glyphs use exact mask texels.
    float alpha = texelFetch(u_tex, ivec2(floor(v_uv * vec2(textureSize(u_tex, 0)))), 0).r;
    // Android's grayscale mask preblend (Skia, Copyright 2012 Google Inc.,
    // BSD-3-Clause, see LICENSE-Skia).
    float linear_out = mix(v_gamma.y, v_gamma.x, alpha);
    alpha = (pow(clamp(linear_out, 0.0, 1.0), 1.0 / 1.4) - v_gamma.z) * v_gamma.w;
    alpha = clamp(floor(alpha * 255.0 + 0.5) / 255.0, 0.0, 1.0);
    frag_color = vec4(v_ink.rgb, v_ink.a * alpha);
}
)glsl";

const char* flat_vert_src = R"glsl(#version 300 es
uniform vec2 u_view;
uniform vec4 u_quad_box;
uniform vec4 u_inner;
out highp vec2 v_pos;
flat out highp int v_solid;
void main() {
    const vec2 corners[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(0, 1),
                                   vec2(0, 1), vec2(1, 0), vec2(1, 1));
    vec4 box = u_quad_box;
    bool split = u_inner.x < u_inner.z;
    int part = gl_InstanceID;
    v_solid = split && part == 0 ? 1 : 0;
    if (split) {
        if (part == 0) box = u_inner;
        if (part == 1) box.w = u_inner.y;
        if (part == 2) box.y = u_inner.w;
        if (part == 3) box = vec4(box.x, u_inner.y, u_inner.x, u_inner.w);
        if (part == 4) box = vec4(u_inner.z, u_inner.y, box.z, u_inner.w);
    }
    v_pos = mix(box.xy, box.zw, corners[gl_VertexID]);
    gl_Position = vec4(v_pos.x * 2.0 / u_view.x - 1.0,
                       1.0 - v_pos.y * 2.0 / u_view.y, 0.0, 1.0);
}
)glsl";

// Screen-sized, square-corner fills only need the rectangle coverage path.
const char* flat_frag_src = R"glsl(#version 300 es
precision highp float;
in vec2 v_pos;
uniform vec4 u_rect;
uniform vec4 u_color;
flat in highp int v_solid;
out vec4 frag_color;
void main() {
    if (v_solid != 0) {
        frag_color = u_color;
        return;
    }
    vec2 half_size = u_rect.zw * 0.5;
    vec2 q = abs(v_pos - u_rect.xy - half_size) - half_size;
    float dist = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0);
    float aa = max(fwidth(dist), 0.0001);
    float coverage = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist);
    frag_color = vec4(u_color.rgb, u_color.a * coverage);
}
)glsl";

GLuint shader(GLenum type, const char* source, std::string& error) {
    GLuint obj = glCreateShader(type);
    if (!obj) { error = "glCreateShader failed"; return 0; }
    glShaderSource(obj, 1, &source, nullptr);
    glCompileShader(obj);
    GLint ok = 0;
    glGetShaderiv(obj, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint size = 0;
        glGetShaderiv(obj, GL_INFO_LOG_LENGTH, &size);
        std::vector<char> log(static_cast<std::size_t>(std::max(1, size)));
        glGetShaderInfoLog(obj, size, nullptr, log.data());
        error = std::string(type == GL_VERTEX_SHADER ? "Vertex shader: " : "Fragment shader: ") + log.data();
        glDeleteShader(obj);
        return 0;
    }
    return obj;
}

unsigned be16(const unsigned char* p) { return unsigned(p[0]) * 256 + p[1]; }
std::uint32_t be32(const unsigned char* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
           (std::uint32_t(p[2]) << 8) | p[3];
}

bool font_ok(const void* bytes, std::size_t size) {
    if (!bytes || size < 12 || size > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
    auto p = static_cast<const unsigned char*>(bytes);
    auto magic = be32(p);
    if (magic != 0x00010000 && magic != 0x4f54544f && magic != 0x74727565) return false;
    unsigned count = be16(p + 4);
    if (!count || 12 + count * 16 > size) return false;
    for (unsigned i = 0; i < count; ++i) {
        auto tab = p + 12 + i * 16;
        std::size_t off = be32(tab + 8), len = be32(tab + 12);
        if (off > size || len > size - off) return false;
    }
    return true;
}

Rect overlap(Rect a, Rect b) {
    float left = std::max(a.x, b.x), top = std::max(a.y, b.y);
    float right = std::min(a.x + a.w, b.x + b.w);
    float bottom = std::min(a.y + a.h, b.y + b.h);
    return {left, top, std::max(0.f, right - left), std::max(0.f, bottom - top)};
}

void enable(GLenum cap, GLboolean flag) {
    if (flag) glEnable(cap); else glDisable(cap);
}

bool gl_diagnostics_enabled() {
    static const bool enabled = std::getenv("M3_GL_DIAGNOSTICS") != nullptr;
    return enabled;
}

void check_gl_error(const char* operation) {
    if (!gl_diagnostics_enabled()) return;
    const auto error = glGetError();
    if (error != GL_NO_ERROR)
        throw std::runtime_error(std::string(operation) + ": " + std::to_string(error));
}

struct Saved {
    GLint program = 0, vao = 0, buffer = 0, active = 0, texture = 0, sampler = 0;
    GLint src_rgb = 0, dst_rgb = 0, src_a = 0, dst_a = 0, eq_rgb = 0, eq_a = 0;
    std::array<GLint, 4> viewport{}, scissor{};
    std::array<GLboolean, 4> mask{};
    std::array<GLfloat, 4> clear{};
    GLboolean blend = 0, depth = 0, cull = 0, clip = 0, discard = 0, stencil = 0;
    GLboolean coverage = 0, alpha_cov = 0;

    void save() {
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        glGetIntegerv(GL_SCISSOR_BOX, scissor.data());
        glGetBooleanv(GL_COLOR_WRITEMASK, mask.data());
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clear.data());
        glGetIntegerv(GL_BLEND_SRC_RGB, &src_rgb);
        glGetIntegerv(GL_BLEND_DST_RGB, &dst_rgb);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &src_a);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &dst_a);
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &eq_rgb);
        glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &eq_a);
        blend = glIsEnabled(GL_BLEND);
        depth = glIsEnabled(GL_DEPTH_TEST);
        cull = glIsEnabled(GL_CULL_FACE);
        clip = glIsEnabled(GL_SCISSOR_TEST);
        discard = glIsEnabled(GL_RASTERIZER_DISCARD);
        stencil = glIsEnabled(GL_STENCIL_TEST);
        coverage = glIsEnabled(GL_SAMPLE_COVERAGE);
        alpha_cov = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }

    void restore() {
        glUseProgram(program);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glBindSampler(0, sampler);
        glActiveTexture(active);
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
        glColorMask(mask[0], mask[1], mask[2], mask[3]);
        glClearColor(clear[0], clear[1], clear[2], clear[3]);
        glBlendFuncSeparate(src_rgb, dst_rgb, src_a, dst_a);
        glBlendEquationSeparate(eq_rgb, eq_a);
        enable(GL_BLEND, blend);
        enable(GL_DEPTH_TEST, depth);
        enable(GL_CULL_FACE, cull);
        enable(GL_SCISSOR_TEST, clip);
        enable(GL_RASTERIZER_DISCARD, discard);
        enable(GL_STENCIL_TEST, stencil);
        enable(GL_SAMPLE_COVERAGE, coverage);
        enable(GL_SAMPLE_ALPHA_TO_COVERAGE, alpha_cov);
    }
};

// Filtering never reads pixels back to the CPU. Offscreen textures keep row
// zero at the logical top, matching ImageBitmap's upload/image convention.
const char* filter_vert_src = R"glsl(#version 300 es
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

const char* filter_frag_src = R"glsl(#version 300 es
precision highp float;
precision highp int;
uniform sampler2D u_tex;
uniform sampler2D u_noise_tex;
uniform vec2 u_source_size;
uniform vec2 u_tex_size;
uniform vec2 u_dest_size;
uniform vec4 u_sample;
uniform vec4 u_tint;
uniform vec2 u_decay;
uniform vec2 u_taps[128];
uniform float u_normalize;
uniform float u_noise;
uniform float u_input_scale;
uniform vec3 u_ramp;
uniform vec2 u_feather;
uniform vec4 u_blur_box;
uniform vec4 u_blur_corner;
uniform float u_sigma;
uniform float u_opac;
uniform bool u_backdrop;
uniform int u_panel_tone;
uniform int u_radius;
uniform int u_pairs;
uniform int u_mode;
out vec4 frag_color;

vec4 premul(vec4 color) { return vec4(color.rgb * color.a, color.a); }
vec4 source_pixel(ivec2 p) {
    return premul(texelFetch(u_tex, clamp(p, ivec2(0), ivec2(u_source_size) - 1), 0));
}
vec4 source_linear(vec2 p) {
    vec2 at = p - 0.5;
    ivec2 lo = ivec2(floor(at));
    vec2 part = fract(at);
    return mix(mix(source_pixel(lo), source_pixel(lo + ivec2(1, 0)), part.x),
               mix(source_pixel(lo + ivec2(0, 1)), source_pixel(lo + ivec2(1, 1)), part.x), part.y);
}
vec2 filter_uv(vec2 uv) {
    if (any(notEqual(u_tex_size, u_source_size)))
        return clamp(uv * u_source_size, vec2(0.5), u_source_size - 0.5) / u_tex_size;
    return uv;
}
vec4 read_pixel(vec2 p) {
    return texture(u_tex, filter_uv(p / u_source_size));
}
float blur_ramp(float y) {
    if (u_ramp.y <= 0.0) return 1.0;
    float t = clamp((y - u_ramp.x) * u_ramp.y, 0.0, 1.0);
    return mix(u_ramp.z, 1.0, t * t * (2.0 - t));
}
float blur_strength(float y) {
    float edge = u_feather.y > 0.0
        ? smoothstep(0.0, 1.0, (u_feather.x - y) * u_feather.y) : 1.0;
    return blur_ramp(y) * edge;
}
vec4 vary_blur(vec2 p, vec2 axis, float sigma) {
    vec4 color = read_pixel(p);
    if (sigma < 0.35) return color;
    float decay = exp(-0.5 / (sigma * sigma));
    float falloff = decay * decay;
    float weight = 1.0;
    float sum = 1.0;
    float factor = decay;
    int radius = int(ceil(sigma * 3.0));
    for (int k = 1; k <= radius; k += 2) {
        weight *= factor;
        factor *= falloff;
        float first = weight;
        float second = 0.0;
        if (k < radius) {
            weight *= factor;
            factor *= falloff;
            second = weight;
        }
        float total = first + second;
        float offset = float(k) + second / max(total, 1e-20);
        color += (read_pixel(p + axis * offset) + read_pixel(p - axis * offset)) * total;
        sum += 2.0 * total;
    }
    return color / sum;
}
vec4 fix_blur(vec2 p, vec2 axis) {
    vec4 color = read_pixel(p);
    // Two neighboring Gaussian taps share one bilinear texture fetch.
    if (u_pairs >= 0) {
        for (int k = 0; k < u_pairs; ++k) {
            vec2 tap = u_taps[k];
            color += (read_pixel(p + axis * tap.x) + read_pixel(p - axis * tap.x)) * tap.y;
        }
    } else {
        float weight = 1.0;
        float factor = u_decay.x;
        for (int k = 1; k <= u_radius; k += 2) {
            weight *= factor;
            factor *= u_decay.y;
            float first = weight;
            float second = 0.0;
            if (k + 1 <= u_radius) {
                weight *= factor;
                factor *= u_decay.y;
                second = weight;
            }
            float total = first + second;
            float offset = float(k) + second / max(total, 1e-20);
            color += (read_pixel(p + axis * offset) + read_pixel(p - axis * offset)) * total;
        }
    }
    return color * u_normalize;
}
vec4 material(vec4 color, vec2 p, float strength) {
    if (u_noise > 0.0) {
        // DstAtop keeps the blurred content's alpha.
        vec2 noise_size = vec2(textureSize(u_noise_tex, 0));
        vec4 tile = texture(u_noise_tex, p / noise_size);
        float alpha = tile.a * u_noise * strength;
        color.rgb = tile.rgb * (alpha * color.a) + color.rgb * (1.0 - alpha);
    }
    float tint = u_tint.a * strength;
    return vec4(u_tint.rgb * tint, tint) + color * (1.0 - tint);
}
vec4 straight(vec4 color) {
    return vec4(color.a > 0.0 ? color.rgb / color.a : vec3(0.0), color.a);
}
vec4 panel_color(vec4 color) {
    if (u_panel_tone == 0 || color.a <= 0.0) return color;
    bool light = (u_panel_tone == 1);
    vec3 rgb = color.rgb / color.a;
    vec3 edge = light ? 1.0 - rgb : rgb;
    float peak = max(edge.r, max(edge.g, edge.b));
    // Compress glare in dark glass and deep shadows in light glass. Ordinary
    // backdrop colors stay linear so nearby surfaces show through the blur.
    const float knee = 0.18;
    if (peak <= knee) return color;
    float over = peak - knee;
    edge *= (knee + over / (1.0 + over / 0.24)) / peak;
    return vec4((light ? 1.0 - edge : edge) * color.a, color.a);
}
vec4 shade_px(vec2 p) {
    p = clamp(p, vec2(0.5), u_dest_size - 0.5);
    vec4 color = read_pixel(p / u_dest_size * u_source_size);
    // Keep the RGBA8 rounding and noise phase of a separately filtered image.
    return round(clamp(straight(material(color, p * u_input_scale, 1.0)), 0.0, 1.0) * 255.0) / 255.0;
}
void main() {
    vec2 p = gl_FragCoord.xy;
    if (u_mode == 0) {
        frag_color = source_linear(u_sample.xy + p / u_dest_size * u_sample.zw);
        return;
    }
    if (u_mode == 3 || u_mode == 5 || u_mode == 7) {
        if (u_mode == 7) p.y = u_dest_size.y - p.y;
        vec4 color = read_pixel(p / u_dest_size * u_source_size);
        if (u_mode == 5) color = material(color, p * u_input_scale, 1.0);
        frag_color = straight(color);
        return;
    }
    if (u_mode == 4) {
        vec2 at = vec2(p.x - u_sample.x, u_sample.y - p.y);
        vec2 uv = at / u_sample.zw;
        float strength = blur_strength(uv.y * u_source_size.y);
        vec4 color = panel_color(texture(u_tex, filter_uv(uv)));
        if (u_feather.y > 0.0) {
            // Let the original framebuffer carry fine detail as the kernel narrows.
            float coverage = smoothstep(0.0, 2.0, u_sigma * strength);
            frag_color = material(color * coverage, p, strength) * u_opac;
        } else {
            frag_color = material(color, p, strength) *
                         (u_opac * smoothstep(0.0, 0.10, strength));
        }
        float corner = p.y >= u_blur_box.y ? (p.x < u_blur_box.x ? u_blur_corner.x : u_blur_corner.y)
                                         : (p.x < u_blur_box.x ? u_blur_corner.w : u_blur_corner.z);
        if (corner > 0.0) {
            vec2 edge = abs(p - u_blur_box.xy) - u_blur_box.zw + corner;
            float dist = length(max(edge, vec2(0))) + min(max(edge.x, edge.y), 0.0) - corner;
            frag_color *= 1.0 - smoothstep(-0.75, 0.75, dist);
        }
        return;
    }
    if (u_mode == 6) {
        vec2 at = vec2(p.x, -p.y) - u_sample.xy;
        vec2 edge = abs(at - u_sample.zw * 0.5) - u_sample.zw * 0.5;
        float dist = length(max(edge, vec2(0.0))) + min(max(edge.x, edge.y), 0.0);
        float aa = max(fwidth(dist), 0.0001);
        if (any(lessThan(at, vec2(0.0))) || any(greaterThanEqual(at, u_sample.zw))) discard;
        vec2 pos = at * (u_dest_size / u_sample.zw) - 0.5;
        vec2 frac = fract(pos);
        vec2 base = floor(pos) + 0.5;
        vec4 line = shade_px(base);
        if (frac.x > 0.0) line = mix(line, shade_px(base + vec2(1.0, 0.0)), frac.x);
        if (frac.y > 0.0) {
            vec4 next = shade_px(base + vec2(0.0, 1.0));
            if (frac.x > 0.0) next = mix(next, shade_px(base + vec2(1.0, 1.0)), frac.x);
            line = mix(line, next, frac.y);
        }
        frag_color = vec4(line.rgb, line.a * u_opac * (1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist)));
        return;
    }
    if (u_mode == 8) {
        vec2 uv = (vec2(p.x, -p.y) - u_sample.xy) / u_sample.zw;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0)))) discard;
        float cover = texture(u_noise_tex, uv).a * u_opac;
        frag_color = vec4(texture(u_tex, uv).rgb * cover, cover);
        return;
    }
    if (u_mode == 9) {
        // Reconstruct the four bilinear samples of an intermediate half-size blit.
        vec2 half_size = max(ceil(u_source_size * 0.5), u_dest_size);
        vec2 at = p * (half_size / u_dest_size) - 0.5;
        vec2 low = floor(at) + 0.5;
        vec2 high = min(low + 1.0, half_size - 0.5);
        vec2 part = fract(at);
        vec2 step = u_source_size / half_size;
        vec4 lower = mix(read_pixel(low * step), read_pixel(vec2(high.x, low.y) * step), part.x);
        vec4 upper = mix(read_pixel(vec2(low.x, high.y) * step), read_pixel(high * step), part.x);
        frag_color = mix(lower, upper, part.y);
        return;
    }
    vec2 axis = u_mode == 1 ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    float strength = u_backdrop ? blur_strength(p.y) : 1.0;
    vec4 color = strength < 1.0
        ? vary_blur(p, axis, u_sigma * strength) : fix_blur(p, axis);
    // Bitmap effects apply grain at the recorded source's input scale.
    if (u_mode == 2 && !u_backdrop) color = material(color, p * u_input_scale, 1.0);
    frag_color = color;
}
)glsl";

struct FilterState {
    Saved saved;
    GLint read_frame = 0, draw_frame = 0, texture1 = 0, sampler1 = 0, unpack = 0;
    GLboolean dither = GL_FALSE;
    void (*restore_fast)(void*) = nullptr;
    void* context = nullptr;
    FilterState() {
        saved.save();
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_frame);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_frame);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
        dither = glIsEnabled(GL_DITHER);
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture1);
        glGetIntegerv(GL_SAMPLER_BINDING, &sampler1);
        glActiveTexture(GL_TEXTURE0);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    }
    FilterState(void (*restore)(void*), void* value, GLuint frame)
        : draw_frame(static_cast<GLint>(frame)), restore_fast(restore), context(value) {
        if (restore_fast) return;
        saved.save();
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_frame);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_frame);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
        dither = glIsEnabled(GL_DITHER);
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture1);
        glGetIntegerv(GL_SAMPLER_BINDING, &sampler1);
        glActiveTexture(GL_TEXTURE0);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    }
    ~FilterState() {
        if (restore_fast) { restore_fast(context); return; }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(read_frame));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw_frame));
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(unpack));
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture1));
        glBindSampler(1, static_cast<GLuint>(sampler1));
        enable(GL_DITHER, dither);
        saved.restore();
    }
};

struct FilterTarget final : ImageTex {
    GLuint texture = 0, frame = 0;
    int width = 0, height = 0;
    EGLContext context = EGL_NO_CONTEXT;
    ~FilterTarget() override { drop(true); }
    std::uint32_t name() const override { return texture; }
    // The pool reuses a target only after every image holding it is released.
    bool fixed() const override { return true; }
    void drop(bool current) noexcept {
        if (current && context == eglGetCurrentContext()) {
            if (frame) glDeleteFramebuffers(1, &frame);
            if (texture) glDeleteTextures(1, &texture);
        }
        frame = texture = 0;
        context = EGL_NO_CONTEXT;
    }
    void init(int w, int h) {
        width = w; height = h; context = eglGetCurrentContext();
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &frame);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, frame);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        if (!texture || !frame || glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Could not allocate filter framebuffer");
    }
};

// Particle update from Telegram's thanos shaders. The sampled sprite uses
// straight alpha and a top-left origin in this renderer.
const char* scat_vert = R"glsl(#version 300 es
precision highp float;
layout(location = 0) in vec2 old_uv;
layout(location = 1) in vec2 old_pos;
layout(location = 2) in vec2 old_vel;
layout(location = 3) in float old_life;
out vec2 next_uv;
out vec2 next_pos;
out vec2 next_vel;
out float next_life;
out vec2 tex_uv;
out float alpha;
uniform vec4 bounds;
uniform vec2 view;
uniform vec3 grid;
uniform vec4 tick;
uniform float density;

float rand(vec2 n) {
    return fract(sin(dot(n, vec2(12.9898, 4.1414 - tick.w * .42))) * 43758.5453);
}
void main() {
    vec2 uv = old_uv, pos = old_pos, vel = old_vel;
    float life = old_life;
    if (tick.z > 0.0) {
        float id = float(gl_VertexID);
        uv = vec2(mod(id, grid.x), floor(id / grid.x)) / grid.xy;
        pos = bounds.xy + (uv + .5 / grid.xy) * bounds.zw;
        float angle = rand(3.0 * uv) * 6.2831853;
        vel = vec2(cos(angle), sin(angle)) * (26.0 + 26.0 * rand(5.0 * uv)) * density;
        life = (.7 + .8 * rand(uv)) / 1.15;
    }
    float effect = clamp(tick.x / .35, 0.0, 1.0);
    float step = tick.y * clamp((.1 + tick.x - uv.x * .6) / .2, 0.0, 1.0);
    pos += vel * step;
    vel += vec2(19.0 * (vel.x > 0.0 ? 1.0 : -1.0) * (1.0 - effect), -65.0) * density * step;
    life = max(0.0, life - 1.2 * step);
    next_uv = tex_uv = uv;
    next_pos = pos;
    next_vel = vel;
    next_life = life;
    alpha = min(.55, life) / .55;
    gl_PointSize = grid.z + 1.0;
    gl_Position = vec4(2.0 * pos.x / view.x - 1.0, 1.0 - 2.0 * pos.y / view.y, 0.0, 1.0);
}
)glsl";

const char* scat_frag = R"glsl(#version 300 es
precision highp float;
in vec2 tex_uv;
in float alpha;
out vec4 frag;
uniform sampler2D tex;
uniform vec2 span;
uniform float opacity;
void main() {
    if (alpha <= 0.0) discard;
    vec4 color = texture(tex, tex_uv + gl_PointCoord * span);
    frag = vec4(color.rgb, color.a * alpha * opacity);
}
)glsl";

struct ScatDraw {
    GLuint program = 0, vao = 0, feedback = 0;
    std::array<GLuint, 2> buffers{};
    GLint bounds = -1, view = -1, grid = -1, tick = -1, px = -1, span = -1, opacity = -1;
    std::uint64_t image = 0;
    int current = 0, capacity = 0;
    float age = 0;

    void drop(bool gl) {
        if (gl) {
            if (program) glDeleteProgram(program);
            if (vao) glDeleteVertexArrays(1, &vao);
            if (feedback) glDeleteTransformFeedbacks(1, &feedback);
            glDeleteBuffers(buffers.size(), buffers.data());
        }
        *this = {};
    }

    bool init() {
        if (program) return true;
        std::string error;
        const GLuint vertex = shader(GL_VERTEX_SHADER, scat_vert, error);
        const GLuint frag = vertex ? shader(GL_FRAGMENT_SHADER, scat_frag, error) : 0;
        if (frag) {
            program = glCreateProgram();
            glAttachShader(program, vertex);
            glAttachShader(program, frag);
            const char* vary[] = {"next_uv", "next_pos", "next_vel", "next_life"};
            glTransformFeedbackVaryings(program, 4, vary, GL_INTERLEAVED_ATTRIBS);
            glLinkProgram(program);
        }
        if (vertex) glDeleteShader(vertex);
        if (frag) glDeleteShader(frag);
        GLint linked = 0;
        if (program) glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (!linked) {
            drop(true);
            return false;
        }
        glGenVertexArrays(1, &vao);
        glGenTransformFeedbacks(1, &feedback);
        glGenBuffers(buffers.size(), buffers.data());
        bounds = glGetUniformLocation(program, "bounds");
        view = glGetUniformLocation(program, "view");
        grid = glGetUniformLocation(program, "grid");
        tick = glGetUniformLocation(program, "tick");
        px = glGetUniformLocation(program, "density");
        span = glGetUniformLocation(program, "span");
        opacity = glGetUniformLocation(program, "opacity");
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program, "tex"), 0);
        return true;
    }
};

struct StageTex final : ImageTex {
    explicit StageTex(std::shared_ptr<FilterTarget> value) : target(std::move(value)) {}
    std::uint32_t name() const override { return target->name(); }
    bool bottom_up() const override { return true; }
    bool fixed() const override { return true; }
    std::shared_ptr<FilterTarget> target;
};

struct FilterPipeline {
    GLuint program = 0, vao = 0, clamp_sampler = 0, repeat_sampler = 0;
    GLint source_size = -1, dest_size = -1, sample = -1, tint = -1, decay = -1;
    GLint tex_size = -1;
    GLint normalize = -1, noise = -1, input_scale = -1, radius = -1, mode = -1, taps = -1, pairs = -1;
    GLint ramp = -1, feather = -1, max_blur = -1, backdrop = -1, opacity = -1;
    GLint blur_box = -1, corner = -1, panel_tone = -1;
    double sigma = -1;
    std::list<std::shared_ptr<FilterTarget>> targets;

    void drop(bool current) noexcept {
        for (auto& target : targets) target->drop(current);
        targets.clear();
        if (current) {
            if (program) glDeleteProgram(program);
            if (vao) glDeleteVertexArrays(1, &vao);
            if (clamp_sampler) glDeleteSamplers(1, &clamp_sampler);
            if (repeat_sampler) glDeleteSamplers(1, &repeat_sampler);
        }
        program = vao = clamp_sampler = repeat_sampler = 0;
        sigma = -1;
    }
    std::shared_ptr<FilterTarget> target(int width, int height) {
        for (const auto& item : targets)
            if (item.use_count() == 1 && item->width == width && item->height == height)
                return item;
        auto result = std::make_shared<FilterTarget>();
        result->init(width, height);
        targets.push_front(result);
        std::size_t bytes = 0;
        for (const auto& item : targets)
            bytes += static_cast<std::size_t>(item->width) * item->height * 4;
        for (auto it = targets.end(); it != targets.begin() && bytes > image_cache_max;) {
            --it;
            if (it->use_count() == 1) {
                bytes -= static_cast<std::size_t>((*it)->width) * (*it)->height * 4;
                it = targets.erase(it);
            }
        }
        return result;
    }
    void init() {
        if (program) return;
        std::string error;
        GLuint vs = shader(GL_VERTEX_SHADER, filter_vert_src, error);
        if (!vs) throw std::runtime_error(error);
        GLuint fs = shader(GL_FRAGMENT_SHADER, filter_frag_src, error);
        if (!fs) { glDeleteShader(vs); throw std::runtime_error(error); }
        GLuint linked = glCreateProgram();
        glAttachShader(linked, vs); glAttachShader(linked, fs); glLinkProgram(linked);
        glDeleteShader(vs); glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(linked, GL_LINK_STATUS, &ok);
        if (!ok) {
            GLint size = 0;
            glGetProgramiv(linked, GL_INFO_LOG_LENGTH, &size);
            std::vector<char> log(static_cast<std::size_t>(std::max(1, size)));
            glGetProgramInfoLog(linked, size, nullptr, log.data());
            glDeleteProgram(linked);
            throw std::runtime_error(std::string("Filter shader link: ") + log.data());
        }
        program = linked;
        glGenVertexArrays(1, &vao);
        glGenSamplers(1, &clamp_sampler);
        glGenSamplers(1, &repeat_sampler);
        for (const auto sampler : {clamp_sampler, repeat_sampler}) {
            glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S,
                                sampler == clamp_sampler ? GL_CLAMP_TO_EDGE : GL_REPEAT);
            glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T,
                                sampler == clamp_sampler ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        }
        const auto loc = [&](const char* name) { return glGetUniformLocation(program, name); };
        source_size = loc("u_source_size"); dest_size = loc("u_dest_size"); sample = loc("u_sample");
        tex_size = loc("u_tex_size");
        tint = loc("u_tint"); decay = loc("u_decay"); normalize = loc("u_normalize");
        noise = loc("u_noise"); input_scale = loc("u_input_scale"); radius = loc("u_radius"); mode = loc("u_mode");
        taps = loc("u_taps[0]"); pairs = loc("u_pairs");
        ramp = loc("u_ramp"); max_blur = loc("u_sigma"); backdrop = loc("u_backdrop");
        opacity = loc("u_opac"); feather = loc("u_feather");
        blur_box = loc("u_blur_box"); corner = loc("u_blur_corner");
        panel_tone = loc("u_panel_tone");
        glUseProgram(program);
        glUniform1i(loc("u_tex"), 0); glUniform1i(loc("u_noise_tex"), 1);
    }
    void prepare(bool fast) {
        init();
        glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_DITHER);
        // An exclusive canvas already set these at begin(). The filter never
        // changes them, so the next pass can keep using that state.
        if (!fast) {
            glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_RASTERIZER_DISCARD);
            glDisable(GL_STENCIL_TEST); glDisable(GL_SAMPLE_COVERAGE); glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
        glUseProgram(program); glBindVertexArray(vao);
        glBindSampler(0, clamp_sampler); glBindSampler(1, repeat_sampler);
    }
    void kernel(double value) {
        if (sigma == value) return;
        sigma = value;
        const int count = static_cast<int>(std::ceil(sigma * 3));
        const double first = sigma > 0 ? std::exp(-.5 / (sigma * sigma)) : 0;
        const double falloff = first * first;
        double weight = 1, sum = 1, step = first;
        for (int i = 1; i <= count; ++i) { weight *= step; step *= falloff; sum += 2 * weight; }
        const int pair_cnt = (count + 1) / 2;
        glUniform1f(normalize, static_cast<float>(1 / sum));
        if (pair_cnt > gauss_pairs) {
            glUniform2f(decay, static_cast<float>(first), static_cast<float>(falloff));
            glUniform1i(radius, count);
            glUniform1i(pairs, -1);
            return;
        }
        // Offsets and weights depend only on sigma, so both passes reuse
        // the same tap table until the input density or radius changes.
        std::array<float, gauss_pairs * 2> data;
        float part = 1, factor = static_cast<float>(first), next = static_cast<float>(falloff);
        for (int i = 0; i < pair_cnt; ++i) {
            const int offset = 1 + i * 2;
            const float one = part *= factor;
            factor *= next;
            float two = 0;
            if (offset < count) {
                two = part *= factor;
                factor *= next;
            }
            const float total = one + two;
            data[i * 2] = offset + two / std::max(total, 1e-20f);
            data[i * 2 + 1] = total;
        }
        glUniform2fv(taps, pair_cnt, data.data());
        glUniform1i(pairs, pair_cnt);
    }
    void draw(const FilterTarget& target, GLuint source, int width, int height, int pass,
              const FilterTarget* source_store = nullptr, int out_w = 0, int out_h = 0) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target.frame);
        // Each pass defines every output texel its consumer can sample.
        constexpr GLenum color = GL_COLOR_ATTACHMENT0;
        glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &color);
        if (!out_w) out_w = target.width;
        if (!out_h) out_h = target.height;
        glViewport(0, 0, out_w, out_h);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, source);
        glUniform2f(source_size, width, height);
        glUniform2f(tex_size, source_store ? source_store->width : width,
                    source_store ? source_store->height : height);
        glUniform2f(dest_size, out_w, out_h);
        glUniform1i(mode, pass);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    void blit(const FilterTarget& target, GLint frame, const std::array<int, 4>& box,
              GLenum sampling, bool save_read, int out_w = 0, int out_h = 0) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(frame));
        const GLenum read = frame ? GL_COLOR_ATTACHMENT0 : GL_BACK;
        GLint old_read = read;
        if (save_read) glGetIntegerv(GL_READ_BUFFER, &old_read);
        glReadBuffer(read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target.frame);
        constexpr GLenum color = GL_COLOR_ATTACHMENT0;
        glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &color);
        glDisable(GL_SCISSOR_TEST);
        if (save_read) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glBlitFramebuffer(box[0], box[1], box[2], box[3], 0, 0,
                          out_w ? out_w : target.width, out_h ? out_h : target.height, GL_COLOR_BUFFER_BIT, sampling);
        glReadBuffer(static_cast<GLenum>(old_read));
    }
};

struct Glyph {
    int x = 0, y = 0, w = 0, h = 0, dx = 0, dy = 0;
};

struct TextVert {
    Vec2 pos, uv;
    Color ink;
    float bucket;
};

float mask_linear(float value) { return std::pow(std::clamp(value, 0.f, 1.f), 1.4f); }

float mask_bucket(Color color) {
    const float luma = mask_linear(color.r) * .2126f + mask_linear(color.g) * .7152f +
                       mask_linear(color.b) * .0722f;
    const auto intensity = static_cast<unsigned>(std::round(std::pow(luma, 1 / 1.4f) * 255));
    return static_cast<float>(std::min(7u, intensity >> 5));
}

struct HintedFont {
    struct SizeSlot {
        FT_Size size = nullptr;
        unsigned fixed = 0;
        std::uint64_t used = 0;
    };
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    std::array<SizeSlot, 16> sizes;
    unsigned size = 0;
    std::uint64_t used = 0;
    hb_font_t* shape = nullptr;
    ~HintedFont() {
        if (shape) hb_font_destroy(shape);
        if (face) FT_Done_Face(face);
        if (library) FT_Done_FreeType(library);
    }
};

struct GlyphMetrics {
    float advance = 0;
    Rect ink;
};

unsigned hint_pixels(float size) {
    if (!std::isfinite(size) || size > 16384)
        throw std::length_error("Font size exceeds rasterizer limits");
    // Android's non-subpixel, normally hinted scaler selects the integer ppem.
    return static_cast<unsigned>(std::max(1.f, std::floor(size)));
}

unsigned raster_size(float size) {
    hint_pixels(size);
    return static_cast<unsigned>(std::max(1.f, std::round(size * 64)));
}

struct Face {
    std::vector<unsigned char> bytes;
    stbtt_fontinfo info{};
    int ascent = 0, descent = 0, gap = 0;
    std::unique_ptr<HintedFont> hinted;
    mutable std::unordered_map<std::uint64_t, GlyphMetrics> metrics;

    bool init_hint() {
        hinted = std::make_unique<HintedFont>();
        unsigned interpreter = 35;
        return !FT_Init_FreeType(&hinted->library) &&
            !FT_Property_Set(hinted->library, "truetype", "interpreter-version", &interpreter);
    }
    bool init(const void* data, std::size_t length) {
        if (!font_ok(data, length)) return false;
        hinted.reset();
        metrics.clear();
        auto begin = static_cast<const unsigned char*>(data);
        bytes.assign(begin, begin + length);
        if (!stbtt_InitFont(&info, bytes.data(), 0)) { bytes.clear(); return false; }
        stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
        if (!init_hint() ||
            FT_New_Memory_Face(hinted->library, bytes.data(), static_cast<FT_Long>(bytes.size()),
                               0, &hinted->face)) {
            hinted.reset(); bytes.clear(); info = {};
            return false;
        }
        return true;
    }
    bool init(const FontSrc& src) {
        if (src.index > static_cast<std::size_t>(std::numeric_limits<FT_Long>::max()) || !init_hint() ||
            FT_New_Face(hinted->library, src.path.c_str(), static_cast<FT_Long>(src.index), &hinted->face) ||
            !FT_IS_SCALABLE(hinted->face) || FT_Select_Charmap(hinted->face, FT_ENCODING_UNICODE)) return false;
        const auto face = hinted->face;
        if (!src.axes.empty()) {
            FT_MM_Var* var = nullptr;
            if (FT_Get_MM_Var(face, &var)) return false;
            auto free = [this](FT_MM_Var* value) { FT_Done_MM_Var(hinted->library, value); };
            const std::unique_ptr<FT_MM_Var, decltype(free)> axes(var, free);
            std::vector<FT_Fixed> coords(var->num_axis);
            for (FT_UInt i = 0; i < var->num_axis; ++i) {
                const auto& axis = var->axis[i];
                const auto at = std::find_if(src.axes.begin(), src.axes.end(),
                    [&](const FontAxis& item) { return item.tag == axis.tag; });
                coords[i] = at == src.axes.end() || !std::isfinite(at->value) ? axis.def :
                    static_cast<FT_Fixed>(std::lround(std::clamp(double(at->value) * 65536.,
                                                               double(axis.minimum), double(axis.maximum))));
            }
            if (FT_Set_Var_Design_Coordinates(face, coords.size(), coords.data())) return false;
        }
        ascent = face->ascender;
        descent = face->descender;
        gap = std::max(0, int(face->height) - ascent + descent);
        return true;
    }

    float scale(float size) const {
        return bytes.empty() ? size / hinted->face->units_per_EM : stbtt_ScaleForMappingEmToPixels(&info, size);
    }
    int line_em() const { return ascent - descent + gap; }
    FT_Face at_size(unsigned size) const {
        if (hinted->size == size) return hinted->face;
        auto& sizes = hinted->sizes;
        auto slot = std::find_if(sizes.begin(), sizes.end(), [size](const auto& item) {
            return item.fixed == size;
        });
        if (slot == sizes.end()) {
            slot = std::min_element(sizes.begin(), sizes.end(), [](const auto& a, const auto& b) {
                return a.used < b.used;
            });
            if (!slot->size && FT_New_Size(hinted->face, &slot->size))
                throw std::runtime_error("Unable to allocate hinted font size");
        }
        if (FT_Activate_Size(slot->size)) throw std::runtime_error("Unable to activate hinted font size");
        if (slot->fixed != size) {
            // FreeType retains the prepared TrueType state for each active size.
            hinted->size = slot->fixed = 0;
            if (FT_Set_Char_Size(hinted->face, 0, size, 72, 72))
                throw std::runtime_error("Unable to set hinted font size");
            slot->fixed = size;
        }
        slot->used = ++hinted->used;
        hinted->size = size;
        return hinted->face;
    }
    GlyphMetrics metric(int index, float size) const {
        const auto fixed_size = raster_size(size);
        const auto key = (std::uint64_t(fixed_size) << 32) | std::uint32_t(index);
        const auto found = metrics.find(key);
        if (found != metrics.end()) return found->second;
        const auto face = at_size(hint_pixels(size) * 64);
        if (FT_Load_Glyph(face, index, FT_LOAD_NO_AUTOHINT | FT_LOAD_NO_BITMAP))
            throw std::runtime_error("Unable to load hinted glyph metrics");
        const float advance = face->glyph->advance.x / 64.f;
        if (fixed_size != hinted->size) {
            at_size(fixed_size);
            if (FT_Load_Glyph(face, index, FT_LOAD_NO_AUTOHINT | FT_LOAD_NO_BITMAP))
                throw std::runtime_error("Unable to load font glyph bounds");
        }
        const auto& m = face->glyph->metrics;
        const float left = std::floor(m.horiBearingX / 64.f);
        const float top = -std::ceil(m.horiBearingY / 64.f);
        GlyphMetrics value{advance,
            {left, top, std::ceil((m.horiBearingX + m.width) / 64.f) - left,
             std::ceil((m.height - m.horiBearingY) / 64.f) - top}};
        if (metrics.size() >= 16384) metrics.clear();
        metrics.emplace(key, value);
        return value;
    }
    hb_font_t* shaper(unsigned pixels) const {
        const auto face = at_size(pixels * 64);
        if (!hinted->shape) {
            hinted->shape = hb_ft_font_create_referenced(face);
            hb_ft_font_set_load_flags(hinted->shape, FT_LOAD_NO_AUTOHINT | FT_LOAD_NO_BITMAP);
        } else hb_ft_font_changed(hinted->shape);
        return hinted->shape;
    }
    int raw(std::uint32_t cp) const {
        return bytes.empty() ? (hinted ? FT_Get_Char_Index(hinted->face, cp) : 0) :
            stbtt_FindGlyphIndex(&info, static_cast<int>(cp));
    }
    int glyph(std::uint32_t cp) const {
        int index = raw(cp);
        if (!index) index = raw(0xfffd);
        if (!index) index = raw('?');
        return index;
    }
    float kern(int prev, int next, float px) const {
        if (!bytes.empty()) return stbtt_GetGlyphKernAdvance(&info, prev, next) * scale(px);
        FT_Vector gap{};
        return FT_Get_Kerning(hinted->face, prev, next, FT_KERNING_UNSCALED, &gap) ? 0 : gap.x * scale(px);
    }
};

constexpr unsigned sans_sys = 15, app_faces = 16;

FontWeight upright(FontWeight weight) {
    if (weight == FontWeight::Italic) return FontWeight::Normal;
    if (weight == FontWeight::BoldIt) return FontWeight::Bold;
    return weight;
}

unsigned face_slot(FontFamily family, FontWeight weight) {
    if (family == FontFamily::Mono) return 10;
    if (family == FontFamily::Roboto)
        return weight == FontWeight::Normal ? sans_sys : upright(weight) == weight ? 11 : 9;
    if (family == FontFamily::Serif) return 12;
    if (family == FontFamily::Cond) return 13;
    if (family == FontFamily::Merri) return 14;
    if (weight == FontWeight::Italic) return 8;
    if (weight == FontWeight::BoldIt) return 9;
    if (family == FontFamily::Brand) return 7;
    if (family == FontFamily::Body) return weight == FontWeight::Bold ? 6 : 5;
    return weight == FontWeight::Bold ? 1 : weight == FontWeight::Medium ? 4 : 0;
}

using Faces = std::array<Face, app_faces>;

unsigned face_slot(const Faces& faces, FontFamily family, FontWeight weight) {
    const auto want = face_slot(family, weight);
    if (!faces[want].bytes.empty()) return want;
    if (want == sans_sys && !faces[11].bytes.empty()) return 11;
    const auto fallback = face_slot(family == FontFamily::Mono ? FontFamily::Body : family, upright(weight));
    if (!faces[fallback].bytes.empty()) return fallback;
    return upright(weight) == FontWeight::Bold ? 1 : 0;
}

struct FontBook {
    struct Entry { FontSrc src; Face face; };
    FontFind find;
    hb_language_t lang = HB_LANGUAGE_INVALID;
    std::deque<Entry> fonts;
    std::unordered_map<std::uint32_t, unsigned> picked;

    unsigned pick(std::uint32_t cp, FontWeight weight) {
        if (!find) return 0;
        const auto key = (cp << 3) | static_cast<unsigned>(weight);
        if (const auto at = picked.find(key); at != picked.end()) return at->second;
        if (picked.size() >= 65536) picked.clear();
        unsigned id = 0;
        if (auto src = find(cp, weight); src && !src->path.empty()) {
            const auto at = std::find_if(fonts.begin(), fonts.end(), [&](const Entry& entry) {
                return entry.src.path == src->path && entry.src.index == src->index &&
                    std::equal(entry.src.axes.begin(), entry.src.axes.end(), src->axes.begin(), src->axes.end(),
                        [](const FontAxis& a, const FontAxis& b) { return a.tag == b.tag && a.value == b.value; });
            });
            if (at != fonts.end()) {
                if (at->face.raw(cp)) id = app_faces + (at - fonts.begin());
            } else if (fonts.size() < 65536 - app_faces) {
                Face face;
                if (face.init(*src) && face.raw(cp)) {
                    id = app_faces + fonts.size();
                    fonts.push_back({std::move(*src), std::move(face)});
                }
            }
        }
        picked.emplace(key, id);
        return id;
    }

    const Face& face(unsigned id) const { return fonts[id - app_faces].face; }
};

struct GlyphPos {
    int index = 0;
    unsigned face = 0;
    float x = 0, y = 0;
    Rect ink;
    std::uint32_t emoji = 0;
    unsigned art = 0;
};

struct EmoRange {
    std::size_t first, last;
};

// Advances and GPOS use Android's integer physical size. Vertical font metrics
// retain the requested size so line boxes remain independent of hinting.
struct TextRun {
    Size size;
    Rect ink;
    std::vector<GlyphPos> glyphs;
    std::vector<EmoRange> art;
    TextMap map;
    bool shaped = false;
};

struct EmoScan {
    std::size_t end = 0;
    unsigned art = 0;

    unsigned tag(TextRun& run, std::string_view text, std::size_t first, std::size_t scalar,
                 std::size_t consumed, std::uint32_t cp, bool bitmap) {
        if (first < end) return consumed <= end ? art : 0;
        const auto bits = detail::emo_bits(cp);
        const bool keycap = cp == '#' || cp == '*' || (cp >= '0' && cp <= '9');
        if (!bitmap && !bits && (!keycap || scalar >= text.size() ||
                static_cast<unsigned char>(text[scalar]) < 0x80)) return 0;
        const auto seq = detail::emoji_end(text, scalar, cp, bits);
        if (!bitmap && !(bits & detail::emo_pic) && seq == scalar) return 0;
        const auto last = std::max(consumed, seq);
        end = detail::glyph_end(text, first);
        art = 0;
        if (detail::peek_cp(text, scalar) == 0xfe0e || end != last) return 0;
        run.art.push_back({first, last});
        art = static_cast<unsigned>(run.art.size());
        return art;
    }
};

struct EmojiSeq {
    std::string text;
    std::uint32_t key;
};

struct EmojiImg {
    ImageBitmap bitmap;
    float em_scale = 1;
    float baseline = .9f;
};

constexpr auto sys_emoji = std::numeric_limits<std::uint32_t>::max();

struct EmoCache {
    struct Item { std::string seq; EmojiInk ink; std::size_t cost; };
    std::list<Item> items;
    std::unordered_map<std::string_view, std::list<Item>::iterator> refs;
    EmoRead read;
    std::size_t bytes = 0;

    const EmojiInk& get(std::string_view seq) {
        if (auto hit = refs.find(seq); hit != refs.end()) {
            items.splice(items.begin(), items, hit->second);
            return hit->second->ink;
        }
        constexpr std::size_t budget = 10 * 1024 * 1024;
        auto ink = read(seq);
        auto pixels = ink.bitmap.empty() || ink.bitmap.gpu_tex() ? 0 : ink.bitmap.tex_data().size();
        if (!pixels || pixels >= budget || !std::isfinite(ink.advance) ||
            ink.advance <= 0 || ink.box.w <= 0 || ink.box.h <= 0) {
            ink = {};
            pixels = 0;
        }
        const auto cost = sizeof(Item) + seq.size() + pixels;
        while (!items.empty() && (bytes + cost > budget || items.size() >= 512)) {
            refs.erase(items.back().seq);
            bytes -= items.back().cost;
            items.pop_back();
        }
        items.push_front({std::string(seq), std::move(ink), cost});
        try { refs.emplace(items.front().seq, items.begin()); }
        catch (...) { items.pop_front(); throw; }
        bytes += cost;
        return items.front().ink;
    }

    void clear() { refs.clear(); items.clear(); bytes = 0; }
};

using EmojiMap = std::unordered_map<std::uint32_t, EmojiImg>;

std::uint32_t read_emo(const Face& face, const EmojiMap& emojis,
                      const std::vector<EmojiSeq>& seqs, EmoCache& extra, std::string_view text,
                      std::size_t start, std::size_t& last, std::uint32_t cp) {
    for (const auto& seq : seqs) {
        if (text.compare(start, seq.text.size(), seq.text) != 0) continue;
        last = start + seq.text.size();
        return seq.key;
    }
    const bool base = emojis.find(cp) != emojis.end();
    const bool variant = last < text.size() && static_cast<unsigned char>(text[last]) == 0xef;
    const bool as_text = variant && detail::peek_cp(text, last) == 0xfe0e;
    if (extra.read && !as_text) {
        const auto bits = detail::emo_bits(cp);
        const auto end = detail::emoji_end(text, last, cp, bits);
        const bool joined = end > last && !(base && end == last + 3 && variant &&
                                           detail::peek_cp(text, last) == 0xfe0f);
        const bool raster = !base && bits && ((bits & detail::emo_pic) || !face.raw(cp));
        if ((joined || raster) && start <= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            if (!extra.get(text.substr(start, end - start)).bitmap.empty()) {
                last = end;
                return sys_emoji;
            }
        }
    }
    return base && !as_text ? cp : 0;
}

std::pair<GlyphPos, float> emo_pos(const EmojiMap& emojis, EmoCache& extra, std::string_view text,
                                  std::size_t first, std::size_t last, std::uint32_t emoji,
                                  float size, float x, float y) {
    if (emoji == sys_emoji) {
        const auto len = last - first;
        const auto& glyph = extra.get(text.substr(first, len));
        const auto box = glyph.box;
        return {{static_cast<int>(first), static_cast<unsigned>(len), x, y,
                 {x + size * box.x, y + size * box.y, size * box.w, size * box.h}, sys_emoji},
                std::max(1.f, std::round(size * glyph.advance))};
    }
    const auto& image = emojis.at(emoji);
    // Android's color bitmap font uses whole-pixel advances.
    const float em = std::max(1.f, std::round(size * image.em_scale));
    return {{0, 0, x, y, {x, y - em * image.baseline, em, em}, emoji}, em};
}

TextRun plain_run(const Face& face, unsigned face_id, const Face& symbols,
                  const EmojiMap& emojis, const std::vector<EmojiSeq>& seqs, EmoCache& extra,
                  FontBook& book, FontWeight weight, const std::string& text, float size) {
    TextRun run;
    run.glyphs.reserve(text.size());
    const auto pixels = hint_pixels(size);
    const auto scale = face.scale(size);
    float x = 0, y = face.ascent * scale, width = 0;
    float left = 0, top = 0, right = 0, bottom = 0;
    float line_h = face.line_em() * scale;
    bool ink = false;
    int prev = 0, lines = 1;
    unsigned prev_face = face_id;
    EmoScan scan;
    const auto add_ink = [&](Rect box) {
        left = ink ? std::min(left, box.x) : box.x;
        top = ink ? std::min(top, box.y) : box.y;
        right = ink ? std::max(right, box.x + box.w) : box.x + box.w;
        bottom = ink ? std::max(bottom, box.y + box.h) : box.y + box.h;
        ink = true;
    };
    for (std::size_t i = 0; i < text.size();) {
        const auto start = i;
        auto cp = detail::next_cp(text, i);
        if (cp == '\r') continue;
        if (cp == '\n') {
            width = std::max(width, x);
            x = 0; y += line_h; prev = 0; prev_face = face_id; ++lines;
            continue;
        }
        if (cp == 0x200d || cp == 0xfe0e || cp == 0xfe0f) continue;
        if (cp == '\t') cp = ' ';
        const auto scalar = i;
        const auto emoji = read_emo(face, emojis, seqs, extra, text, start, i, cp);
        const auto art = scan.tag(run, text, start, scalar, i, cp, emoji != 0);
        if (emoji) {
            auto [glyph, advance] = emo_pos(emojis, extra, text, start, i, emoji, size, x, y);
            glyph.art = art;
            run.glyphs.push_back(glyph);
            add_ink(glyph.ink);
            x += advance;
            prev = 0;
            continue;
        }
        const Face* glyph_face = &face;
        unsigned glyph_face_id = face_id;
        int index = face.raw(cp);
        if (!index && !symbols.bytes.empty()) {
            const int symbol_index = stbtt_FindGlyphIndex(&symbols.info, static_cast<int>(cp));
            if (symbol_index) {
                glyph_face = &symbols;
                glyph_face_id = 3;
                index = symbol_index;
            }
        }
        if (!index) {
            if (const auto sys = book.pick(cp, weight)) {
                glyph_face = &book.face(sys);
                glyph_face_id = sys;
                index = glyph_face->raw(cp);
            }
        }
        if (!index) index = face.glyph(cp);
        // Minikin shapes words separately, so GPOS must not cross a space.
        if (cp != ' ' && prev && prev_face == glyph_face_id) {
            const float kern = glyph_face->kern(prev, index, static_cast<float>(pixels));
            x += std::round(kern * 256) / 256;
        }
        const auto metric = glyph_face->metric(index, size);
        if (metric.ink.w > 0 && metric.ink.h > 0) {
            const float gx0 = x + metric.ink.x, gx1 = gx0 + metric.ink.w;
            const float gy0 = y + metric.ink.y, gy1 = gy0 + metric.ink.h;
            run.glyphs.push_back({index, glyph_face_id, x, y,
                                  {gx0, gy0, gx1 - gx0, gy1 - gy0}, 0, art});
            add_ink({gx0, gy0, gx1 - gx0, gy1 - gy0});
        }
        x += metric.advance;
        prev = cp == ' ' ? 0 : index;
        prev_face = glyph_face_id;
    }
    run.size = {std::max(width, x), line_h * lines};
    if (ink) run.ink = {left, top, right - left, bottom - top};
    return run;
}

bool needs_shape(std::string_view text) {
    const auto uni = hb_unicode_funcs_get_default();
    for (std::size_t at = 0; at < text.size();) {
        const auto cp = detail::next_cp(text, at);
        if (cp < 0x80 || cp == 0x200d || cp == 0xfe0e || cp == 0xfe0f) continue;
        const auto type = SBCodepointGetBidiType(cp);
        if (type == SBBidiTypeR || type == SBBidiTypeAL || type == SBBidiTypeAN ||
            type == SBBidiTypeBN || cp == 0x200e ||
            (cp >= 0x202a && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069) ||
            cp == 0x2028 || cp == 0x2029) return true;
        switch (hb_unicode_script(uni, cp)) {
        case HB_SCRIPT_LATIN:
        case HB_SCRIPT_GREEK:
        case HB_SCRIPT_CYRILLIC:
        case HB_SCRIPT_COMMON:
        case HB_SCRIPT_INHERITED:
        case HB_SCRIPT_UNKNOWN:
            if (hb_unicode_combining_class(uni, cp)) return true;
            break;
        default:
            return true;
        }
    }
    return false;
}

struct Rune {
    std::size_t first, last;
    std::uint32_t emoji;
    unsigned face;
    FontWeight weight;
    unsigned art;
};

struct FontPart {
    std::size_t first, last;
    unsigned font;
    hb_script_t script;
};

bool script_set(hb_script_t script) {
    return script != HB_SCRIPT_COMMON && script != HB_SCRIPT_INHERITED && script != HB_SCRIPT_UNKNOWN &&
        script != HB_SCRIPT_INVALID;
}

TextRun shape_run(const Faces& faces, unsigned face_id, const Face& symbols,
                  const EmojiMap& emojis, const std::vector<EmojiSeq>& seqs, EmoCache& extra,
                  FontBook& book, FontWeight weight, const std::string& text, float size, TextDir dir,
                  const std::vector<FontSpan>& styles) {
    const auto& face = faces[face_id];
    TextRun run;
    run.shaped = true;
    const unsigned pixels = hint_pixels(size);
    const float scale = face.scale(size), line_h = face.line_em() * scale;
    const auto uni = hb_unicode_funcs_get_default();
    const auto font = [&](unsigned id) -> const Face& {
        return id < faces.size() ? faces[id] : book.face(id);
    };
    const auto add = [&](const GlyphPos& glyph) {
        const auto& box = glyph.ink;
        if (box.w <= 0 || box.h <= 0) return;
        if (run.glyphs.empty()) run.ink = box;
        else {
            const float left = std::min(run.ink.x, box.x), top = std::min(run.ink.y, box.y);
            const float right = std::max(run.ink.x + run.ink.w, box.x + box.w);
            const float bottom = std::max(run.ink.y + run.ink.h, box.y + box.h);
            run.ink = {left, top, right - left, bottom - top};
        }
        run.glyphs.push_back(glyph);
    };
    const std::unique_ptr<hb_buffer_t, decltype(&hb_buffer_destroy)> buf(hb_buffer_create(), hb_buffer_destroy);
    std::vector<hb_codepoint_t> codes;
    std::vector<Rune> runes;
    std::vector<FontPart> parts;
    std::vector<std::size_t> graphemes;
    const auto base = dir == TextDir::Auto ? SBLevelDefaultLTR : dir == TextDir::Rtl ? SBLevel(1) : SBLevel(0);
    float y = face.ascent * scale;
    bool first_line = true;
    std::size_t at = 0;
    EmoScan scan;
    auto style = styles.begin();
    for (;;) {
        runes.clear();
        codes.clear();
        bool newline = false;
        while (at < text.size()) {
            const auto first = at;
            auto cp = detail::next_cp(text, at);
            if (cp == '\r') continue;
            if (cp == '\n' || cp == 0x2028 || SBCodepointGetBidiType(cp) == SBBidiTypeB) {
                newline = true;
                break;
            }
            if (cp == '\t') cp = ' ';
            while (style != styles.end() && style->last <= first) ++style;
            const bool span = style != styles.end() && style->first <= first;
            const auto id = span ? face_slot(faces, style->family, style->weight) : face_id;
            const auto scalar = at;
            const auto emoji = read_emo(font(id), emojis, seqs, extra, text, first, at, cp);
            const auto art = scan.tag(run, text, first, scalar, at, cp, emoji != 0);
            codes.push_back(cp);
            runes.push_back({first, at, emoji, id, span ? style->weight : weight, art});
        }
        run.size.h += line_h;
        if (!codes.empty()) {
            const SBCodepointSequence seq{SBStringEncodingUTF32, codes.data(), codes.size()};
            const std::unique_ptr<std::remove_pointer_t<SBAlgorithmRef>, decltype(&SBAlgorithmRelease)>
                algo(SBAlgorithmCreate(&seq), SBAlgorithmRelease);
            if (!algo) return plain_run(face, face_id, symbols, emojis, seqs, extra, book, weight, text, size);
            const std::unique_ptr<std::remove_pointer_t<SBParagraphRef>, decltype(&SBParagraphRelease)>
                para(SBAlgorithmCreateParagraph(algo.get(), 0, codes.size(), base), SBParagraphRelease);
            if (!para) return plain_run(face, face_id, symbols, emojis, seqs, extra, book, weight, text, size);
            const std::unique_ptr<std::remove_pointer_t<SBLineRef>, decltype(&SBLineRelease)>
                line(SBParagraphCreateLine(para.get(), 0, codes.size()), SBLineRelease);
            if (!line) return plain_run(face, face_id, symbols, emojis, seqs, extra, book, weight, text, size);
            if (first_line) run.map.rtl = SBParagraphGetBaseLevel(para.get()) & 1;
            float x = 0;
            const auto* visual = SBLineGetRunsPtr(line.get());
            for (std::size_t r = 0; r < SBLineGetRunCount(line.get()); ++r) {
                const auto& bi = visual[r];
                const auto stop = bi.offset + bi.length;
                parts.clear();
                hb_script_t script = HB_SCRIPT_COMMON;
                for (auto i = bi.offset; i < stop; ++i) {
                    const auto next = hb_unicode_script(uni, codes[i]);
                    if (script_set(next)) { script = next; break; }
                }
                for (auto i = bi.offset; i < stop; ++i) {
                    const auto cp = codes[i];
                    const auto found = hb_unicode_script(uni, cp);
                    const auto cat = hb_unicode_general_category(uni, cp);
                    if (script_set(found)) script = found;
                    auto id = runes[i].face;
                    if (!runes[i].emoji) {
                        if (!parts.empty() && !runes[parts.back().first].emoji &&
                            (cat == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK ||
                             cat == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK ||
                             cat == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK ||
                             cat == HB_UNICODE_GENERAL_CATEGORY_FORMAT))
                            id = parts.back().font;
                        if (!font(id).raw(cp) && cat != HB_UNICODE_GENERAL_CATEGORY_FORMAT &&
                            cp != 0xfe0e && cp != 0xfe0f) {
                            if (symbols.raw(cp)) id = 3;
                            else if (const auto sys = book.pick(cp, runes[i].weight)) id = sys;
                        }
                    }
                    if (!parts.empty() && !runes[i].emoji && !runes[parts.back().first].emoji &&
                        parts.back().font == id && parts.back().script == script)
                        parts.back().last = i + 1;
                    else parts.push_back({i, i + 1, id, script});
                }

                const bool rtl = bi.level & 1;
                if (rtl) std::reverse(parts.begin(), parts.end());
                const auto span = [&](std::size_t a, std::size_t b, float left, float right,
                                      hb_font_t* shaper, hb_codepoint_t glyph, float shift) {
                    if (!first_line || newline || a >= b) return;
                    const auto start = runes[a].first, end = runes[b - 1].last;
                    const auto first = detail::glyph_end(text, start);
                    if (first >= end) {
                        run.map.spans.push_back({start, end, rtl ? right : left, rtl ? left : right, bi.level});
                        return;
                    }
                    graphemes.assign({start, first});
                    for (auto next = detail::glyph_end(text, first); next < end;
                         next = detail::glyph_end(text, next)) graphemes.push_back(next);
                    graphemes.push_back(end);
                    const auto count = graphemes.size() - 1;
                    std::array<hb_position_t, 16> carets;
                    unsigned slots = carets.size();
                    bool gdef = shaper && count <= carets.size() + 1 &&
                        hb_ot_layout_get_ligature_carets(shaper, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR,
                                                       glyph, 0, &slots, carets.data()) == count - 1;
                    if (gdef) {
                        std::sort(carets.begin(), carets.begin() + slots);
                        gdef = left < shift + carets[0] / 64.f &&
                            shift + carets[slots - 1] / 64.f < right;
                    }
                    float edge = left;
                    for (std::size_t i = 0; i < count; ++i) {
                        const auto n = rtl ? count - 1 - i : i;
                        const float next = i + 1 == count ? right : gdef ? shift + carets[i] / 64.f :
                            left + (right - left) * (i + 1) / count;
                        run.map.spans.push_back({graphemes[n], graphemes[n + 1],
                                                rtl ? next : edge, rtl ? edge : next, bi.level});
                        edge = next;
                    }
                };
                for (const auto& part : parts) {
                    const auto& rune = runes[part.first];
                    if (rune.emoji) {
                        auto [glyph, advance] = emo_pos(emojis, extra, text, rune.first, rune.last,
                                                       rune.emoji, size, x, y);
                        glyph.art = rune.art;
                        add(glyph);
                        span(part.first, part.last, x, x + advance, nullptr, 0, 0);
                        x += advance;
                        continue;
                    }
                    hb_buffer_reset(buf.get());
                    hb_buffer_set_direction(buf.get(), rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
                    hb_buffer_set_script(buf.get(), part.script);
                    hb_buffer_set_language(buf.get(), book.lang);
                    hb_buffer_set_flags(buf.get(), HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES);
                    hb_buffer_add_codepoints(buf.get(), codes.data(), codes.size(),
                                             part.first, part.last - part.first);
                    const auto& f = font(part.font);
                    auto* shaper = f.shaper(pixels);
                    hb_shape(shaper, buf.get(), nullptr, 0);
                    unsigned count = 0;
                    const auto* info = hb_buffer_get_glyph_infos(buf.get(), &count);
                    const auto* pos = hb_buffer_get_glyph_positions(buf.get(), nullptr);
                    auto right = part.last;
                    if (!count)
                        span(part.first, part.last, x, x, nullptr, 0, 0);
                    else if (!rtl)
                        span(part.first, info[0].cluster, x, x, nullptr, 0, 0);
                    for (unsigned i = 0; i < count;) {
                        const auto first = i;
                        const auto cluster = info[i].cluster;
                        const float begin = x;
                        do {
                            const int glyph = info[i].codepoint;
                            auto box = f.metric(glyph, size).ink;
                            const float gx = x + pos[i].x_offset / 64.f, gy = y - pos[i].y_offset / 64.f;
                            box.x += gx;
                            box.y += gy;
                            add({glyph, part.font, gx, gy, box, 0, runes[cluster].art});
                            x += pos[i++].x_advance / 64.f;
                        } while (i < count && info[i].cluster == cluster);
                        const auto next = i < count ? static_cast<std::size_t>(info[i].cluster) : part.last;
                        if (i == first + 1 && runes[cluster].last < runes[(rtl ? right : next) - 1].last)
                            f.at_size(pixels * 64);
                        span(cluster, rtl ? right : next, begin, x, i == first + 1 ? shaper : nullptr,
                             info[first].codepoint, begin + pos[first].x_offset / 64.f);
                        if (rtl) right = cluster;
                    }
                    if (rtl && count)
                        span(part.first, right, x, x, nullptr, 0, 0);
                }
            }
            run.size.w = std::max(run.size.w, x);
        }
        if (!newline) break;
        first_line = false;
        y += line_h;
    }
    return run;
}

struct RunCache {
    struct Item { std::string key; TextRun run; std::size_t bytes = 0; };
    std::list<Item> items;
    std::unordered_map<std::string, std::list<Item>::iterator> lookup;
    std::size_t bytes = 0;

    const TextRun& get(const Faces& faces, unsigned face_id, const Face& symbols, const EmojiMap& emojis,
                       const std::vector<EmojiSeq>& seqs, EmoCache& extra, FontBook& book, FontWeight weight,
                       const std::string& text, float size, TextDir dir, const std::vector<FontSpan>& spans,
                       TextRun& scratch) {
        std::string key(sizeof(size), '\0');
        std::memcpy(&key[0], &size, sizeof(size));
        key += static_cast<char>(weight);
        key += static_cast<char>(dir == TextDir::Ltr ? TextDir::Auto : dir);
        key += static_cast<char>(!spans.empty());
        if (!spans.empty()) {
            const auto count = spans.size();
            key.append(reinterpret_cast<const char*>(&count), sizeof(count));
            for (const auto& span : spans) {
                key.append(reinterpret_cast<const char*>(&span.first), sizeof(span.first));
                key.append(reinterpret_cast<const char*>(&span.last), sizeof(span.last));
                key += static_cast<char>(span.family);
                key += static_cast<char>(span.weight);
            }
        }
        key += text;
        auto found = lookup.find(key);
        bool shape = dir == TextDir::Rtl || !spans.empty();
        if (dir == TextDir::Ltr && (shape || (found == lookup.end() ? needs_shape(text) : found->second->run.shaped))) {
            // Auto and explicit LTR share layout for the simple script path.
            shape = true;
            key[sizeof(size) + 1] = static_cast<char>(dir);
            found = lookup.find(key);
        }
        if (found != lookup.end()) {
            items.splice(items.begin(), items, found->second);
            return found->second->run;
        }
        if (dir == TextDir::Auto && !shape) shape = needs_shape(text);
        scratch = shape
            ? shape_run(faces, face_id, symbols, emojis, seqs, extra, book, weight, text, size, dir, spans)
            : plain_run(faces[face_id], face_id, symbols, emojis, seqs, extra, book, weight, text, size);
        const std::size_t cost = key.size() * 2 + scratch.glyphs.capacity() * sizeof(GlyphPos) +
            scratch.art.capacity() * sizeof(EmoRange) + scratch.map.spans.capacity() * sizeof(TextSpan) +
            sizeof(Item) + 96;
        if (cost > cache_max) return scratch;
        while (!items.empty() && (bytes + cost > cache_max || items.size() >= 2048)) {
            auto& last = items.back();
            bytes -= last.bytes;
            lookup.erase(last.key);
            items.pop_back();
        }
        items.push_front({std::move(key), std::move(scratch), cost});
        try { lookup.emplace(items.front().key, items.begin()); }
        catch (...) { items.pop_front(); throw; }
        bytes += cost;
        return items.front().run;
    }

    void clear() { lookup.clear(); items.clear(); bytes = 0; }
};

std::unordered_map<GlCanvas*, EmoPaint>& emo_paints() {
    static thread_local std::unordered_map<GlCanvas*, EmoPaint> paints;
    return paints;
}

} // namespace

void set_emo_paint(GlCanvas& canvas, EmoPaint paint) {
    if (paint) emo_paints().insert_or_assign(&canvas, std::move(paint));
    else emo_paints().erase(&canvas);
}

struct GlCanvas::Impl {
    GLuint program = 0, flat_program = 0, text_prog = 0;
    GLuint vao = 0, text_vao = 0, vbo = 0, atlas = 0;
    FilterPipeline filter;
    ScatDraw scatter;
    detail::VideoBlur vid_blur;
    GLint view_loc = -1, rect_loc = -1, color_loc = -1, a_loc = -1, b_loc = -1;
    GLint rad_loc = -1, width_loc = -1, mode_loc = -1, tex_loc = -1;
    GLint quad_box_loc = -1, quad_uv_loc = -1, turn_loc = -1, mirror_loc = -1, flat_box_loc = -1;
    GLint text_view = -1;
    GLint stops_loc = -1, stop_pos_loc = -1, stop_count_loc = -1;
    GLint flat_view_loc = -1, flat_rect_loc = -1, flat_color_loc = -1, flat_mid_loc = -1;
    // Effect passes use their own programs and leave these canvas uniforms intact.
    struct DrawState {
        int mode = -1;
        std::optional<std::array<float, 4>> color, radii;
    } uniforms;
    Faces faces;
    std::array<RunCache, app_faces> runs;
    FontBook book;
    std::unordered_map<std::uint32_t, EmojiImg> emojis;
    std::vector<EmojiSeq> seqs;
    EmoCache extra;
    std::uint32_t next_seq = 0x110000;
    struct BitmapTexture {
        GLuint texture = 0;
        std::size_t bytes = 0;
        std::uint64_t last_used = 0;
        std::uint64_t stamp = 0;
    };
    struct UploadState {
        GLint alignment = 4, row_length = 0, skip_pixels = 0, skip_rows = 0, unpack_buffer = 0;
        bool saved = false;
    } upload_state;
    std::unordered_map<std::uint64_t, BitmapTexture> bitmap_textures;
    std::size_t bitmap_bytes = 0;
    std::uint64_t frame_index = 0;
    bool ready = false, drawing = false, opaque_frame = false, preserve_state = true;
    bool clear_only = false;
    Color clear_rgb, base_rgb;
    int base_fills = 0;
    struct BaseImage {
        std::shared_ptr<const PaintId> id;
        std::array<float, 8> underlay{};
        int w = 0, h = 0, fills = 0;
        float density = 0;
        EGLSurface surface = EGL_NO_SURFACE;
        std::uint64_t seen = 0;
        GLuint texture = 0;
        bool ready = false;
    } base;
    EGLSurface base_surf = EGL_NO_SURFACE;
    bool base_ok = false;
    int width = 0, height = 0;
    int max_texture_size = 0;
    GLint win_samples = -1;
    GLuint layer_fb = 0;
    int atlas_x = 1, atlas_y = 1, row_h = 0;
    int put_x = 0, put_y = 0, put_h = 0, put_end = 0;
    std::vector<unsigned char> atlas_row;
    float density = 1;
    std::unordered_map<std::uint64_t, Glyph> glyphs;
    std::vector<TextVert> batch;
    std::vector<Rect> clips;
    std::array<int, 4> scissor_px{};
    Rect view_clip;
    Saved saved;
    // Window draws since begin(), in order. A backdrop reuses the previous
    // frame's blur only when every draw reaching its sample matches.
    struct DrawMark {
        std::array<int, 4> box;
        std::uint64_t key;
        bool live;
    };
    std::vector<DrawMark> marks;
    int mute = 0;
    // Draws in this scope belong to content already marked by identity.
    struct Hush {
        Impl& gl;
        explicit Hush(Impl& value) : gl(value) { ++gl.mute; }
        ~Hush() { --gl.mute; }
    };
    struct BlurMemo {
        std::uint64_t key = 0, used = 0;
        std::shared_ptr<FilterTarget> small;
    };
    std::vector<BlurMemo> memos;
    // A window region copied while an earlier backdrop had already resolved
    // the tiles. It stands in for the window until a draw reaches it.
    struct Grab {
        std::array<int, 4> box;
        std::array<int, 2> at;
        GLint frame = 0;
        std::size_t since = 0;
        std::shared_ptr<FilterTarget> copy;
    };
    std::vector<std::array<int, 4>> reads, last_reads;
    std::vector<Grab> grabs;

    unsigned face_id(FontFamily family, FontWeight weight) const {
        return face_slot(faces, family, weight);
    }
    const Face& face(FontWeight weight, FontFamily family = FontFamily::Default) const {
        return faces[face_id(family, weight)];
    }
    const TextRun& run(const std::string& text, float size, FontWeight weight, TextRun& scratch,
                       FontFamily family = FontFamily::Default, TextDir dir = TextDir::Auto,
                       const std::vector<FontSpan>& spans = {}) {
        auto index = face_id(family, weight);
        return runs[index].get(faces, index, faces[3], emojis, seqs, extra, book,
                               weight, text, size * density, dir, spans, scratch);
    }

    void prepare_bitmap_upload() {
        if (!preserve_state && drawing) return;
        if (!upload_state.saved) {
            glGetIntegerv(GL_UNPACK_ALIGNMENT, &upload_state.alignment);
            glGetIntegerv(GL_UNPACK_ROW_LENGTH, &upload_state.row_length);
            glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &upload_state.skip_pixels);
            glGetIntegerv(GL_UNPACK_SKIP_ROWS, &upload_state.skip_rows);
            glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &upload_state.unpack_buffer);
            upload_state.saved = true;
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
        }
    }

    void restore_bitmap_upload() {
        if (!upload_state.saved) return;
        glPixelStorei(GL_UNPACK_ALIGNMENT, upload_state.alignment);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, upload_state.row_length);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, upload_state.skip_pixels);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, upload_state.skip_rows);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(upload_state.unpack_buffer));
        upload_state.saved = false;
    }

    void restore_canvas_state() {
        glBindFramebuffer(GL_FRAMEBUFFER, layer_fb);
        glViewport(0, 0, width, height);
        glUseProgram(program);
        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, atlas);
        glBindSampler(0, 0);
        glEnable(GL_DITHER);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_SCISSOR_TEST);
        scissor(true);
    }

    static void restore_canvas_state_fast(void* value) {
        static_cast<Impl*>(value)->restore_canvas_state();
    }

    void scissor(bool force = false) {
        Rect box = clips.empty() ? Rect{0, 0, width / density, height / density} : clips.back();
        int left = std::max(0, static_cast<int>(std::floor(box.x * density)));
        int top = std::max(0, static_cast<int>(std::floor(box.y * density)));
        int right = std::min(width, static_cast<int>(std::ceil((box.x + box.w) * density)));
        int bottom = std::min(height, static_cast<int>(std::ceil((box.y + box.h) * density)));
        int clip_w = std::max(0, right - left), clip_h = std::max(0, bottom - top);
        const std::array<int, 4> bounds{left, height - bottom, clip_w, clip_h};
        if (force || bounds != scissor_px) {
            flush();
            glScissor(bounds[0], bounds[1], bounds[2], bounds[3]);
            scissor_px = bounds;
        }
        // Use the expanded pixel scissor, not its narrower logical rectangle.
        view_clip = {left / density, top / density, clip_w / density, clip_h / density};
    }

    bool visible(Rect box, float pad = 0) const {
        if (view_clip.w <= 0 || view_clip.h <= 0) return false;
        return !(box.x + box.w + pad < view_clip.x || box.y + box.h + pad < view_clip.y ||
                 box.x - pad > view_clip.x + view_clip.w || box.y - pad > view_clip.y + view_clip.h);
    }

    // CPU pixels are immutable per stamp. A GPU texture is stable only when
    // its owner guarantees it; otherwise the draw counts as changed.
    static void add_image(DrawHash& hash, bool& live, const ImageBitmap& image) {
        hash.add(image.identity()).add(image.revision()).add(image.frame_id());
        hash.add(image.width()).add(image.height());
        const auto* tex = image.gpu_tex();
        if (!tex) return;

        hash.add(tex->name());
        live = live || !tex->fixed();
    }

    static void add_spec(DrawHash& hash, const BlurSpec& spec) {
        hash.add(spec.radius).add(spec.scale).add(spec.tint).add(spec.noise);
        hash.add(spec.ramp).add(spec.feather).add(spec.corner).add(spec.corners).add(spec.tone);
    }

    // Record the window pixels a draw can reach inside the active scissor.
    void mark(Rect area, const DrawHash& hash, bool live = false) {
        if (!drawing || layer_fb || mute) return;

        const int clip_y = height - scissor_px[1] - scissor_px[3];
        std::array<int, 4> box{scissor_px[0], clip_y, scissor_px[0] + scissor_px[2], clip_y + scissor_px[3]};
        if (std::isfinite(area.x) && std::isfinite(area.y) && std::isfinite(area.w) && std::isfinite(area.h)) {
            const auto px = [](float value, int lo, int hi) {
                return static_cast<int>(std::clamp(value, static_cast<float>(lo), static_cast<float>(hi)));
            };
            // One extra pixel covers edge antialiasing and rounding.
            const int left = px(std::floor(area.x * density) - 1, box[0], box[2]);
            const int top = px(std::floor(area.y * density) - 1, box[1], box[3]);
            const int right = px(std::ceil((area.x + area.w) * density) + 1, box[0], box[2]);
            const int bottom = px(std::ceil((area.y + area.h) * density) + 1, box[1], box[3]);
            box = {left, top, right, bottom};
        }
        if (box[0] >= box[2] || box[1] >= box[3]) return;

        DrawHash key = hash;
        for (int edge : scissor_px) {
            key.add(edge);
        }
        marks.push_back({box, key.value, live});
    }

    Rect full_area() const { return {0, 0, width / density, height / density}; }

    // Fingerprint, in draw order, every mark that reaches a pixel region.
    std::uint64_t region_key(const std::array<int, 4>& area, bool& live) const {
        DrawHash hash;
        for (const auto& item : marks) {
            if (item.box[0] >= area[2] || item.box[2] <= area[0] ||
                item.box[1] >= area[3] || item.box[3] <= area[1]) continue;
            hash.add(item.key);
            live = live || item.live;
        }
        return hash.value;
    }

    // A memo is valid only if it was produced on this or the previous frame
    // in the current context.
    BlurMemo* find_memo(std::uint64_t key) {
        for (auto& memo : memos) {
            if (memo.key != key || memo.used + 1 < frame_index || !memo.small->texture ||
                memo.small->context != eglGetCurrentContext()) continue;
            memo.used = frame_index;
            return &memo;
        }
        return nullptr;
    }

    // True if a draw marked after index from reaches the pixel region.
    bool touched(const std::array<int, 4>& area, std::size_t from) const {
        for (std::size_t at = from; at < marks.size(); ++at) {
            const auto& box = marks[at].box;
            if (box[0] < area[2] && box[2] > area[0] && box[1] < area[3] && box[3] > area[1]) return true;
        }
        return false;
    }

    // Linear blits may read a texel past the region, so copies keep a margin.
    std::array<int, 4> grab_area(const std::array<int, 4>& box) const {
        return {std::max(0, box[0] - 2), std::max(0, box[1] - 2),
                std::min(width, box[2] + 2), std::min(height, box[3] + 2)};
    }

    const Grab* find_grab(const std::array<int, 4>& box, GLint frame) const {
        for (auto it = grabs.rbegin(); it != grabs.rend(); ++it) {
            if (it->box != box || it->frame != frame) continue;
            return touched(grab_area(box), it->since) ? nullptr : &*it;
        }
        return nullptr;
    }

    // Each readback of the window resolves every tile. While they are
    // resolved, copy the regions that later backdrops read last frame.
    void take_grabs(GLint frame) {
        for (const auto& box : last_reads) {
            if (grabs.size() >= grab_max) break;
            if (std::find(reads.begin(), reads.end(), box) != reads.end() || find_grab(box, frame)) continue;
            const auto area = grab_area(box);
            const int w = area[2] - area[0], h = area[3] - area[1];
            if (w <= 0 || h <= 0 || w > max_texture_size || h > max_texture_size) continue;
            auto copy = filter.target(w, h);
            filter.blit(*copy, frame, {area[0], height - area[1], area[2], height - area[3]}, GL_NEAREST, false);
            grabs.push_back({box, {area[0], area[1]}, frame, marks.size(), std::move(copy)});
        }
    }

    void keep_memo(std::uint64_t key, std::shared_ptr<FilterTarget> small) {
        auto slot = std::find_if(memos.begin(), memos.end(), [&](const BlurMemo& memo) {
            return memo.key == key;
        });
        if (slot == memos.end() && memos.size() >= memo_max) {
            slot = std::min_element(memos.begin(), memos.end(), [](const BlurMemo& a, const BlurMemo& b) {
                return a.used < b.used;
            });
        }
        if (slot == memos.end()) slot = memos.insert(memos.end(), BlurMemo{});
        *slot = {key, frame_index, std::move(small)};
    }

    void put_row() {
        if (!put_h) return;
        const bool restore = !drawing || (preserve_state && !upload_state.saved);
        if (restore) prepare_bitmap_upload();
        glPixelStorei(GL_UNPACK_ROW_LENGTH, atlas_px);
        glTexSubImage2D(GL_TEXTURE_2D, 0, put_x, put_y, put_end - put_x, put_h,
                         GL_RED, GL_UNSIGNED_BYTE, atlas_row.data() + put_x);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        if (restore) restore_bitmap_upload();
        put_h = 0;
    }

    bool full_box(Rect box) const {
        return box.x == 0 && box.y == 0 && box.w == width / density && box.h == height / density &&
               scissor_px == std::array<int, 4>{0, 0, width, height};
    }

    void flush() {
        if (base_fills) {
            const Rect box{0, 0, width / density, height / density};
            const float pad = 1.5f / density;
            const Rect area{-pad, -pad, box.w + 2 * pad, box.h + 2 * pad};
            for (int i = 0; i < base_fills; ++i) flat_rect(box, area, base_rgb);
            base_fills = 0;
        }
        put_row();
        if (batch.empty()) return;
        // Preserve draw order across clips, photos, shapes and backdrop captures.
        glUseProgram(text_prog);
        glBindVertexArray(text_vao);
        glUniform2f(text_view, width / density, height / density);
        glBufferData(GL_ARRAY_BUFFER, batch.size() * sizeof(TextVert), batch.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(batch.size()));
        glBindVertexArray(vao);
        glUseProgram(program);
        batch.clear();
    }

    GLuint bitmap_texture(const ImageBitmap& bitmap, bool& transient) {
        if (bitmap.empty()) return 0;
        auto found = bitmap_textures.find(bitmap.identity());
        if (found != bitmap_textures.end()) {
            found->second.last_used = frame_index;
            if (found->second.stamp == bitmap.frame_id()) return found->second.texture;
            prepare_bitmap_upload();
            glBindTexture(GL_TEXTURE_2D, found->second.texture);
            const auto box = bitmap.upload_box(found->second.stamp);
            const auto offset = (static_cast<std::size_t>(box.y) * bitmap.width() + box.x) * 4;
            const bool strided = box.w != bitmap.width();
            if (strided) glPixelStorei(GL_UNPACK_ROW_LENGTH, bitmap.width());
            glTexSubImage2D(GL_TEXTURE_2D, 0, box.x, box.y, box.w, box.h,
                            GL_RGBA, GL_UNSIGNED_BYTE, bitmap.tex_data().data() + offset);
            if (strided) glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            // Canvas drawing owns texture unit zero for the frame. Let image()
            // bind the requested texture and return to the atlas after drawing;
            // avoid synchronous GL state reads on every animated media frame.
            glBindTexture(GL_TEXTURE_2D, atlas);
            found->second.stamp = bitmap.frame_id();
            transient = false;
            if (!drawing) restore_bitmap_upload();
            return found->second.texture;
        }
        if (bitmap.width() > max_texture_size || bitmap.height() > max_texture_size)
            throw std::length_error("image exceeds the OpenGL texture limit");
        const auto& pixels = bitmap.tex_data();
        const std::size_t bytes = pixels.size();
        const bool cache = bytes <= image_cache_max;
        while (cache && !bitmap_textures.empty() && bitmap_bytes > image_cache_max - bytes) {
            auto oldest = std::min_element(bitmap_textures.begin(), bitmap_textures.end(),
                [](const auto& a, const auto& b) { return a.second.last_used < b.second.last_used; });
            glDeleteTextures(1, &oldest->second.texture);
            bitmap_bytes -= oldest->second.bytes;
            bitmap_textures.erase(oldest);
        }
        prepare_bitmap_upload();
        GLuint texture = 0;
        glGenTextures(1, &texture);
        if (!texture) throw std::runtime_error("Could not allocate image texture");
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (bitmap.is_mask()) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_ONE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_G, GL_ONE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_ONE);
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bitmap.width(), bitmap.height(), 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindTexture(GL_TEXTURE_2D, atlas);
        const GLenum error = glGetError();
        if (!drawing) restore_bitmap_upload();
        if (error != GL_NO_ERROR) {
            glDeleteTextures(1, &texture);
            throw std::runtime_error("Image texture upload failed: " + std::to_string(error));
        }
        if (cache) {
            try {
                bitmap_textures.emplace(bitmap.identity(),
                                        BitmapTexture{texture, bytes, frame_index, bitmap.frame_id()});
            } catch (...) {
                glDeleteTextures(1, &texture);
                throw;
            }
            bitmap_bytes += bytes;
            transient = false;
        } else {
            transient = true;
        }
        return texture;
    }

    void quad(Rect box, float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1, const Rect* bounds = nullptr) {
        if (!visible(bounds ? *bounds : box)) return;
        clear_only = false;
        glUniform4f(quad_box_loc, box.x, box.y, box.x + box.w, box.y + box.h);
        // Only icons and images sample the immediate quad's texture coordinates.
        if (uniforms.mode == 4 || uniforms.mode == 8 || uniforms.mode == 14 || uniforms.mode == 15 || uniforms.mode == 16)
            glUniform4f(quad_uv_loc, u0, v0, u1, v1);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    void glyph_box(Rect box, const Glyph& glyph, Color ink, float bucket) {
        if (!visible(box)) return;
        if (batch.size() + 6 > batch_max) flush();
        clear_only = false;
        const float right = box.x + box.w, bottom = box.y + box.h;
        const float u0 = float(glyph.x) / atlas_px, v0 = float(glyph.y) / atlas_px;
        const float u1 = float(glyph.x + glyph.w) / atlas_px, v1 = float(glyph.y + glyph.h) / atlas_px;
        const TextVert tl{{box.x, box.y}, {u0, v0}, ink, bucket};
        const TextVert tr{{right, box.y}, {u1, v0}, ink, bucket};
        const TextVert bl{{box.x, bottom}, {u0, v1}, ink, bucket};
        const TextVert br{{right, bottom}, {u1, v1}, ink, bucket};
        batch.insert(batch.end(), {tl, tr, bl, bl, tr, br});
    }

    void mode(int value) {
        if (uniforms.mode == value) return;
        glUniform1i(mode_loc, value);
        uniforms.mode = value;
    }

    void color(Color c) {
        const std::array<float, 4> values{c.r, c.g, c.b, std::max(0.f, std::min(1.f, c.a))};
        if (uniforms.color == values) return;
        glUniform4f(color_loc, values[0], values[1], values[2], values[3]);
        uniforms.color = values;
    }

    void radii(const std::array<float, 4>& values) {
        if (uniforms.radii == values) return;
        glUniform4f(rad_loc, values[0], values[1], values[2], values[3]);
        uniforms.radii = values;
    }

    void flat_rect(Rect box, Rect area, Color color) {
        glUseProgram(flat_program);
        glUniform2f(flat_view_loc, width / density, height / density);
        glUniform4f(flat_rect_loc, box.x, box.y, box.w, box.h);
        glUniform4f(flat_color_loc, color.r, color.g, color.b, std::min(1.f, color.a));
        glUniform4f(flat_box_loc, area.x, area.y, area.x + area.w, area.y + area.h);

        const int left = scissor_px[0], bottom = scissor_px[1];
        const int right = left + scissor_px[2], top = bottom + scissor_px[3];
        const auto crop_px = [](float value, int lo, int hi) {
            return static_cast<int>(std::fmax(float(lo), std::fmin(float(hi), value)));
        };
        // Keep the antialias pass on the same geometry at the edge. The two-pixel
        // inset puts all interior fragments in the full-coverage part of the shader.
        const int in_left = crop_px(std::ceil(box.x * density + 2), left, right);
        const int in_right = crop_px(std::floor((box.x + box.w) * density - 2), left, right);
        const int in_bot = crop_px(height - std::floor((box.y + box.h) * density - 2), bottom, top);
        const int in_top = crop_px(height - std::ceil(box.y * density + 2), bottom, top);
        const auto pixels = static_cast<std::int64_t>(in_right - in_left) * (in_top - in_bot);
        if (in_right > in_left && in_top > in_bot && pixels >= flat_min_px) {
            // Instance the interior and its four edge strips under the same clip.
            glUniform4f(flat_mid_loc, in_left / density, (height - in_top) / density,
                        in_right / density, (height - in_bot) / density);
            glDrawArraysInstanced(GL_TRIANGLES, 0, 6, 5);
        } else {
            glUniform4f(flat_mid_loc, 0, 0, 0, 0);
            glDrawArrays(GL_TRIANGLES, 0, 6);
        }
        glUseProgram(program);
    }

    void shape(Rect box, const std::array<float, 4>& corners, float thick, int kind, Color c,
               Vec2 a = {}, Vec2 b = {}) {
        if (!drawing || box.w <= 0 || box.h <= 0 || c.a <= 0) return;
        float pad = kind == 5 ? thick * 3 : 1.5f / density;
        if (!visible(box, pad)) return;
        const Rect area{box.x - pad, box.y - pad, box.w + pad * 2, box.h + pad * 2};
        DrawHash hash;
        hash.add(kind).add(box).add(corners).add(thick).add(c).add(a).add(b);
        mark(area, hash);
        if (kind == 0 && box.w * box.h * density * density >= flat_min_px &&
            corners == std::array<float, 4>{}) {
            // SrcOver of the clear color leaves an opaque, cleared framebuffer intact.
            if (clear_only && c.r == clear_rgb.r && c.g == clear_rgb.g && c.b == clear_rgb.b) return;
            const bool same_fill = base_fills && c.r == base_rgb.r && c.g == base_rgb.g && c.b == base_rgb.b;
            // A static base can replace its leading fills, including their antialiased edges.
            if (!preserve_state && !layer_fb && c.a == 1 && batch.empty() && base_fills < 2 &&
                (clear_only || same_fill) && full_box(box)) {
                base_rgb = c;
                ++base_fills;
                clear_only = false;
                return;
            }
            flush();
            clear_only = false;
            flat_rect(box, area, c);
            return;
        }
        flush();
        mode(kind);
        glUniform4f(rect_loc, box.x, box.y, box.w, box.h);
        if (kind != 3 && kind != 6) radii(corners);
        if (kind != 0) glUniform1f(width_loc, thick);
        if (kind == 2 || kind == 3 || kind == 6 || kind == 18 || kind == 20) glUniform2f(a_loc, a.x, a.y);
        if (kind == 3 || kind == 18) glUniform2f(b_loc, b.x, b.y);
        color(c);
        quad(area);
    }

    void shape(Rect box, float radius, float thick, int mode, Color c, Vec2 a = {}, Vec2 b = {}) {
        shape(box, {{radius, radius, radius, radius}}, thick, mode, c, a, b);
    }

    void add_mask(const Glyph& item, const FT_Bitmap& mask) {
        if (mask.pixel_mode != FT_PIXEL_MODE_GRAY && mask.pixel_mode != FT_PIXEL_MODE_MONO)
            throw std::runtime_error("Unsupported font glyph coverage format");
        const int rows = std::max(put_h, item.h);
        const auto needed = static_cast<std::size_t>(atlas_px) * rows;
        if (atlas_row.size() < needed) atlas_row.resize(needed);
        if (!put_h) { put_x = item.x; put_y = item.y; }
        auto* start = atlas_row.data() + item.x;
        // Keep a transparent border for the atlas sampler's linear filter.
        std::fill_n(start, item.w, 0);
        std::fill_n(start + (item.h - 1) * atlas_px, item.w, 0);
        for (unsigned row = 0; row < mask.rows; ++row) {
            const auto* src = mask.buffer +
                (mask.pitch >= 0 ? row : mask.rows - 1 - row) * std::abs(mask.pitch);
            auto* dest = start + (row + 1) * atlas_px;
            dest[0] = dest[item.w - 1] = 0;
            if (mask.pixel_mode == FT_PIXEL_MODE_GRAY) std::copy_n(src, mask.width, dest + 1);
            else for (unsigned col = 0; col < mask.width; ++col)
                dest[col + 1] = src[col / 8] & (0x80 >> (col % 8)) ? 255 : 0;
        }
        put_h = rows;
        put_end = item.x + item.w;
    }

    Glyph raster(int index, unsigned face_id, unsigned pixels = 0) {
        std::uint64_t key = (std::uint64_t(pixels) << 40) |
                            (std::uint64_t(face_id) << 24) | std::uint32_t(index);
        auto found = glyphs.find(key);
        if (found != glyphs.end()) return found->second;
        Glyph item;
        const auto& font = face_id < app_faces ? faces[face_id] : book.face(face_id);
        const FT_Bitmap* mask = nullptr;
        unsigned char* sdf = nullptr;
        if (pixels) {
            const auto face = font.at_size(pixels);
            if (FT_Load_Glyph(face, index, FT_LOAD_RENDER | FT_LOAD_NO_AUTOHINT | FT_LOAD_NO_BITMAP))
                throw std::runtime_error("Unable to rasterize hinted font glyph");
            const auto& bitmap = face->glyph->bitmap;
            if (bitmap.width && bitmap.rows) {
                item.w = static_cast<int>(bitmap.width) + 2;
                item.h = static_cast<int>(bitmap.rows) + 2;
                item.dx = face->glyph->bitmap_left - 1;
                item.dy = -face->glyph->bitmap_top - 1;
                mask = &bitmap;
            }
        } else {
            sdf = stbtt_GetGlyphSDF(&font.info, font.scale(font_px), index, 8, 128, 16,
                                   &item.w, &item.h, &item.dx, &item.dy);
        }
        if (!mask && !sdf) {
            if (item.w > 0 && item.h > 0) throw std::runtime_error("Unable to rasterize font glyph");
            glyphs.emplace(key, item);
            return item;
        }
        if (item.w + 2 > atlas_px || item.h + 2 > atlas_px) {
            stbtt_FreeSDF(sdf, nullptr);
            throw std::runtime_error("Font glyph exceeds atlas dimensions");
        }
        if (atlas_x + item.w + 1 > atlas_px) {
            put_row();
            atlas_x = 1;
            atlas_y += row_h + 1;
            row_h = 0;
        }
        if (atlas_y + item.h + 1 > atlas_px) {
            // Submit pending glyphs before the atlas storage is reused.
            flush();
            glyphs.clear();
            atlas_x = atlas_y = 1;
            row_h = 0;
        }
        item.x = atlas_x;
        item.y = atlas_y;
        if (mask) add_mask(item, *mask);
        else {
            put_row();
            const bool restore = !drawing || (preserve_state && !upload_state.saved);
            if (restore) prepare_bitmap_upload();
            glTexSubImage2D(GL_TEXTURE_2D, 0, item.x, item.y, item.w, item.h, GL_RED, GL_UNSIGNED_BYTE, sdf);
            if (restore) restore_bitmap_upload();
            stbtt_FreeSDF(sdf, nullptr);
        }
        atlas_x += item.w + 1;
        row_h = std::max(row_h, item.h);
        glyphs.emplace(key, item);
        return item;
    }
};

GlCanvas::GlCanvas() : impl(new Impl) {}
GlCanvas::~GlCanvas() { release(); }

bool GlCanvas::init(const void* regular, std::size_t reg_len, const void* bold,
                    std::size_t bold_len, std::string& error) {
    return init(regular, reg_len, bold, bold_len, nullptr, 0, error);
}

bool GlCanvas::init(const void* regular, std::size_t reg_len, const void* bold,
                    std::size_t bold_len, const void* icons, std::size_t icon_len,
                    std::string& error) {
    return init(regular, reg_len, bold, bold_len, icons, icon_len, nullptr, 0, error);
}

bool GlCanvas::init(const void* regular, std::size_t reg_len, const void* bold,
                    std::size_t bold_len, const void* icons, std::size_t icon_len,
                    const void* symbols, std::size_t symbols_len, std::string& error) {
    release();
    error.clear();
    if (!impl->faces[0].init(regular, reg_len)) {
        error = "Normal TrueType font initialization failed";
        return false;
    }
    if (!impl->faces[1].init(bold, bold_len)) {
        error = "Bold TrueType font initialization failed";
        abandon();
        return false;
    }
    if (symbols || symbols_len) {
        if (!impl->faces[3].init(symbols, symbols_len)) {
            error = "Unicode symbol fallback font initialization failed";
            abandon();
            return false;
        }
    }
    if (icons || icon_len) {
        if (!impl->faces[2].init(icons, icon_len)) {
            error = "Material icon font initialization failed";
            abandon();
            return false;
        }
        for (int cp : icon_cps) {
            if (!stbtt_FindGlyphIndex(&impl->faces[2].info, cp)) {
                error = "Material icon font is missing a required glyph";
                abandon();
                return false;
            }
        }
    }
    if (!glGetString(GL_VERSION)) { error = "No current OpenGL ES context"; return false; }
    GLint max_tex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
    if (max_tex < atlas_px) { error = "OpenGL texture limit is below 2048"; return false; }
    impl->max_texture_size = max_tex;
    GLuint vs = shader(GL_VERTEX_SHADER, vert_src, error);
    if (!vs) return false;
    const auto link = [&](GLuint vertex, const char* fragment) -> GLuint {
        const GLuint fs = shader(GL_FRAGMENT_SHADER, fragment, error);
        if (!fs) return 0;
        const GLuint program = glCreateProgram();
        glAttachShader(program, vertex);
        glAttachShader(program, fs);
        glLinkProgram(program);
        glDeleteShader(fs);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (ok) return program;
        GLint size = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &size);
        std::vector<char> log(static_cast<std::size_t>(std::max(1, size)));
        glGetProgramInfoLog(program, size, nullptr, log.data());
        error = std::string("Shader link: ") + log.data();
        glDeleteProgram(program);
        return 0;
    };
    impl->program = link(vs, frag_src);
    glDeleteShader(vs);
    if (impl->program) {
        vs = shader(GL_VERTEX_SHADER, flat_vert_src, error);
        if (vs) {
            impl->flat_program = link(vs, flat_frag_src);
            glDeleteShader(vs);
        }
    }
    if (impl->flat_program) {
        vs = shader(GL_VERTEX_SHADER, text_vert_src, error);
        if (vs) {
            impl->text_prog = link(vs, text_frag_src);
            glDeleteShader(vs);
        }
    }
    if (!impl->text_prog) {
        release();
        return false;
    }
    impl->view_loc = glGetUniformLocation(impl->program, "u_view");
    impl->rect_loc = glGetUniformLocation(impl->program, "u_rect");
    impl->color_loc = glGetUniformLocation(impl->program, "u_color");
    impl->a_loc = glGetUniformLocation(impl->program, "u_a");
    impl->b_loc = glGetUniformLocation(impl->program, "u_b");
    impl->rad_loc = glGetUniformLocation(impl->program, "u_corners");
    impl->width_loc = glGetUniformLocation(impl->program, "u_width");
    impl->mode_loc = glGetUniformLocation(impl->program, "u_mode");
    impl->tex_loc = glGetUniformLocation(impl->program, "u_tex");
    impl->stops_loc = glGetUniformLocation(impl->program, "u_stops[0]");
    impl->stop_pos_loc = glGetUniformLocation(impl->program, "u_stop_positions[0]");
    impl->stop_count_loc = glGetUniformLocation(impl->program, "u_stop_count");
    impl->quad_box_loc = glGetUniformLocation(impl->program, "u_quad_box");
    impl->quad_uv_loc = glGetUniformLocation(impl->program, "u_quad_uv");
    impl->turn_loc = glGetUniformLocation(impl->program, "u_turn");
    impl->mirror_loc = glGetUniformLocation(impl->program, "u_mirror");
    impl->flat_box_loc = glGetUniformLocation(impl->flat_program, "u_quad_box");
    impl->flat_view_loc = glGetUniformLocation(impl->flat_program, "u_view");
    impl->flat_rect_loc = glGetUniformLocation(impl->flat_program, "u_rect");
    impl->flat_color_loc = glGetUniformLocation(impl->flat_program, "u_color");
    impl->flat_mid_loc = glGetUniformLocation(impl->flat_program, "u_inner");
    impl->text_view = glGetUniformLocation(impl->text_prog, "u_view");
    Saved saved;
    saved.save();
    std::array<float, 32> gamma;
    for (std::size_t i = 0; i < 8; ++i) {
        const float src = ((i << 5) | (i << 2) | (i >> 1)) / 255.f;
        const float dst = 1 - src;
        gamma[i * 4] = mask_linear(src);
        gamma[i * 4 + 1] = mask_linear(dst);
        gamma[i * 4 + 2] = dst;
        gamma[i * 4 + 3] = 1 / (src - dst);
    }
    glUseProgram(impl->text_prog);
    glUniform4fv(glGetUniformLocation(impl->text_prog, "u_gamma[0]"), 8, gamma.data());
    glGenVertexArrays(1, &impl->vao);
    glGenVertexArrays(1, &impl->text_vao);
    glBindVertexArray(impl->text_vao);
    glGenBuffers(1, &impl->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, impl->vbo);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(TextVert), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(TextVert),
                          reinterpret_cast<void*>(offsetof(TextVert, uv)));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(TextVert),
                          reinterpret_cast<void*>(offsetof(TextVert, ink)));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(TextVert),
                          reinterpret_cast<void*>(offsetof(TextVert, bucket)));
    glGenTextures(1, &impl->atlas);
    glBindTexture(GL_TEXTURE_2D, impl->atlas);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8, atlas_px, atlas_px);
    try {
        // Icons retain their scalable distance fields. Text uses hinted
        // coverage at its actual pixel size and is cached on first use.
        if (!impl->faces[2].bytes.empty())
            for (int cp : icon_cps)
                impl->raster(stbtt_FindGlyphIndex(&impl->faces[2].info, cp), 2);
        if (!impl->faces[3].bytes.empty()) {
            constexpr std::array<int, 2> common_symbols{{0x2615, 0x2764}};
            for (int cp : common_symbols) {
                const int glyph = stbtt_FindGlyphIndex(&impl->faces[3].info, cp);
                if (glyph) impl->raster(glyph, 3);
            }
        }
    } catch (const std::exception& failure) {
        saved.restore();
        error = std::string("Font atlas initialization failed: ") + failure.what();
        release();
        return false;
    }
    GLenum status = glGetError();
    saved.restore();
    if (status != GL_NO_ERROR) {
        error = "OpenGL resource initialization failed: " + std::to_string(status);
        release();
        return false;
    }
    impl->ready = true;
    impl->batch.reserve(batch_max);
    return true;
}

bool GlCanvas::setFont(FontFamily family, FontWeight weight, const void* bytes,
                       std::size_t length, std::string& error) {
    error.clear();
    if (!impl->ready || impl->drawing) {
        error = "Font changes require an initialized canvas between frames";
        return false;
    }
    if (family > FontFamily::Merri || weight > FontWeight::BoldIt) {
        error = "Invalid font family or weight";
        return false;
    }
    const unsigned index = face_slot(family, weight);
    Face font;
    if (!font.init(bytes, length)) {
        error = "TrueType face initialization failed";
        return false;
    }
    impl->faces[index].hinted.reset();
    impl->faces[index] = std::move(font);
    for (auto& cache : impl->runs) cache.clear();
    for (auto glyph = impl->glyphs.begin(); glyph != impl->glyphs.end();) {
        if (((glyph->first >> 24) & 0xffff) == index) glyph = impl->glyphs.erase(glyph);
        else ++glyph;
    }
    return true;
}

void GlCanvas::setEmoji(std::uint32_t code, const ImageBitmap& bitmap, float em_scale, float baseline) {
    if (!impl->ready || impl->drawing)
        throw std::logic_error("Emoji changes require an initialized canvas between frames");
    if (!code || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
        throw std::invalid_argument("Invalid emoji codepoint");
    if (!std::isfinite(em_scale) || em_scale <= 0 || em_scale > 4)
        throw std::invalid_argument("Invalid emoji em scale");
    if (!std::isfinite(baseline) || baseline < 0 || baseline > 2)
        throw std::invalid_argument("Invalid emoji bitmap baseline");
    if (bitmap.empty()) impl->emojis.erase(code);
    else impl->emojis.insert_or_assign(code, EmojiImg{bitmap, em_scale, baseline});
    for (auto& cache : impl->runs) cache.clear();
}

void GlCanvas::setEmoji(const std::string& sequence, const ImageBitmap& bitmap, float em_scale, float baseline) {
    if (!impl->ready || impl->drawing)
        throw std::logic_error("Emoji changes require an initialized canvas between frames");
    if (sequence.empty()) throw std::invalid_argument("Empty emoji sequence");
    if (!std::isfinite(em_scale) || em_scale <= 0 || em_scale > 4)
        throw std::invalid_argument("Invalid emoji em scale");
    if (!std::isfinite(baseline) || baseline < 0 || baseline > 2)
        throw std::invalid_argument("Invalid emoji bitmap baseline");
    std::size_t count = 0;
    std::uint32_t single = 0;
    for (std::size_t i = 0; i < sequence.size();) {
        const auto start = i;
        single = detail::next_cp(sequence, i);
        const bool replacement = sequence.compare(start, i - start, "\xef\xbf\xbd") == 0;
        if (!single || single < 0x20 || single == 0x7f || (single == 0xfffd && !replacement))
            throw std::invalid_argument("Invalid UTF-8 emoji sequence");
        ++count;
    }
    if (count == 1) { setEmoji(single, bitmap, em_scale, baseline); return; }
    const auto found = std::find_if(impl->seqs.begin(), impl->seqs.end(), [&](const EmojiSeq& seq) {
        return seq.text == sequence;
    });
    if (found != impl->seqs.end()) {
        if (bitmap.empty()) {
            impl->emojis.erase(found->key);
            impl->seqs.erase(found);
        } else impl->emojis.insert_or_assign(found->key, EmojiImg{bitmap, em_scale, baseline});
    } else if (!bitmap.empty()) {
        if (impl->next_seq == std::numeric_limits<std::uint32_t>::max())
            throw std::overflow_error("Emoji sequence identities exhausted");
        const auto key = impl->next_seq;
        impl->emojis.emplace(key, EmojiImg{bitmap, em_scale, baseline});
        try { impl->seqs.push_back({sequence, key}); }
        catch (...) { impl->emojis.erase(key); throw; }
        ++impl->next_seq;
        std::sort(impl->seqs.begin(), impl->seqs.end(), [](const EmojiSeq& a, const EmojiSeq& b) {
            return a.text.size() > b.text.size();
        });
    }
    for (auto& cache : impl->runs) cache.clear();
}

void GlCanvas::set_emo_read(EmoRead read) {
    if (!impl->ready || impl->drawing)
        throw std::logic_error("Emoji changes require an initialized canvas between frames");
    impl->extra.clear();
    impl->extra.read = std::move(read);
    for (auto& cache : impl->runs) cache.clear();
}

void GlCanvas::set_font_find(FontFind find, const std::string& locale) {
    if (!impl->ready || impl->drawing)
        throw std::logic_error("Font fallback requires an initialized canvas between frames");
    impl->book.find = std::move(find);
    impl->book.lang = hb_language_from_string(locale.empty() ? "und" : locale.c_str(), -1);
    if (impl->book.find && impl->faces[sans_sys].bytes.empty()) {
        const auto src = impl->book.find('A', FontWeight::Normal);
        Face face;
        if (src && face.init(*src) && face.raw('A')) impl->faces[sans_sys] = std::move(face);
    }
    impl->book.picked.clear();
    for (auto& cache : impl->runs) cache.clear();
}

void GlCanvas::seed(std::initializer_list<FontSeed> fonts,
                    const std::vector<ImageBitmap>& bitmaps) {
    if (!impl->ready || impl->drawing)
        throw std::logic_error("Texture preparation requires an initialized canvas between frames");
    Saved state;
    state.save();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, impl->atlas);
    try {
        for (const auto& font : fonts) {
            const float size = font.size * impl->density;
            const auto pixels = raster_size(size);
            const auto id = impl->face_id(font.family, font.weight);
            const auto& face = impl->faces[id];
            for (std::size_t at = 0; at < font.glyphs.size();) {
                const auto index = face.glyph(detail::next_cp(font.glyphs, at));
                face.metric(index, size);
                impl->raster(index, id, pixels);
            }
        }
        impl->put_row();
        for (const auto& bitmap : bitmaps) {
            if (bitmap.empty() || bitmap.gpu_tex()) continue;
            bool transient = false;
            const auto texture = impl->bitmap_texture(bitmap, transient);
            if (transient) glDeleteTextures(1, &texture);
        }
    } catch (...) {
        state.restore();
        throw;
    }
    state.restore();
}

void GlCanvas::release() {
    if (!impl) return;
    if (impl->drawing) end();
    impl->memos.clear();
    impl->grabs.clear();
    impl->filter.drop(true);
    impl->scatter.drop(true);
    impl->vid_blur.release(true);
    for (const auto& item : impl->bitmap_textures)
        glDeleteTextures(1, &item.second.texture);
    impl->bitmap_textures.clear();
    impl->bitmap_bytes = 0;
    if (impl->base.texture) glDeleteTextures(1, &impl->base.texture);
    if (impl->atlas) glDeleteTextures(1, &impl->atlas);
    if (impl->vbo) glDeleteBuffers(1, &impl->vbo);
    if (impl->vao) glDeleteVertexArrays(1, &impl->vao);
    if (impl->text_vao) glDeleteVertexArrays(1, &impl->text_vao);
    if (impl->program) glDeleteProgram(impl->program);
    if (impl->flat_program) glDeleteProgram(impl->flat_program);
    if (impl->text_prog) glDeleteProgram(impl->text_prog);
    abandon();
}

void GlCanvas::abandon() {
    if (!impl) return;
    emo_paints().erase(this);
    impl->memos.clear();
    impl->marks.clear();
    impl->grabs.clear();
    impl->filter.drop(false);
    impl->scatter.drop(false);
    impl->vid_blur.release(false);
    impl->atlas = impl->vbo = impl->vao = impl->text_vao = 0;
    impl->program = impl->flat_program = impl->text_prog = 0;
    impl->base = {};
    impl->base_fills = 0;
    impl->base_surf = EGL_NO_SURFACE;
    impl->base_ok = false;
    impl->max_texture_size = 0;
    impl->win_samples = -1;
    impl->layer_fb = 0;
    impl->ready = false;
    impl->drawing = false;
    for (auto& face : impl->faces) {
        face.hinted.reset();
        face.bytes.clear(); face.info = {}; face.metrics.clear();
    }
    for (auto& cache : impl->runs) cache.clear();
    impl->book = {};
    impl->glyphs.clear();
    impl->emojis.clear();
    impl->seqs.clear();
    impl->next_seq = 0x110000;
    impl->extra.clear();
    impl->extra.read = {};
    impl->bitmap_textures.clear();
    impl->bitmap_bytes = 0;
    impl->batch.clear();
    impl->clips.clear();
    impl->atlas_x = impl->atlas_y = 1;
    impl->row_h = 0;
}

Size GlCanvas::measure(const std::string& text, float size, FontWeight weight) const {
    return measureFace(text, size, weight, FontFamily::Default);
}

void GlCanvas::setDensity(float density) {
    if (density <= 0 || !std::isfinite(density))
        throw std::invalid_argument("Invalid text pixel density");
    if (impl->base_fills && impl->density != density) impl->flush();
    impl->density = density;
}

void GlCanvas::setPreserveState(bool preserve) {
    if (impl->drawing) throw std::logic_error("GL state preservation can only change between frames");
    impl->restore_bitmap_upload();
    impl->preserve_state = preserve;
}

int GlCanvas::textureLimit() const {
    return impl->max_texture_size;
}

Size GlCanvas::measureFace(const std::string& text, float size, FontWeight weight,
                            FontFamily family, TextDir dir) const {
    if (!impl->ready || size <= 0 || !std::isfinite(size) || text.empty()) return {};
    TextRun scratch;
    const auto& run = impl->run(text, size, weight, scratch, family, dir);
    return {run.size.w / impl->density, run.size.h / impl->density};
}

float GlCanvas::textLine(float size, FontWeight weight, FontFamily family) const {
    if (!impl->ready || size <= 0 || !std::isfinite(size)) return 0;
    const float px = size * impl->density;
    hint_pixels(px);
    const auto& face = impl->faces[impl->face_id(family, weight)];
    return face.line_em() * face.scale(px) / impl->density;
}

Rect GlCanvas::textBounds(const std::string& text, float size, FontWeight weight) const {
    return boundsFace(text, size, weight, FontFamily::Default);
}

Rect GlCanvas::boundsFace(const std::string& text, float size, FontWeight weight,
                           FontFamily family, TextDir dir) const {
    if (!impl->ready || size <= 0 || !std::isfinite(size) || text.empty()) return {};
    TextRun scratch;
    const auto& run = impl->run(text, size, weight, scratch, family, dir);
    const float scale = 1 / impl->density;
    return {run.ink.x * scale, run.ink.y * scale, run.ink.w * scale, run.ink.h * scale};
}

TextDir GlCanvas::textDir(std::string_view text) const {
    unsigned isolate = 0;
    for (std::size_t at = 0; at < text.size();) {
        const auto cp = detail::next_cp(text, at);
        if (cp < 0x80) {
            const auto lower = cp | 32;
            if (!isolate && lower >= 'a' && lower <= 'z') break;
            continue;
        }
        const auto type = SBCodepointGetBidiType(cp);
        if (type == SBBidiTypeLRI || type == SBBidiTypeRLI || type == SBBidiTypeFSI) ++isolate;
        else if (type == SBBidiTypePDI && isolate) --isolate;
        else if (!isolate) {
            if (type == SBBidiTypeR || type == SBBidiTypeAL) return TextDir::Rtl;
            if (type == SBBidiTypeL || type == SBBidiTypeB) break;
        }
    }
    return TextDir::Ltr;
}

TextMap GlCanvas::textMap(const std::string& text, float size, FontWeight weight,
                          FontFamily family, TextDir dir) const {
    if (!impl->ready || size <= 0 || !std::isfinite(size) || text.empty()) return {};
    TextRun scratch;
    auto map = impl->run(text, size, weight, scratch, family, dir).map;
    for (auto& span : map.spans) {
        span.head /= impl->density;
        span.tail /= impl->density;
    }
    return map;
}

FontLine GlCanvas::shapeRun(const std::string& text, float size, FontWeight weight, FontFamily family,
                               TextDir dir, const std::vector<FontSpan>& spans) const {
    if (!impl->ready || size <= 0 || !std::isfinite(size) || text.empty()) return {};
    TextRun scratch;
    const auto& run = impl->run(text, size, weight, scratch, family, dir, spans);
    const float scale = 1.f / impl->density;
    const auto& face = impl->face(weight, family);
    FontLine result{{run.size.w * scale, run.size.h * scale},
                      {run.ink.x * scale, run.ink.y * scale, run.ink.w * scale, run.ink.h * scale},
                      run.map, face.ascent * face.scale(size * impl->density) * scale};
    for (auto& span : result.map.spans) {
        span.head *= scale;
        span.tail *= scale;
    }
    return result;
}

void GlCanvas::begin(int width, int height, float density, Color clear) {
    if (!impl->ready) throw std::logic_error("GlCanvas must be initialized before begin");
    if (impl->drawing) throw std::logic_error("GlCanvas begin/end calls must be paired");
    if (width <= 0 || height <= 0 || density <= 0 || !std::isfinite(density))
        throw std::invalid_argument("Invalid viewport or density");
    impl->restore_bitmap_upload();
    if (impl->preserve_state) impl->saved.save();
    impl->drawing = true;
    impl->upload_state.saved = false;
    impl->uniforms = {};
    impl->opaque_frame = clear.a >= 1;
    impl->clear_only = !impl->preserve_state && impl->opaque_frame;
    impl->clear_rgb = clear;
    impl->width = width;
    impl->height = height;
    setDensity(density);
    ++impl->frame_index;
    if (impl->base.texture && impl->frame_index - impl->base.seen > 2) {
        glDeleteTextures(1, &impl->base.texture);
        impl->base = {};
    }
    impl->clips.clear();
    if (!impl->preserve_state) glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_RASTERIZER_DISCARD);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SAMPLE_COVERAGE);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(clear.r, clear.g, clear.b, clear.a);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);
    impl->scissor(true);
    impl->marks.clear();
    impl->mute = 0;
    impl->grabs.clear();
    impl->last_reads.swap(impl->reads);
    impl->reads.clear();
    auto& memos = impl->memos;
    memos.erase(std::remove_if(memos.begin(), memos.end(), [&](const Impl::BlurMemo& memo) {
        return memo.used + 1 < impl->frame_index;
    }), memos.end());
    DrawHash scene;
    scene.add(width).add(height).add(density).add(clear);
    impl->mark(impl->full_area(), scene);
    glUseProgram(impl->program);
    glBindVertexArray(impl->vao);
    glBindBuffer(GL_ARRAY_BUFFER, impl->vbo);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, impl->atlas);
    glBindSampler(0, 0);
    if (!impl->preserve_state) {
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    }
    glUniform1i(impl->tex_loc, 0);
    glUniform2f(impl->view_loc, width / density, height / density);
}

void GlCanvas::end() {
    if (!impl->drawing) return;
    impl->flush();
    impl->restore_bitmap_upload();
    if (impl->preserve_state) impl->saved.restore();
    impl->drawing = false;
    impl->clips.clear();
}

void GlCanvas::baseLayer(Rect box, const std::shared_ptr<const PaintId>& id, const std::function<void()>& paint) {
    auto& gl = *impl;
    if (!gl.drawing || gl.preserve_state || gl.layer_fb || !id || !gl.opaque_frame ||
        (!gl.clear_only && !gl.base_fills) || !gl.batch.empty() || !gl.full_box(box) ||
        gl.width > gl.max_texture_size || gl.height > gl.max_texture_size ||
        static_cast<std::size_t>(gl.width) * gl.height * 4 > image_cache_max / 4) {
        paint();
        return;
    }
    const auto surface = eglGetCurrentSurface(EGL_DRAW);
    if (surface != gl.base_surf) {
        gl.base_surf = surface;
        GLint format[4]{}, samples = 0, encoding = 0;
        glGetIntegerv(GL_RED_BITS, &format[0]); glGetIntegerv(GL_GREEN_BITS, &format[1]);
        glGetIntegerv(GL_BLUE_BITS, &format[2]); glGetIntegerv(GL_ALPHA_BITS, &format[3]);
        glGetIntegerv(GL_SAMPLES, &samples);
        glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_BACK, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &encoding);
        gl.base_ok = !samples && encoding == GL_LINEAR && format[0] == 8 && format[1] == 8 &&
                     format[2] == 8 && format[3] == 8;
    }
    if (!gl.base_ok) { paint(); return; }
    const auto clear = gl.clear_rgb, fill = gl.base_fills ? gl.base_rgb : Color{};
    const std::array<float, 8> underlay{clear.r, clear.g, clear.b, clear.a, fill.r, fill.g, fill.b, fill.a};
    auto& base = gl.base;
    const bool match = base.id == id && base.w == gl.width && base.h == gl.height && base.density == gl.density &&
                       base.fills == gl.base_fills && base.underlay == underlay && base.surface == surface;
    const bool capture = match && base.seen + 1 == gl.frame_index;
    base.seen = gl.frame_index;
    // The base cache already treats one paint identity as fixed content. The
    // held identity keeps its address unique across consecutive frames.
    DrawHash hash;
    hash.add(reinterpret_cast<std::uintptr_t>(id.get())).add(box).add(gl.base_fills);
    for (float value : underlay) {
        hash.add(value);
    }
    gl.mark(box, hash);
    if (match && base.ready) {
        gl.base_fills = 0;
        glDisable(GL_BLEND);
        glBindTexture(GL_TEXTURE_2D, base.texture);
        gl.mode(19);
        gl.quad(box);
        glBindTexture(GL_TEXTURE_2D, gl.atlas);
        glEnable(GL_BLEND);
        return;
    }
    base.id = id; base.w = gl.width; base.h = gl.height; base.density = gl.density;
    base.fills = gl.base_fills; base.underlay = underlay; base.surface = surface; base.ready = false;
    gl.flush();
    {
        Impl::Hush hush(gl);
        paint();
    }
    if (!capture) return;
    gl.flush();
    if (!base.texture) glGenTextures(1, &base.texture);
    if (!base.texture) return;
    glBindTexture(GL_TEXTURE_2D, base.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, gl.width, gl.height, 0);
    base.ready = glGetError() == GL_NO_ERROR;
    glBindTexture(GL_TEXTURE_2D, gl.atlas);
}

ImageBitmap GlCanvas::snapshot(Rect source) {
    if (!impl->drawing) throw std::logic_error("Snapshot requires an active canvas frame");
    if (!std::isfinite(source.x) || !std::isfinite(source.y) ||
        !std::isfinite(source.w) || !std::isfinite(source.h) ||
        !std::isfinite(source.x + source.w) || !std::isfinite(source.y + source.h) ||
        source.w < 0 || source.h < 0)
        throw std::invalid_argument("Invalid snapshot bounds");
    source = overlap(source, {0, 0, impl->width / impl->density, impl->height / impl->density});
    if (source.w <= 0 || source.h <= 0) return {};
    const int left = std::clamp(static_cast<int>(std::floor(source.x * impl->density)), 0, impl->width);
    const int top = std::clamp(static_cast<int>(std::floor(source.y * impl->density)), 0, impl->height);
    const int right = std::clamp(static_cast<int>(std::ceil((source.x + source.w) * impl->density)), left, impl->width);
    const int bottom = std::clamp(static_cast<int>(std::ceil((source.y + source.h) * impl->density)), top, impl->height);
    if (left == right || top == bottom) return {};
    if (right - left > impl->max_texture_size || bottom - top > impl->max_texture_size)
        throw std::length_error("Snapshot exceeds the OpenGL texture limit");
    impl->flush();
    const bool fast_state = !impl->preserve_state && impl->drawing;
    FilterState state(fast_state ? Impl::restore_canvas_state_fast : nullptr, impl.get(), impl->layer_fb);
    const auto target = impl->filter.target(right - left, bottom - top);
    // Reversing the source Y extent stores the screen's top row at texel Y=0.
    impl->filter.blit(*target, state.draw_frame, {left, impl->height - top, right, impl->height - bottom},
                      GL_NEAREST, !fast_state);
    auto result = target;
    if (!impl->opaque_frame) {
        // SrcOver rendering stores premultiplied framebuffer colors, whereas
        // ImageBitmap/image expose straight-alpha texture values.
        result = impl->filter.target(target->width, target->height);
        impl->filter.prepare(fast_state);
        impl->filter.draw(*result, target->texture, target->width, target->height, 3);
    }
    if (static const bool diagnostics = std::getenv("M3_GL_DIAGNOSTICS") != nullptr; !fast_state || diagnostics) check_gl_error("GPU snapshot failed");
    return ImageBitmap::from_tex(result->width, result->height, result);
}

ImageBitmap GlCanvas::readPixels(Rect source) {
    if (!impl->drawing || !impl->opaque_frame) return {};
    source = overlap(source, {0, 0, impl->width / impl->density, impl->height / impl->density});
    if (source.w <= 0 || source.h <= 0) return {};
    const int left = std::lround(source.x * impl->density);
    const int top = std::lround(source.y * impl->density);
    const int w = std::lround((source.x + source.w) * impl->density) - left;
    const int h = std::lround((source.y + source.h) * impl->density) - top;
    if (w <= 0 || h <= 0 || w > 1600 || h > 1600) return {};
    return read_img(left, top, w, h);
}

ImageBitmap GlCanvas::read_img(int left, int top, int w, int h) {
    std::vector<std::uint8_t> pixels(std::size_t(w) * h * 4);
    impl->flush();
    constexpr std::array<GLenum, 4> fields{GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH,
                                         GL_PACK_SKIP_PIXELS, GL_PACK_SKIP_ROWS};
    std::array<GLint, fields.size()> saved;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        glGetIntegerv(fields[i], &saved[i]);
        glPixelStorei(fields[i], i == 0 ? 1 : 0);
    }
    GLint read = 0, draw = 0, buffer = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, draw);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glReadPixels(left, impl->height - top - h, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    for (std::size_t i = 0; i < fields.size(); ++i) glPixelStorei(fields[i], saved[i]);
    check_gl_error("Canvas image export failed");
    const std::size_t stride = std::size_t(w) * 4;
    for (int y = 0; y < h / 2; ++y)
        std::swap_ranges(pixels.data() + y * stride, pixels.data() + (y + 1) * stride,
                         pixels.data() + (h - y - 1) * stride);
    if (!impl->opaque_frame) {
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            const int alpha = pixels[i + 3];
            if (alpha == 255) continue;
            for (int c = 0; c < 3; ++c)
                pixels[i + c] = alpha ? std::min(255, (pixels[i + c] * 255 + alpha / 2) / alpha) : 0;
        }
    }
    return ImageBitmap(w, h, std::move(pixels));
}

ImageBitmap GlCanvas::stage(const std::function<void()>& draw) {
    if (!impl->drawing || impl->preserve_state || !impl->opaque_frame || impl->layer_fb ||
        impl->width > impl->max_texture_size || impl->height > impl->max_texture_size)
        return {};
    impl->flush();
    FilterState state(Impl::restore_canvas_state_fast, impl.get(), 0);
    auto target = impl->filter.target(impl->width, impl->height);
    const bool clear = impl->clear_only;
    impl->layer_fb = target->frame;
    impl->restore_canvas_state();
    const auto color = impl->clear_rgb;
    glDisable(GL_SCISSOR_TEST);
    glClearColor(color.r, color.g, color.b, color.a);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    impl->clear_only = true;
    const auto leave = [&] { impl->layer_fb = 0; impl->clear_only = clear; };
    try { draw(); impl->flush(); }
    catch (...) { leave(); throw; }
    leave();
    return ImageBitmap::from_tex(impl->width, impl->height,
                                 std::make_shared<StageTex>(std::move(target)));
}

ImageBitmap GlCanvas::sprite(Size size, const std::function<void(Canvas&)>& draw) {
    return sprite_img(size, draw, false);
}

ImageBitmap GlCanvas::spritePixels(Size size, const std::function<void(Canvas&)>& draw) {
    return sprite_img(size, draw, true);
}

bool GlCanvas::fadeLayer(Rect area, EdgeMask mask, const std::function<void(Vec2)>& draw) {
    if (!impl->drawing || area.w <= 0 || area.h <= 0) return false;
    const float px = impl->density;
    const float x = std::floor(area.x * px) / px;
    const float y = std::floor(area.y * px) / px;
    const Size frame{std::ceil((area.x + area.w) * px) / px - x,
                     std::ceil((area.y + area.h) * px) / px - y};
    const auto tile = sprite(frame, [&](Canvas&) {
        draw({x, y});
        impl->flush();
        // Remove alpha from the tab layer before putting it over the live glass.
        glBlendFuncSeparate(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
        const auto cut = [&](Rect edge, Vec2 from, Vec2 to, float alpha) {
            if (alpha > .001f) linearGradient(edge, from, to,
                {{0, {0, 0, 0, alpha}}, {1, {0, 0, 0, 0}}});
        };
        const float left = area.x - x, top = area.y - y, right = left + area.w;
        const float span_x = std::min(mask.span, area.w);
        const float span_y = std::min(mask.span, area.h);
        cut({left, top, span_x, area.h}, {left, top}, {left + span_x, top}, mask.left);
        cut({left, top, area.w, span_y}, {left, top}, {left, top + span_y}, mask.top);
        cut({right - span_x, top, span_x, area.h}, {right, top}, {right - span_x, top}, mask.right);
        impl->flush();
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    });
    if (tile.empty()) return false;
    image({x, y, tile.width() / px, tile.height() / px}, tile, ContentScale::FillBounds, {}, {1, 1, 1, 1});
    return true;
}

bool GlCanvas::scatter(Rect box, const ImageBitmap& bitmap, float seconds, float alpha) {
    const auto* tex = bitmap.gpu_tex();
    if (!impl->drawing || !tex || !tex->name() || box.w <= 0 || box.h <= 0) return false;
    if (seconds >= 2 || alpha <= 0) return true;
    // Particles keep feedback state between frames and leave their box.
    impl->mark(impl->full_area(), {}, true);
    const bool fast = !impl->preserve_state;
    impl->flush();
    FilterState state(fast ? Impl::restore_canvas_state_fast : nullptr, impl.get(), impl->layer_fb);
    auto& fx = impl->scatter;
    if (!fx.init()) return false;
    const float dp = impl->density, w = box.w * dp, h = box.h * dp, cell = std::max(1.f, dp * .4f);
    const int count = std::clamp(int(w * h / (cell * cell)), 10, 30000);
    int rows = std::max(1, int(std::lround(std::sqrt(count * h / w))));
    int cols = std::max(1, int(std::lround(float(count) / rows)));
    while (cols * rows < count) {
        if (float(cols) / rows < w / h) ++cols;
        else ++rows;
    }
    const float point = std::max(w / cols, h / rows);
    const float age = std::max(0.f, seconds) * (1.15f / (1 + .5f / 3));
    const bool reset = fx.image != bitmap.identity() || age < fx.age || fx.capacity < cols * rows;
    const float step = reset ? 0.f : std::min(.05f, age - fx.age);
    GLint saved_tf = 0, saved_buf = 0;
    if (!fast) {
        glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING, &saved_tf);
        glGetIntegerv(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING, &saved_buf);
    }
    glUseProgram(fx.program);
    glBindVertexArray(fx.vao);
    glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, fx.feedback);
    if (fx.capacity < cols * rows) {
        fx.capacity = cols * rows;
        for (const auto buffer : fx.buffers) {
            glBindBuffer(GL_ARRAY_BUFFER, buffer);
            glBufferData(GL_ARRAY_BUFFER, fx.capacity * 7 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
        }
    }
    glUniform4f(fx.bounds, box.x * dp, box.y * dp, w, h);
    glUniform2f(fx.view, impl->width, impl->height);
    glUniform3f(fx.grid, cols, rows, point);
    glUniform4f(fx.tick, age, step, reset ? 1.f : 0.f, float(bitmap.identity() % 1009) * .001f);
    glUniform1f(fx.px, dp);
    glUniform2f(fx.span, (point + 1) / w, (point + 1) / h);
    glUniform1f(fx.opacity, alpha);
    glBindTexture(GL_TEXTURE_2D, tex->name());
    glBindBuffer(GL_ARRAY_BUFFER, fx.buffers[fx.current]);
    const std::array<int, 4> lengths{2, 2, 2, 1};
    for (unsigned i = 0; i < lengths.size(); ++i) {
        glVertexAttribPointer(i, lengths[i], GL_FLOAT, false, 7 * sizeof(float),
            reinterpret_cast<const void*>(std::size_t(i) * 2 * sizeof(float)));
        glEnableVertexAttribArray(i);
    }
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, fx.buffers[1 - fx.current]);
    glBeginTransformFeedback(GL_POINTS);
    glDrawArrays(GL_POINTS, 0, cols * rows);
    glEndTransformFeedback();
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
    glBindTransformFeedback(GL_TRANSFORM_FEEDBACK, static_cast<GLuint>(saved_tf));
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, static_cast<GLuint>(saved_buf));
    if (fast) glBindBuffer(GL_ARRAY_BUFFER, impl->vbo);
    fx.image = bitmap.identity();
    fx.age = age;
    fx.current = 1 - fx.current;
    check_gl_error("Message disintegration failed");
    return true;
}

ImageBitmap GlCanvas::sprite_img(Size size, const std::function<void(Canvas&)>& draw, bool pixels) {
    if (!impl->drawing || !(size.w > 0 && size.h > 0) ||
        size.w * impl->density > impl->max_texture_size ||
        size.h * impl->density > impl->max_texture_size) return {};
    const int w = static_cast<int>(std::ceil(size.w * impl->density));
    const int h = static_cast<int>(std::ceil(size.h * impl->density));
    impl->flush();
    const bool fast = !impl->preserve_state;
    FilterState state(fast ? Impl::restore_canvas_state_fast : nullptr, impl.get(), impl->layer_fb);
    auto& filter = impl->filter;
    const auto layer = filter.target(w, h);
    const auto frame = impl->layer_fb;
    const auto width = impl->width, height = impl->height;
    const bool clear = impl->clear_only, opaque = impl->opaque_frame;
    auto clips = std::move(impl->clips);
    impl->clips.clear();
    impl->layer_fb = layer->frame;
    impl->width = w;
    impl->height = h;
    impl->clear_only = true;
    impl->opaque_frame = false;
    impl->restore_canvas_state();
    glUniform2f(impl->view_loc, w / impl->density, h / impl->density);
    constexpr GLfloat transparent[4]{};
    glClearBufferfv(GL_COLOR, 0, transparent);
    const auto restore = [&] {
        impl->clips = std::move(clips);
        impl->layer_fb = frame;
        impl->width = width;
        impl->height = height;
        impl->clear_only = clear;
        impl->opaque_frame = opaque;
        impl->restore_canvas_state();
        glUniform2f(impl->view_loc, width / impl->density, height / impl->density);
    };
    ImageBitmap image;
    try {
        draw(*this);
        if (pixels) image = read_img(0, 0, w, h);
        else impl->flush();
    }
    catch (...) { restore(); throw; }
    restore();
    if (pixels) return image;
    const auto result = filter.target(w, h);
    filter.prepare(fast);
    filter.draw(*result, layer->texture, w, h, 7);
    return ImageBitmap::from_tex(w, h, result);
}

struct GlCanvas::BlurDraw {
    Rect dest;
    float alpha;
    bool drawn = false;
};

ImageBitmap GlCanvas::blur(const ImageBitmap& source, Rect sample_px, float radius_px,
                          float input_scale, Color tint, float noise,
                          const ImageBitmap& noise_texture, Rect view) {
    return blur_img(source, sample_px, {radius_px, input_scale, tint, noise}, noise_texture, view, nullptr);
}

bool GlCanvas::drawBlur(Rect dest, const ImageBitmap& source, Rect sample, const BlurSpec& spec,
                        const ImageBitmap& tile, Rect view, float alpha) {
    if (!impl->drawing || (!glass_on() && spec.radius > 0)) return false;
    if (dest.w <= 0 || dest.h <= 0 || alpha <= 0 || !impl->visible(dest)) return true;
    DrawHash hash;
    bool live = false;
    Impl::add_image(hash, live, source);
    Impl::add_image(hash, live, tile);
    Impl::add_spec(hash, spec);
    hash.add(dest).add(sample).add(view).add(alpha);
    impl->mark(dest, hash, live);
    BlurDraw draw{dest, alpha};
    const auto effect = blur_img(source, sample, spec, tile, view, &draw);
    if (effect.empty()) return draw.drawn;
    // The result is a new image each call; the mark above already covers it.
    Impl::Hush hush(*impl);
    image(dest, effect, ContentScale::FillBounds, {}, {1, 1, 1, alpha});
    return true;
}

bool GlCanvas::blurMask(Rect dest, const ImageBitmap& source, const ImageBitmap& mask, float alpha) {
    if (!impl->drawing || source.empty() || mask.empty()) return false;
    if (dest.w <= 0 || dest.h <= 0 || alpha <= 0 || !impl->visible(dest)) return true;
    DrawHash hash;
    bool live = false;
    Impl::add_image(hash, live, source);
    Impl::add_image(hash, live, mask);
    hash.add(dest).add(alpha);
    impl->mark(dest, hash, live);
    impl->flush();
    const bool fast = !impl->preserve_state;
    FilterState state(fast ? Impl::restore_canvas_state_fast : nullptr, impl.get(), impl->layer_fb);
    struct Texture {
        GLuint name = 0;
        bool owned = false;
        ~Texture() { if (owned) glDeleteTextures(1, &name); }
    } src, cover;
    const auto* media = source.gpu_tex();
    src.name = media ? media->name() : impl->bitmap_texture(source, src.owned);
    cover.name = mask.gpu_tex() ? mask.gpu_tex()->name() : impl->bitmap_texture(mask, cover.owned);
    if (!src.name || !cover.name) return false;

    auto& filter = impl->filter;
    filter.prepare(fast);
    const auto blurred = impl->vid_blur.draw(src.name, source.width(), source.height(), nullptr,
                                             media && media->bottom_up() ? 0 : -1);
    glUseProgram(filter.program);
    glBindVertexArray(filter.vao);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(state.draw_frame));
    glViewport(0, 0, impl->width, impl->height);
    const auto& clip = impl->scissor_px;
    glEnable(GL_SCISSOR_TEST);
    glScissor(clip[0], clip[1], clip[2], clip[3]);
    glEnable(GL_BLEND);
    glEnable(GL_DITHER);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE1);
    glBindSampler(1, filter.clamp_sampler);
    glBindTexture(GL_TEXTURE_2D, cover.name);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, blurred);
    const float d = impl->density;
    glUniform4f(filter.sample, dest.x * d, dest.y * d - impl->height, dest.w * d, dest.h * d);
    glUniform1f(filter.opacity, alpha);
    glUniform1i(filter.mode, 8);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    impl->clear_only = false;
    if (static const bool diagnostics = std::getenv("M3_GL_DIAGNOSTICS") != nullptr; !fast || diagnostics)
        check_gl_error("GPU video blur failed");
    return true;
}

static float blur_scale(float radius, float scale, bool varying = false) {
    // Keep more taps where the radius varies across the image.
    const float min_sigma = varying ? 8.0f : 6.0f;
    while (radius * scale >= 2 * min_sigma) scale *= 0.5f;
    return scale;
}

ImageBitmap GlCanvas::blur_img(const ImageBitmap& source, Rect sample_px, const BlurSpec& spec,
                               const ImageBitmap& noise_texture, Rect view, BlurDraw* draw) {
    const float radius_px = spec.radius, input_scale = spec.scale, noise = spec.noise;
    const auto tint = spec.tint;
    if (!impl->ready) throw std::logic_error("Blur requires an initialized canvas");
    if (source.empty()) return {};
    if (!std::isfinite(sample_px.x) || !std::isfinite(sample_px.y) ||
        !std::isfinite(sample_px.w) || !std::isfinite(sample_px.h) ||
        !std::isfinite(sample_px.x + sample_px.w) || !std::isfinite(sample_px.y + sample_px.h) ||
        sample_px.x < 0 || sample_px.y < 0 || sample_px.w <= 0 || sample_px.h <= 0 ||
        sample_px.x + sample_px.w > source.width() || sample_px.y + sample_px.h > source.height() ||
        !std::isfinite(radius_px) || radius_px < 0 || radius_px > impl->max_texture_size ||
        !std::isfinite(input_scale) || input_scale <= 0 || input_scale > 1 ||
        !std::isfinite(tint.r) || !std::isfinite(tint.g) || !std::isfinite(tint.b) ||
        !std::isfinite(tint.a) || tint.a < 0 || tint.a > 1 ||
        !std::isfinite(noise) || noise < 0 || noise > 1 ||
        !std::isfinite(view.x) || !std::isfinite(view.y) || !std::isfinite(view.w) || !std::isfinite(view.h) ||
        !std::isfinite(view.x + view.w) || !std::isfinite(view.y + view.h))
        throw std::invalid_argument("Invalid blur parameters");
    view = overlap(view, {0, 0, 1, 1});
    if (view.w <= 0 || view.h <= 0) return {};
    if (source.width() > impl->max_texture_size || source.height() > impl->max_texture_size ||
        noise_texture.width() > impl->max_texture_size || noise_texture.height() > impl->max_texture_size)
        throw std::length_error("Blur image exceeds the OpenGL texture limit");
    if (noise > 0 && noise_texture.empty())
        throw std::invalid_argument("Noise requires an explicit tile bitmap");
    if ((source.gpu_tex() && !source.gpu_tex()->name()) ||
        (noise > 0 && noise_texture.gpu_tex() && !noise_texture.gpu_tex()->name())) return {};
    const int width = std::max(1, static_cast<int>(std::round(sample_px.w)));
    const int height = std::max(1, static_cast<int>(std::round(sample_px.h)));
    const float work = blur_scale(radius_px, input_scale);
    const bool broad = work < input_scale;
    const int small_w = std::max(1, static_cast<int>(std::round(sample_px.w * work)));
    const int small_h = std::max(1, static_cast<int>(std::round(sample_px.h * work)));
    if (impl->drawing) impl->flush();
    const bool fast_state = !impl->preserve_state && impl->drawing;
    const bool direct = draw && broad && fast_state;
    FilterState state(fast_state ? Impl::restore_canvas_state_fast : nullptr, impl.get(), impl->layer_fb);
    struct TemporaryTexture {
        GLuint texture = 0;
        bool owned = false;
        ~TemporaryTexture() { if (owned && texture) glDeleteTextures(1, &texture); }
    } source_tex, noise_tex;
    source_tex.texture = source.gpu_tex() ? source.gpu_tex()->name() :
        impl->bitmap_texture(source, source_tex.owned);
    if (noise > 0)
        noise_tex.texture = noise_texture.gpu_tex() ? noise_texture.gpu_tex()->name() :
            impl->bitmap_texture(noise_texture, noise_tex.owned);
    auto& filter = impl->filter;
    const auto small = filter.target(small_w, small_h);
    const auto horizontal = filter.target(small_w, small_h);
    filter.prepare(fast_state);
    filter.kernel(radius_px * static_cast<double>(work));
    glUniform1i(filter.backdrop, 0);
    glUniform4f(filter.sample, sample_px.x, sample_px.y, sample_px.w, sample_px.h);
    glUniform4f(filter.tint, tint.r, tint.g, tint.b, broad ? 0 : tint.a);
    glUniform1f(filter.noise, !broad && noise >= .005f ? noise : 0);
    glUniform1f(filter.input_scale, input_scale);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, noise_tex.texture);
    glActiveTexture(GL_TEXTURE0);
    // Premultiply while sampling the crop, then halve through linear
    // intermediates to preserve fine strokes and translucent edges.
    int crop_w = std::max(small_w, static_cast<int>(std::round(sample_px.w * 0.5f)));
    int crop_h = std::max(small_h, static_cast<int>(std::round(sample_px.h * 0.5f)));
    if (crop_w == small_w && crop_h == small_h) {
        filter.draw(*small, source_tex.texture, source.width(), source.height(), 0);
    } else {
        auto stage = filter.target(crop_w, crop_h);
        filter.draw(*stage, source_tex.texture, source.width(), source.height(), 0);
        while (crop_w > small_w || crop_h > small_h) {
            const std::array<int, 4> crop{0, 0, crop_w, crop_h};
            crop_w = std::max(small_w, (crop_w + 1) / 2);
            crop_h = std::max(small_h, (crop_h + 1) / 2);
            auto next = crop_w == small_w && crop_h == small_h ? small : filter.target(crop_w, crop_h);
            filter.blit(*next, stage->frame, crop, GL_LINEAR, !fast_state);
            stage = std::move(next);
        }
    }
    filter.draw(*horizontal, small->texture, small_w, small_h, 1);
    const bool cropped = view.w < 1 || view.h < 1;
    const auto view_px = [](Rect area, int w, int h) {
        // Keep the neighboring texels sampled by linear interpolation.
        const int x = std::max(0, static_cast<int>(std::floor(area.x * w)) - 2);
        const int y = std::max(0, static_cast<int>(std::floor(area.y * h)) - 2);
        const int right = std::min(w, static_cast<int>(std::ceil((area.x + area.w) * w)) + 2);
        const int bottom = std::min(h, static_cast<int>(std::ceil((area.y + area.h) * h)) + 2);
        return std::array<int, 4>{x, y, right - x, bottom - y};
    };
    std::array<int, 4> output_px{};
    if (cropped) {
        output_px = view_px(view, width, height);
        const Rect output_uv{output_px[0] / static_cast<float>(width), output_px[1] / static_cast<float>(height),
                             output_px[2] / static_cast<float>(width), output_px[3] / static_cast<float>(height)};
        const auto inset_px = view_px(output_uv, small_w, small_h);
        glEnable(GL_SCISSOR_TEST);
        glScissor(inset_px[0], inset_px[1], inset_px[2], inset_px[3]);
    }
    // The horizontal pass has consumed the downsample, so the vertical pass
    // can write into the same target before the final enlargement.
    filter.draw(*small, horizontal->texture, small_w, small_h, 2);
    if (broad) {
        glUniform4f(filter.tint, tint.r, tint.g, tint.b, tint.a);
        glUniform1f(filter.noise, noise >= .005f ? noise : 0);
        glUniform1f(filter.input_scale, input_scale * input_scale);
    }
    if (direct) {
        const auto dest = draw->dest;
        const float d = impl->density;
        const auto clip = impl->scissor_px;
        glEnable(GL_SCISSOR_TEST);
        glScissor(clip[0], clip[1], clip[2], clip[3]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(state.draw_frame));
        glViewport(0, 0, impl->width, impl->height);
        glEnable(GL_DITHER);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glUniform4f(filter.sample, dest.x * d, dest.y * d - impl->height, dest.w * d, dest.h * d);
        glUniform2f(filter.source_size, small_w, small_h);
        glUniform2f(filter.dest_size, width, height);
        glUniform1f(filter.opacity, draw->alpha);
        glUniform1i(filter.mode, 6);
        glBindTexture(GL_TEXTURE_2D, small->texture);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        impl->clear_only = false;
        draw->drawn = true;
        if (static const bool diag = std::getenv("M3_GL_DIAGNOSTICS") != nullptr; diag)
            check_gl_error("GPU blur composite failed");
        return {};
    }
    if (cropped) glScissor(output_px[0], output_px[1], output_px[2], output_px[3]);
    const auto output = filter.target(width, height);
    filter.draw(*output, small->texture, small_w, small_h, broad ? 5 : 3);
    if (static const bool diagnostics = std::getenv("M3_GL_DIAGNOSTICS") != nullptr; !fast_state || diagnostics) check_gl_error("GPU blur failed");
    return ImageBitmap::from_tex(width, height, output);
}

bool GlCanvas::backdrop(Rect bounds, Rect sample, const BlurSpec& spec, const ImageBitmap& tile,
                        float alpha) {
    if (!impl->drawing || (!glass_on() && spec.radius > 0)) return false;
    const float d = impl->density;
    const float radius = spec.radius * d;
    const float feather = spec.feather * d;
    auto corners = spec.corners;
    const float max_corner = std::min(bounds.w, bounds.h) * d * .5f;
    for (auto& radius : corners) {
        if (!std::isfinite(radius) || radius < -1) throw std::invalid_argument("Invalid backdrop corner");
        radius = std::min((radius < 0 ? spec.corner : radius) * d, max_corner);
    }
    const auto finite = [](Rect box) {
        return std::isfinite(box.x) && std::isfinite(box.y) && std::isfinite(box.w + box.x) &&
               std::isfinite(box.h + box.y) && box.w >= 0 && box.h >= 0;
    };
    const auto& tint = spec.tint;
    if (!std::isfinite(radius) || radius < 0 || radius > impl->max_texture_size ||
        !std::isfinite(spec.scale) || spec.scale <= 0 || spec.scale > 1 ||
        !std::isfinite(spec.ramp) || spec.ramp > 1 ||
        !std::isfinite(feather) || feather < 0 ||
        !std::isfinite(spec.corner) || spec.corner < 0 ||
        !std::isfinite(tint.r) || !std::isfinite(tint.g) || !std::isfinite(tint.b) ||
        !std::isfinite(tint.a) || tint.a < 0 || tint.a > 1 ||
        !std::isfinite(alpha) || alpha < 0 || alpha > 1 || !finite(bounds) || !finite(sample) ||
        !std::isfinite(spec.noise) || spec.noise < 0 || spec.noise > 1)
        throw std::invalid_argument("Invalid backdrop blur");
    const bool fast_state = !impl->preserve_state;
    const bool wide = fast_state && sample.w * d >= impl->width - 1;
    sample = overlap(sample, {0, 0, impl->width / d, impl->height / d});
    const auto view = overlap(overlap(bounds, impl->view_clip), sample);
    if (view.w <= 0 || view.h <= 0 || alpha <= 0) return true;
    const int left = static_cast<int>(std::floor(sample.x * d));
    const int top = static_cast<int>(std::floor(sample.y * d));
    const int right = std::min(impl->width, static_cast<int>(std::ceil((sample.x + sample.w) * d)));
    const int bottom = std::min(impl->height, static_cast<int>(std::ceil((sample.y + sample.h) * d)));
    const int width = right - left, height = bottom - top;
    const bool varying = spec.ramp >= 0 || feather > 0;
    const float work = blur_scale(radius, spec.scale, varying);
    const int small_w = std::max(1, static_cast<int>(std::round(width * work)));
    const int small_h = std::max(1, static_cast<int>(std::round(height * work)));
    if (width <= 0 || height <= 0) return true;
    if (small_w > impl->max_texture_size || small_h > impl->max_texture_size) return false;
    impl->flush();
    auto& filter = impl->filter;
    FilterState state(fast_state ? Impl::restore_canvas_state_fast : nullptr, impl.get(), impl->layer_fb);
    GLint samples = impl->layer_fb ? 0 : impl->win_samples;
    if (!fast_state || samples < 0) glGetIntegerv(GL_SAMPLES, &samples);
    if (fast_state && !impl->layer_fb) impl->win_samples = samples;
    // Full-width sheets change height while dragging. Reuse scratch textures
    // at the same width and in groups of 32 rows as their sample moves.
    int stage_w = wide ? std::min(impl->max_texture_size, impl->width) : width;
    const auto storage_height = [&](int height) {
        constexpr int rows = 32;
        return wide ? std::min(impl->max_texture_size, ((height + rows - 1) / rows) * rows) : height;
    };
    const int small_cap = std::max(small_w, static_cast<int>(std::round(stage_w * work)));
    const int small_rows = storage_height(small_h);
    const float sigma = radius * work;
    const float scale_y = small_h / static_cast<float>(height);
    const float bar_top = (bounds.y * d - top) * scale_y;
    const float bar_h = bounds.h * d * scale_y;
    const int view_l = std::max(left, static_cast<int>(std::floor(view.x * d)));
    const int view_r = std::min(right, static_cast<int>(std::ceil((view.x + view.w) * d)));
    const int view_t = std::max(top, static_cast<int>(std::floor(view.y * d)));
    const int view_b = std::min(bottom, static_cast<int>(std::ceil((view.y + view.h) * d)));
    // Keep the neighboring rows needed for interpolation into the full-size bar.
    const int y0 = std::max(0, static_cast<int>(std::floor((view_t - top) * scale_y)) - 1);
    const int y1 = std::min(small_h, static_cast<int>(std::ceil((view_b - top) * scale_y)) + 1);

    // Reuse the previous frame's blur when every draw under the sample is
    // unchanged. This skips the framebuffer readback, which forces a tile
    // resolve on tiled GPUs, and all reduction and Gaussian passes. Linear
    // blits may read a texel past the sample, so the region grows by two.
    bool live = !fast_state || impl->layer_fb;
    DrawHash key;
    key.add(impl->region_key({left - 2, top - 2, right + 2, bottom + 2}, live));
    key.add(impl->width).add(impl->height).add(left).add(top).add(right).add(bottom);
    key.add(small_w).add(small_h).add(small_cap).add(small_rows).add(stage_w).add(samples);
    key.add(work).add(sigma).add(varying).add(spec.ramp).add(feather).add(bar_top).add(bar_h);
    key.add(y0).add(y1);
    auto* memo = live ? nullptr : impl->find_memo(key.value);
    const bool window = fast_state && impl->drawing && !impl->layer_fb;
    const std::array<int, 4> region{left, top, right, bottom};
    if (window && impl->reads.size() < 4 * grab_max) impl->reads.push_back(region);
    const auto small = memo ? memo->small : filter.target(small_cap, small_rows);
    std::shared_ptr<FilterTarget> filter_mid;
    if (memo) {
        filter.prepare(fast_state);
    } else {
        filter_mid = filter.target(small_cap, small_rows);
        std::array<int, 4> src{left, impl->height - top, right, impl->height - bottom};
        GLint frame = state.draw_frame;
        if (window) {
            if (const auto* grab = impl->find_grab(region, frame)) {
                // Copies run top-down, like every stage after the first.
                src = {left - grab->at[0], top - grab->at[1], right - grab->at[0], bottom - grab->at[1]};
                frame = static_cast<GLint>(grab->copy->frame);
                samples = 0;
            } else {
                impl->take_grabs(frame);
            }
        }
        std::shared_ptr<FilterTarget> stage;
        const auto reduce = [&](int w, int h, GLenum sampling) {
            auto target = filter.target(std::max(w, stage_w), storage_height(h));
            filter.blit(*target, frame, src, sampling, !fast_state, w, h);
            src = {0, 0, w, h};
            frame = static_cast<GLint>(target->frame);
            stage = std::move(target);
        };
        if (samples > 0 && (width != small_w || height != small_h)) {
            if (width > impl->max_texture_size || height > impl->max_texture_size) return false;
            reduce(width, height, GL_NEAREST);
            samples = 0;
        }
        // A single bilinear blit can skip thin strokes when shrinking by more than 2x.
        bool fused = false;
        for (int w = width, h = height; w > 2 * small_w || h > 2 * small_h;) {
            const int half_w = std::clamp((w + 1) / 2, small_w, impl->max_texture_size);
            const int half_h = std::clamp((h + 1) / 2, small_h, impl->max_texture_size);
            if (work < spec.scale && stage && half_w <= 2 * small_w && half_h <= 2 * small_h) {
                filter.prepare(fast_state);
                filter.draw(*small, stage->texture, w, h, 9, stage.get(), small_w, small_h);
                fused = true;
                break;
            }
            w = half_w;
            h = half_h;
            stage_w = (stage_w + 1) / 2;
            reduce(w, h, GL_LINEAR);
        }
        if (!fused) {
            filter.blit(*small, frame, src, samples > 0 ? GL_NEAREST : GL_LINEAR, !fast_state, small_w, small_h);
            filter.prepare(fast_state);
        }
    }
    glUniform1i(filter.backdrop, 1);
    filter.kernel(sigma);
    glUniform1f(filter.max_blur, sigma);
    glUniform3f(filter.ramp, bar_top, spec.ramp >= 0 ? 1 / bar_h : 0, spec.ramp);
    glUniform2f(filter.feather, bar_top + bar_h, feather > 0 ? 1 / (feather * scale_y) : 0);
    if (memo) {
        glEnable(GL_SCISSOR_TEST);
    } else {
        if (!varying) filter.draw(*filter_mid, small->texture, small_w, small_h, 1, small.get(), small_w, small_h);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, y0, small_w, y1 - y0);
        // Filter vertically first when sigma varies by row so both axes use the same radius.
        if (varying) filter.draw(*filter_mid, small->texture, small_w, small_h, 2, small.get(), small_w, small_h);
        filter.draw(*small, filter_mid->texture, small_w, small_h, varying ? 1 : 2, filter_mid.get(), small_w, small_h);
        if (!live) impl->keep_memo(key.value, small);
    }

    bool transient = false;
    GLuint grain = 0;
    if (!tile.empty() && spec.noise > 0)
        grain = tile.gpu_tex() ? tile.gpu_tex()->name() : impl->bitmap_texture(tile, transient);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, grain);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, small->texture);
    glUniform2f(filter.source_size, small_w, small_h);
    glUniform2f(filter.tex_size, small_cap, small_rows);
    glUniform4f(filter.sample, left, impl->height - top, width, height);
    glUniform4f(filter.tint, tint.r, tint.g, tint.b, tint.a);
    glUniform1f(filter.noise, grain ? spec.noise : 0);
    glUniform1f(filter.opacity, alpha);
    glUniform4fv(filter.corner, 1, corners.data());
    glUniform1i(filter.panel_tone, static_cast<int>(spec.tone));
    if (std::any_of(corners.begin(), corners.end(), [](float radius) { return radius > 0; }))
        glUniform4f(filter.blur_box, (bounds.x + bounds.w * .5f) * d, impl->height - (bounds.y + bounds.h * .5f) * d,
                    bounds.w * d * .5f, bounds.h * d * .5f);
    // Keep feather coverage independent of the filter's working resolution.
    glUniform1f(filter.max_blur, radius * spec.scale);
    glUniform1i(filter.mode, 4);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(state.draw_frame));
    glViewport(0, 0, impl->width, impl->height);
    glScissor(view_l, impl->height - view_b, view_r - view_l, view_b - view_t);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    impl->clear_only = false;
    DrawHash ink = key;
    Impl::add_spec(ink, spec);
    Impl::add_image(ink, live, tile);
    ink.add(bounds).add(alpha);
    impl->mark(view, ink, live);
    if (transient) glDeleteTextures(1, &grain);
    if (static const bool diagnostics = std::getenv("M3_GL_DIAGNOSTICS") != nullptr;
        !fast_state || diagnostics) check_gl_error("GPU backdrop failed");
    return true;
}

void GlCanvas::rect(Rect box, float radius, Color color) { impl->shape(box, radius, 0, 0, color); }
void GlCanvas::stroke(Rect box, float radius, float width, Color color) {
    if (width > 0) impl->shape(box, radius, width, 1, color);
}

void GlCanvas::text(Vec2 origin, const std::string& text, float size, Color color, FontWeight weight) {
    textFace(origin, text, size, color, weight, FontFamily::Default);
}

void GlCanvas::textFace(Vec2 origin, const std::string& text, float size, Color color,
                         FontWeight weight, FontFamily family, TextDir dir) {
    text_scaled(origin, text, size, 1.f, color, weight, family, dir);
}

void GlCanvas::text_scaled(Vec2 origin, const std::string& text, float size, float factor, Color color,
                           FontWeight weight, FontFamily family, TextDir dir) {
    textSpan(origin, text, size, factor, color, weight, family, dir, {});
}

void GlCanvas::textSpan(Vec2 origin, const std::string& text, float size, float factor, Color color,
                          FontWeight weight, FontFamily family, TextDir dir, const std::vector<FontSpan>& spans) {
    if (!impl->drawing || size <= 0 || !std::isfinite(size) || factor <= 0 || !std::isfinite(factor) ||
        color.a <= 0) return;
    TextRun scratch;
    const auto& run = impl->run(text, size, weight, scratch, family, dir, spans);
    const float dp = 1.f / impl->density;
    const float scale = dp * factor;
    const auto pixels = raster_size(size * impl->density);
    const float pad = 2 * scale;
    if (run.glyphs.empty() || !impl->visible({origin.x + run.ink.x * scale, origin.y + run.ink.y * scale,
                                            run.ink.w * scale, run.ink.h * scale}, pad)) return;
    DrawHash hash;
    hash.add(origin).add(text).add(size).add(factor).add(color).add(weight).add(family).add(dir);
    for (const auto& span : spans) {
        hash.add(span.first).add(span.last).add(span.family).add(span.weight);
    }
    // Glyph rasters carry a transparent border and snap to whole pixels.
    const float edge = pad + 2 * dp;
    impl->mark({origin.x + run.ink.x * scale - edge, origin.y + run.ink.y * scale - edge,
                run.ink.w * scale + 2 * edge, run.ink.h * scale + 2 * edge}, hash);
    color.a = std::min(1.f, color.a);
    const float bucket = mask_bucket(color);
    const Color white{1, 1, 1, color.a};
    const auto place = [&](Rect ink) -> Rect {
        return {origin.x + ink.x * scale, origin.y + ink.y * scale, ink.w * scale, ink.h * scale};
    };
    const auto fallback = [&](const GlyphPos& pos) {
        const auto box = place(pos.ink);
        if (!impl->visible(box, pad)) return;
        if (pos.emoji) {
            if (pos.emoji == sys_emoji) {
                const auto& glyph = impl->extra.get(std::string_view(text).substr(
                    static_cast<std::size_t>(pos.index), pos.face));
                if (glyph.bitmap.empty()) return;
                image(box, glyph.bitmap, ContentScale::FillBounds, {}, glyph.tint ? color : white);
            } else {
                const auto found = impl->emojis.find(pos.emoji);
                if (found == impl->emojis.end()) return;
                image(box, found->second.bitmap, ContentScale::Fit, {}, white);
            }
            return;
        }
        const auto glyph = impl->raster(pos.index, pos.face, pixels);
        if (glyph.w <= 0 || glyph.h <= 0) return;
        const float x = std::round(origin.x * impl->density + pos.x * factor);
        const float y = std::round(origin.y * impl->density + pos.y * factor);
        impl->glyph_box({(x + glyph.dx * factor) * dp, (y + glyph.dy * factor) * dp,
                         glyph.w * scale, glyph.h * scale}, glyph, color, bucket);
    };
    const EmoPaint* paint = nullptr;
    if (!run.art.empty()) {
        const auto& paints = emo_paints();
        const auto bound = paints.find(this);
        if (bound != paints.end()) paint = &bound->second;
    }
    if (!paint) {
        for (const auto& pos : run.glyphs) fallback(pos);
        return;
    }
    for (std::size_t i = 0; i < run.glyphs.size();) {
        const auto& pos = run.glyphs[i];
        if (!pos.art) {
            fallback(pos);
            ++i;
            continue;
        }
        float left = pos.ink.x, top = pos.ink.y;
        float right = left + pos.ink.w, bottom = top + pos.ink.h;
        auto end = i + 1;
        while (end < run.glyphs.size() && run.glyphs[end].art == pos.art) {
            const auto box = run.glyphs[end++].ink;
            left = std::min(left, box.x);
            top = std::min(top, box.y);
            right = std::max(right, box.x + box.w);
            bottom = std::max(bottom, box.y + box.h);
        }
        const auto box = place({left, top, right - left, bottom - top});
        const auto clipped = clip_box(box);
        if (clipped.w > 0 && clipped.h > 0) {
            const auto& key = run.art[pos.art - 1];
            const auto px = std::clamp(std::max(box.w, box.h) * impl->density,
                                       1.f, static_cast<float>(impl->max_texture_size));
            const auto art = (*paint)(std::string_view(text).substr(key.first, key.last - key.first),
                                      static_cast<int>(std::ceil(px)));
            if (!art.image.empty()) {
                image(box, art.image, ContentScale::Fit, {}, art.tint ? color : white);
                i = end;
                continue;
            }
        }
        for (; i < end; ++i) fallback(run.glyphs[i]);
    }
}

void GlCanvas::icon(Rect box, IconName icon, Color color) {
    if (!impl->drawing || box.w <= 0 || box.h <= 0 || color.a <= 0) return;
    if (impl->faces[2].bytes.empty()) throw std::logic_error("Material icons require an icon font at init");
    auto id = static_cast<unsigned>(icon);
    if (id >= icon_cps.size()) throw std::invalid_argument("Unknown Material icon");
    const auto& face = impl->faces[2];
    int index = stbtt_FindGlyphIndex(&face.info, icon_cps[id]);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetGlyphBox(&face.info, index, &x0, &y0, &x1, &y1);
    float size = std::min(box.w, box.h), scale = face.scale(size), ratio = size / font_px;
    // Preserve the icon's design viewport and center its visible outline.
    float x = box.x + box.w * .5f - (x0 + x1) * scale * .5f;
    float y = box.y + box.h * .5f + (y0 + y1) * scale * .5f;
    if (!impl->visible({x + x0 * scale, y - y1 * scale, (x1 - x0) * scale, (y1 - y0) * scale},
                       9 * ratio + 1 / impl->density)) return;
    impl->flush();
    auto glyph = impl->raster(index, 2);
    impl->mode(4);
    impl->color(color);
    const Rect target{x + glyph.dx * ratio, y + glyph.dy * ratio, glyph.w * ratio, glyph.h * ratio};
    DrawHash hash;
    hash.add(icon).add(box).add(color);
    impl->mark(target, hash);
    impl->quad(target, float(glyph.x) / atlas_px, float(glyph.y) / atlas_px,
               float(glyph.x + glyph.w) / atlas_px, float(glyph.y + glyph.h) / atlas_px);
}

void GlCanvas::linearGradient(Rect box, Vec2 start, Vec2 end,
                              const std::vector<GradientStop>& stops, float radius) {
    gradient(box, start, end, stops, radius, 0);
}

void GlCanvas::linearGradientStroke(Rect box, Vec2 start, Vec2 end,
                                    const std::vector<GradientStop>& stops,
                                    float radius, float width) {
    if (width <= 0) return;
    gradient(box, start, end, stops, radius, width);
}

void GlCanvas::gradient(Rect box, Vec2 start, Vec2 end,
                        const std::vector<GradientStop>& stops, float radius, float width) {
    if (!impl->drawing || box.w <= 0 || box.h <= 0) return;
    if (!std::isfinite(start.x) || !std::isfinite(start.y) ||
        !std::isfinite(end.x) || !std::isfinite(end.y) ||
        !std::isfinite(radius) || radius < 0 || !std::isfinite(width) || width < 0 ||
        stops.size() < 2 || stops.size() > gradient_max_stops)
        throw std::invalid_argument("invalid linear gradient");
    DrawHash hash;
    hash.add(box).add(start).add(end).add(radius).add(width);
    for (const auto& stop : stops) {
        hash.add(stop.position).add(stop.color);
    }
    impl->mark(box, hash);
    impl->flush();
    std::array<float, gradient_max_stops * 4> colors{};
    std::array<float, gradient_max_stops> positions{};
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const auto& stop = stops[i];
        const auto& color = stop.color;
        if (!std::isfinite(stop.position) || stop.position < 0 || stop.position > 1 ||
            (i && stop.position < stops[i - 1].position) ||
            !std::isfinite(color.r) || !std::isfinite(color.g) ||
            !std::isfinite(color.b) || !std::isfinite(color.a))
            throw std::invalid_argument("invalid linear gradient stop");
        positions[i] = stop.position;
        colors[i * 4] = color.r;
        colors[i * 4 + 1] = color.g;
        colors[i * 4 + 2] = color.b;
        colors[i * 4 + 3] = color.a;
    }
    const std::array<float, 4> radii{{radius, radius, radius, radius}};
    impl->mode(width > 0 ? 11 : 7);
    glUniform1f(impl->width_loc, width);
    glUniform4f(impl->rect_loc, box.x, box.y, box.w, box.h);
    impl->radii(radii);
    glUniform2f(impl->a_loc, start.x, start.y);
    glUniform2f(impl->b_loc, end.x, end.y);
    glUniform1i(impl->stop_count_loc, static_cast<GLint>(stops.size()));
    glUniform4fv(impl->stops_loc, static_cast<GLsizei>(stops.size()), colors.data());
    glUniform1fv(impl->stop_pos_loc, static_cast<GLsizei>(stops.size()), positions.data());
    impl->color({1, 1, 1, 1});
    impl->quad(box);
}

void GlCanvas::radialGradient(Rect box, Vec2 center, float radius,
                              const std::vector<GradientStop>& stops) {
    if (!impl->drawing || box.w <= 0 || box.h <= 0) return;
    if (!std::isfinite(center.x) || !std::isfinite(center.y) ||
        !std::isfinite(radius) || radius <= 0 ||
        stops.size() < 2 || stops.size() > gradient_max_stops)
        throw std::invalid_argument("invalid radial gradient");
    DrawHash hash;
    hash.add(box).add(center).add(radius);
    for (const auto& stop : stops) {
        hash.add(stop.position).add(stop.color);
    }
    impl->mark(box, hash);
    impl->flush();
    std::array<float, gradient_max_stops * 4> colors{};
    std::array<float, gradient_max_stops> positions{};
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const auto& stop = stops[i];
        const auto& color = stop.color;
        if (!std::isfinite(stop.position) || stop.position < 0 || stop.position > 1 ||
            (i && stop.position < stops[i - 1].position) ||
            !std::isfinite(color.r) || !std::isfinite(color.g) ||
            !std::isfinite(color.b) || !std::isfinite(color.a))
            throw std::invalid_argument("invalid radial gradient stop");
        positions[i] = stop.position;
        colors[i * 4] = color.r;
        colors[i * 4 + 1] = color.g;
        colors[i * 4 + 2] = color.b;
        colors[i * 4 + 3] = color.a;
    }
    const std::array<float, 4> radii{};
    impl->mode(9);
    glUniform4f(impl->rect_loc, box.x, box.y, box.w, box.h);
    impl->radii(radii);
    glUniform2f(impl->a_loc, center.x, center.y);
    glUniform2f(impl->b_loc, center.x, center.y);
    glUniform1f(impl->width_loc, radius);
    glUniform1i(impl->stop_count_loc, static_cast<GLint>(stops.size()));
    glUniform4fv(impl->stops_loc, static_cast<GLsizei>(stops.size()), colors.data());
    glUniform1fv(impl->stop_pos_loc, static_cast<GLsizei>(stops.size()), positions.data());
    impl->color({1, 1, 1, 1});
    impl->quad(box);
}

void GlCanvas::image(Rect box, const ImageBitmap& bitmap, ContentScale scale,
                     const std::array<float, 4>& radii, Color tint) {
    image_fx(box, bitmap, scale, radii, tint, {});
}

void GlCanvas::imageRotateY(Rect box, const ImageBitmap& bitmap, float pivot_x,
                           float radians, float camera_distance, float alpha) {
    const auto* texture = bitmap.gpu_tex();
    if (!impl->drawing || !texture || !texture->name() || alpha <= 0 || camera_distance <= 0) return;
    DrawHash hash;
    bool live = false;
    Impl::add_image(hash, live, bitmap);
    hash.add(box).add(pivot_x).add(radians).add(camera_distance).add(alpha);
    // Perspective can project the quad beyond its box.
    impl->mark(impl->full_area(), hash, live);
    impl->flush();
    glBindTexture(GL_TEXTURE_2D, texture->name());
    impl->mode(14);
    glUniform4f(impl->turn_loc, pivot_x, box.y + box.h * .5f,
                std::cos(radians), std::sin(radians) / camera_distance);
    impl->color({1, 1, 1, alpha});
    const float top = texture->bottom_up() ? 1.f : 0.f;
    impl->quad(box, 0, top, 1, 1 - top);
    glBindTexture(GL_TEXTURE_2D, impl->atlas);
}

void GlCanvas::imageTurn(Rect box, const ImageBitmap& bitmap, float angle, float alpha, float mirror) {
    if (!impl->drawing || bitmap.empty() || box.w <= 0 || box.h <= 0 || alpha <= 0) return;
    if (!std::isfinite(angle) || !std::isfinite(alpha) || !std::isfinite(mirror))
        throw std::invalid_argument("invalid image turn");
    mirror = std::clamp(mirror, 0.f, 1.f);
    const float c = std::cos(angle), s = std::sin(angle);
    const float x = box.x + box.w * .5f, y = box.y + box.h * .5f;
    const float shear = box.w * mirror * (1 - mirror), span = box.w * std::abs(1 - 2 * mirror);
    const float w = span * std::abs(c) + (box.h + shear) * std::abs(s);
    const float h = span * std::abs(s) + (box.h + shear) * std::abs(c);
    const Rect bounds{x - (w + s * shear) * .5f, y - (h - c * shear) * .5f, w, h};
    if (!impl->visible(bounds)) return;
    bool transient = false;
    const auto* gpu = bitmap.gpu_tex();
    const auto texture = gpu ? gpu->name() : impl->bitmap_texture(bitmap, transient);
    if (!texture) return;
    DrawHash hash;
    bool live = false;
    Impl::add_image(hash, live, bitmap);
    hash.add(box).add(angle).add(alpha).add(mirror);
    impl->mark(bounds, hash, live);
    impl->flush();
    glBindTexture(GL_TEXTURE_2D, texture);
    impl->mode(16);
    glUniform4f(impl->turn_loc, x, y, c, s);
    glUniform1f(impl->mirror_loc, mirror);
    impl->color({1, 1, 1, alpha});
    const float top = gpu && gpu->bottom_up() ? 1.f : 0.f;
    impl->quad(box, 0, top, 1, 1 - top, &bounds);
    glBindTexture(GL_TEXTURE_2D, impl->atlas);
    if (transient) glDeleteTextures(1, &texture);
}

void GlCanvas::imageSpot(Rect box, const ImageBitmap& bitmap, Rect source, float angle,
                        float radius, float mag, float alpha) {
    if (!impl->drawing || bitmap.empty() || box.w <= 0 || box.h <= 0 || source.w <= 0 ||
        source.h <= 0 || mag <= 0 || alpha <= 0) return;
    const float c = std::cos(angle), s = std::sin(angle);
    const float x = box.x + box.w * .5f, y = box.y + box.h * .5f;
    const float w = box.w * mag, h = box.h * mag;
    const float edge = 1 / impl->density;
    const float dx = std::abs(c) * w * .5f + std::abs(s) * h * .5f + edge;
    const float dy = std::abs(s) * w * .5f + std::abs(c) * h * .5f + edge;
    const Rect bounds{x - dx, y - dy, 2 * dx, 2 * dy};
    if (!impl->visible(bounds)) return;
    bool transient = false;
    const auto* gpu = bitmap.gpu_tex();
    const auto texture = gpu ? gpu->name() : impl->bitmap_texture(bitmap, transient);
    if (!texture) return;
    DrawHash hash;
    bool live = false;
    Impl::add_image(hash, live, bitmap);
    hash.add(box).add(source).add(angle).add(radius).add(mag).add(alpha);
    impl->mark(bounds, hash, live);
    impl->flush();
    glBindTexture(GL_TEXTURE_2D, texture);
    impl->mode(17);
    glUniform4f(impl->turn_loc, x, y, c, s);
    glUniform1f(impl->mirror_loc, 0);
    glUniform4f(impl->rect_loc, -w * .5f, -h * .5f, w, h);
    impl->radii({radius * mag, gpu && gpu->bottom_up() ? 1.f : 0.f, 0, 0});
    glUniform2f(impl->a_loc, source.x, source.y);
    glUniform2f(impl->b_loc, source.w, source.h);
    glUniform1f(impl->width_loc, mag);
    impl->color({1, 1, 1, alpha});
    impl->quad({x - w * .5f - edge, y - h * .5f - edge, w + 2 * edge, h + 2 * edge},
               0, 0, 1, 1, &bounds);
    glBindTexture(GL_TEXTURE_2D, impl->atlas);
    if (transient) glDeleteTextures(1, &texture);
}

void GlCanvas::image_fx(Rect box, const ImageBitmap& bitmap, ContentScale scale,
                        const std::array<float, 4>& radii, Color tint, ImageFx fx) {
    if (!impl->drawing || bitmap.empty() || box.w <= 0 || box.h <= 0 || tint.a <= 0) return;
    for (float radius : radii)
        if (!std::isfinite(radius) || radius < 0) throw std::invalid_argument("invalid image corner radius");
    if (!std::isfinite(tint.r) || !std::isfinite(tint.g) ||
        !std::isfinite(tint.b) || !std::isfinite(tint.a))
        throw std::invalid_argument("invalid image tint");

    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    Rect destination = box;
    const float source_ratio = static_cast<float>(bitmap.width()) / bitmap.height();
    const float target_ratio = box.w / box.h;
    if (scale == ContentScale::Fit) {
        if (source_ratio > target_ratio) {
            destination.h = box.w / source_ratio;
            destination.y += (box.h - destination.h) * .5f;
        } else {
            destination.w = box.h * source_ratio;
            destination.x += (box.w - destination.w) * .5f;
        }
    } else if (scale == ContentScale::Crop) {
        if (source_ratio > target_ratio) {
            float visible = target_ratio / source_ratio;
            u0 = (1 - visible) * .5f;
            u1 = 1 - u0;
        } else {
            float visible = source_ratio / target_ratio;
            v0 = (1 - visible) * .5f;
            v1 = 1 - v0;
        }
    }
    if (!impl->visible(destination)) return;
    bool transient = false;
    const auto* gpu = bitmap.gpu_tex();
    if (gpu && (bitmap.width() > impl->max_texture_size || bitmap.height() > impl->max_texture_size))
        throw std::length_error("image exceeds the OpenGL texture limit");
    const GLuint texture = gpu ? gpu->name() : impl->bitmap_texture(bitmap, transient);
    if (!texture) return;
    if (gpu && gpu->bottom_up()) { v0 = 1 - v0; v1 = 1 - v1; }
    DrawHash hash;
    bool live = false;
    Impl::add_image(hash, live, bitmap);
    hash.add(destination).add(u0).add(v0).add(u1).add(v1).add(radii).add(tint);
    hash.add(fx.center).add(fx.radius).add(fx.dust).add(fx.edge_aa);
    impl->mark(destination, hash, live);
    impl->flush();
    glBindTexture(GL_TEXTURE_2D, texture);
    impl->mode(fx.radius >= 0 ? 10 : fx.dust >= 0 ? 12 : fx.edge_aa ? 8 : 15);
    if (fx.radius >= 0) {
        glUniform2f(impl->a_loc, fx.center.x, fx.center.y);
        glUniform1f(impl->width_loc, fx.radius);
    } else if (fx.dust >= 0) {
        glUniform1f(impl->width_loc, fx.dust);
    }
    glUniform4f(impl->rect_loc, destination.x, destination.y, destination.w, destination.h);
    impl->radii(radii);
    impl->color(tint);
    impl->quad(destination, u0, v0, u1, v1);
    glBindTexture(GL_TEXTURE_2D, impl->atlas);
    if (transient) glDeleteTextures(1, &texture);
}

void GlCanvas::line(Vec2 from, Vec2 to, float width, Color color) {
    if (width <= 0) return;
    float half = width * 0.5f;
    Rect box{std::min(from.x, to.x) - half, std::min(from.y, to.y) - half,
             std::abs(to.x - from.x) + width, std::abs(to.y - from.y) + width};
    impl->shape(box, 0, width, 3, color, from, to);
}

bool GlCanvas::fillFan(Vec2 center, const Vec2* rim, std::size_t count, Color color) {
    auto& gl = *impl;
    if (!gl.drawing || count < 3 || color.a <= 0) return true;
    // Negative atlas V marks solid triangles. U carries the one-pixel coverage ramp.
    const auto vert = [color](Vec2 pos, float coverage) {
        return TextVert{pos, {coverage, -1}, color, 0};
    };
    const auto edge = [&](Vec2 point) {
        const float dx = point.x - center.x, dy = point.y - center.y;
        const float step = .5f / (gl.density * std::max(.01f, std::hypot(dx, dy)));
        return std::array<TextVert, 2>{vert({point.x - dx * step, point.y - dy * step}, 1),
                                      vert({point.x + dx * step, point.y + dy * step}, 0)};
    };
    DrawHash hash;
    hash.add(center).add(color).add(count);
    float left = center.x, top = center.y, right = center.x, bottom = center.y;
    for (std::size_t i = 0; i < count; i++) {
        hash.add(rim[i]);
        left = std::min(left, rim[i].x);
        top = std::min(top, rim[i].y);
        right = std::max(right, rim[i].x);
        bottom = std::max(bottom, rim[i].y);
    }
    // The coverage ramp extends half a pixel past the rim.
    const float ramp = 1 / gl.density;
    gl.mark({left - ramp, top - ramp, right - left + 2 * ramp, bottom - top + 2 * ramp}, hash);
    gl.clear_only = false;
    const auto hub = vert(center, 1);
    auto prev = edge(rim[count - 1]);
    for (std::size_t i = 0; i < count; ++i) {
        const auto next = edge(rim[i]);
        if (gl.batch.size() + 9 > batch_max) gl.flush();
        gl.batch.insert(gl.batch.end(), {hub, prev[0], next[0],
            prev[0], prev[1], next[1], prev[0], next[1], next[0]});
        prev = next;
    }
    return true;
}

void GlCanvas::arc(Rect box, float start, float sweep, float width, Color color) {
    if (sweep <= 0 || width <= 0) return;
    constexpr float tau = 6.28318530718f;
    start = std::fmod(start, tau);
    if (start < 0) start += tau;
    impl->shape(box, 0, width, 6, color, {start, std::min(sweep, tau)});
}

void GlCanvas::dashRing(Rect box, float width, float dash, Color color) {
    const float radius = (std::min(box.w, box.h) - width) * .5f;
    if (radius <= 0 || width <= 0 || dash <= 0) return;
    const float count = std::max(1.f, std::round(3.14159265f * radius / dash));
    impl->shape(box, 0, width, 20, color, {count, 0});
}

void GlCanvas::annular(Rect box, float start, float sweep, float width, float grad,
                       Color inside, Color outside) {
    if (sweep <= 0 || width <= 0 || grad <= 0) return;
    impl->shape(box, {{inside.r, inside.g, inside.b, inside.a}}, width, 18, outside,
        {start, sweep}, {grad, 0});
}

void GlCanvas::clip(Rect box) {
    if (!impl->drawing) return;
    impl->clips.push_back(clip_box(box));
    impl->scissor();
}

Rect GlCanvas::clip_box(Rect box) const {
    Rect bounds = impl->clips.empty() ? Rect{0, 0, impl->width / impl->density, impl->height / impl->density}
                                      : impl->clips.back();
    return overlap(bounds, box);
}

void GlCanvas::unclip() {
    if (!impl->drawing) return;
    if (impl->clips.empty()) throw std::logic_error("GlCanvas clip stack underflow");
    impl->clips.pop_back();
    impl->scissor();
}

void GlCanvas::ripple(Rect box, float corner, Vec2 origin, float radius, Color color) {
    if (radius > 0) impl->shape(box, corner, radius, 2, color, origin);
}

void GlCanvas::roundRect(Rect box, const std::array<float, 4>& radii, Color color) {
    impl->shape(box, radii, 0, 0, color);
}
void GlCanvas::roundStroke(Rect box, const std::array<float, 4>& radii, float width, Color color) {
    if (width > 0) impl->shape(box, radii, width, 1, color);
}
void GlCanvas::roundRipple(Rect box, const std::array<float, 4>& radii, Vec2 origin, float radius, Color color) {
    if (radius > 0) impl->shape(box, radii, radius, 2, color, origin);
}
void GlCanvas::shadow(Rect box, const std::array<float, 4>& radii, float elevation, Color color) {
    if (elevation <= 0) return;
    box.y += elevation * .1f;
    impl->shape(box, radii, std::max(.75f, elevation * .45f), 5, color.opacity(.16f));
    box.y += elevation * .35f;
    impl->shape(box, radii, std::max(.85f, elevation * .65f), 5, color.opacity(.24f));
}

} // namespace m3
