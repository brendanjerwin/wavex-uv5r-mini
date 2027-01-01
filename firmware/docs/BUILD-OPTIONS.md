# WaveX Mini build options (WAVEX-OPTIONS/1)

The installer's builder lets someone choose things before flashing: the TX range row preselected on the first-start
screen, their call sign, the home style, which apps show on the grid, and a set of feature switches (the radio's own
settings as they start out: dual watch, beeps, fast scan, TEXT listening, …). It writes them into one 128-byte block
inside the WaveX system image. Nothing is compiled in the browser: the block is patched in a copy of the
verified package, and every other byte must stay as the package's SHA-256 says.

## The block

Little-endian, 4-byte aligned, inside the system part of app.bin (at or after +0x5F00, so the pinned core
sha256(app[0:0x5F00]) is unchanged). The installer finds it by its magic, which must occur exactly once.

| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0 | 16 | magic | `WAVEX-OPTIONS/1` and a zero byte |
| 16 | 1 | set | 0: nothing chosen (all defaults); 1: the fields below were chosen by a builder |
| 17 | 1 | tx_range | the row preselected on the first-start TX range screen: 0 Ham + GMRS, 1 Full, 2 Listen only, 0xFF the build's own default |
| 18 | 1 | home | 0 normal, 1 simple, 0xFF the default |
| 19 | 1 | reserved | 0 |
| 20 | 10 | call | the call sign: A–Z, 0–9 and `/`, zero-padded; all zero = none |
| 30 | 1 | count | how many feature pairs follow (0–38) |
| 31 | 1 | reserved | 0 |
| 32 | 16 | apps_off | bit n (byte n / 8, bit n % 8) set: app n starts hidden from the grid; ids from the package's `options.apps` list |
| 48 | 76 | features | `count` pairs of (id, value), one byte each: a setting's id from the package's `options.features` list and the value it starts with; the rest zero |
| 124 | 4 | crc32 | IEEE CRC-32 (zlib's) of bytes 0–123; a wrong CRC means "no options" |

As built, the block holds the magic, `set` 0, 0xFF for tx_range and home, zeros elsewhere and a valid CRC.

## What the radio does with it

- Only at a first start (a new install, or after a settings reset): tx_range preselects a row on the TX range screen,
  which the user still confirms on the radio; home sets the home style; apps_off hides those apps (Settings shows them
  again); each feature pair sets that setting through the same code as its Settings row, with the same limits (an
  unknown id or a value that row doesn't offer is skipped). After that the radio's own settings win.
- Features that transmit by themselves (receipts, beacons, …) are offered only if their Settings row exists, start Off
  in the package's defaults, and are shown in the builder with what they send.
- The call sign is used by TEXT, CW BEACON and APRS while the radio's own call sign setting is empty.
- A block with a wrong CRC, an unknown value or `set` 0 changes nothing.
- The options never unlock anything the radio's own menus can't: the bands it may transmit on, the transmit gate, the
  time-out and every other safety rule are the same with or without them.

## What the package says

The `.wxmini` package carries `options`: `{"format": "WAVEX-OPTIONS/1", "txRangeDefault": 0|1, "apps": [{"id": n,
"name": "Text", "group": "Radio", "usual": true}, ...], "features": [{"id": n, "name": "Fast scan", "group": "Receive",
"values": [["Off", 0], ["On", 1]], "default": 1, "note": "one line", "experimental": false, "sends": false}, ...]}`, so
the installer draws the app list and the feature switches (grouped, with a note each, a "Reset to the defaults", and an
EXPERIMENTAL tag where set) from the package and never guesses ids.

## What the installer checks

1. The package as before: format, kind, size, SHA-256, the marker, the pinned core, the system header.
2. The magic occurs exactly once, inside the system part, 4-byte aligned.
3. After patching: only bytes inside that 128-byte block differ from the verified package app; the CRC is right.
4. Then the image is built from the person's own stock file and checked again before sending, as before.

WaveX / wavexradio.com
