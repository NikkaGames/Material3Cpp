#include <m3/gl.hpp>
#include "gallery.hpp"
#include "android_font.hpp"
#include "android_emoji.hpp"
#include "android_cut.hpp"
#include "android_av.hpp"
#include "android_pick.hpp"
#include "android_jni.hpp"
#include "pic_pin.hpp"

#include <android/asset_manager.h>
#include <android/configuration.h>
#include <android/input.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdarg>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>
#include <unordered_map>
#include <fcntl.h>
#include <dlfcn.h>
#include <unistd.h>

struct AChoreographer;
struct AChoreographerFrameCallbackData;

namespace {

double seconds() {
    using Clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

std::string utf8(int32_t codepoint) {
    std::string result;
    if (codepoint < 0 || codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
        return result;
    if (codepoint <= 0x7f) result.push_back(static_cast<char>(codepoint));
    else if (codepoint <= 0x7ff) {
        result.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint <= 0xffff) {
        result.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        result.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        result.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
    return result;
}

inline std::optional<m3::TextKey> key_edit(int key, int meta) {
    using m3::TextKey;
    constexpr int ctrl = AMETA_CTRL_ON | AMETA_CTRL_LEFT_ON | AMETA_CTRL_RIGHT_ON;
    constexpr int alt = AMETA_ALT_ON | AMETA_ALT_LEFT_ON | AMETA_ALT_RIGHT_ON;
    constexpr int cmd = AMETA_META_ON | AMETA_META_LEFT_ON | AMETA_META_RIGHT_ON;
    if ((meta & ctrl) && !(meta & (alt | cmd))) {
        switch (key) {
        case AKEYCODE_A: return TextKey::SelectAll;
        case AKEYCODE_C: return TextKey::Copy;
        case AKEYCODE_X: return TextKey::Cut;
        case AKEYCODE_V: return TextKey::Paste;
        default: break;
        }
    }
    switch (key) {
    case AKEYCODE_DEL: return TextKey::Backspace;
    case AKEYCODE_FORWARD_DEL: return TextKey::Delete;
    case AKEYCODE_DPAD_LEFT: return TextKey::Left;
    case AKEYCODE_DPAD_RIGHT: return TextKey::Right;
    case AKEYCODE_DPAD_UP: return TextKey::Up;
    case AKEYCODE_DPAD_DOWN: return TextKey::Down;
    case AKEYCODE_MOVE_HOME: return TextKey::Home;
    case AKEYCODE_MOVE_END: return TextKey::End;
    case AKEYCODE_ENTER:
    case AKEYCODE_NUMPAD_ENTER: return TextKey::Enter;
    default: return std::nullopt;
    }
}

inline std::optional<std::string> key_text(JavaVM* vm, int dev, int key, int meta, std::uint32_t& accent) {
    const demo::JniEnv jni(vm);
    const auto type = jni.type("android/view/KeyCharacterMap");
    const auto load = jni.static_method(type, "load", "(I)Landroid/view/KeyCharacterMap;");
    const auto map = jni.env->CallStaticObjectMethod(type, load, dev);
    jni.check("keyboard_map");
    const auto get = jni.method(type, "get", "(II)I");
    auto code = static_cast<std::uint32_t>(jni.env->CallIntMethod(map, get, key, meta));
    jni.check("keyboard_character");
    // KeyCharacterMap marks a pending dead accent in the high bit.
    constexpr std::uint32_t dead = 0x80000000u;
    if (code & dead) {
        accent = code & ~dead;
        return std::string{};
    }
    if (code < 0x20 || code == 0x7f || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
        return std::nullopt;
    if (const auto prior = std::exchange(accent, 0)) {
        const auto combine = jni.static_method(type, "getDeadChar", "(II)I");
        const auto result = jni.env->CallStaticIntMethod(type, combine, jint(prior), jint(code));
        jni.check("keyboard_compose");
        if (result > 0) code = static_cast<std::uint32_t>(result);
    }
    return utf8(static_cast<int32_t>(code));
}

void jni_check(JNIEnv* env) {
    if (!env->ExceptionCheck()) return;
    env->ExceptionDescribe();
    env->ExceptionClear();
    throw std::runtime_error("Android window update failed");
}

struct JniScope {
    JNIEnv* env;
    explicit JniScope(JNIEnv* value) : env(value) {
        if (env->PushLocalFrame(32) < 0) {
            jni_check(env);
            throw std::runtime_error("Could not allocate JNI local frame");
        }
    }
    ~JniScope() { env->PopLocalFrame(nullptr); }
};

jmethodID method(JNIEnv* env, jobject object, const char* name, const char* sig) {
    if (!object) throw std::runtime_error("Android system bar object was null");
    const auto type = env->GetObjectClass(object);
    jni_check(env);
    const auto id = env->GetMethodID(type, name, sig);
    env->DeleteLocalRef(type);
    jni_check(env);
    if (!id) throw std::runtime_error(std::string("Missing Android method: ") + name);
    return id;
}

jstring to_java(JNIEnv* env, const std::string& value) {
    const auto wide = demo::to_u16(value);
    return env->NewString(reinterpret_cast<const jchar*>(wide.data()), static_cast<jsize>(wide.size()));
}

using demo::from_jstr;

std::size_t utf8_at(const std::string& value, int units) {
    std::size_t bytes = 0;
    int count = 0;
    while (bytes < value.size() && count < units) {
        const auto first = static_cast<unsigned char>(value[bytes]);
        const std::size_t step = first < 0x80 ? 1 : (first & 0xe0) == 0xc0 ? 2 :
                                 (first & 0xf0) == 0xe0 ? 3 : 4;
        if (bytes + step > value.size()) break;
        bytes += step;
        count += step == 4 ? 2 : 1;
    }
    return bytes;
}

jint utf16_at(const std::string& value, std::size_t limit) {
    std::size_t bytes = 0;
    jint count = 0;
    while (bytes < value.size() && bytes < limit) {
        const auto first = static_cast<unsigned char>(value[bytes]);
        const std::size_t step = first < 0x80 ? 1 : (first & 0xe0) == 0xc0 ? 2 :
                                 (first & 0xf0) == 0xe0 ? 3 : 4;
        if (bytes + step > limit || bytes + step > value.size()) break;
        bytes += step;
        count += step == 4 ? 2 : 1;
    }
    return count;
}

struct ImeState {
    std::string value;
    std::size_t sel_start = 0, sel_end = 0;
    std::size_t comp_start = 0, comp_end = 0;
    bool valid = false, done = false;
    int deletes = 0;
};

class ImeApi {
public:
    void attach(ANativeActivity* activity) {
        if (editor) return;
        this->activity = activity;
        JNIEnv* env = activity->env;
        JniScope scope(env);
        const demo::JniEnv jni(activity->vm);
        const auto edit_type = jni.app_type(activity->clazz, "dev.m3cpp.gallery.M3Editor");
        const JNINativeMethod signal{const_cast<char*>("onState"), const_cast<char*>("(JLjava/lang/String;IIIIZI)V"),
                                    reinterpret_cast<void*>(on_edit)};
        if (env->RegisterNatives(edit_type, &signal, 1) != JNI_OK) {
            jni_check(env);
            throw std::runtime_error("Could not register text input callback");
        }
        jobject view = env->NewObject(edit_type, jni.method(edit_type, "<init>", "(Landroid/content/Context;J)V"),
                                      activity->clazz, static_cast<jlong>(reinterpret_cast<std::uintptr_t>(this)));
        jni_check(env);
        editor = env->NewGlobalRef(view);
        jni_check(env);
        call_void(env, editor, "setSingleLine", "(Z)V", JNI_TRUE);
        call_void(env, editor, "setTextSize", "(F)V", 1.f);
        call_void(env, editor, "setPadding", "(IIII)V", 0, 0, 0, 0);
        call_void(env, editor, "setBackgroundColor", "(I)V", 0);
        call_void(env, editor, "setAlpha", "(F)V", .01f);
        call_void(env, editor, "setFocusable", "(Z)V", JNI_FALSE);
        call_void(env, editor, "setFocusableInTouchMode", "(Z)V", JNI_FALSE);
        call_void(env, editor, "setCursorVisible", "(Z)V", JNI_FALSE);
        call_void(env, editor, "setImportantForAccessibility", "(I)V", 2);
        call_void(env, editor, "setInputType", "(I)V", 1);
        call_void(env, editor, "setImeOptions", "(I)V", 6);
        jclass params_type = env->FindClass("android/widget/FrameLayout$LayoutParams");
        jni_check(env);
        jobject params = env->NewObject(params_type,
            env->GetMethodID(params_type, "<init>", "(III)V"), 1, 1, 0x33);
        jni_check(env);
        call_void(env, activity->clazz, "addContentView",
            "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V", editor, params);
        call_void(env, editor, "clearFocus", "()V");
        jstring service = env->NewStringUTF("input_method");
        jobject manager = env->CallObjectMethod(activity->clazz,
            method(env, activity->clazz, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;"), service);
        jni_check(env);
        input = env->NewGlobalRef(manager);
        jni_check(env);
        jstring clip_name = env->NewStringUTF("clipboard");
        jobject clip_service = env->CallObjectMethod(activity->clazz,
            method(env, activity->clazz, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;"), clip_name);
        jni_check(env);
        clipboard = env->NewGlobalRef(clip_service);
        jni_check(env);
        loop = ALooper_forThread();
        if (!loop) throw std::runtime_error("Android UI Looper is unavailable for text input");
        ALooper_acquire(loop);
        if (pipe2(fds, O_NONBLOCK | O_CLOEXEC) < 0)
            throw std::runtime_error("Could not create text input dispatch pipe");
        if (ALooper_addFd(loop, fds[0], ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
                          receive, this) != 1) {
            close(fds[0]);
            close(fds[1]);
            fds[0] = fds[1] = -1;
            ALooper_release(loop);
            loop = nullptr;
            throw std::runtime_error("Could not register UI-thread text input dispatch");
        }
    }

    bool ready() const { return editor && input && clipboard && fds[1] >= 0; }

    void watch(ALooper* next) {
        const std::lock_guard<std::mutex> lock(queue_mutex);
        if (next == reader) return;
        if (next) ALooper_acquire(next);
        if (reader) ALooper_release(reader);
        reader = next;
        if (reader && (cached || paste_ready)) ALooper_wake(reader);
    }

    void show(const m3::EditState& edit, bool caret_only) {
        enqueue(Action::Show, &edit, {}, caret_only);
    }

    void write(const m3::EditState& edit, bool caret_only) {
        enqueue(Action::Write, &edit, {}, caret_only);
    }

    void copy(const std::string& value) {
        enqueue(Action::Copy, nullptr, value);
    }

    bool paste() {
        return enqueue(Action::Paste);
    }

    bool take_paste(std::optional<std::string>& value) {
        std::lock_guard<std::mutex> lock(queue_mutex);
        if (!paste_ready) return false;
        value = std::move(paste_value);
        paste_value.reset();
        paste_ready = false;
        return true;
    }

    void hide() {
        enqueue(Action::Hide);
    }

    std::optional<ImeState> take_edit() {
        const std::lock_guard<std::mutex> lock(queue_mutex);
        return std::exchange(cached, {});
    }

    void release(JNIEnv* env) {
        watch(nullptr);
        if (loop) {
            if (fds[0] >= 0) {
                ALooper_removeFd(loop, fds[0]);
                close(fds[0]);
                close(fds[1]);
            }
            fds[0] = fds[1] = -1;
            ALooper_release(loop);
            loop = nullptr;
        }
        editor_on = false;
        if (editor) {
            call_void(env, editor, "disconnect", "()V");
            jobject parent = env->CallObjectMethod(editor, method(env, editor, "getParent", "()Landroid/view/ViewParent;"));
            jni_check(env);
            if (parent) {
                jclass group = env->FindClass("android/view/ViewGroup");
                jni_check(env);
                if (env->IsInstanceOf(parent, group)) {
                    const auto remove = env->GetMethodID(group, "removeView", "(Landroid/view/View;)V");
                    jni_check(env);
                    env->CallVoidMethod(parent, remove, editor);
                    jni_check(env);
                }
            }
            env->DeleteGlobalRef(editor);
        }
        if (input) env->DeleteGlobalRef(input);
        if (clipboard) env->DeleteGlobalRef(clipboard);
        editor = input = clipboard = nullptr;
        editor_key.clear();
        editor_type = editor_action = -1;
        activity = nullptr;
        std::lock_guard<std::mutex> lock(queue_mutex);
        pending.clear();
        cached.reset();
        published = {};
        paste_value.reset();
        paste_ready = false;
    }

private:
    enum class Action { Show, Write, Hide, Copy, Paste };
    struct Task {
        Action action;
        m3::EditState edit;
        std::string text;
        std::uint64_t rev;
        bool caret_only;
    };
    ANativeActivity* activity = nullptr;
    jobject editor = nullptr, input = nullptr, clipboard = nullptr;
    ALooper* loop = nullptr;
    ALooper* reader = nullptr;
    int fds[2] = {-1, -1};
    std::mutex queue_mutex;
    std::deque<Task> pending;
    std::optional<ImeState> cached;
    ImeState published;
    std::uint64_t rev = 0;
    std::uint64_t applied = 0;
    std::optional<std::string> paste_value;
    bool paste_ready = false;
    std::string editor_key;
    int editor_type = -1, editor_action = -1;
    bool editor_single_line = true;
    bool editor_on = false;

    bool enqueue(Action action, const m3::EditState* edit = nullptr, const std::string& text = {},
                 bool caret_only = false) {
        if (!ready()) return false;
        {
            std::lock_guard<std::mutex> lock(queue_mutex);
            if (action == Action::Show || action == Action::Write || action == Action::Hide) {
                ++rev;
                cached.reset();
                published.valid = false;
            }
            Task task{action, {}, text, rev, caret_only};
            if (edit) task.edit = *edit;
            pending.push_back(std::move(task));
        }
        const unsigned char wake = 1;
        ssize_t count;
        do { count = ::write(fds[1], &wake, sizeof(wake)); } while (count < 0 && errno == EINTR);
        if (count < 0 && errno == EAGAIN) return true;
        if (count != sizeof(wake)) throw std::runtime_error("Could not queue text input update");
        return true;
    }

    static void set_editor(JNIEnv* env, jobject editor, const m3::EditState& edit) {
        jstring text = to_java(env, edit.value);
        call_void(env, editor, "setText", "(Ljava/lang/CharSequence;)V", text);
        call_void(env, editor, "setSelection", "(II)V",
                  utf16_at(edit.value, edit.selection_start), utf16_at(edit.value, edit.selection_end));
    }

    static void JNICALL on_edit(JNIEnv* env, jclass, jlong peer, jstring text,
                                jint start, jint end, jint from, jint to, jboolean done, jint deletes) {
        auto* self = reinterpret_cast<ImeApi*>(static_cast<std::uintptr_t>(peer));
        if (!self || !self->editor_on) return;
        try {
            ImeState value;
            value.value = from_jstr(env, text);
            value.sel_start = utf8_at(value.value, start);
            value.sel_end = utf8_at(value.value, end);
            value.comp_start = utf8_at(value.value, from);
            value.comp_end = utf8_at(value.value, to);
            value.valid = true;
            const std::lock_guard<std::mutex> lock(self->queue_mutex);
            if (self->applied != self->rev) return;
            const auto& old = self->published;
            if (!done && !deletes && old.valid && old.sel_start == value.sel_start && old.sel_end == value.sel_end &&
                old.comp_start == value.comp_start && old.comp_end == value.comp_end && old.value == value.value) return;
            self->published = value;
            value.done = done || (self->cached && self->cached->done);
            value.deletes = std::min(32, std::clamp(deletes, 0, 32) + (self->cached ? self->cached->deletes : 0));
            self->cached = std::move(value);
            if (self->reader) ALooper_wake(self->reader);
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "Could not receive text input (%s)", error.what());
        }
    }

    void report(JNIEnv* env, const Task& task) {
        applied = task.rev;
        call_void(env, editor, "queueState", "()V");
    }

    bool same_editor_text(JNIEnv* env, const std::string& value) {
        jobject editable = env->CallObjectMethod(editor,
            method(env, editor, "getText", "()Landroid/text/Editable;"));
        jni_check(env);
        jstring text = static_cast<jstring>(env->CallObjectMethod(editable,
            method(env, editable, "toString", "()Ljava/lang/String;")));
        jni_check(env);
        return from_jstr(env, text) == value;
    }

    void dispatch(JNIEnv* env) {
        std::deque<Task> tasks;
        {
            std::lock_guard<std::mutex> lock(queue_mutex);
            tasks.swap(pending);
        }
        for (const auto& task : tasks) {
            JniScope scope(env);
            switch (task.action) {
            case Action::Show: {
                call_void(env, editor, "setFocusable", "(Z)V", JNI_TRUE);
                call_void(env, editor, "setFocusableInTouchMode", "(Z)V", JNI_TRUE);
                jint input_flags = input_type(task.edit.keyboard_type);
                if (!task.edit.single_line && task.edit.keyboard_type == m3::KeyboardType::Text)
                    input_flags |= 0x20000;
                const int action = ime_action(task.edit.ime_action);
                // A repeated canvas tap can reopen the same focused editor.
                // Reconfiguring its input type would restart an already open
                // keyboard and discard its composing state unnecessarily.
                if (editor_type < 0 || editor_single_line != task.edit.single_line)
                    call_void(env, editor, "setSingleLine", "(Z)V", task.edit.single_line ? JNI_TRUE : JNI_FALSE);
                if (editor_type != input_flags)
                    call_void(env, editor, "setInputType", "(I)V", input_flags);
                if (editor_action != action)
                    call_void(env, editor, "setImeOptions", "(I)V", action);
                const bool new_field = editor_key != task.edit.key;
                const bool same = !new_field && same_editor_text(env, task.edit.value);
                if (new_field || (!same && !task.caret_only))
                    set_editor(env, editor, task.edit);
                else if (same)
                    call_void(env, editor, "setSelection", "(II)V",
                              utf16_at(task.edit.value, task.edit.selection_start),
                              utf16_at(task.edit.value, task.edit.selection_end));
                const bool restart = new_field && editor_on;
                editor_key = task.edit.key;
                editor_type = input_flags;
                editor_action = action;
                editor_single_line = task.edit.single_line;
                call_bool(env, editor, "requestFocus", "()Z");
                // The same Android view can represent a different native field.
                if (restart) call_void(env, input, "restartInput", "(Landroid/view/View;)V", editor);
                call_bool(env, input, "showSoftInput", "(Landroid/view/View;I)Z", editor, 0);
                editor_on = true;
                report(env, task);
                break;
            }
            case Action::Write: {
                const bool same = same_editor_text(env, task.edit.value);
                // A caret move can arrive after the IME has changed the text.
                if (!same && task.caret_only) {
                    report(env, task);
                    break;
                }
                if (!same)
                    call_void(env, editor, "setText", "(Ljava/lang/CharSequence;)V",
                              to_java(env, task.edit.value));
                else if (task.edit.composing_start == task.edit.composing_end) {
                    jobject edit = env->CallObjectMethod(editor,
                        method(env, editor, "getText", "()Landroid/text/Editable;"));
                    jni_check(env);
                    jclass base = env->FindClass("android/view/inputmethod/BaseInputConnection");
                    jni_check(env);
                    auto remove = env->GetStaticMethodID(base, "removeComposingSpans",
                                                        "(Landroid/text/Spannable;)V");
                    jni_check(env);
                    env->CallStaticVoidMethod(base, remove, edit);
                    jni_check(env);
                }
                call_void(env, editor, "setSelection", "(II)V",
                          utf16_at(task.edit.value, task.edit.selection_start),
                          utf16_at(task.edit.value, task.edit.selection_end));
                report(env, task);
                break;
            }
            case Action::Hide: {
                editor_on = false;
                jobject token = env->CallObjectMethod(editor,
                    method(env, editor, "getWindowToken", "()Landroid/os/IBinder;"));
                jni_check(env);
                call_bool(env, input, "hideSoftInputFromWindow", "(Landroid/os/IBinder;I)Z", token, 0);
                call_void(env, editor, "clearFocus", "()V");
                call_void(env, editor, "setFocusable", "(Z)V", JNI_FALSE);
                call_void(env, editor, "setFocusableInTouchMode", "(Z)V", JNI_FALSE);
                applied = task.rev;
                break;
            }
            case Action::Copy: {
                jclass type = env->FindClass("android/content/ClipData");
                jni_check(env);
                jmethodID make = env->GetStaticMethodID(type, "newPlainText",
                    "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
                jni_check(env);
                jstring label = env->NewStringUTF("text");
                jstring value = to_java(env, task.text);
                jobject data = env->CallStaticObjectMethod(type, make, label, value);
                jni_check(env);
                call_void(env, clipboard, "setPrimaryClip", "(Landroid/content/ClipData;)V", data);
                break;
            }
            case Action::Paste: {
                jobject data = env->CallObjectMethod(clipboard,
                    method(env, clipboard, "getPrimaryClip", "()Landroid/content/ClipData;"));
                jni_check(env);
                std::optional<std::string> value;
                if (data) {
                    jint count = call_int(env, data, "getItemCount", "()I");
                    if (count > 0) {
                        jobject item = env->CallObjectMethod(data,
                            method(env, data, "getItemAt", "(I)Landroid/content/ClipData$Item;"), 0);
                        jni_check(env);
                        jobject text = env->CallObjectMethod(item,
                            method(env, item, "coerceToText", "(Landroid/content/Context;)Ljava/lang/CharSequence;"),
                            activity->clazz);
                        jni_check(env);
                        if (text) {
                            jstring string = static_cast<jstring>(env->CallObjectMethod(text,
                                method(env, text, "toString", "()Ljava/lang/String;")));
                            jni_check(env);
                            value = from_jstr(env, string);
                        }
                    }
                }
                std::lock_guard<std::mutex> lock(queue_mutex);
                paste_value = std::move(value);
                paste_ready = true;
                if (reader) ALooper_wake(reader);
                break;
            }
            }
        }
    }

    static int receive(int fd, int events, void* context) {
        auto* self = static_cast<ImeApi*>(context);
        try {
            if (events & (ALOOPER_EVENT_ERROR | ALOOPER_EVENT_HANGUP))
                throw std::runtime_error("Text input UI dispatch pipe closed unexpectedly");
            unsigned char bytes[64];
            for (;;) {
                const auto count = ::read(fd, bytes, sizeof(bytes));
                if (count > 0) continue;
                if (count < 0 && errno == EINTR) continue;
                if (count < 0 && errno == EAGAIN) break;
                throw std::runtime_error("Could not read text input dispatch pipe");
            }
            self->dispatch(self->activity->env);
            return 1;
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "%s", error.what());
            ANativeActivity_finish(self->activity);
            return 0;
        }
    }

    static void call_void(JNIEnv* env, jobject target, const char* name, const char* sig, ...) {
        auto id = method(env, target, name, sig);
        va_list args;
        va_start(args, sig);
        env->CallVoidMethodV(target, id, args);
        va_end(args);
        jni_check(env);
    }

    static jboolean call_bool(JNIEnv* env, jobject target, const char* name, const char* sig, ...) {
        auto id = method(env, target, name, sig);
        va_list args;
        va_start(args, sig);
        const auto result = env->CallBooleanMethodV(target, id, args);
        va_end(args);
        jni_check(env);
        return result;
    }

    static jint call_int(JNIEnv* env, jobject target, const char* name, const char* sig, ...) {
        auto id = method(env, target, name, sig);
        va_list args;
        va_start(args, sig);
        const auto result = env->CallIntMethodV(target, id, args);
        va_end(args);
        jni_check(env);
        return result;
    }

    static jint input_type(m3::KeyboardType type) {
        switch (type) {
        case m3::KeyboardType::Number: return 2;
        case m3::KeyboardType::Decimal: return 2 | 0x2000;
        case m3::KeyboardType::Email: return 1 | 0x20;
        case m3::KeyboardType::Uri: return 1 | 0x10;
        case m3::KeyboardType::Password: return 1 | 0x80;
        case m3::KeyboardType::Text: default: return 1;
        }
    }

    static jint ime_action(m3::ImeAction action) {
        switch (action) {
        case m3::ImeAction::Done: return 6;
        case m3::ImeAction::Go: return 2;
        case m3::ImeAction::Search: return 3;
        case m3::ImeAction::Send: return 4;
        case m3::ImeAction::Next: return 5;
        case m3::ImeAction::Default: default: return 0;
        }
    }

};

class BarState {
public:
    explicit BarState(ANativeActivity* value) : activity(value), loop(ALooper_forThread()) {
        if (!loop) throw std::runtime_error("Android main Looper is unavailable");
        read_rate();
        if (pipe2(fds, O_NONBLOCK | O_CLOEXEC) < 0)
            throw std::runtime_error("Could not create system bar update pipe");
        ALooper_acquire(loop);
        if (ALooper_addFd(loop, fds[0], ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, receive, this) != 1) {
            close(fds[0]);
            close(fds[1]);
            ALooper_release(loop);
            throw std::runtime_error("Could not register main Looper system bar callback");
        }
    }

    ~BarState() {
        ALooper_removeFd(loop, fds[0]);
        close(fds[0]);
        close(fds[1]);
        ALooper_release(loop);
    }

    ANativeActivity* activity;
    ImeApi ime;
    void (*destroy)(ANativeActivity*) = nullptr;
    std::atomic<float> rate{60};
    std::atomic<float> current{60};

    void request(bool dark) {
        const int value = dark ? 1 : 0;
        if (wanted.exchange(value) == value) return;
        wake();
    }

    void refresh() {
        query.store(true);
        wake();
    }

    void motion(bool active) {
        if (moving.exchange(active) != active) wake();
    }

private:
    ALooper* loop;
    int fds[2] = {-1, -1};
    std::atomic<int> wanted{-1};
    std::atomic<bool> query{false};
    std::atomic<bool> moving{false};
    float applied = -1;
    int last_bar = -1;
    int mode_id = 0, old_mode = -1;
    bool styled = false;

    void wake() {
        const unsigned char wake = 1;
        ssize_t count;
        do { count = write(fds[1], &wake, sizeof(wake)); } while (count < 0 && errno == EINTR);
        if (count < 0 && errno == EAGAIN) return;
        if (count != sizeof(wake)) throw std::runtime_error("Could not queue window update");
    }

    void read_rate() {
        JNIEnv* env = activity->env;
        JniScope scope(env);
        const auto get_mgr = method(env, activity->clazz, "getWindowManager", "()Landroid/view/WindowManager;");
        jobject manager = env->CallObjectMethod(activity->clazz, get_mgr);
        jni_check(env);
        const auto get_disp = method(env, manager, "getDefaultDisplay", "()Landroid/view/Display;");
        jobject display = env->CallObjectMethod(manager, get_disp);
        jni_check(env);
        const auto get_rate = method(env, display, "getRefreshRate", "()F");
        float active = env->CallFloatMethod(display, get_rate);
        jni_check(env);
        if (!std::isfinite(active) || active <= 0) active = 60;
        current.store(active);
        struct Rate { float hz; int id; };
        std::vector<Rate> rates{{active, 0}};
        if (activity->sdkVersion >= 23) {
            const auto get_mode = method(env, display, "getMode", "()Landroid/view/Display$Mode;");
            jobject mode = env->CallObjectMethod(display, get_mode);
            jni_check(env);
            const auto get_w = method(env, mode, "getPhysicalWidth", "()I");
            const auto get_h = method(env, mode, "getPhysicalHeight", "()I");
            const auto get_hz = method(env, mode, "getRefreshRate", "()F");
            const auto get_id = method(env, mode, "getModeId", "()I");
            const jint width = env->CallIntMethod(mode, get_w);
            const jint height = env->CallIntMethod(mode, get_h);
            jni_check(env);
            const auto get_all = method(env, display, "getSupportedModes", "()[Landroid/view/Display$Mode;");
            auto modes = static_cast<jobjectArray>(env->CallObjectMethod(display, get_all));
            jni_check(env);
            const jsize count = env->GetArrayLength(modes);
            for (jsize i = 0; i < count; ++i) {
                jobject item = env->GetObjectArrayElement(modes, i);
                const jint w = env->CallIntMethod(item, get_w);
                const jint h = env->CallIntMethod(item, get_h);
                const float hz = env->CallFloatMethod(item, get_hz);
                const jint id = env->CallIntMethod(item, get_id);
                env->DeleteLocalRef(item);
                jni_check(env);
                if (w == width && h == height && std::isfinite(hz) && hz > 0) rates.push_back({hz, id});
            }
        }
        float peak = active;
        for (const auto& item : rates) peak = std::max(peak, item.hz);
        const auto get_res = method(env, activity->clazz, "getContentResolver", "()Landroid/content/ContentResolver;");
        jobject resolver = env->CallObjectMethod(activity->clazz, get_res);
        jni_check(env);
        jclass settings = env->FindClass("android/provider/Settings$System");
        jni_check(env);
        const auto get_peak = env->GetStaticMethodID(settings, "getFloat", "(Landroid/content/ContentResolver;Ljava/lang/String;F)F");
        jni_check(env);
        jstring name = env->NewStringUTF("peak_refresh_rate");
        const float limit = env->CallStaticFloatMethod(settings, get_peak, resolver, name, peak);
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
            __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Refresh preference unavailable; Android will apply its display policy");
        } else if (std::isfinite(limit) && limit > 0) {
            peak = std::min(peak, limit);
        }
        float chosen = 0;
        mode_id = 0;
        for (const auto& item : rates) {
            if (item.hz <= peak + .01f && item.hz >= chosen) {
                chosen = item.hz;
                mode_id = item.id;
            }
        }
        if (chosen <= 0) chosen = peak;
        rate.store(chosen);
    }

    void apply() {
        if (query.exchange(false)) read_rate();
        JNIEnv* env = activity->env;
        JniScope scope(env);
        const auto get_win = method(env, activity->clazz, "getWindow", "()Landroid/view/Window;");
        jobject window = env->CallObjectMethod(activity->clazz, get_win);
        jni_check(env);
        if (!styled) {
            const auto status = method(env, window, "setStatusBarColor", "(I)V");
            env->CallVoidMethod(window, status, 0);
            jni_check(env);
            if (activity->sdkVersion >= 29) {
                const auto contrast = method(env, window, "setStatusBarContrastEnforced", "(Z)V");
                env->CallVoidMethod(window, contrast, JNI_FALSE);
                jni_check(env);
            }
            styled = true;
        }
        const float hz = moving.load() ? rate.load() : 0;
        const int mode = hz > 0 ? mode_id : 0;
        if (applied != hz || old_mode != mode) {
            const auto get_attr = method(env, window, "getAttributes", "()Landroid/view/WindowManager$LayoutParams;");
            jobject attrs = env->CallObjectMethod(window, get_attr);
            jni_check(env);
            jclass type = env->GetObjectClass(attrs);
            const auto rate_id = env->GetFieldID(type, "preferredRefreshRate", "F");
            jni_check(env);
            env->SetFloatField(attrs, rate_id, hz);
            if (activity->sdkVersion >= 23) {
                const auto id = env->GetFieldID(type, "preferredDisplayModeId", "I");
                jni_check(env);
                env->SetIntField(attrs, id, mode);
            }
            const auto set_attr = method(env, window, "setAttributes", "(Landroid/view/WindowManager$LayoutParams;)V");
            env->CallVoidMethod(window, set_attr, attrs);
            jni_check(env);
            const int sdk = activity->sdkVersion;
            if (sdk >= 35 || (sdk >= 30 && hz > 0)) {
                const auto get_view = method(env, window, "getDecorView", "()Landroid/view/View;");
                jobject decor = env->CallObjectMethod(window, get_view);
                jni_check(env);
                if (hz > 0) {
                    // The GL engine resamples touch against its own vsync.
                    const auto unbuffer = method(env, decor, "requestUnbufferedDispatch", "(I)V");
                    env->CallVoidMethod(decor, unbuffer, AINPUT_SOURCE_CLASS_POINTER);
                    jni_check(env);
                }
                if (sdk >= 35) {
                    const auto set_fps = method(env, decor, "setRequestedFrameRate", "(F)V");
                    env->CallVoidMethod(decor, set_fps, hz > 0 ? hz : -1.f);
                    jni_check(env);
                    const auto dirty = method(env, decor, "invalidate", "()V");
                    env->CallVoidMethod(decor, dirty);
                    jni_check(env);
                }
            }
            applied = hz;
            old_mode = mode;
        }
        const int theme = wanted.load();
        if (theme < 0 || theme == last_bar) return;
        const bool dark = theme != 0;
        if (activity->sdkVersion >= 30) {
            const auto get_ctrl = method(env, window, "getInsetsController", "()Landroid/view/WindowInsetsController;");
            jobject control = env->CallObjectMethod(window, get_ctrl);
            jni_check(env);
            if (control) {
                const auto set_bars = method(env, control, "setSystemBarsAppearance", "(II)V");
                const jint mask = 8 | 16;
                env->CallVoidMethod(control, set_bars, dark ? 0 : mask, mask);
                jni_check(env);
                last_bar = theme;
                return;
            }
        }
        if (activity->sdkVersion >= 23) {
            const auto get_view = method(env, window, "getDecorView", "()Landroid/view/View;");
            jobject decor = env->CallObjectMethod(window, get_view);
            jni_check(env);
            const auto get_ui = method(env, decor, "getSystemUiVisibility", "()I");
            const jint flags = env->CallIntMethod(decor, get_ui);
            jni_check(env);
            const jint mask = 8192 | (activity->sdkVersion >= 26 ? 16 : 0);
            const auto set_ui = method(env, decor, "setSystemUiVisibility", "(I)V");
            env->CallVoidMethod(decor, set_ui, (flags & ~mask) | (dark ? 0 : mask));
            jni_check(env);
        }
        last_bar = theme;
    }

    static int receive(int fd, int events, void* context) {
        auto* state = static_cast<BarState*>(context);
        try {
            if (events & (ALOOPER_EVENT_ERROR | ALOOPER_EVENT_HANGUP))
                throw std::runtime_error("System bar update pipe closed unexpectedly");
            unsigned char bytes[64];
            for (;;) {
                const auto count = read(fd, bytes, sizeof(bytes));
                if (count > 0) continue;
                if (count < 0 && errno == EINTR) continue;
                if (count < 0 && errno == EAGAIN) break;
                throw std::runtime_error("Could not read system bar update pipe");
            }
            state->apply();
            return 1;
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "%s", error.what());
            ANativeActivity_finish(state->activity);
            return 0;
        }
    }
};

std::mutex bars_lock;
std::unordered_map<ANativeActivity*, std::unique_ptr<BarState>> bars;

BarState* bar_state(ANativeActivity* activity) {
    std::lock_guard<std::mutex> lock(bars_lock);
    return bars.at(activity).get();
}

void destroy(ANativeActivity* activity) {
    BarState* state = bar_state(activity);
    // The original callback joins the native worker before releasing its bridge.
    state->destroy(activity);
    try { state->ime.release(activity->env); }
    catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "Text input cleanup failed: %s", error.what());
    }
    std::lock_guard<std::mutex> lock(bars_lock);
    bars.erase(activity);
}

// Older app glue declares contentRect but never installs this callback.
void content_rect(ANativeActivity* activity, const ARect* rect) {
    auto* app = static_cast<android_app*>(activity->instance);
    pthread_mutex_lock(&app->mutex);
    app->contentRect = *rect;
    app->pendingContentRect = *rect;
    pthread_mutex_unlock(&app->mutex);
    const int8_t cmd = APP_CMD_CONTENT_RECT_CHANGED;
    ssize_t count;
    do { count = write(app->msgwrite, &cmd, sizeof(cmd)); } while (count < 0 && errno == EINTR);
    if (count != sizeof(cmd)) {
        __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "Could not deliver native content rectangle");
        ANativeActivity_finish(activity);
    }
}

class Host {
public:
    explicit Host(android_app* value)
        : app(value), bar(bar_state(value->activity)), cut(value->activity, value->looper),
          pick(value->activity, value->looper), av(value->activity, value->looper) {
        init_clock();
        bar->ime.watch(ALooper_forThread());
    }
    ~Host() {
        bar->ime.watch(nullptr);
        close_gl();
        if (window_lib) dlclose(window_lib);
        if (clock_lib) dlclose(clock_lib);
    }

    android_app* app;
    BarState* bar;
    bool resumed = false;
    bool focused = false;
    bool redraw = true;
    bool failed = false;
    int touch_id = -1;
    demo::PicPin pic_pin;
    struct Pinch {
        m3::Vec2 center;
        float radius = 0;
    } last_pin;
    bool pinching = false;
    bool keyboard_shown = false;
    std::string ime_key;
    ImeState last_ime;
    std::optional<m3::EditState> paste_at;
    bool pasting = false;
    bool dismissing_keyboard = false;
    std::uint64_t ime_req = 0;
    std::uint32_t accent = 0;
    int key_dev = -1;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    m3::GlCanvas canvas;
    demo::CutWork cut;
    demo::PickWork pick;
    demo::AvWork av;
    std::unique_ptr<demo::Gallery> gallery;
    using Post64 = void (*)(AChoreographer*, void (*)(int64_t, void*), void*);
    using PostOld = void (*)(AChoreographer*, void (*)(long, void*), void*);
    using Timeline = AChoreographerFrameCallbackData;
    using PostSync = void (*)(AChoreographer*, void (*)(const Timeline*, void*), void*);
    using GetFrame = int64_t (*)(const Timeline*);
    using SetRate = int32_t (*)(ANativeWindow*, float, int8_t);
    using SetMode = int32_t (*)(ANativeWindow*, float, int8_t, int8_t);
    void* clock_lib = nullptr;
    void* window_lib = nullptr;
    AChoreographer* choreo = nullptr;
    Post64 post64 = nullptr;
    PostOld post_old = nullptr;
    PostSync post_sync = nullptr;
    GetFrame get_frame = nullptr;
    SetRate set_rate = nullptr;
    SetMode set_mode = nullptr;
    bool pending = false;
    float voted = 0;
    double next_due = 0;
    double last_anim = 0;
    double wake_at = -1;


    void init_clock() {
        if (app->activity->sdkVersion >= 24) {
            clock_lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
            if (clock_lib) {
                using GetClock = AChoreographer* (*)();
                const auto get = reinterpret_cast<GetClock>(dlsym(clock_lib, "AChoreographer_getInstance"));
                post64 = reinterpret_cast<Post64>(dlsym(clock_lib, "AChoreographer_postFrameCallback64"));
                post_old = reinterpret_cast<PostOld>(dlsym(clock_lib, "AChoreographer_postFrameCallback"));
                post_sync = reinterpret_cast<PostSync>(dlsym(clock_lib, "AChoreographer_postVsyncCallback"));
                get_frame = reinterpret_cast<GetFrame>(dlsym(clock_lib, "AChoreographerFrameCallbackData_getFrameTimeNanos"));
                if (!get_frame) post_sync = nullptr;
                if (get && (post_sync || post64 || post_old)) choreo = get();
            }
        }
        if (app->activity->sdkVersion >= 30) {
            window_lib = dlopen("libnativewindow.so", RTLD_NOW | RTLD_LOCAL);
            if (window_lib) {
                set_mode = reinterpret_cast<SetMode>(dlsym(window_lib, "ANativeWindow_setFrameRateWithChangeStrategy"));
                set_rate = reinterpret_cast<SetRate>(dlsym(window_lib, "ANativeWindow_setFrameRate"));
            }
        }
    }

    void vote(float hz) {
        if (!app->window || hz == voted || (!set_mode && !set_rate)) return;
        // A surface preference only: default compatibility, seamless changes.
        const int result = set_mode ? set_mode(app->window, hz, 0, 0) : set_rate(app->window, hz, 0);
        if (result != 0) {
            __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Surface frame-rate vote %.2f rejected: %d", hz, result);
        }
        voted = hz;
    }

    void schedule() {
        if (!visible() || !redraw || pending) return;
        vote(bar->rate.load());
        if (choreo) {
            pending = true;
            if (post_sync) post_sync(choreo, on_sync, this);
            else if (post64) post64(choreo, on_frame, this);
            else post_old(choreo, on_old, this);
        } else if (next_due == 0) {
            next_due = seconds();
        }
    }

    int timeout() const {
        if (!visible()) return -1;
        double due = redraw ? (choreo ? -1 : next_due) : wake_at;
        if (due < 0) return -1;
        return static_cast<int>(std::clamp(std::ceil((due - seconds()) * 1000), 0., 2147483647.));
    }

    void fallback() {
        if (!visible()) return;
        sync_editor();
        sync_paste();
        if (cut.drain()) redraw = true;
        if (pick.drain()) redraw = true;
        if (av.drain()) redraw = true;
        const double stamp = seconds();
        if (wake_at >= 0 && stamp >= wake_at) {
            wake_at = -1; redraw = true;
            schedule();
        }
        if (choreo || !redraw || stamp < next_due) return;
        draw(stamp);
        const double period = 1.0 / bar->current.load();
        next_due += period;
        if (next_due <= seconds()) next_due = seconds() + period;
        if (!redraw) next_due = 0;
    }

    static void on_sync(const Timeline* data, void* context) {
        auto* host = static_cast<Host*>(context);
        host->frame(host->get_frame(data));
    }

    static void on_frame(int64_t stamp, void* context) {
        static_cast<Host*>(context)->frame(stamp);
    }

    static void on_old(long stamp, void* context) {
        // The legacy API truncates timestamps on 32-bit Android.
        if (sizeof(long) < sizeof(int64_t)) stamp = 0;
        static_cast<Host*>(context)->frame(stamp);
    }

    void frame(int64_t stamp) {
        pending = false;
        if (app->destroyRequested) return;
        try {
            draw(stamp > 0 ? stamp / 1e9 : seconds());
            schedule();
        } catch (const std::exception& error) { fail(error.what()); }
    }

    bool visible() const {
        return resumed && focused && !failed && surface != EGL_NO_SURFACE;
    }

    void fail(const std::string& error) {
        __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "%s", error.c_str());
        failed = true;
        ANativeActivity_finish(app->activity);
    }

    void cancel() {
        if (gallery && touch_id >= 0) gallery->pointer(3, 0, 0);
        if (gallery && pic_pin.active()) gallery->end_xform(true);
        else if (gallery && pinching) gallery->zoomEnd(true);
        touch_id = -1;
        accent = 0;
        pinching = false;
        pic_pin = {};
        last_pin = {};
    }

    void sync_keyboard() {
        if (!gallery || !bar->ime.ready()) return;
        auto edit = gallery->textInput();
        if (edit && !edit->read_only && edit->show_ime) {
            if (!keyboard_shown || ime_key != edit->key || ime_req != edit->focus_request) {
                const bool reopen = keyboard_shown && ime_key == edit->key &&
                    last_ime.valid && edit->value == last_ime.value;
                bar->ime.show(*edit, reopen);
                keyboard_shown = true;
                ime_req = edit->focus_request;
                ime_key = edit->key;
                last_ime = ime_value(*edit);
            } else if (last_ime.valid && !same_ime(*edit, last_ime)) {
                bar->ime.write(*edit, edit->value == last_ime.value);
                last_ime = ime_value(*edit);
            }
        } else if (keyboard_shown) {
            bar->ime.hide();
            keyboard_shown = false;
            ime_req = 0;
            ime_key.clear();
            last_ime = {};
        }
    }

    void sync_editor(bool at_up = false) {
        if (!gallery || !keyboard_shown || (!at_up && touch_id >= 0)) return;
        auto current = bar->ime.take_edit();
        if (!current || (!current->done && !current->deletes && same_ime(*current, last_ime))) return;
        auto edit = gallery->textInput();
        if (!edit || edit->read_only || !edit->show_ime || edit->key != ime_key ||
            edit->focus_request != ime_req) return;
        // A local replacement such as Send takes precedence over a pending snapshot.
        if (last_ime.valid && edit->value != last_ime.value) return;
        if (!same_ime(*edit, *current)) {
            edit->value = current->value;
            edit->selection_start = current->sel_start;
            edit->selection_end = current->sel_end;
            edit->composing_start = current->comp_start;
            edit->composing_end = current->comp_end;
            accent = 0;
            if (gallery->setTextInput(std::move(*edit))) redraw = true;
        }
        const bool done = current->done;
        const int deletes = current->deletes;
        last_ime = std::move(*current);
        // Android may batch an empty Backspace with subsequent typing.
        if (deletes && gallery->empty_deletes(deletes)) redraw = true;
        if (done && gallery->textAction()) redraw = true;
    }

    void text_cmd() {
        if (!gallery) return;
        auto command = gallery->take_text_cmd();
        if (!command) return;
        if (command->kind == m3::TextCmdKind::Paste) {
            if (!pasting) {
                auto edit = gallery->textInput();
                if (edit && !edit->read_only && bar->ime.paste()) {
                    paste_at = std::move(edit);
                    pasting = true;
                }
            }
        } else {
            bar->ime.copy(command->value);
        }
        redraw = true;
    }

    void sync_paste() {
        if (!gallery) return;
        std::optional<std::string> value;
        if (!bar->ime.take_paste(value)) return;
        pasting = false;
        auto at = std::move(paste_at);
        paste_at.reset();
        auto edit = gallery->textInput();
        if (value && edit && at && touch_id < 0 && edit->key == at->key && same_ime(*edit, ime_value(*at))) {
            gallery->commitText(*value);
            sync_keyboard();
            redraw = true;
        }
    }

    static ImeState ime_value(const m3::EditState& edit) {
        ImeState value;
        value.value = edit.value;
        value.sel_start = edit.selection_start;
        value.sel_end = edit.selection_end;
        value.comp_start = edit.composing_start;
        value.comp_end = edit.composing_end;
        value.valid = true;
        return value;
    }

    static bool same_ime(const m3::EditState& edit, const ImeState& value) {
        return value.valid && edit.value == value.value && edit.selection_start == value.sel_start &&
            edit.selection_end == value.sel_end && edit.composing_start == value.comp_start &&
            edit.composing_end == value.comp_end;
    }

    static bool same_ime(const ImeState& left, const ImeState& right) {
        return left.valid && right.valid && left.value == right.value &&
            left.sel_start == right.sel_start && left.sel_end == right.sel_end &&
            left.comp_start == right.comp_start && left.comp_end == right.comp_end;
    }

    bool text_key(AInputEvent* event) {
        const int32_t key = AKeyEvent_getKeyCode(event);
        const int32_t action = AKeyEvent_getAction(event);
        if (key == AKEYCODE_BACK && dismissing_keyboard) {
            if (action == AKEY_EVENT_ACTION_UP) dismissing_keyboard = false;
            return true;
        }
        const auto edit = gallery->textInput();
        if (!edit) { accent = 0; return false; }
        if (key == AKEYCODE_BACK && (!edit->show_ime || edit->read_only)) return false;
        const int32_t flags = AKeyEvent_getFlags(event);
        if ((flags & AKEY_EVENT_FLAG_SOFT_KEYBOARD) != 0) return false;
        if (action != AKEY_EVENT_ACTION_DOWN) return true;
        const int32_t meta = AKeyEvent_getMetaState(event);
        const bool shift = (meta & (AMETA_SHIFT_ON | AMETA_SHIFT_LEFT_ON | AMETA_SHIFT_RIGHT_ON)) != 0;
        if (key == AKEYCODE_BACK || key == AKEYCODE_ESCAPE) {
            accent = 0;
            dismissing_keyboard = key == AKEYCODE_BACK;
            gallery->clearTextFocus();
        } else if (key == AKEYCODE_TAB) {
            accent = 0;
            if (edit->single_line) gallery->focusNext(shift);
            else gallery->commitText("\t");
        } else if (const auto command = key_edit(key, meta)) {
            const bool erase_accent = *command == m3::TextKey::Backspace && accent != 0;
            accent = 0;
            if (!erase_accent) gallery->textKey(*command, shift);
        } else {
            const auto device = AInputEvent_getDeviceId(event);
            if (device != key_dev) { key_dev = device; accent = 0; }
            const auto text = key_text(app->activity->vm, device, key, meta, accent);
            if (!text) return false;
            if (!text->empty()) gallery->commitText(*text);
        }
        text_cmd();
        sync_keyboard();
        redraw = true;
        return true;
    }

    void pause() {
        cancel();
        paste_at.reset();
        sync_editor();
        if (keyboard_shown) {
            bar->ime.hide();
            keyboard_shown = false;
            ime_req = 0;
            ime_key.clear();
            last_ime = {};
        }
        if (gallery) gallery->pause();
        redraw = true;
        next_due = 0;
        wake_at = -1;
        bar->motion(false);
        vote(0);
    }

    std::vector<std::uint8_t> read_bin(const char* name, bool optional = false) const {
        std::unique_ptr<AAsset, decltype(&AAsset_close)> asset(
            AAssetManager_open(app->activity->assetManager, name, AASSET_MODE_BUFFER), AAsset_close);
        if (!asset) {
            if (optional) return {};
            throw std::runtime_error(std::string("Missing APK asset: ") + name);
        }
        const auto length = AAsset_getLength(asset.get());
        if (length <= 0 || length > 64 * 1024 * 1024)
            throw std::runtime_error(std::string("Invalid APK asset length: ") + name);
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
        for (std::size_t pos = 0; pos < bytes.size();) {
            const auto count = AAsset_read(asset.get(), bytes.data() + pos, bytes.size() - pos);
            if (count <= 0) throw std::runtime_error(std::string("Failed to read APK asset: ") + name);
            pos += static_cast<std::size_t>(count);
        }
        return bytes;
    }

    float sys_font() const {
        const demo::JniEnv jni(app->activity->vm);
        const auto res = jni.env->CallObjectMethod(app->activity->clazz,
            jni.method(jni.type("android/content/Context"), "getResources", "()Landroid/content/res/Resources;"));
        jni.check("getResources");
        const auto config = jni.env->CallObjectMethod(res, jni.method(jni.type("android/content/res/Resources"),
            "getConfiguration", "()Landroid/content/res/Configuration;"));
        jni.check("getConfiguration");
        const auto field = jni.env->GetFieldID(jni.type("android/content/res/Configuration"), "fontScale", "F");
        jni.check("fontScale");
        const float scale = jni.env->GetFloatField(config, field);
        jni.check("fontScale");
        return std::isfinite(scale) && scale > 0 ? scale : 1;
    }

    void resize() {
        if (!gallery || surface == EGL_NO_SURFACE) return;
        EGLint width = 0, height = 0;
        if (!eglQuerySurface(display, surface, EGL_WIDTH, &width) ||
            !eglQuerySurface(display, surface, EGL_HEIGHT, &height)) {
            throw std::runtime_error("eglQuerySurface failed");
        }
        int dpi = AConfiguration_getDensity(app->config);
        if (dpi <= 0 || dpi >= 0xfffe) dpi = 160;
        pthread_mutex_lock(&app->mutex);
        const ARect safe = app->contentRect;
        pthread_mutex_unlock(&app->mutex);
        m3::Insets insets;
        if (safe.right > safe.left && safe.bottom > safe.top) {
            insets.left = static_cast<float>(std::clamp(safe.left, 0, width));
            insets.top = static_cast<float>(std::clamp(safe.top, 0, height));
            insets.right = static_cast<float>(std::clamp(width - safe.right, 0, width));
            insets.bottom = static_cast<float>(std::clamp(height - safe.bottom, 0, height));
        }
        gallery->resize(width, height, static_cast<float>(dpi) / 160.f, insets, sys_font());
        redraw = true;
    }

    void open_gl() {
        if (!app->window || failed) return;
        close_gl();
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr))
            throw std::runtime_error("EGL display initialization failed");
        if (!eglBindAPI(EGL_OPENGL_ES_API))
            throw std::runtime_error("EGL could not bind OpenGL ES");
        const EGLint attrs[] = {
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE
        };
        EGLConfig config;
        EGLint count = 0, format = 0;
        if (!eglChooseConfig(display, attrs, &config, 1, &count) || count != 1)
            throw std::runtime_error("No EGL configuration supports OpenGL ES 3");
        if (!eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &format))
            throw std::runtime_error("EGL configuration has no native pixel format");
        if (ANativeWindow_setBuffersGeometry(app->window, 0, 0, format) != 0)
            throw std::runtime_error("Native window rejected the EGL pixel format");
        surface = eglCreateWindowSurface(display, config, app->window, nullptr);
        const EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx_attrs);
        if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT ||
            !eglMakeCurrent(display, surface, surface, context))
            throw std::runtime_error("EGL surface/context creation failed");
        if (!eglSwapInterval(display, 1))
            throw std::runtime_error("EGL could not enable vertical synchronization");
        const auto regular = read_bin("sans.ttf"), bold = read_bin("sans_bold.ttf");
        const auto icons = read_bin("icons.ttf"), symbols = read_bin("symbols.ttf");
        std::string error;
        if (!canvas.init(regular.data(), regular.size(), bold.data(), bold.size(),
                         icons.data(), icons.size(), symbols.data(), symbols.size(), error))
            throw std::runtime_error("GL renderer initialization failed: " + error);
        const auto set_face = [&](const char* name, m3::FontFamily family, m3::FontWeight weight,
                                  bool optional = false) {
            const auto bytes = read_bin(name, optional);
            if (!bytes.empty() && !canvas.setFont(family, weight, bytes.data(), bytes.size(), error))
                throw std::runtime_error(std::string("Font initialization failed: ") + name + ": " + error);
        };
        set_face("sans_500.ttf", m3::FontFamily::Default, m3::FontWeight::Medium);
        set_face("sans_med.ttf", m3::FontFamily::Default, m3::FontWeight::Medium, true);
        set_face("body.ttf", m3::FontFamily::Body, m3::FontWeight::Normal, true);
        set_face("body_bold.ttf", m3::FontFamily::Body, m3::FontWeight::Bold, true);
        set_face("brand.ttf", m3::FontFamily::Brand, m3::FontWeight::Bold, true);
        set_face("text_italic.ttf", m3::FontFamily::Body, m3::FontWeight::Italic);
        set_face("text_bold_it.ttf", m3::FontFamily::Body, m3::FontWeight::BoldIt);
        set_face("text_mono.ttf", m3::FontFamily::Mono, m3::FontWeight::Normal);
        set_face("story_roboto.ttf", m3::FontFamily::Roboto, m3::FontWeight::Medium);
        set_face("story_serif.ttf", m3::FontFamily::Serif, m3::FontWeight::Bold);
        set_face("story_cond.ttf", m3::FontFamily::Cond, m3::FontWeight::Bold);
        set_face("story_merri.ttf", m3::FontFamily::Merri, m3::FontWeight::Bold);
        demo::bind_emo(canvas, app->activity->vm, app->activity->sdkVersion,
                       [this](const char* name) { return read_bin(name); });
        char lang[2]{}, land[2]{};
        AConfiguration_getLanguage(app->config, lang);
        AConfiguration_getCountry(app->config, land);
        auto locale = lang[0] && lang[1] ? std::string(lang, 2) : std::string{};
        if (!locale.empty() && land[0] && land[1]) locale += "-" + std::string(land, 2);
        canvas.set_font_find(demo::font_find(app->activity->sdkVersion, locale), locale);
        canvas.setPreserveState(false);
        if (!gallery) {
            demo::MediaOps media;
            media.subjects = [this](const m3::ImageBitmap& photo, m3::CutDone done) {
                return cut.submit(photo, std::move(done));
            };
            media.pick = [this](demo::PickKind kind, demo::PickDone done) {
                return pick.submit(kind, std::move(done));
            };
            av.bind(media);
            gallery = std::make_unique<demo::Gallery>(canvas, [this](const char* path) {
                return read_bin(path);
            }, std::move(media));
        }
        av.restore();
        resize();
    }

    void close_gl() {
        cancel();
        if (display != EGL_NO_DISPLAY) {
            const bool current = context != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE &&
                eglMakeCurrent(display, surface, surface, context);
            av.clear_gl(current);
            if (current) canvas.release();
            else canvas.abandon();
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
            if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
            eglTerminate(display);
        }
        display = EGL_NO_DISPLAY;
        surface = EGL_NO_SURFACE;
        context = EGL_NO_CONTEXT;
        voted = 0;
    }

    void draw(double stamp) {
        if (!visible() || !redraw || !gallery) return;
        sync_paste();
        sync_editor();
        // Drain ready input before sampling the frame, even when the Looper
        // delivered its display callback ahead of the input file descriptor.
        if (app->inputQueue) app->inputPollSource.process(app, &app->inputPollSource);
        if (!visible() || !redraw || !gallery) return;
        last_anim = std::max(last_anim, stamp);
        // Keep input sampling on display cadence before touch slop is crossed.
        redraw = gallery->frame(last_anim) || touch_id >= 0;
        if (touch_id < 0) sync_keyboard();
        wake_at = gallery->nextWake();
        // Register before swap can block across the next app-vsync.
        schedule();
        bar->request(gallery->lightIcons());
        // Let SurfaceFlinger latch each buffer when ready. Choreographer's
        // preferred presentation slot can change even at a steady refresh rate.
        if (!eglSwapBuffers(display, surface)) {
            const EGLint error = eglGetError();
            if (error == EGL_CONTEXT_LOST || error == EGL_BAD_SURFACE) {
                __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Recreating lost EGL surface/context (0x%x)", error);
                open_gl();
            } else {
                throw std::runtime_error("eglSwapBuffers failed: " + std::to_string(error));
            }
        }
    }

    void command(int32_t cmd) {
        switch (cmd) {
        case APP_CMD_INIT_WINDOW: open_gl(); break;
        case APP_CMD_TERM_WINDOW: pause(); close_gl(); break;
        case APP_CMD_RESUME:
            resumed = true; redraw = true; bar->motion(focused); bar->refresh(); break;
        case APP_CMD_PAUSE: resumed = false; pause(); break;
        case APP_CMD_GAINED_FOCUS:
            focused = true; redraw = true; bar->motion(resumed); break;
        case APP_CMD_LOST_FOCUS: focused = false; pause(); break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_CONTENT_RECT_CHANGED:
        case APP_CMD_CONFIG_CHANGED: resize(); bar->refresh(); break;
        case APP_CMD_WINDOW_REDRAW_NEEDED: redraw = true; break;
        default: break;
        }
    }

    int32_t input(AInputEvent* event) {
        if (!gallery || failed) return 0;
        if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY) {
            sync_editor();
            if (text_key(event)) return 1;
            if (AKeyEvent_getKeyCode(event) != AKEYCODE_BACK) return 0;
            if (AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_UP) {
                cancel();
                if (!gallery->back()) ANativeActivity_finish(app->activity);
                redraw = true;
            }
            return 1;
        }
        if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return 0;
        const double stamp = AMotionEvent_getEventTime(event) / 1e9;
        const int32_t action = AMotionEvent_getAction(event);
        const int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
        const auto index = static_cast<std::size_t>((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
        const std::size_t count = AMotionEvent_getPointerCount(event);
        if (masked == AMOTION_EVENT_ACTION_DOWN && pic_pin.active()) cancel();
        const auto contact = [event](std::size_t i) -> demo::PicPt {
            return {AMotionEvent_getPointerId(event, i), {AMotionEvent_getX(event, i), AMotionEvent_getY(event, i)}};
        };
        const auto pinch_at = [&](std::size_t skip) {
            Pinch value;
            const auto contacts = count - (skip < count);
            for (std::size_t i = 0; i < count; ++i) {
                if (i == skip) continue;
                value.center.x += AMotionEvent_getX(event, i);
                value.center.y += AMotionEvent_getY(event, i);
            }
            value.center.x /= contacts;
            value.center.y /= contacts;
            for (std::size_t i = 0; i < count; ++i) {
                if (i == skip) continue;
                value.radius += std::hypot(AMotionEvent_getX(event, i) - value.center.x,
                                           AMotionEvent_getY(event, i) - value.center.y);
            }
            value.radius /= contacts;
            return value;
        };
        const auto zoom_move = [&](const Pinch& sample) {
            const float factor = last_pin.radius > .01f && sample.radius > .01f
                ? sample.radius / last_pin.radius : 1.f;
            const m3::Vec2 delta{sample.center.x - last_pin.center.x, sample.center.y - last_pin.center.y};
            if (factor != 1 || delta.x != 0 || delta.y != 0)
                gallery->zoom(factor, sample.center.x, sample.center.y, delta);
            last_pin = sample;
        };
        const bool added = masked == AMOTION_EVENT_ACTION_POINTER_DOWN && count >= 2;
        if (added && count == 2 && index < count && !pinching) {
            const auto first = contact(1 - index);
            if (touch_id >= 0 && first.id == touch_id && pic_pin.begin(first, contact(index))) {
                if (gallery->start_xform(pic_pin.center())) {
                    pinching = true;
                    touch_id = -1;
                    accent = 0;
                } else pic_pin = {};
            }
        }
        if (pic_pin.active()) {
            if (masked == AMOTION_EVENT_ACTION_MOVE) {
                if (const auto sample = pic_pin.move(count, contact)) gallery->xform(*sample);
            } else if (added || (masked == AMOTION_EVENT_ACTION_POINTER_UP && index < count)) {
                const auto skip = added ? count : index;
                if (const auto sample = pic_pin.rebase(count, skip, contact)) gallery->xform(*sample);
            } else if (masked == AMOTION_EVENT_ACTION_UP) {
                gallery->end_xform(false);
                pic_pin = {};
                pinching = false;
            } else if (masked == AMOTION_EVENT_ACTION_CANCEL) cancel();
        } else if (added) {
            if (!pinching) cancel();
            pinching = true;
            last_pin = pinch_at(count);
        } else if (pinching && masked != AMOTION_EVENT_ACTION_DOWN) {
            if (masked == AMOTION_EVENT_ACTION_MOVE && count >= 2) {
                zoom_move(pinch_at(count));
            } else if (masked == AMOTION_EVENT_ACTION_POINTER_UP && index < count && count > 1) {
                if (count == 2) gallery->zoomEnd(false);
                last_pin = pinch_at(index);
            } else if (masked == AMOTION_EVENT_ACTION_CANCEL || masked == AMOTION_EVENT_ACTION_UP) {
                gallery->zoomEnd(masked == AMOTION_EVENT_ACTION_CANCEL);
                pinching = false;
                last_pin = {};
            }
        } else if (masked == AMOTION_EVENT_ACTION_DOWN && count > 0) {
            cancel();
            sync_editor();
            touch_id = AMotionEvent_getPointerId(event, 0);
            gallery->pointer(0, AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0), stamp);
        } else if (masked == AMOTION_EVENT_ACTION_MOVE && touch_id >= 0) {
            for (std::size_t i = 0; i < count; ++i) {
                if (AMotionEvent_getPointerId(event, i) == touch_id) {
                    const std::size_t history = AMotionEvent_getHistorySize(event);
                    for (std::size_t sample = 0; sample < history; ++sample) {
                        gallery->pointer(1, AMotionEvent_getHistoricalX(event, i, sample),
                            AMotionEvent_getHistoricalY(event, i, sample),
                            AMotionEvent_getHistoricalEventTime(event, sample) / 1e9);
                    }
                    gallery->pointer(1, AMotionEvent_getX(event, i), AMotionEvent_getY(event, i), stamp);
                    break;
                }
            }
        } else if ((masked == AMOTION_EVENT_ACTION_UP || masked == AMOTION_EVENT_ACTION_POINTER_UP) &&
                   index < count && AMotionEvent_getPointerId(event, index) == touch_id) {
            sync_editor(true);
            gallery->pointer(2, AMotionEvent_getX(event, index), AMotionEvent_getY(event, index), stamp);
            touch_id = -1;
        } else if (masked == AMOTION_EVENT_ACTION_CANCEL) {
            cancel();
        }
        text_cmd();
        if (masked == AMOTION_EVENT_ACTION_UP || masked == AMOTION_EVENT_ACTION_POINTER_UP)
            sync_keyboard();
        redraw = true;
        return 1;
    }
};

