#pragma once

#include "media_ops.hpp"
#include <android/looper.h>
#include <android/native_activity.h>
#include <memory>

namespace demo {

class PickWork {
public:
    PickWork(ANativeActivity* act, ALooper* loop);
    ~PickWork();
    m3::Action submit(PickKind kind, PickDone done);
    bool drain();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace demo
