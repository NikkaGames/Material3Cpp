#pragma once

#include <jni.h>
#include <m3/text_utf.hpp>
#include <string>
#include <stdexcept>

namespace demo {

class JniEnv {
public:
    explicit JniEnv(JavaVM* vm) : vm(vm) {
        const auto result = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
        if (result == JNI_EDETACHED) {
            if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) throw std::runtime_error("android_jni_attach");
            attached = true;
        } else if (result != JNI_OK) throw std::runtime_error("android_jni_env");
        if (env->PushLocalFrame(32) != JNI_OK) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (attached) vm->DetachCurrentThread();
            throw std::runtime_error("android_jni_frame");
        }
    }
    ~JniEnv() {
        env->PopLocalFrame(nullptr);
        if (attached) vm->DetachCurrentThread();
    }
    void check(const char* operation) const {
        if (!env->ExceptionCheck()) return;
        env->ExceptionClear();
        throw std::runtime_error(operation);
    }
    jclass type(const char* name) const {
        auto result = env->FindClass(name);
        check(name);
        return result;
    }
    jmethodID method(jclass klass, const char* name, const char* signature) const {
        auto result = env->GetMethodID(klass, name, signature);
        check(name);
        return result;
    }
    jmethodID static_method(jclass klass, const char* name, const char* signature) const {
        auto result = env->GetStaticMethodID(klass, name, signature);
        check(name);
        return result;
    }
    jclass app_type(jobject context, const char* name) const {
        const auto loader = env->CallObjectMethod(context,
            method(type("android/content/Context"), "getClassLoader", "()Ljava/lang/ClassLoader;"));
        check("app_class_loader");
        const auto label = env->NewStringUTF(name);
        check("app_class_name");
        const auto klass = env->CallObjectMethod(loader,
            method(type("java/lang/ClassLoader"), "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;"), label);
        check("app_class");
        return static_cast<jclass>(klass);
    }
    JNIEnv* env = nullptr;
private:
    JavaVM* vm;
    bool attached = false;
    JniEnv(const JniEnv&) = delete;
    JniEnv& operator=(const JniEnv&) = delete;
};

inline std::u16string to_u16(std::string_view value) {
    std::u16string result;
    result.reserve(value.size());
    for (std::size_t pos = 0; pos < value.size();) {
        auto code = m3::detail::next_cp(value, pos);
        if (code <= 0xffff) {
            result.push_back(static_cast<char16_t>(code));
        } else {
            code -= 0x10000;
            result.push_back(static_cast<char16_t>(0xd800 + (code >> 10)));
            result.push_back(static_cast<char16_t>(0xdc00 + (code & 0x3ff)));
        }
    }
    return result;
}

inline std::string from_jstr(JNIEnv* env, jstring value) {
    if (!value) return {};
    const jsize length = env->GetStringLength(value);
    std::u16string wide(length, u'\0');
    env->GetStringRegion(value, 0, length, reinterpret_cast<jchar*>(wide.data()));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        throw std::runtime_error("Could not read Android text");
    }
    std::string out;
    out.reserve(wide.size());
    for (std::size_t i = 0; i < wide.size(); ++i) {
        std::uint32_t code = wide[i];
        if (code >= 0xd800 && code <= 0xdfff) {
            if (code <= 0xdbff && i + 1 < wide.size() && wide[i + 1] >= 0xdc00 && wide[i + 1] <= 0xdfff)
                code = 0x10000 + ((code - 0xd800) << 10) + (wide[++i] - 0xdc00);
            else code = 0xfffd;
        }
        if (code <= 0x7f) out.push_back(static_cast<char>(code));
        else if (code <= 0x7ff) {
            out.push_back(static_cast<char>(0xc0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else if (code <= 0xffff) {
            out.push_back(static_cast<char>(0xe0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else {
            out.push_back(static_cast<char>(0xf0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        }
    }
    return out;
}

} // namespace demo
