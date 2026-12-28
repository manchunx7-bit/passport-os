#!/usr/bin/env bash
set -euo pipefail

# 生成本机工作区版本的 buddy_font_16.c (原 gen_buddy_font.sh 写死了 WSL 路径)。
# 用法: bash main/fonts/gen_buddy_font_local.sh
cd "$(dirname "$0")/../.."
PROJ="$PWD"
OTF="$PROJ/managed_components/lvgl__lvgl/scripts/built_in_font/SourceHanSansSC-Normal.otf"
OUT="$PROJ/main/fonts/buddy_font_16.c"

BASE_SYMBOLS=$(cat "$PROJ/main/fonts/buddy_16_symbols.txt")
NAME_SYMBOLS=$(cat "$PROJ/main/fonts/buddy_16_name_symbols.txt")
CITY_SYMBOLS=$(cat "$PROJ/main/fonts/city_symbols.txt")
CHAT_SYMBOLS=$(cat "$PROJ/main/fonts/buddy_16_chat_symbols.txt")
SYMBOLS="${BASE_SYMBOLS}${NAME_SYMBOLS}${CITY_SYMBOLS}${CHAT_SYMBOLS}"

echo "=== Generating buddy_font_16.c ==="
echo "OTF: $OTF"
echo "chars: ${#SYMBOLS}"

npx --yes lv_font_conv \
  --font "$OTF" \
  --range 0x20-0x7e \
  --symbols "$SYMBOLS" \
  --size 16 --bpp 2 --format lvgl --no-compress --no-prefilter --no-kerning \
  --lv-include lvgl.h --lv-font-name buddy_font_16 \
  -o "$OUT"

echo "Done: $(ls -lh "$OUT")"
