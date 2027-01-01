#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: a made-up external flash for the emulator: a few sample channels in the stock record
layout (Open UV-5R Mini store/channels.h). Sample data only: no real radio's data.

    python3 tests/mk_test_ext.py OUT.bin [--set 0xNN=V ...]

--set writes a stock settings slot (the log at 0x9010, store/settings.h) with the stock defaults and these bytes
changed, e.g. --set 0x0F=1 (busy lock on), --set 0x05=1 (TX time-out 15 s), --set 0x04=0 (dual watch off).
--limits writes factory band limits at 0xF230 in the calibration's format (BCD MHz pairs at bytes 1-4, 6-9, 11-14 and
17-20), the usual ones for this model: 136-174, 400-520, 220-260, 350-355 (for TX range Full, 0.1.1).
--range full|ham|listen writes WaveX's own settings bytes in that slot too (store/settings.h ext, app.c load) with the
TX range chosen (0.1.1 review S1: the code and its complement), as a radio already set up: it starts on home, not on the
first start's TX range screen. Everything else in them is WaveX's default, and the layout byte is left 0, so the first
start's other rules still run (both sides on their VFO at Low; the time-out from stock's byte).
--text CALL[,receipts][,background][,gmrs] (0.2) writes a Text settings record (txtradio.c, the log at 0x1FF000) as a radio
whose Text was opened before: the receipts question answered, the call sign CALL, receipts / background listening on
when named (the made-up N0CALL in the tests).
--x KEY=V[,KEY=V] (0.2.0) writes 0.2.0's settings record (src/wavex/ext.h WxX, the log at 0x1F9000): quiet=1 (minutes before the
closing Morse ID), tag=0|1 (the name tag), name=ALEX, pos=1 (41.71000,-72.73000)."""
import sys
import zlib

def bcd(f10):
    s = '%08d' % f10
    return bytes(int(s[i:i + 2], 16) for i in (6, 4, 2, 0))   # little-endian BCD

def rec(name, rx, tx=None, rt=0, tt=0, low=False, narrow=False, scan=True):
    r = bytearray(b'\xFF' * 32)
    r[0:4] = bcd(rx)
    r[4:8] = b'\xFF' * 4 if tx == 0 else bcd(tx if tx else rx)
    r[8:10] = rt.to_bytes(2, 'little')
    r[10:12] = tt.to_bytes(2, 'little')
    r[12] = 0; r[13] = 0
    r[14] = 1 if low else 0
    r[15] = (0x40 if narrow else 0) | (0x04 if scan else 0)
    r[16:20] = b'\x00' * 4
    n = name.encode()[:12]
    r[20:32] = n + b'\x00' * (12 - len(n))
    return bytes(r)

ext = bytearray(b'\xFF' * 0x200000)
chans = [
    rec('CALL 2M', 14652000), rec('CALL 70CM', 44600000), rec('FRS 1', 46256250, narrow=True, low=True),
    rec('FRS 2', 46258750, narrow=True, low=True), rec('NOAA 1', 16255000, tx=0), rec('RPT TEST', 14700000, 14760000, 1000, 1000),
    rec('AIR TWR', 11810000, tx=0, scan=False), rec('GMRS 20', 46267500, 46767500, 1413, 1413),
]
for i, c in enumerate(chans):
    ext[i * 32:(i + 1) * 32] = c
# one more far down the list: a three-digit number and a name of the full 12 characters
ext[107 * 32:108 * 32] = rec('LONG NAME 12', 44912500, 44412500, 0, 0)


def crc16(b):            # CRC-16/XMODEM, as the stock logs
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021) if c & 0x8000 else c << 1
            c &= 0xFFFF
    return c


args = sys.argv[1:]
out = 'build/test_ext.bin'
sets = {}
rng = None
while args:
    a = args.pop(0)
    if a == '--limits':
        ext[0xF230:0xF230 + 21] = bytes([0x01, 0x01, 0x36, 0x01, 0x74, 0x01, 0x04, 0x00, 0x05, 0x20, 0x01,
                                         0x02, 0x20, 0x02, 0x60, 0x00, 0x01, 0x03, 0x50, 0x03, 0x55])
    elif a == '--range':
        rng = args.pop(0)
    elif a == '--text':
        f = args.pop(0).split(',')
        r = bytearray(b'\xFF' * 256)
        r[0:3] = b'WT\x01'
        r[3] = 64 | (1 if 'receipts' in f else 0) | (2 if 'background' in f else 0) | (32 if 'gmrs' in f else 0)   # asked, receipts, background, GMRS send
        r[4] = 0x57                      # the TEXT ID (odd)
        r[5] = 0
        r[6:8] = (-550).to_bytes(2, 'little', signed=True)
        r[8:20] = f[0].encode()[:10].ljust(12, b'\0')
        for q, t in enumerate(['OK', 'YES', 'NO', 'ON MY WAY', 'CALL ME', 'WHERE ARE YOU?', 'BACK SOON', '73']):
            r[20 + 25 * q:45 + 25 * q] = t.encode().ljust(25, b'\0')
        c = crc16(r[:254])
        r[254], r[255] = c & 0xFF, c >> 8
        ext[0x1FF000:0x1FF100] = r
    elif a == '--x':
        r = bytearray(256)
        r[0:3] = b'WX\x01'
        r[18:22] = b'\xff' * 4
        r[22:54] = b'\xff' * 32
        for kv in args.pop(0).split(','):
            k, v = kv.split('=')
            if k == 'quiet':
                r[89] = int(v)
            elif k == 'tag':
                r[56] = int(v)
            elif k == 'name':
                r[58:68] = v.encode()[:10].ljust(10, b'\0')
            elif k == 'pos':
                r[72:80] = (4171000).to_bytes(4, 'little', signed=True) + (-7273000).to_bytes(4, 'little', signed=True)
                r[80] = 1
        r[252:256] = zlib.crc32(r[:252]).to_bytes(4, 'little')
        ext[0x1F9000:0x1F9100] = r
    elif a == '--set':
        k, v = args.pop(0).split('=')
        sets[int(k, 0)] = int(v, 0)
    else:
        out = a
if sets or rng:
    slot = bytearray(0x60)
    for k, v in {0x00: 3, 0x01: 1, 0x03: 3, 0x04: 1, 0x05: 8, 0x06: 1, 0x0A: 1, 0x0F: 0, 0x10: 0, 0x17: 0, 0x18: 1,
                 0x1A: 0x11, 0x1B: 0, 0x21: 1}.items():       # the stock defaults (store/settings.c)
        slot[k] = v
    for k, v in sets.items():
        slot[k] = v
    if rng:
        code = {'ham': 0x6, 'listen': 0x3, 'full': 0xA}[rng]
        e = bytearray(30)
        e[0:2] = b'WX'
        e[9] = code << 4                 # the TX range code (app.c RANGE_CODE_*), PTT mode 0
        e[11] = 3 << 2                   # Mic gain 3
        e[12] = 10                       # volume
        e[13] = 1                        # scan resume: carrier
        e[15] = (~code & 0xF) << 4       # its complement
        slot[0x40:0x40 + 30] = e         # e[16] = 0: not layout 2
    c = crc16(slot[:0x5E])
    slot[0x5E], slot[0x5F] = c & 0xFF, c >> 8
    ext[0x9010:0x9010 + 0x60] = slot                         # slot 0: the header at 0x9000 is still all 0xFF
open(out, 'wb').write(ext)
print('wrote', len(chans) + 1, 'channels' + (', settings ' + ' '.join('%02X=%d' % kv for kv in sets.items()) if sets else '')
      + (', TX range ' + rng if rng else ''))
