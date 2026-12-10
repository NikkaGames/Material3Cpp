#pragma once

#include "android_jni.hpp"
#include <m3/vid_hdr.hpp>

#include <android/log.h>
#include <dlfcn.h>

#include <cstdint>
#include <utility>

struct ASurfaceTexture;

namespace demo {

class SurfTex {
public:
    SurfTex() = default;
    SurfTex(const SurfTex&) = delete;
    SurfTex& operator=(const SurfTex&) = delete;
    ~SurfTex() { reset(); }

    void open(const JniEnv& jni, unsigned name) {
        auto* env = jni.env;
        if (env->GetJavaVM(&vm) != JNI_OK) throw std::runtime_error("codec_texture_vm");
        const auto type = jni.type("android/graphics/SurfaceTexture");
        release = jni.method(type, "release", "()V");
        get_space = env->GetMethodID(type, "getDataSpace", "()I");
        if (!get_space && env->ExceptionCheck()) env->ExceptionClear(); // API 33.
        const auto object = env->NewObject(type, jni.method(type, "<init>", "(I)V"), jint(name));
        jni.check("codec_texture_create");
        texture = env->NewGlobalRef(object);
        jni.check("codec_texture_ref");
        const auto& api = functions();
        if (api) {
            native = api.from(env, texture);
            jni.check("codec_texture_native");
        }
        if (native) return;

        update = jni.method(type, "updateTexImage", "()V");
        timestamp = jni.method(type, "getTimestamp", "()J");
        transform = jni.method(type, "getTransformMatrix", "([F)V");
        const auto array = env->NewFloatArray(16);
        jni.check("codec_texture_matrix");
        matrix = static_cast<jfloatArray>(env->NewGlobalRef(array));
        jni.check("codec_texture_matrix_ref");
    }

    jobject source() const { return texture; }

    std::int64_t sample(std::int64_t prior, float* uv) const {
        if (native) {
            const auto& api = functions();
            if (api.update(native) != 0) throw std::runtime_error("codec_texture_update");
            const auto stamp = api.stamp(native);
            if (stamp != prior) api.uv(native, uv);
            return stamp;
        }
        const JniEnv jni(vm);
        jni.env->CallVoidMethod(texture, update);
        jni.check("codec_texture_update");
        const auto stamp = jni.env->CallLongMethod(texture, timestamp);
        jni.check("codec_texture_timestamp");
        if (stamp != prior) {
            jni.env->CallVoidMethod(texture, transform, matrix);
            jni.check("codec_texture_transform");
            jni.env->GetFloatArrayRegion(matrix, 0, 16, uv);
            jni.check("codec_texture_coordinates");
        }
        return stamp;
    }

    m3::detail::VidHdr hdr(m3::detail::VidHdr hint) const {
        using m3::detail::VidHdr;
        if (!get_space) return hint;
        const JniEnv jni(vm);
        const auto space = static_cast<unsigned>(jni.env->CallIntMethod(texture, get_space));
        jni.check("codec_texture_space");
        // The buffer's dataspace takes precedence when the decoder outputs SDR.
        const auto standard = (space >> 16) & 63u;
        const auto transfer = (space >> 22) & 31u;
        if (standard && standard != 6 && standard != 7) return VidHdr::Off;
        if (transfer == 7) return VidHdr::Pq;
        if (transfer == 8) return VidHdr::Hlg;
        return transfer ? VidHdr::Off : hint;
    }

    void reset() {
        if (native) functions().drop(std::exchange(native, nullptr));
        if (!texture) return;
        try {
            const JniEnv jni(vm);
            jni.env->CallVoidMethod(texture, release);
            if (jni.env->ExceptionCheck()) {
                jni.env->ExceptionClear();
                __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Could not release SurfaceTexture");
            }
            jni.env->DeleteGlobalRef(texture);
            if (matrix) jni.env->DeleteGlobalRef(matrix);
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Closing SurfaceTexture: %s", error.what());
        }
        texture = nullptr;
        matrix = nullptr;
    }

private:
    struct TexApi {
        template<class Fn> static Fn load(const char* name) {
            return reinterpret_cast<Fn>(dlsym(RTLD_DEFAULT, name));
        }
        ASurfaceTexture* (*from)(JNIEnv*, jobject) = load<decltype(from)>("ASurfaceTexture_fromSurfaceTexture");
        void (*drop)(ASurfaceTexture*) = load<decltype(drop)>("ASurfaceTexture_release");
        int (*update)(ASurfaceTexture*) = load<decltype(update)>("ASurfaceTexture_updateTexImage");
        std::int64_t (*stamp)(ASurfaceTexture*) = load<decltype(stamp)>("ASurfaceTexture_getTimestamp");
        void (*uv)(ASurfaceTexture*, float*) = load<decltype(uv)>("ASurfaceTexture_getTransformMatrix");
        explicit operator bool() const { return from && drop && update && stamp && uv; }
    };

    // API 28 functions remain optional for the API 21 APK.
    static const TexApi& functions() {
        static const TexApi api;
        return api;
    }

    JavaVM* vm = nullptr;
    ASurfaceTexture* native = nullptr;
    jobject texture = nullptr;
    jfloatArray matrix = nullptr;
    jmethodID release = nullptr, update = nullptr, timestamp = nullptr, transform = nullptr;
    jmethodID get_space = nullptr;
};

} // namespace demo
