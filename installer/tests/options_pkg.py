#!/usr/bin/env python3
"""A WaveX Mini package with build options, for the tests only (never shipped, never flashed to a radio).

usage: python3 -I tests/options_pkg.py REAL.wxmini OUT.wxmini [--tx-default 0|1] [--version V]
                                       [--bad crc|twice|none|nodecl|misaligned|notbuilt|format|sendson]
Takes a real package and writes an as-built WAVEX-OPTIONS/1 block (the WaveX Mini repo's docs/BUILD-OPTIONS.md, 128
bytes: magic, set 0, 0xFF for tx_range and home, zeros, a valid CRC-32 of bytes 0-123 at 124) into the first 4-byte
aligned run of filler bytes (0xFF) in its system part, adds an options list (apps and features), and updates the
app's SHA-256. The pinned core (app[0:0x5F00]), the size and the system header stay. --bad makes the broken variants: a
wrong CRC, the block twice, the list without a block, a block without the list, a block off its 4-byte alignment, a
block not as built (set 1), a newer format, a feature that transmits by itself starting On.
WaveX / wavexradio.com.
"""
import argparse
import base64
import hashlib
import json
import struct
import zlib

SYS_AT = 0x5F00
MAGIC = b'WAVEX-OPTIONS/1\0'
LEN = 128
APPS = [  # made up for the tests: ids, names and groups like the real list will have, one id past the first byte
    {'id': 0, 'name': 'Text', 'group': 'Radio', 'usual': True},
    {'id': 1, 'name': 'Scanner', 'group': 'Radio', 'usual': True},
    {'id': 2, 'name': 'FM radio', 'group': 'Radio', 'usual': True},
    {'id': 3, 'name': 'CW beacon', 'group': 'Radio', 'usual': False},
    {'id': 4, 'name': 'APRS', 'group': 'Radio', 'usual': False},
    {'id': 6, 'name': 'Spectrum', 'group': 'Tools', 'usual': True},
    {'id': 9, 'name': 'Direction finder', 'group': 'Tools', 'usual': False},
    {'id': 10, 'name': 'Repeater check', 'group': 'Tools', 'usual': False},
    {'id': 100, 'name': 'Games', 'group': 'Fun', 'usual': False},
]
FEATURES = [  # made up for the tests, in the shape the package will carry: switches, dropdowns, two that transmit
    {'id': 1, 'name': 'Dual watch', 'group': 'Receive', 'values': [['Off', 0], ['On', 1]], 'default': 1,
     'note': 'Listen on both sides at once.'},
    {'id': 2, 'name': 'Fast scan', 'group': 'Receive', 'values': [['Off', 0], ['On', 1]], 'default': 0,
     'note': 'Scanning looks only at the level until something is there.', 'experimental': True},
    {'id': 3, 'name': 'Key beep', 'group': 'Display', 'values': [['Off', 0], ['Quiet', 1], ['Loud', 2]], 'default': 1,
     'note': 'The beep at each key.'},
    {'id': 5, 'name': 'Backlight', 'group': 'Display', 'values': [['5 s', 5], ['10 s', 10], ['Always', 255]], 'default': 10,
     'note': 'How long the screen stays lit.'},
    {'id': 7, 'name': 'TEXT listening', 'group': 'Text', 'values': [['Off', 0], ['On', 1]], 'default': 1,
     'note': 'Shows TEXT messages heard on the channel.'},
    {'id': 8, 'name': 'Text receipts', 'group': 'Text', 'values': [['Off', 0], ['On', 1]], 'default': 0, 'sends': True,
     'note': 'a short receipt back to whoever sent you a TEXT message'},
    {'id': 9, 'name': 'CW beacon', 'group': 'Transmit', 'values': [['Off', 0], ['Every 10 min', 1], ['Every 30 min', 2]],
     'default': 0, 'sends': True, 'note': 'your call sign in Morse on the channel at that interval'},
]


def block(set_=0, tx=0xFF, home=0xFF, crc_ok=True):
    b = bytearray(LEN)
    b[0:16] = MAGIC
    b[16], b[17], b[18] = set_, tx, home
    crc = zlib.crc32(bytes(b[:124])) & 0xFFFFFFFF
    struct.pack_into('<I', b, 124, crc if crc_ok else crc ^ 1)
    return bytes(b)


def filler_runs(app):
    end = struct.unpack_from('<I', app, SYS_AT + 16)[0] - 0x01E00100
    i, out = SYS_AT + 64, []
    while i + LEN + 2 <= end:
        if i % 4 == 0 and app[i:i + LEN + 2] == b'\xff' * (LEN + 2):
            out.append(i)
            i += LEN + 4
        else:
            i += 1
    return out


def make(real, out, tx_default=0, version='0.1.9 (options test)', bad=None):
    pkg = json.load(open(real))
    app = bytearray(base64.b64decode(pkg['app']['base64']))
    core = hashlib.sha256(app[:SYS_AT]).hexdigest()
    runs = filler_runs(app)
    at = runs[0]
    if bad != 'none':
        if bad == 'misaligned':
            app[at + 2:at + 2 + LEN] = block()
        else:
            app[at:at + LEN] = block(set_=1 if bad == 'notbuilt' else 0, tx=1 if bad == 'notbuilt' else 0xFF,
                                     crc_ok=bad != 'crc')
        if bad == 'twice':
            app[runs[1]:runs[1] + LEN] = block()
    assert hashlib.sha256(app[:SYS_AT]).hexdigest() == core and len(app) == pkg['app']['size']
    pkg['app'].update(sha256=hashlib.sha256(bytes(app)).hexdigest(), base64=base64.b64encode(bytes(app)).decode())
    pkg['version'] = version
    if bad != 'nodecl':
        feats = json.loads(json.dumps(FEATURES))
        if bad == 'sendson':
            feats[5]['default'] = 1                      # Text receipts starting On: refused
        pkg['options'] = {'format': 'WAVEX-OPTIONS/2' if bad == 'format' else 'WAVEX-OPTIONS/1',
                          'txRangeDefault': tx_default, 'apps': APPS, 'features': feats}
    with open(out, 'w') as f:
        json.dump(pkg, f, indent=1)
    return at


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('real')
    ap.add_argument('out')
    ap.add_argument('--tx-default', type=int, default=0, choices=[0, 1])
    ap.add_argument('--version', default='0.1.9 (options test)')
    ap.add_argument('--bad', choices=['crc', 'twice', 'none', 'nodecl', 'misaligned', 'notbuilt', 'format', 'sendson'])
    a = ap.parse_args()
    print('options block at 0x%x' % make(a.real, a.out, a.tx_default, a.version, a.bad))
