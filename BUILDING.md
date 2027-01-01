# Building

You don't need to build anything to use WaveX: the [installer](https://wavexradio.com/uv5rmini/install) has it all. This is for people who want to change it.

## What is where

| Folder | What |
|---|---|
| `firmware/src/wavex` | WaveX Mini: the radio logic, screens and apps |
| `firmware/src/open` | Open UV-5R Mini's core, drivers and stores |
| `firmware/web/cps` | the WaveX CPS (one offline HTML file) |
| `firmware/web/phone` | the phone page |
| `firmware/tests` | host tests, the screens drawn on a PC, the browser emulator |
| `firmware/docs` | the cable and Bluetooth protocols, TEXT's relay and receipts, build options |
| `installer` | the one-file installer page |
| `releases` | the firmware package |

## The firmware

You need Python 3, the pi32v2 LLVM toolchain (23.1.8-1) and JieLi's br23 libraries (`cpu/br23/liba` of [fw-AC63_BT_SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK)). Open UV-5R Mini's README says where the toolchain comes from.

```sh
cd firmware
PI32V2_TOOLS=<toolchain>/bin WX_JIELI=<sdk>/cpu/br23/liba python3 build.py
python3 tools/mkpkg.py          # build/WaveX-Mini-1.0.7.wxmini
```

`build/app.bin` of 1.0.7 has SHA-256 `87b9b2a81b55a0c6148b91bc140b44f1d470d268722f208770f618c97b2895a9`.

## The CPS, the emulator and the installer

```sh
cd firmware
pip install ziglang             # builds the screens for the browser
python3 web/cps/build.py --wasm # web/cps/dist
sh tests/web/build.sh           # build/web/wavex-mini.wasm
cd ../installer
python3 -I tools/build.py ../firmware/build/WaveX-Mini-1.0.7.wxmini
```

## Tests

`sh tests/run_host.sh` and `sh tests/ui_preview.sh` in `firmware`, `sh web/cps/tests/run_all.sh` for the CPS, `node tests/run.mjs` in `installer`. A few need your own copy of Baofeng's stock file or Open UV-5R Mini's emulator; they say so.

## Before you flash your own build

Use a radio you can spare, keep a backup, and leave the core (the first 0x5F00 bytes of `app.bin`) alone: it holds the update mode that gets a radio back. Never write the calibration.
