#include "android_av.hpp"
#include "android_feed.hpp"
#include "android_pix.hpp"

#include <android/log.h>
#include <EGL/egl.h>
#include <cstdio>
#include <mutex>
#include <unordered_map>

namespace demo {
namespace {

struct ClipEvt {
    int phase, ms, at, rate, w, h;
    bool playing;
};

enum class CamPhase { Waiting, Open, Ready, Denied, Failed, Recording };

struct CamEvt {
    CamPhase phase;
    int w, h, angle, flash;
    float max_zoom;
    bool mirror;
};

struct ShotEvt {
    jlong id;
    CamShot shot;
    std::string issue;
};

constexpr int thumb_max = 6;
struct Signal {
    std::optional<ClipEvt> clip;
    std::optional<CamEvt> cam;
    std::optional<ShotEvt> shot;
    std::array<m3::ImageBitmap, thumb_max> tiles;
    bool frame = false, strip = false, cam_reset = false;
};

struct AvSlot {
    explicit AvSlot(ALooper* loop) : loop(loop) { ALooper_acquire(loop); }
    ~AvSlot() { ALooper_release(loop); }
    ALooper* loop;
    std::mutex lock;
    Signal pending;
    jlong tag = 0;
};

std::mutex slot_lock;
jlong next_tag = 0;
std::unordered_map<jlong, std::weak_ptr<AvSlot>> slots;

std::shared_ptr<AvSlot> get_slot(jlong tag) {
    const std::lock_guard<std::mutex> guard(slot_lock);
    const auto at = slots.find(tag);
    return at == slots.end() ? nullptr : at->second.lock();
}

template<class Write>
void emit(jlong tag, Write write) {
    const auto slot = get_slot(tag);
    if (!slot) return;
    {
        const std::lock_guard<std::mutex> guard(slot->lock);
        write(slot->pending);
    }
    ALooper_wake(slot->loop);
}

void sensor_uv(float (&uv)[16]) {
    // Keep the producer crop and GL origin. Display orientation is applied by TexFeed.
    const float x = uv[12] + std::min(0.f, uv[0]) + std::min(0.f, uv[4]);
    const float y = uv[13] + std::max(0.f, uv[1]) + std::max(0.f, uv[5]);
    uv[0] = std::abs(uv[0]) + std::abs(uv[4]);
    uv[5] = -std::abs(uv[1]) - std::abs(uv[5]);
    uv[1] = uv[4] = 0;
    uv[12] = x;
    uv[13] = y;
}

void log_av(const char* op, const std::exception& error) {
    __android_log_print(ANDROID_LOG_WARN, "m3cpp", "%s: %s", op, error.what());
}

} // namespace

extern "C" JNIEXPORT void JNICALL Java_dev_m3cpp_gallery_M3Play_onFrame(JNIEnv*, jclass, jlong tag) {
    emit(tag, [](Signal& out) { out.frame = true; });
}

extern "C" JNIEXPORT void JNICALL Java_dev_m3cpp_gallery_M3Play_onState(
        JNIEnv*, jclass, jlong tag, jint phase, jint ms, jint at, jint rate, jboolean playing, jint w, jint h) {
    emit(tag, [=](Signal& out) { out.clip = ClipEvt{phase, ms, at, rate, w, h, playing != JNI_FALSE}; });
}

extern "C" JNIEXPORT void JNICALL Java_dev_m3cpp_gallery_M3Play_onThumb(
        JNIEnv* env, jclass, jlong tag, jint index, jint w, jint h, jintArray pixels) {
    if (index < 0 || index >= thumb_max || !get_slot(tag)) return;
    try {
        auto image = read_argb(env, w, h, pixels);
        emit(tag, [index, image = std::move(image)](Signal& out) {
            out.tiles[index] = image;
            out.strip = true;
        });
    } catch (const std::exception& error) {
        log_av("Video thumbnail", error);
    }
}

extern "C" JNIEXPORT void JNICALL Java_dev_m3cpp_gallery_M3Cam_onFrame(JNIEnv*, jclass, jlong tag) {
    emit(tag, [](Signal& out) { out.frame = true; });
}

extern "C" JNIEXPORT void JNICALL Java_dev_m3cpp_gallery_M3Cam_onState(
        JNIEnv*, jclass, jlong tag, jint phase, jint w, jint h, jint angle, jboolean mirror, jint flash, jfloat zoom) {
    const auto next = static_cast<CamPhase>(phase);
    emit(tag, [=](Signal& out) {
        out.cam = CamEvt{next, w, h, angle, flash, zoom, mirror != JNI_FALSE};
        out.cam_reset |= next == CamPhase::Open || next == CamPhase::Waiting;
    });
}

extern "C" JNIEXPORT void JNICALL Java_dev_m3cpp_gallery_M3Cam_onShot(
        JNIEnv* env, jclass, jlong tag, jlong shot, jint w, jint h, jintArray pixels, jstring issue) {
    if (!get_slot(tag)) return;
    ShotEvt reply{shot, {}, {}};
    try {
        reply.shot.image = read_argb(env, w, h, pixels, 1600);
        reply.issue = from_jstr(env, issue);
    } catch (const std::exception& error) {
        log_av("Reading camera photo", error);
        reply.issue = "Could not read the camera photo.";
    }
    emit(tag, [reply = std::move(reply)](Signal& out) mutable { out.shot = std::move(reply); });
}

extern "C" JNIEXPORT jboolean JNICALL Java_dev_m3cpp_gallery_M3Cam_onVideo(
        JNIEnv* env, jclass, jlong tag, jlong shot, jstring uri, jstring path, jint w, jint h, jintArray pixels) {
    if (!get_slot(tag)) return JNI_FALSE;
    ShotEvt reply{shot, {}, {}};
    try {
        auto link = from_jstr(env, uri), file = from_jstr(env, path);
        auto image = read_argb(env, w, h, pixels);
        if (link.empty() || file.empty() || image.empty()) throw std::runtime_error("Incomplete camera recording");
        const auto keep = std::shared_ptr<const std::string>(new std::string(std::move(file)), [](const std::string* path) {
            std::remove(path->c_str());
            delete path;
        });
        reply.shot = {std::move(image), ClipSrc{std::move(link), "Camera video", PickKind::Video, keep}};
    } catch (const std::exception& error) {
        log_av("Reading camera video", error);
        reply.issue = "Could not read the recording.";
        emit(tag, [reply = std::move(reply)](Signal& out) mutable { out.shot = std::move(reply); });
        return JNI_FALSE;
    }
    emit(tag, [reply = std::move(reply)](Signal& out) mutable { out.shot = std::move(reply); });
    return JNI_TRUE;
}

struct AvWork::Impl {
    enum class Mode { None, Clip, Camera };
    ANativeActivity* act;
    ALooper* loop;
    Mode mode = Mode::None;
    std::shared_ptr<AvSlot> slot;
    std::unique_ptr<TexFeed> feed;
    ClipSrc src;
    ClipDone clip_cb;
    std::function<void(const CamView&)> cam_cb;
    ShotDone shot_cb;
    ClipView clip;
    CamView cam;
    m3::ImageBitmap frame;
    std::array<m3::ImageBitmap, thumb_max> tiles;
    std::uint64_t session = 0;
    jlong shot_id = 0, shot_seq = 0;
    int w = 0, h = 0, turn = 0;
    bool front = false, mirror = false, cam_conf = false;

