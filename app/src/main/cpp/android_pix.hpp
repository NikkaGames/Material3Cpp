#pragma once

#include <m3/canvas.hpp>
#include <algorithm>
#include <array>
#include <jni.h>

namespace demo {

inline m3::ImageBitmap read_argb(JNIEnv* env, jint w, jint h, jintArray argb, int side = 768) {
    if (!argb) return {};
    if (w < 1 || h < 1 || w > side || h > side || env->GetArrayLength(argb) != w * h)
        throw std::runtime_error("Invalid photo dimensions");
    std::vector<std::uint8_t> rgba(std::size_t(w) * h * 4);
    std::array<jint, 512> chunk{};
    for (int offset = 0; offset < w * h;) {
        const int count = std::min(w * h - offset, int(chunk.size()));
        env->GetIntArrayRegion(argb, offset, count, chunk.data());
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            throw std::runtime_error("Could not read photo pixels");
        }
        auto* out = rgba.data() + 4 * offset;
        for (int i = 0; i < count; ++i) {
            const auto color = static_cast<std::uint32_t>(chunk[i]);
            *out++ = color >> 16;
            *out++ = color >> 8;
            *out++ = color;
            *out++ = color >> 24;
        }
        offset += count;
    }
    return {w, h, std::move(rgba)};
}

} // namespace demo
