# MiSans body fonts

MiSans Fonts, designed by Beijing Xiaomi Mobile Software Co., Ltd. and Hanyi
Fonts, can be supplied as local body font overrides.

Project and license: https://hyperos.mi.com/font/en/download

Official font package: https://hyperos.mi.com/font-download/MiSans.zip

Local builds can package the full, unmodified static TrueType faces at
`app/src/main/assets/body.ttf` and `body_bold.ttf`. The fonts retain all glyphs,
TrueType hinting, kerning, and OpenType positioning data. See the accompanying
`MiSans-LICENSE` for license terms.

| Asset | Face | Internal version | SHA-256 |
| --- | --- | --- | --- |
| `body.ttf` | MiSans Regular | 4.009 | `9c120f0a849bc0aa5048daae2a3c0f6eecd828b5b33fce682a9622833f5feea6` |
| `body_bold.ttf` | MiSans Bold | 4.009 | `d0c1d327952ed935e86fb78a97a6c182b44f2c2b08777326786b1f8b26d1fe1e` |

Both files carry the embedded notice Copyright © 2020–2025 Beijing Xiaomi
Mobile Software Co., Ltd. All Rights Reserved.

Android `Paint` and `StaticLayout` measurements at the reference density
2.8125 and font scale 0.9 confirm the Regular face's hinted advances. At 14sp,
its 35.4375px size has integer ascent 37px and descent 10px.