    Impl(ANativeActivity* act, ALooper* loop) : act(act), loop(loop) {}
    ~Impl() { clear_gl(false); }

    jobject bridge(const JniEnv& jni) const {
        auto* env = jni.env;
        const auto kind = env->GetObjectClass(act->clazz);
        const auto field = mode == Mode::Clip
            ? env->GetFieldID(kind, "clips", "Ldev/m3cpp/gallery/M3Play;")
            : env->GetFieldID(kind, "camera", "Ldev/m3cpp/gallery/M3Cam;");
        jni.check("media_service");
        const auto service = env->GetObjectField(act->clazz, field);
        jni.check("media_service");
        return service;
    }

    template<class... Args>
    void call(const char* method, const char* sig, Args... args) const {
        if (!slot) return;
        const JniEnv jni(act->vm);
        const auto obj = bridge(jni);
        auto* env = jni.env;
        const auto type = env->GetObjectClass(obj);
        jni.check("media_class");
        env->CallVoidMethod(obj, jni.method(type, method, sig), slot->tag, args...);
        jni.check(method);
    }

    template<class... Args>
    bool cam_call(const char* method, const char* sig, Args... args) {
        if (mode != Mode::Camera || !slot || !cam.ready) return false;
        try {
            call(method, sig, args...);
            return true;
        } catch (const std::exception& error) {
            log_av(method, error);
            return false;
        }
    }

    bool take(const char* method, ShotDone done) {
        if (shot_id) return false;
        const auto id = ++shot_seq;
        if (!cam_call(method, "(JJ)V", id)) return false;
        shot_id = id;
        shot_cb = std::move(done);
        return true;
    }

    void finish(CamShot shot, const std::string& issue) {
        shot_id = 0;
        if (auto done = std::exchange(shot_cb, {})) done(std::move(shot), issue);
    }

