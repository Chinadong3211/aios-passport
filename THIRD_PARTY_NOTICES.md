# Third-party notices

## FoloToy AI Passport

The BSP adaptation under `main/bsp/` and portions of the display/audio setup are based on
[FoloToy/ai-passport](https://github.com/FoloToy/ai-passport), licensed under the MIT License.
The full license text is in `licenses/FoloToy-LICENSE.txt`.

## Fonts

`main/fonts.c` and `main/icons.c` contain bitmap glyphs rasterized from:

- **Noto Sans CJK SC** — Copyright 2014-2021 Adobe (http://www.adobe.com/). Noto is a trademark of Google Inc. Licensed under the SIL Open Font License 1.1; see `licenses/OFL-NotoSansCJK.txt`.
- **Noto Sans Mono** — Copyright 2018 The Noto Project Authors. Licensed under the SIL Open Font License 1.1; see `licenses/OFL-NotoSansMono.txt`.

The font files themselves are not committed; `tools/fetch_fonts.sh` downloads them for regenerating the
bitmap files.

## Font bitmap data

The bitmap font data in `main/fonts.c` and the font-derived glyph portions of `main/icons.c` are
derived from Noto Sans CJK SC and Noto Sans Mono and are distributed under the SIL Open Font
License 1.1. The remaining project code is distributed under the MIT License in `LICENSE`.
The OFL license texts are in `licenses/OFL-NotoSansCJK.txt` and `licenses/OFL-NotoSansMono.txt`.

## ESP-IDF and managed components

The firmware uses ESP-IDF 5.5.3 and the Espressif `esp_codec_dev` managed component (version 1.6.2).
Both are distributed under the Apache License 2.0; see `licenses/Apache-2.0.txt`. ESP-IDF bundles
additional third-party components under their own licenses in the upstream ESP-IDF distribution.
These dependencies are not vendored in this repository; they are resolved by the ESP-IDF component
manager during a build.
