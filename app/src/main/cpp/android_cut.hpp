#pragma once

#include "media_ops.hpp"
#include <android/looper.h>
#include <android/native_activity.h>
#include <memory>

namespace demo {

class CutWork {
public:
    CutWork(ANativeActivity* activity, ALooper* loop);
    ~CutWork();

    m3::Action submit(m3::ImageBitmap photo, m3::CutDone done);
    bool drain();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace demo
