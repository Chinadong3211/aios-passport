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

## ESP-IDF and managed components

The firmware uses ESP-IDF 5.5.3 and the Espressif `esp_codec_dev` managed component. Their licenses are
provided by their respective upstream distributions.
