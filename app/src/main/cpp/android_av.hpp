#pragma once

#include "media_ops.hpp"
#include <android/looper.h>
#include <android/native_activity.h>

namespace demo {

class AvWork {
public:
    AvWork(ANativeActivity* act, ALooper* loop);
    ~AvWork();

    void bind(MediaOps& ops);
    bool drain();
    void clear_gl(bool current);
    void restore();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace demo
