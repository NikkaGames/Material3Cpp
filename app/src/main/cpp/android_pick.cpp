#include "android_pick.hpp"
#include "android_jni.hpp"
#include "android_pix.hpp"

#include <android/log.h>
#include <mutex>
#include <unordered_map>

namespace demo {
namespace {

struct PickJob {
    explicit PickJob(ALooper* loop) : loop(loop) { ALooper_acquire(loop); }
    ~PickJob() { ALooper_release(loop); }

    ALooper* loop;
    PickDone done;
    std::mutex lock;
    std::optional<PickReply> reply;
    jlong tag = 0;
    bool closed = false;
};

std::mutex jobs_lock;
jlong next_tag = 0;
std::unordered_map<jlong, std::weak_ptr<PickJob>> jobs;

std::shared_ptr<PickJob> take_job(jlong tag) {
    const std::lock_guard<std::mutex> guard(jobs_lock);
    auto at = jobs.find(tag);
    if (at == jobs.end()) return {};
    auto job = at->second.lock();
    jobs.erase(at);
    return job;
}

void cancel_job(const std::shared_ptr<PickJob>& job) {
    take_job(job->tag);
    const std::lock_guard<std::mutex> guard(job->lock);
    job->closed = true;
    job->reply.reset();
}

} // namespace

extern "C" JNIEXPORT void JNICALL Java_dev_m3cpp_gallery_M3Gallery_onPick(
        JNIEnv* env, jclass, jlong tag, jstring uri, jstring title, jint w, jint h, jintArray argb, jstring issue) {
    auto job = take_job(tag);
    if (!job) return;
    PickReply reply;
    try {
        reply = {read_argb(env, w, h, argb), from_jstr(env, uri), from_jstr(env, title), from_jstr(env, issue)};
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Media picker: %s", error.what());
        reply.issue = "Could not open the selected file.";
    }
    {
        const std::lock_guard<std::mutex> guard(job->lock);
        if (job->closed) return;
        job->reply.emplace(std::move(reply));
    }
    ALooper_wake(job->loop);
}

struct PickWork::Impl {
    ANativeActivity* act;
    ALooper* loop;
    std::shared_ptr<PickJob> job;
};

PickWork::PickWork(ANativeActivity* act, ALooper* loop) : impl(new Impl{act, loop, {}}) {}

PickWork::~PickWork() {
    if (impl->job) cancel_job(impl->job);
}

m3::Action PickWork::submit(PickKind kind, PickDone done) {
    if (const auto job = impl->job) {
        bool closed;
        {
            const std::lock_guard<std::mutex> guard(job->lock);
            closed = job->closed;
        }
        if (!closed) {
            done({{}, {}, {}, "A media picker is already open."});
            return {};
        }
    }
    auto job = std::make_shared<PickJob>(impl->loop);
    job->done = std::move(done);
    {
        const std::lock_guard<std::mutex> guard(jobs_lock);
        job->tag = ++next_tag;
        jobs.emplace(job->tag, job);
    }
    impl->job = job;
    try {
        const JniEnv jni(impl->act->vm);
        const auto type = jni.env->GetObjectClass(impl->act->clazz);
        jni.check("pick_activity");
        jni.env->CallVoidMethod(impl->act->clazz, jni.method(type, "pickMedia", "(JI)V"), job->tag, jint(kind));
        jni.check("pick_media");
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_WARN, "m3cpp", "Media picker: %s", error.what());
        cancel_job(job);
        impl->job.reset();
        job->done({{}, {}, {}, "Could not open the media picker."});
        return {};
    }
    return [weak = std::weak_ptr<PickJob>(job)] {
        if (const auto current = weak.lock()) cancel_job(current);
    };
}

bool PickWork::drain() {
    const auto job = impl->job;
    if (!job) return false;
    std::optional<PickReply> reply;
    {
        const std::lock_guard<std::mutex> guard(job->lock);
        if (job->closed) {
            impl->job.reset();
            return false;
        }
        if (!job->reply) return false;
        reply = std::move(job->reply);
        job->closed = true;
    }
    impl->job.reset();
    job->done(std::move(*reply));
    return true;
}

} // namespace demo
