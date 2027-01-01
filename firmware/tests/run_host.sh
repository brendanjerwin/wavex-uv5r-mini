#!/bin/sh
# WaveX Mini / wavexradio.com: build and run the host tests (gcc), then the cable cross-tests (node).
set -e
cd "$(dirname "$0")/.."
H=build/hostinc
rm -rf $H && mkdir -p $H/bsp
cp src/open/board.h $H/board.h            # next to the stand-in register header (tests/host/bsp/ac695n.h)
cp tests/host/bsp/ac695n.h $H/bsp/ac695n.h
CF="-O1 -g -Wall -Wextra -std=c11 -D_DEFAULT_SOURCE -I$H -Isrc/shim -Isrc/open -Isrc"
gcc $CF tests/host/radio_host.c src/wavex/radio.c src/wavex/util.c src/open/radio/tones.c -o build/radio_host
LINK="src/wavex/prog.c src/wavex/proglink.c src/wavex/fup.c src/wavex/ext.c src/wavex/zone.c src/wavex/wxj.c src/wavex/sigset.c src/wavex/txp.c src/wavex/util.c src/open/store/settings.c src/open/store/channels.c src/open/app/scratch.c src/open/radio/tones.c"
gcc $CF tests/host/prog_host.c $LINK -o build/prog_host
gcc $CF tests/host/phone_host.c src/wavex/phlink.c src/wavex/wxtime.c src/open/radio/rds.c $LINK -o build/phone_host
gcc $CF tests/host/update_host.c src/open/update/update.c src/open/app/scratch.c -o build/update_host
gcc $CF tests/host/batt_host.c src/wavex/battery.c -o build/batt_host
gcc $CF tests/host/vfo_host.c src/wavex/util.c src/open/store/settings.c src/open/radio/tones.c -o build/vfo_host
gcc $CF tests/host/fm_host.c src/wavex/fm.c -o build/fm_host
gcc $CF -Wno-unused-function tests/host/scan_host.c src/wavex/smart.c -o build/scan_host
gcc $CF tests/host/txt_host.c src/wavex/txt.c src/wavex/txp.c -o build/txt_host
gcc $CF tests/host/air_host.c src/wavex/air.c src/wavex/txt.c src/wavex/aprs.c -o build/air_host
gcc $CF tests/host/qr_host.c src/wavex/qr.c -o build/qr_host
gcc $CF tests/host/tm_host.c src/wavex/tmring.c -o build/tm_host
gcc $CF tests/host/sat_host.c src/wavex/satdop.c -o build/sat_host -lm
gcc $CF tests/host/rds_host.c src/open/radio/rds.c src/wavex/wxtime.c src/wavex/util.c -o build/rds_host -lm
gcc $CF tests/host/tools_host.c src/wavex/mtap.c src/wavex/scope.c src/wavex/rptfind.c src/wavex/recent.c src/wavex/snake.c -o build/tools_host
# (0.1.2) the new apps' logic: their own program, so each branch's tests stay apart
gcc $CF tests/host/apps3_host.c $(cat tests/host/apps3_logic.txt) -o build/apps3_host
gcc $CF tests/host/fifopace_host.c src/wavex/ax25.c -o build/fifopace_host
gcc $CF tests/host/sig_host.c src/wavex/ax25.c src/wavex/aprs.c src/wavex/mdc1200.c src/wavex/sigset.c src/wavex/sigtx.c src/wavex/txp.c -o build/sig_host
# (0.2.0) can't talk?, doctor, the battery's time left, smart scan: their decisions
gcc $CF tests/host/core_host.c src/wavex/matchl.c src/wavex/docl.c src/wavex/blifel.c src/wavex/smart.c src/wavex/rptfind.c src/open/radio/tones.c -o build/core_host
# (0.2.0) Pictures, the voice, the weather warnings
gcc $CF -O2 -Wno-misleading-indentation tests/host/sstv_host.c src/wavex/sstv.c -lm -o build/sstv_host
gcc $CF -O2 tests/host/dacpace_host.c -o build/dacpace_host
gcc $CF tests/host/voice_host.c src/wavex/voice.c src/wavex/voicedata.c -o build/voice_host
gcc $CF tests/host/wx_host.c src/wavex/wxsame.c -o build/wx_host
# the programs built here (ours and Open UV-5R Mini's code) run without the network, as the project's rules ask
NET="unshare -rn"
echo "== radio logic (and 0.1.1's frequency snap through the gate)"; $NET ./build/radio_host
echo "== the VFOs through a power cycle: nothing past the stock record's 999.99999 MHz (review S4)"; $NET ./build/vfo_host
echo "== battery: empty"; $NET ./build/batt_host
echo "== the FM radio: on, off, the FM watch, PTT, seek, presets"; $NET ./build/fm_host
echo "== the scanner: a slow squelch, empty steps"; $NET ./build/scan_host
echo "== TEXT: every test vector, the link, the data transmit rules, the Morse ID"; $NET ./build/txt_host
echo "== 0.2.0: the names heard, a position in a text, the relay (stations, losses, limits)"; $NET ./build/air_host
echo "== typing, SCOPE, REPEATER FINDER, RECENT, SNAKE"; $NET ./build/tools_host
echo "== the FM radio's RDS: a station's signal made here, through the decoder: the name, RadioText, the clock time"; $NET ./build/rds_host
echo "== TIME MACHINE's store: NOR flash with power cuts (three runs), the space's owner, an empty battery"
for sd in 1 2 3; do $NET ./build/tm_host $sd | tail -1; done
echo "== SAT: the Doppler model against a satellite on a circular orbit, passes 5-90 degrees high"; $NET ./build/sat_host
echo "== SHARE: the QR encoder, every version, level and mask, read back by a strict reader and by OpenCV"
mkdir -p build/qr && $NET ./build/qr_host build/qr && $NET python3 -I tests/qr_check.py build/qr
echo "== the apps of 0.1.2: GAMES' logic, the kept scores"; $NET ./build/apps3_host
echo "== the channel editor's records, the zone table, the journal (power cuts at every step)"; $NET python3 -I tests/zones_check.py
echo "== FAST UPDATE: its updater, a power cut at every erase and program (one in 7 here; all of them: fup_host ... 1)"
g++ -O2 -std=c++17 -w -Itests/host/fup -Isrc/open -Isrc tests/host/fup_host.cpp -o build/fup_host
[ ! -f build/fup.bin ] || $NET ./build/fup_host - build/app.bin build/fup.bin 7
echo "== TEXT with the WaveX DM-32's and UV-32's own code (read from their trees, built in a scratch folder)"; ./tests/interop/run.sh | tail -1
echo "== the signalling apps: MDC-1200 (and tests/sig_wire.py, its second implementation), the rules for what they send"; $NET python3 -I tests/sig_wire.py >/dev/null && $NET ./build/sig_host
echo "== 1.0.6: the packet modem's buffer read on time, whatever the screen does"; $NET ./build/fifopace_host
echo "== CAN'T TALK?, DOCTOR, the battery's time left, SMART SCAN"; $NET ./build/core_host
# (0.1.1 review S1) the emulator's flashes come with the TX range chosen (Full, chosen for the tests), as a radio
# already set up; test_ext_first.bin hasn't one: the first start's TX range screen (tests/s_first.txt)
python3 -I tests/mk_test_ext.py build/test_ext.bin --range full >/dev/null
python3 -I tests/mk_test_ext.py build/test_ext_first.bin >/dev/null
python3 -I tests/mk_test_ext.py build/test_ext_tot.bin --set 0x05=1 --range full >/dev/null
python3 -I tests/mk_test_ext.py build/test_ext_bcl.bin --set 0x0F=1 --set 0x04=0 --limits --range full >/dev/null
python3 -I tests/mk_test_ext.py build/test_ext_full.bin --limits --range full >/dev/null
python3 -I tests/mk_wrap_ext.py build/test_ext_wrap.bin >/dev/null   # (0.1.1 review B1) a VFO split that would wrap
python3 -I tests/mk_test_ext.py build/test_ext_text.bin --range full --text N0CALL,receipts --x quiet=1 >/dev/null   # (0.2) Text set up
python3 -I tests/mk_test_ext.py build/test_ext_gmrs.bin --range full --text N0CALL,receipts,gmrs >/dev/null   # (0.2) and GMRS send On
# (0.2.0) the name tag, the relay, a position: a name set (the tag still off), dual watch off
python3 -I tests/mk_test_ext.py build/test_ext_air.bin --range full --set 0x04=0 --text N0CALL,gmrs --x quiet=1,name=ALEX,pos=1 >/dev/null
# (0.1.2) the signalling apps' runs: TEXT's settings in it (the made-up call N0CALL, listening in the background)
python3 -I tests/sig_wire.py --ext build/test_ext.bin build/test_ext_sig.bin
echo "== PICTURES: Robot 36 made into sound and read by a decoder of the test's own"; $NET ./build/sstv_host
echo "== the FM radio's sound: a reserve in the DAC's ring"; $NET ./build/dacpace_host
echo "== the voice: every word through the radio's decoder"; $NET ./build/voice_host
echo "== WARNINGS: SAME headers as a modem may give them, with errors; noise"; $NET ./build/wx_host
echo "== cable programming: the installer's backup and restore"; $NET node tests/prog_cross.mjs
echo "== the WaveX programming commands (docs/CPS-LINK.md), over the cable and over the phone's link"; $NET node tests/link_cross.mjs
echo "== the phone page is what its sources make (its own test, in Chrome: node tests/phone_page.cjs)"; python3 -I web/phone/build.py --check
echo "== update mode: the installer's update session"; $NET node tests/update_cross.mjs
# (0.2.0) tests/s_simple.txt: simple mode on, channels 1, 3 and one that is empty, the code 1234, the card's lines
python3 -I tests/mk_gx.py build/test_ext.bin build/test_ext_simple.bin 16=1 18=1 19=2 20=3 21=4 22=w:0 24=w:2 26=w:500 164=s:ALEX_SAMPLE 188=s:CALL_555-0100
# tests/s_keys.txt: PTT B is DOCTOR; the side key SCAN; the light key held CAN'T TALK?; # the emergency card; smart scan on
python3 -I tests/mk_gx.py build/test_ext.bin build/test_ext_keys.bin 4=2 7=14 10=19 12=15 83=1
