#!/bin/sh
# WaveX Mini CPS: every test. The cross-checks build the firmware's own code from this tree into /tmp and run it with no
# network (unshare -rn). NOE2E=1 leaves the browser out.
set -e
cd "$(dirname "$0")/.."
FW=$(cd ../.. && pwd)
X=/tmp/cmx; rm -rf $X && mkdir -p $X/hostinc/bsp
git -C "$FW" rev-parse --short HEAD > $X/fw.rev
cp $FW/src/open/board.h $X/hostinc/board.h && cp $FW/tests/host/bsp/ac695n.h $X/hostinc/bsp/ac695n.h
CF="-O1 -Wall -Wextra -std=c11 -D_DEFAULT_SOURCE -I$X/hostinc -I$FW/src/shim -I$FW/src/open -I$FW/src -I$FW/tests/host"
LINK=$(sed -n 's/^LINK="\(.*\)"$/\1/p' $FW/tests/run_host.sh | tr ' ' '\n' | sed "s#^#$FW/#" | tr '\n' ' ')
nice gcc $CF $FW/tests/host/prog_host.c $LINK -o $X/prog_host
nice gcc $CF -Wno-unused-function -Wno-unused-variable tests/xcheck/xx.c $(echo $LINK | tr ' ' '\n' | grep -v "/prog.c$") -o $X/xx
nice gcc $CF -DCHANNELS_HOST_TEST tests/xcheck/chx.c $FW/src/open/store/channels.c $FW/src/open/store/settings.c $FW/src/open/radio/tones.c -o $X/chx
python3 build.py "$@"
node tests/unit.test.mjs
node tests/xcheck.cjs $X/chx
node tests/xcheck_x.cjs $X/xx
node tests/prog_cross.cjs $X/prog_host
node tests/link_x.cjs $X/prog_host
[ -n "$NOE2E" ] || node tests/e2e.cjs
