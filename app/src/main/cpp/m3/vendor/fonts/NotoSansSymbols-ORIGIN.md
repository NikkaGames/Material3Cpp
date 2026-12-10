Noto Sans Symbols fallback font

The fallback font starts with Android's `/system/fonts/NotoSansSymbols-Regular-Subsetted2.ttf`.
The monochrome U+232B ERASE TO THE LEFT glyph is added from Android's
`/system/fonts/NotoSansSymbols-Regular-Subsetted.ttf` so the sticker picker's
backspace matches native text. Both source fonts use 2048 units per em and the
same vertical metrics; the original 124 character mappings, outlines, and
advances are preserved.

It provides monochrome outline glyphs for Unicode symbols such as coffee,
heart, and backspace that are not present in Google Sans. Color emoji fonts use
bitmap tables that stb_truetype does not rasterize, so this fallback is limited
to outline symbols.

Noto Fonts project: https://github.com/notofonts/noto-fonts
License: SIL Open Font License 1.1; see NotoSansSymbols-LICENSE.
