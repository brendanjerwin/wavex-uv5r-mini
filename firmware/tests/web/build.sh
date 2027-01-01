#!/bin/sh
# the browser emulator: build/web/wavex-mini.wasm (python3 -m ziglang: zig's clang with WASI's C library). A public build.
cd "$(dirname "$0")/../.." || exit 1
mkdir -p build/web
UNIQ=$(grep -m1 "^UNIQ=" tests/ui_preview.sh | sed 's/^UNIQ=//; s/"//g')
SIG=$(grep -m1 "^SIG=" tests/ui_preview.sh | sed 's/^SIG=//; s/"//g')
python3 -m ziglang cc --target=wasm32-wasi -O2 -s -fno-sanitize=undefined -mexec-model=reactor -D_DEFAULT_SOURCE -DWX_HOST_TEXT_CHECK -DWX_PUBLIC=1 \
  -I"$(pwd)" -Isrc/shim -Isrc/open -Isrc tests/web/web.c src/wavex/gfx.c src/wavex/ui.c src/wavex/apps.c src/wavex/apps2.c \
  src/wavex/assets.c src/wavex/util.c src/wavex/mtap.c src/wavex/scope.c src/wavex/rptfind.c src/wavex/recent.c src/wavex/txp.c \
  src/wavex/snake.c src/open/radio/tones.c $UNIQ $(cat tests/host/apps3_sources.txt) $(cat tests/host/ext_sources.txt) src/wavex/zui.c src/wavex/zone.c \
  src/wavex/wxj.c src/wavex/chrec.c $SIG -o build/web/wavex-mini.wasm