void command(android_app* app, int32_t cmd) {
    auto* host = static_cast<Host*>(app->userData);
    try { host->command(cmd); }
    catch (const std::exception& error) { host->fail(error.what()); }
}

int32_t input(android_app* app, AInputEvent* event) {
    auto* host = static_cast<Host*>(app->userData);
    try { return host->input(event); }
    catch (const std::exception& error) { host->fail(error.what()); return 1; }
}

} // namespace

void android_main(android_app* app) {
    Host host(app);
    app->userData = &host;
    app->onAppCmd = command;
    app->onInputEvent = input;
    while (!app->destroyRequested) {
        try { host.schedule(); }
        catch (const std::exception& error) { host.fail(error.what()); }
        int events = 0;
        android_poll_source* source = nullptr;
        const int ident = ALooper_pollOnce(host.timeout(), nullptr, &events, reinterpret_cast<void**>(&source));
        if (ident == ALOOPER_POLL_ERROR) {
            host.fail("Android event polling failed");
            break;
        }
        if (ident >= 0 && source) source->process(app, source);
        if (!app->destroyRequested) {
            try { host.fallback(); }
            catch (const std::exception& error) { host.fail(error.what()); }
        }
    }
}

extern "C" void m3_glue_create(ANativeActivity*, void*, std::size_t);

extern "C" JNIEXPORT void ANativeActivity_onCreate(ANativeActivity* activity, void* saved, std::size_t size) {
    try {
        auto state = std::make_unique<BarState>(activity);
        std::lock_guard<std::mutex> lock(bars_lock);
        bars.emplace(activity, std::move(state));
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_ERROR, "m3cpp", "%s", error.what());
        ANativeActivity_finish(activity);
        return;
    }
    auto& ime = bar_state(activity)->ime;
    try { ime.attach(activity); }
    catch (const std::exception& error) {
        ime.release(activity->env);
        __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Native text editor unavailable: %s", error.what());
    }
    m3_glue_create(activity, saved, size);
    bar_state(activity)->destroy = activity->callbacks->onDestroy;
    activity->callbacks->onDestroy = destroy;
    activity->callbacks->onContentRectChanged = content_rect;
}