    void show_err(const char* message, bool denied = false) {
        if (mode == Mode::Clip) {
            clip.issue = message;
            clip.playing = clip.loading = false;
            clip_cb(clip);
        } else if (mode == Mode::Camera) {
            cam = {false, message};
            cam.denied = denied;
            cam_cb(cam);
        }
    }

    void clear_gl(bool current) {
        if (slot) {
            try { call("close", "(J)V"); }
            catch (const std::exception& error) { log_av("Closing media", error); }
            {
                const std::lock_guard<std::mutex> guard(slot_lock);
                slots.erase(slot->tag);
            }
            slot.reset();
        }
        if (feed) feed->clear(current);
        feed.reset();
        frame = {};
        w = h = turn = 0;
        clip.playing = false;
        cam.ready = cam_conf = cam.running = false;
        finish({}, {});
    }

    void close() {
        clear_gl(eglGetCurrentContext() != EGL_NO_CONTEXT);
        mode = Mode::None;
        src = {};
        clip_cb = {};
        cam_cb = {};
        clip = {};
        cam = {};
        tiles = {};
    }

    void restore() {
        if (slot || mode == Mode::None || eglGetCurrentContext() == EGL_NO_CONTEXT) return;
        try {
            slot = std::make_shared<AvSlot>(loop);
            {
                const std::lock_guard<std::mutex> guard(slot_lock);
                slot->tag = ++next_tag;
                slots.emplace(slot->tag, slot);
            }
            const JniEnv jni(act->vm);
            if (mode == Mode::Camera || src.kind == PickKind::Video) {
                feed = std::make_unique<TexFeed>();
                feed->create(jni);
            }
            const auto obj = bridge(jni);
            const auto type = jni.env->GetObjectClass(obj);
            jni.check("media_class");
            const auto surface = feed ? feed->source() : nullptr;
            if (mode == Mode::Clip) {
                auto wide = to_u16(src.uri);
                auto uri = jni.env->NewString(reinterpret_cast<const jchar*>(wide.data()), jsize(wide.size()));
                jni.check("media_uri");
                const auto open = jni.method(type, "open", "(JLjava/lang/String;Landroid/graphics/SurfaceTexture;IIZ)V");
                jni.env->CallVoidMethod(obj, open, slot->tag, uri, surface, jint(clip.at), jint(clip.rate),
                                        jboolean(!clip.thumbs));
                jni.check("media_open");
                clip.loading = true;
                clip.issue.clear();
                clip_cb(clip);
            } else {
                const auto open = jni.method(type, "open", "(JLandroid/graphics/SurfaceTexture;Z)V");
                jni.env->CallVoidMethod(obj, open, slot->tag, surface, jboolean(front));
                jni.check("camera_open");
                cam = {};
                cam_cb(cam);
            }
        } catch (const std::exception& error) {
            log_av("Opening media", error);
            clear_gl(true);
            show_err(mode == Mode::Clip ? "Could not open this file." : "Could not open the camera.");
        }
    }

    void sample() {
        const bool camera = mode == Mode::Camera;
        const bool tall = turn == 90 || turn == 270;
        const int width = tall ? h : w, height = tall ? w : h;
        const auto hdr = camera ? std::optional<m3::detail::VidHdr>{} : m3::detail::VidHdr::Off;
        frame = feed->sample(width, height, turn, camera && mirror, camera ? sensor_uv : nullptr, hdr);
    }

