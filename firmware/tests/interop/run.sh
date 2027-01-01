#!/bin/sh
# WaveX Mini / wavexradio.com: TEXT with the WaveX DM-32 1.7's and UV-32 9.2b's own code (tests/interop/interop.c).
# Their trees are only read: WX_DM32_SRC (the DM-32's src/, with wxtext.c) and WX_UV32_BODY (the UV-32's fw/body.c),
# by default beside this one (../../work/dm170/src, ../../work/uv32-92/fw/body.c); skipped when they are not there.
# Built and run in a scratch folder (deleted after), without the network, as the project's rules ask.
set -e
H=$(cd "$(dirname "$0")/../.." && pwd)
DM=${WX_DM32_SRC:-$H/../../work/dm170/src}
UV=${WX_UV32_BODY:-$H/../../work/uv32-92/fw/body.c}
if [ ! -f "$DM/wxtext.c" ] || [ ! -f "$UV" ]; then
	echo "skipped: the DM-32 / UV-32 sources are not here (WX_DM32_SRC, WX_UV32_BODY)"
	exit 0
fi
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
cp "$DM/wxtext.c" "$DM/wxtext.h" "$DM/inbox.h" "$W/"
printf '#pragma once\n#include <string.h>\n' > "$W/mini.h"
python3 -I "$H/tests/interop/extract_uv32.py" "$UV" "$W/uv32.c"
gcc -O1 -w -c "$W/wxtext.c" -o "$W/wxtext.o"
gcc -O1 -w -c "$W/uv32.c" -o "$W/uv32.o"
# the Mini 0.1.9's own txt.c, from this repository's history (commit 92dd777), every name of it with old_ in front
OLD=
if git -C "$H" show 92dd777:src/wavex/txt.c > "$W/old_txt.c" 2>/dev/null; then
	mkdir "$W/old" "$W/old/wavex"
	git -C "$H" show 92dd777:src/wavex/txt.h > "$W/old/wavex/txt.h"
	gcc -O1 -w -std=c11 -fno-stack-protector -I"$W/old" -c "$W/old_txt.c" -o "$W/old_txt.o"
	objcopy --prefix-symbols=old_ "$W/old_txt.o"
	OLD="-DHAVE_OLD $W/old_txt.o"
fi
# the AR-5RM TEXT app's own receive code (Rust), when its source and rustc are here (WX_AR5RM_SRC: its logic.rs)
AR=${WX_AR5RM_SRC:-"/mnt/user-data/uploads/UV-5RM Custom Firmware/firmware-source/apps/textapp/src/logic.rs"}
if [ -f "$AR" ] && command -v rustc >/dev/null; then
	python3 -I "$H/tests/interop/extract_ar5rm.py" "$AR" "$W/ar5rm.rs"
	rustc --edition 2021 -O -C panic=abort --crate-type staticlib "$W/ar5rm.rs" -o "$W/libar5rm.a" 2>"$W/rustc.txt" || { cat "$W/rustc.txt"; exit 1; }
	OLD="$OLD -DHAVE_AR $W/libar5rm.a -lpthread -ldl"
else
	echo "(the AR-5RM app's source or rustc isn't here: that part is left out)"
fi
gcc -O1 -Wall -Wextra -std=c11 -I"$W" -I"$H/src" -o "$W/interop" "$H/tests/interop/interop.c" "$H/src/wavex/txt.c" \
    "$W/wxtext.o" "$W/uv32.o" $OLD
unshare -rn "$W/interop"
