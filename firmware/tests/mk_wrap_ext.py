#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: a test flash with stock's VFO log holding a split that would wrap (the 0.1.1 review's
B1): VFO A at FREQ (10 Hz, default 19.995 MHz) with shift - and an offset of OFFSET (default 20.000 MHz, more than the
frequency: FREQ - OFFSET goes below 0 Hz), wide; VFO B 446.00625 narrow. Sample data only.

    python3 tests/mk_wrap_ext.py OUT.bin [FREQ OFFSET [n]]"""
import sys


def crc16(b):
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021) if c & 0x8000 else c << 1
            c &= 0xFFFF
    return c


def vfo(f10, off10, shift, narrow):
    r = bytearray(32)
    r[0:8] = bytes(int(d) for d in '%08d' % f10)              # MMM.MMMMM, one digit a byte
    r[14] = (2 if shift < 0 else 1 if shift > 0 else 0) << 5
    r[16] = 1                                                 # Low
    r[17] = 0x40 if narrow else 0
    r[19] = 4
    r[20:27] = bytes(int(d) for d in '%07d' % (off10 // 10))  # MMM.MMMM
    r[29] = r[30] = r[31] = 0xFF
    return bytes(r)


ext = bytearray(b'\xFF' * 0x200000)
slot = vfo(int(sys.argv[2]) if len(sys.argv) > 2 else 1999500, int(sys.argv[3]) if len(sys.argv) > 3 else 2000000, -1,
           len(sys.argv) > 4 and sys.argv[4] == 'n') + vfo(44600625, 500000, 0, True)
c = crc16(slot)
ext[0x8010:0x8010 + 0x42] = slot + bytes([c & 0xFF, c >> 8])
open(sys.argv[1], 'wb').write(ext)
print('wrote', sys.argv[1])