    bool drain() {
        if (!slot) return false;
        Signal signal;
        {
            const std::lock_guard<std::mutex> guard(slot->lock);
            signal = std::exchange(slot->pending, {});
        }
        if (signal.clip) {
            const auto& next = *signal.clip;
            if (next.phase == 2) {
                clear_gl(true);
                show_err("Could not play this file.");
                return true;
            }
            w = next.w;
            h = next.h;
            clip.ms = next.ms;
            clip.at = next.at;
            clip.rate = next.rate;
            clip.playing = next.playing;
            clip.loading = false;
        }
        if (signal.strip) {
            for (int i = 0; i < thumb_max; ++i)
                if (!signal.tiles[i].empty()) tiles[i] = std::move(signal.tiles[i]);
            clip.thumbs = std::make_shared<const std::vector<m3::ImageBitmap>>(tiles.begin(), tiles.end());
        }
        if (signal.clip || signal.strip) clip_cb(clip);
        if (signal.cam) {
            const auto& next = *signal.cam;
            if (next.phase == CamPhase::Failed || next.phase == CamPhase::Denied) {
                const bool denied = next.phase == CamPhase::Denied;
                clear_gl(true);
                show_err(denied ? "Allow camera access to take photos." : "Could not open the camera.", denied);
                return true;
            }
            if (signal.cam_reset) {
                frame = {};
                cam = {};
            }
            w = next.w;
            h = next.h;
            turn = next.angle;
            mirror = next.mirror;
            cam.flash = next.flash;
            cam.max_zoom = next.max_zoom;
            cam.running = next.phase == CamPhase::Recording;
            cam_conf = next.phase == CamPhase::Ready || cam.running;
            cam_cb(cam);
        }
        if (signal.shot && signal.shot->id == shot_id) finish(std::move(signal.shot->shot), signal.shot->issue);
        bool changed = signal.clip || signal.strip || signal.cam || signal.shot;
        const bool fresh = mode == Mode::Camera ? cam_conf && signal.frame
            : signal.frame || (frame.empty() && signal.clip);
        if (feed && w > 0 && h > 0 && fresh) {
            try {
                const auto prior = feed->stamp();
                sample();
                const bool updated = feed->stamp() != prior;
                changed |= updated;
                if (mode == Mode::Camera && !cam.ready) {
                    if (updated && !frame.empty()) {
                        cam.ready = true;
                        cam_cb(cam);
                    } else frame = {};
                }
            } catch (const std::exception& error) {
                log_av("Sampling media frame", error);
                clear_gl(true);
                show_err(mode == Mode::Clip ? "Could not display this video." : "Could not display the camera.");
                changed = true;
            }
        }
        return changed;
    }

    m3::Action cleanup() {
        return [this, id = ++session] { if (session == id) close(); };
    }
};

AvWork::AvWork(ANativeActivity* act, ALooper* loop) : impl(new Impl(act, loop)) {}
AvWork::~AvWork() = default;

void AvWork::bind(MediaOps& ops) {
    ops.clip.open = [this](const ClipSrc& src, ClipDone done) {
        impl->close();
        impl->mode = Impl::Mode::Clip;
        impl->src = src;
        impl->clip_cb = std::move(done);
        impl->restore();
        return impl->cleanup();
    };
    ops.clip.frame = [this] { return impl->mode == Impl::Mode::Clip ? impl->frame : m3::ImageBitmap{}; };
    ops.clip.play = [this](bool play, int first, int last) {
        if (impl->mode != Impl::Mode::Clip) return;
        try { impl->call("play", "(JZII)V", jboolean(play), jint(first), jint(last)); }
        catch (const std::exception& error) { log_av("Changing playback", error); }
    };
    ops.clip.seek = [this](int at) {
        if (impl->mode != Impl::Mode::Clip) return;
        try { impl->call("seek", "(JI)V", jint(at)); }
        catch (const std::exception& error) { log_av("Seeking media", error); }
    };
    if (impl->act->sdkVersion >= 23) {
        ops.clip.rate = [this](int rate) {
            if (impl->mode != Impl::Mode::Clip) return;
            try { impl->call("speed", "(JI)V", jint(rate)); }
            catch (const std::exception& error) { log_av("Changing playback speed", error); }
        };
    }
    ops.camera.open = [this](bool front, std::function<void(const CamView&)> done) {
        impl->close();
        impl->mode = Impl::Mode::Camera;
        impl->front = front;
        impl->cam_cb = std::move(done);
        impl->restore();
        return impl->cleanup();
    };
    ops.camera.frame = [this] { return impl->mode == Impl::Mode::Camera ? impl->frame : m3::ImageBitmap{}; };
    ops.camera.snap = [this](ShotDone done) {
        return impl->take("photo", std::move(done));
    };
    ops.camera.record = [this](ShotDone done) {
        return impl->take("record", std::move(done));
    };
    ops.camera.end = [this](bool keep) {
        if (impl->mode != Impl::Mode::Camera || !impl->shot_id) return;
        try { impl->call("end", "(JZ)V", jboolean(keep)); }
        catch (const std::exception& error) { log_av("Stopping the camera", error); }
    };
    ops.camera.lamp = [this](int flash) {
        impl->cam_call("lamp", "(JI)V", jint(flash));
    };
    ops.camera.zoom = [this](float ratio) {
        impl->cam_call("zoom", "(JF)V", jfloat(ratio));
    };
    ops.camera.focus = [this](float x, float y) {
        impl->cam_call("focus", "(JFF)V", jfloat(x), jfloat(y));
    };
}

bool AvWork::drain() { return impl->drain(); }
void AvWork::clear_gl(bool current) { impl->clear_gl(current); }
void AvWork::restore() { impl->restore(); }

} // namespace demo
