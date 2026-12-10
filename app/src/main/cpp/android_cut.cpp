#include "android_cut.hpp"
#include "android_jni.hpp"

#include <android/log.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace demo {
namespace {

using Clock = std::chrono::steady_clock;
using Parts = std::vector<m3::CutPart>;

struct CutJob {
    m3::ImageBitmap photo;
    m3::CutDone done;
    std::atomic<bool> stop{false};
    Parts parts;
    std::string issue;
};

struct Scan {
    JNIEnv* env;
    jobject obj;
    jmethodID close;

    ~Scan() {
        env->CallVoidMethod(obj, close);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Could not close subject segmenter");
        }
    }
};

jfieldID cut_field(const JniEnv& jni, jclass type, const char* name, const char* sig) {
    const auto id = jni.env->GetFieldID(type, name, sig);
    jni.check("cut_mask");
    return id;
}

Parts cut_parts(ANativeActivity* act, const CutJob& job) {
    const auto& photo = job.photo;
    const int w = photo.width(), h = photo.height();
    if (w < 1 || h < 1 || w > 768 || h > 768 || photo.pixels().size() != std::size_t(w * h * 4))
        throw std::invalid_argument("cut_input");

    JniEnv jni(act->vm);
    auto* env = jni.env;
    const auto type = jni.app_type(act->clazz, "dev.m3cpp.gallery.CutScan");
    const auto open = jni.static_method(type, "open",
        "(Landroid/content/Context;Ljava/nio/ByteBuffer;II)Ldev/m3cpp/gallery/CutScan;");
    const auto count = jni.method(type, "count", "()I");
    const auto read = jni.method(type, "mask", "(I)Ldev/m3cpp/gallery/CutScan$Mask;");
    const auto close = jni.method(type, "close", "()V");
    // Java copies the straight RGBA input before returning from open.
    const auto rgba = env->NewDirectByteBuffer(const_cast<std::uint8_t*>(photo.pixels().data()), photo.pixels().size());
    jni.check("cut_input");
    const auto obj = env->CallStaticObjectMethod(type, open, act->clazz, rgba, jint(w), jint(h));
    jni.check("cut_open");
    if (!obj) throw std::runtime_error("cut_unavailable");
    const Scan scan{env, obj, close};
    const auto end = Clock::now() + std::chrono::seconds(60);
    int n;
    for (;;) {
        if (job.stop) return {};
        n = env->CallIntMethod(obj, count);
        jni.check("cut_count");
        if (n >= 0) break;
        if (Clock::now() >= end) throw std::runtime_error("cut_timeout");
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }

    Parts parts;
    if (!n) return parts;
    const auto shape = jni.app_type(act->clazz, "dev.m3cpp.gallery.CutScan$Mask");
    const auto x = cut_field(jni, shape, "x", "I"), y = cut_field(jni, shape, "y", "I");
    const auto width = cut_field(jni, shape, "w", "I"), height = cut_field(jni, shape, "h", "I");
    const auto alpha = cut_field(jni, shape, "alpha", "[B");
    for (int i = 0; i < n && !job.stop; ++i) {
        const auto item = env->CallObjectMethod(obj, read, jint(i));
        jni.check("cut_mask");
        if (!item) throw std::runtime_error("cut_mask");
        m3::CutPart part;
        part.x = env->GetIntField(item, x);
        part.y = env->GetIntField(item, y);
        part.w = env->GetIntField(item, width);
        part.h = env->GetIntField(item, height);
        const auto bytes = static_cast<jbyteArray>(env->GetObjectField(item, alpha));
        jni.check("cut_mask");
        if (part.w <= 0 || part.w > w || part.h <= 0 || part.h > h || !bytes ||
                env->GetArrayLength(bytes) != part.w * part.h)
            throw std::runtime_error("cut_mask");
        part.alpha.resize(part.w * part.h);
        if (!part.fits(w, h)) throw std::runtime_error("cut_mask");
        env->GetByteArrayRegion(bytes, 0, jsize(part.alpha.size()), reinterpret_cast<jbyte*>(part.alpha.data()));
        jni.check("cut_mask");
        env->DeleteLocalRef(bytes);
        env->DeleteLocalRef(item);
        parts.push_back(std::move(part));
    }
    return parts;
}

} // namespace

struct CutWork::Impl {
    ANativeActivity* act;
    ALooper* loop;
    std::mutex lock;
    std::condition_variable ready;
    std::thread worker;
    std::shared_ptr<CutJob> live, pending, result;
    bool closing = false;

    Impl(ANativeActivity* act, ALooper* loop) : act(act), loop(loop) {}

    ~Impl() {
        {
            std::lock_guard<std::mutex> guard(lock);
            closing = true;
            if (live) live->stop = true;
        }
        ready.notify_one();
        if (worker.joinable()) worker.join();
    }

    void run() {
        for (;;) {
            std::shared_ptr<CutJob> job;
            {
                std::unique_lock<std::mutex> guard(lock);
                ready.wait(guard, [this] { return closing || pending; });
                if (closing) return;
                job = std::move(pending);
            }
            if (job->stop) continue;
            try {
                job->parts = cut_parts(act, *job);
            } catch (const std::exception& error) {
                job->issue = error.what();
                if (!job->stop)
                    __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Subject scan: %s", error.what());
            }
            {
                std::lock_guard<std::mutex> guard(lock);
                if (closing || job->stop) continue;
                result = std::move(job);
            }
            ALooper_wake(loop);
        }
    }
};

CutWork::CutWork(ANativeActivity* activity, ALooper* loop) : impl(new Impl(activity, loop)) {}
CutWork::~CutWork() = default;

m3::Action CutWork::submit(m3::ImageBitmap photo, m3::CutDone done) {
    auto job = std::make_shared<CutJob>();
    job->photo = std::move(photo);
    job->done = std::move(done);
    try {
        std::lock_guard<std::mutex> guard(impl->lock);
        if (!impl->worker.joinable())
            impl->worker = std::thread([work = impl.get()] { work->run(); });
        if (impl->live) impl->live->stop = true;
        impl->result.reset();
        impl->live = impl->pending = job;
    } catch (const std::system_error& error) {
        __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Subject worker: %s", error.what());
        job->done({}, "cut_unavailable");
        return {};
    }
    impl->ready.notify_one();
    return [weak = std::weak_ptr<CutJob>(job)] {
        if (const auto current = weak.lock()) current->stop = true;
    };
}

bool CutWork::drain() {
    std::shared_ptr<CutJob> job;
    {
        std::lock_guard<std::mutex> guard(impl->lock);
        job = std::move(impl->result);
        if (job && job == impl->live) impl->live.reset();
    }
    if (!job || job->stop) return false;
    job->done(std::move(job->parts), job->issue);
    return true;
}

} // namespace demo
