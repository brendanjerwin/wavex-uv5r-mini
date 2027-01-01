#!/bin/sh
# WaveX Mini / wavexradio.com: build the screens on the PC (tests/host/ui_host.c), draw them, make a sheet, and a
# second one in the panel view (as the radio's own panel shows them).
set -e
cd "$(dirname "$0")/.."
H=build/hostinc
mkdir -p $H/bsp build/ui
cp src/open/board.h $H/board.h
cp tests/host/bsp/ac695n.h $H/bsp/ac695n.h
rm -f build/ui/*.ppm
CF="-DWX_PUBLIC=0 -O1 -g -Wall -Wextra -std=c11 -D_DEFAULT_SOURCE -DWX_HOST_TEXT_CHECK -I$H -Isrc/shim -Isrc/open -Isrc"
# the newer tool apps (src/wavex/uniq.h)
UNIQ="src/wavex/uniq.c src/wavex/qr.c src/wavex/share.c src/wavex/chcheck.c src/wavex/dfind.c src/wavex/wxtime.c src/wavex/rptchk.c src/wavex/rfi.c src/wavex/tmring.c src/wavex/tmach.c src/wavex/sat.c src/wavex/satdop.c"
# the signalling apps (src/wavex/sig.h; their stand-ins in tests/host/ui_sig.inc)
SIG="src/wavex/sig.c src/wavex/sigset.c src/wavex/sigtx.c src/wavex/mdc1200.c src/wavex/sig_signals.c src/wavex/sig_dtmf.c src/wavex/sig_aprs.c src/wavex/ax25.c src/wavex/aprs.c"
gcc $CF tests/host/ui_host.c src/wavex/gfx.c src/wavex/ui.c src/wavex/apps.c src/wavex/apps2.c src/wavex/assets.c src/wavex/util.c \
    src/wavex/mtap.c src/wavex/scope.c src/wavex/rptfind.c src/wavex/recent.c src/wavex/txp.c src/wavex/snake.c src/open/radio/tones.c \
    $UNIQ $(cat tests/host/apps3_sources.txt) $(cat tests/host/ext_sources.txt) src/wavex/zui.c src/wavex/zone.c src/wavex/wxj.c src/wavex/chrec.c $SIG -o build/ui_host
./build/ui_host build/ui ${UI_ONLY:-}
# SHARE's codes on the screens, read back (tests/qr_check.py: a strict reader and OpenCV's)
python3 -I tests/qr_check.py --screens build/ui
python3 tests/ui_sheet.py build/ui build/ui-sheet.png ${1:-3} ${2:-6}
# the panel view: the same screens as the radio's own panel shows them (tests/ui_sheet.py --panel), to judge them by
python3 tests/ui_sheet.py build/ui build/ui-panel-sheet.png ${1:-3} ${2:-6} --panel
