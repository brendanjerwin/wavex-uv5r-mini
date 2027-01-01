#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: 0.2.0's settings record (src/wavex/ext.h WxX) put into a made-up external flash, for the
emulator's runs.

    python3 tests/mk_gx.py IN.bin OUT.bin OFFSET=VALUE ...       a byte; OFFSET=w:VALUE 16 bits; OFFSET=s:TEXT letters
"""
import sys
import zlib

ext = bytearray(open(sys.argv[1], 'rb').read())
r = bytearray(256)
r[0:3] = b'WX\x01'
r[18:22] = b'\xFF' * 4                    # no code
r[22:54] = b'\xFF' * 32                   # no channels in simple mode
for a in sys.argv[3:]:
    k, v = a.split('=', 1)
    k = int(k, 0)
    if v.startswith('w:'):
        r[k:k + 2] = int(v[2:], 0).to_bytes(2, 'little')
    elif v.startswith('s:'):
        t = v[2:].replace('_', ' ').encode()
        r[k:k + len(t)] = t
    else:
        r[k] = int(v, 0)
r[252:256] = zlib.crc32(r[:252]).to_bytes(4, 'little')
ext[0x1F9000:0x1FA000] = r + b'\xFF' * (4096 - 256)
open(sys.argv[2], 'wb').write(ext)
