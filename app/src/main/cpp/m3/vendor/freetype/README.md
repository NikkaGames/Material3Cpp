# FreeType 2.13.3

Selected source modules from the unmodified upstream release archive:

https://downloads.sourceforge.net/freetype/freetype-2.13.3.tar.xz

SHA-256: `0550350666d427c74daeb85d5ac7bb353acba5f76956395995311a9c6f063289`

The source and public/internal headers retain upstream copyright notices.
`include/freetype/config/ftmodule.h` selects the TrueType and CFF/OpenType
drivers, their PostScript helpers, auto hinting, SFNT parsing, and the grayscale
and monochrome rasterizers. `include/freetype/config/ftoption.h` disables
environment-controlled properties, LZW/Zlib fonts, Macintosh resource forks,
and SVG glyphs. There are no optional compression, image, shaping, or shared
library dependencies. The native bytecode hinter and variable-font support
remain enabled. `sources.txt` is the shared build input for Android.mk and
the on-device GLES tools.

The library is compiled statically into the ARM64 application with Android
API 21 headers and hidden symbols. Device comparison binaries compile this
same source; neither build links against Termux's FreeType library.

The application uses FreeType under the FreeType License (FTL.TXT), compatible
with the application's GPL version 3 license. LICENSE.TXT documents upstream's
dual-license terms and GPLv2.TXT is retained as supplied. The application
documentation and APK notices include the required credit:

Portions of this software are copyright © 2024 The FreeType Project
(https://freetype.org). All rights reserved.
