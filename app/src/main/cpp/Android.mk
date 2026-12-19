LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := m3ft
M3_FT_PATH := m3/vendor/freetype
LOCAL_SRC_FILES := $(addprefix $(M3_FT_PATH)/,$(shell cat $(LOCAL_PATH)/$(M3_FT_PATH)/sources.txt))
LOCAL_C_INCLUDES := $(LOCAL_PATH)/$(M3_FT_PATH)/include
LOCAL_EXPORT_C_INCLUDES := $(LOCAL_C_INCLUDES)
LOCAL_CFLAGS := -DFT2_BUILD_LIBRARY -fvisibility=hidden
include $(BUILD_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := m3hb
M3_HB := m3/vendor/harfbuzz
LOCAL_SRC_FILES := $(M3_HB)/src/harfbuzz.cc
LOCAL_EXPORT_C_INCLUDES := $(LOCAL_PATH)/$(M3_HB)/src
LOCAL_CPPFLAGS := -std=c++17 -fvisibility=hidden $(shell cat $(LOCAL_PATH)/$(M3_HB)/flags.txt)
LOCAL_STATIC_LIBRARIES := m3ft
include $(BUILD_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := m3bidi
M3_BIDI := m3/vendor/sheenbidi
LOCAL_SRC_FILES := $(M3_BIDI)/Source/SheenBidi.c
LOCAL_EXPORT_C_INCLUDES := $(LOCAL_PATH)/$(M3_BIDI)/Headers
LOCAL_C_INCLUDES := $(LOCAL_EXPORT_C_INCLUDES) $(LOCAL_PATH)/$(M3_BIDI)/Source
LOCAL_CFLAGS := -DSB_CONFIG_UNITY -fvisibility=hidden
include $(BUILD_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := m3ui
LOCAL_SRC_FILES := m3/ui.cpp m3/nav.cpp m3/theme.cpp m3/gl.cpp m3/components.cpp
LOCAL_SRC_FILES += m3/charts.cpp m3/collage.cpp m3/cut_mask.cpp m3/cut_view.cpp m3/date.cpp \
    m3/figure.cpp m3/framing.cpp m3/haze.cpp m3/ink.cpp m3/palette.cpp m3/play_bar.cpp m3/trim.cpp m3/reorder.cpp \
    m3/rec_cam.cpp
M3_COLOR_FILES := $(wildcard $(LOCAL_PATH)/m3/vendor/material/cpp/*/*.cc)
LOCAL_SRC_FILES += $(patsubst $(LOCAL_PATH)/%,%,$(M3_COLOR_FILES))
LOCAL_C_INCLUDES := $(LOCAL_PATH) $(LOCAL_PATH)/m3/vendor $(LOCAL_PATH)/m3/vendor/material
LOCAL_EXPORT_C_INCLUDES := $(LOCAL_PATH)
# liblog carries the report of UI declared outside composition.
LOCAL_EXPORT_LDLIBS := -lGLESv3 -lEGL -ldl -llog
LOCAL_CPPFLAGS := -std=c++17 -Wall -Wextra
LOCAL_STATIC_LIBRARIES := m3ft m3hb m3bidi
include $(BUILD_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := m3demo
LOCAL_SRC_FILES := main.cpp android_font.cpp android_emoji.cpp gallery.cpp home.cpp motion.cpp components.cpp catalog.cpp
LOCAL_SRC_FILES += showcase.cpp media_ui.cpp android_cut.cpp android_pick.cpp android_av.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH)
LOCAL_CPPFLAGS := -std=c++17 -Wall -Wextra
LOCAL_LDLIBS := -landroid -llog -lEGL -lGLESv3 -ldl -lz
LOCAL_LDFLAGS := -Wl,-z,max-page-size=16384 -Wl,-u,ANativeActivity_onCreate
LOCAL_STATIC_LIBRARIES := m3ui m3ft m3glue
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := m3glue
LOCAL_SRC_FILES := $(NDK_ROOT)/sources/android/native_app_glue/android_native_app_glue.c
LOCAL_CFLAGS := -DANativeActivity_onCreate=m3_glue_create -DNDEBUG
LOCAL_EXPORT_C_INCLUDES := $(NDK_ROOT)/sources/android/native_app_glue
include $(BUILD_STATIC_LIBRARY)
