# Material 3 for C++

Material 3 for C++ is a declarative UI toolkit for Android. It uses C++17 and
renders through OpenGL ES 3. The gallery app demonstrates Material 3
components, theming, navigation, motion, and device-backed media tools.

## Gallery

- **Home** previews color schemes and provides the reduced motion setting.
- **Motion** demonstrates transitions and easing.
- **Components** presents buttons, fields, selection controls, and other widgets.
- **Showcase** brings together inputs, charts, and media tools. Open
  **Media → Collage → Camera** for the full-screen photo and video controls.

The gallery builds for ARM64 devices running Android 5.0 (API 21) or later with
OpenGL ES 3 support.

## Documentation

- Build the native library and install the Android gallery. [Build guide](docs/build.md)
- Compose UI, manage state, and connect the toolkit to an Android host. [Architecture](docs/arch.md)

## License

The project is distributed under the GNU General Public License, version 3.
Third-party code, fonts, and artwork retain their respective license terms.
[License](LICENSE) · [Third-party notices](app/src/main/cpp/m3/vendor/NOTICE)
