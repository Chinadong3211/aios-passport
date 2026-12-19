#!/bin/bash
# Download the OFL-licensed Noto fonts used to regenerate main/fonts.c and main/icons.c.
# Optional: GH_PROXY=https://gh-proxy.com/ ./tools/fetch_fonts.sh
set -euo pipefail
cd "$(dirname "$0")"
BASE="${GH_PROXY:-}"
mkdir -p fonts
CN="fonts/NotoSansCJKsc-Regular.otf"
MONO="fonts/NotoSansMono-Regular.ttf"
curl -fL --retry 3 -C - -o "$CN" "${BASE}https://raw.githubusercontent.com/notofonts/noto-cjk/main/Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Regular.otf"
curl -fL --retry 3 -C - -o "$MONO" "${BASE}https://raw.githubusercontent.com/notofonts/noto-fonts/main/hinted/ttf/NotoSansMono/NotoSansMono-Regular.ttf"
echo "Fonts downloaded to tools/fonts/."
