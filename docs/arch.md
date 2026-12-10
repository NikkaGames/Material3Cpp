# Architecture

`m3ui` is the C++17 UI library. `m3demo` links it into the Android gallery.
The NDK build exports the library headers under `m3/` and links the toolkit
against EGL and OpenGL ES 3. [Native targets](../app/src/main/cpp/Android.mk)

## Composition

`m3::Engine` takes a `Canvas` and a content callback. Declare the view
hierarchy in the callback. `remember` holds state across compositions and
state updates request a frame. Use stable keys for repeated or reordered
content so its state follows the corresponding item.
[Engine and state API](../app/src/main/cpp/m3/ui.hpp)

```cpp
#include <m3/components.hpp>
#include <m3/theme.hpp>
#include <string>

void Counter(m3::Engine& engine) {
    using namespace m3;
    engine.setContent([] {
        const auto count = remember<int>("count", 0);
        MaterialTheme(rememberColorScheme(0xff6750a4u), [count] {
            Column(Modifier{}.padding(16), [count] {
                Text(std::to_string(count.get()));
                FilledTonalButton([count] { count.set(count.get() + 1); },
                                  Modifier{}.key("increment"),
                                  [] { Text("Increment"); });
            }, 8);
        });
    });
}
```

The host calls `resize` with the framebuffer dimensions in pixels and the
display density, forwards pointer events in window pixels, and calls `frame`
with monotonic time in seconds. The layout uses density-independent units.
`NavController` owns the navigation stack. `NavHost` places screen content
inside the corresponding transition. [Gallery host](../app/src/main/cpp/gallery.cpp) · [Navigation API](../app/src/main/cpp/m3/nav.hpp)

## Rendering and Android integration

- `GlCanvas` draws the UI using the host's current GLES 3 context. The renderer
  uses FreeType, HarfBuzz, and SheenBidi for text and can resolve fallback
  glyphs from Android fonts. [Renderer](../app/src/main/cpp/m3/gl.cpp)
- `M3Gallery` extends Android's `NativeActivity`. The native host owns the EGL
  window surface, forwards input and insets to the engine, and connects text
  fields to the Android IME. [Native host](../app/src/main/cpp/main.cpp) · [Activity](../app/src/main/java/dev/m3cpp/gallery/M3Gallery.java)
- The Showcase receives Android media operations through JNI. Android's media
  picker and decoders provide images and clips. Camera2 supplies the preview
  and JPEG capture. MediaRecorder writes H.264/AAC video, and MediaPlayer plays
  audio and sends video frames to a surface. C++ draws the editors, camera
  controls, and playback UI. [Media showcase](../app/src/main/cpp/media_ui.cpp) · [Android media bridge](../app/src/main/cpp/android_av.cpp)
