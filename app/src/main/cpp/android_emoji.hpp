#pragma once
#include "assets.hpp"

#include <jni.h>
#include <m3/gl.hpp>

namespace demo {

void bind_emo(m3::GlCanvas& canvas, JavaVM* vm, int sdk, const AssetRead& read);

} // namespace demo
