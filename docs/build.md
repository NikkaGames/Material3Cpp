# Build and run

The reference build runs in Termux on ARM64 Android. It produces a signed
debug APK for `dev.m3cpp.gallery` and an Android static library.

## Prerequisites

- Termux with Clang, Make, Python 3, JDK 21, curl, and SHA-256 utilities.
- An Android-hosted NDK with `ndk-build`, API 21 support, and
  `android_native_app_glue`. The reference build uses the AIDE NDK.
- An AAPT1 executable that can run in Termux.

Install the Termux packages.

```sh
pkg install clang coreutils curl git make openjdk-21 python
```

## Build the gallery

Clone the repository.

```sh
git clone https://github.com/NikkaGames/Material3Cpp.git
cd Material3Cpp
```

From the repository root, set `M3_NDK` and `M3_AAPT` to the local toolchain
paths. Set `M3_OUT` to an absolute path for the build output.

```sh
export M3_NDK=/path/to/android-ndk
export M3_AAPT=/path/to/aapt
export M3_OUT="$PWD/build"
sh build.sh
```

The APK is written to `$M3_OUT/outputs/apk/debug/app-debug.apk`. The build
downloads and verifies the Android API 31 platform, D8, apksig, and the Maven
dependencies in the dependency lock. It creates a local debug signing key on
the first build and verifies the APK signature after signing.
[Build script](../build.sh) · [Dependency lock](../tools/segment.json)

To build the C++ targets with `ndk-build`, use the native-only command. The
`m3ui` archive is at `$M3_OUT/ndk/obj/local/arm64-v8a/libm3ui.a`.

```sh
sh build.sh native
```

### Build options

| Variable | Value |
| --- | --- |
| `M3_JOBS` | Number of parallel native build jobs. The default is `4`. |
| `M3_CLANG`, `M3_CLANGXX` | C and C++ compilers used with the legacy AIDE NDK. The defaults are `clang` and `clang++`. |
| `M3_ANDROID_JAR` | Optional Android platform JAR for Java compilation and D8. AAPT uses the pinned API 31 platform. |
| `M3_MAVEN` | Optional local Maven cache containing the paths in `tools/segment.json`. Artifacts are checked against their pinned SHA-256 digests. |
| `M3_KEYSTORE` | Local JKS debug keystore path. The default is `~/.android/m3cpp-debug.jks`. |

### Local font overrides

The bundled Google Sans faces supply default, body, and brand text. To use
other faces in a local build, place licensed TrueType files in
`app/src/main/assets/` with the following names.

| File | Text role |
| --- | --- |
| `sans_med.ttf` | Default medium text |
| `body.ttf` | Regular body text |
| `body_bold.ttf` | Bold body text |
| `brand.ttf` | Brand text |

These paths are ignored by Git. The APK packages overrides present at build
time. [Font credits](../app/src/main/cpp/m3/vendor/NOTICE)

## Install and use the gallery

Open the APK on an ARM64 Android device with OpenGL ES 3 support. With an ADB
connection to the device, install and launch it from the build output.

```sh
adb install -r "$M3_OUT/outputs/apk/debug/app-debug.apk"
adb shell am start -n dev.m3cpp.gallery/android.app.NativeActivity
```

The launcher label is **M3 C++**. In **Showcase → Media**, use **Crop** or
**Paint** to open a photo, **Collage → Camera** to capture photos and video,
or **Play** to open audio and video files. Android requests camera access for
the live preview and microphone access for video recording.

**Cut out** uses ML Kit Subject Segmentation on Android 7.0 (API 24) or later
with Google Play services. The first use can require a model download.
[ML Kit integration](../app/src/main/java/dev/m3cpp/gallery/CutScan.java)
