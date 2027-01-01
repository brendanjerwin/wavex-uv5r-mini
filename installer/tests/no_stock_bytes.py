#!/usr/bin/env python3
"""No stock bytes in what we ship: scan files for any 64-byte window of Baofeng's stock file.

usage: python3 -I tests/no_stock_bytes.py STOCK.ufw [PATH ...]      (default PATH: dist/)
Every 64-byte window of the stock file is looked for in every file under the paths, raw and as base64 (the stock
file's base64 at all three byte alignments: the way binary would sit in a page). Windows that are filler (fewer than
16 different byte values, such as runs of 0xFF) are left out: they say nothing about where bytes came from. A self-test
first plants a window in memory and checks it is found, raw and as base64. Exit 1 if any stock window is found.
The stock file stays where it is; nothing is written. WaveX / wavexradio.com.
"""
import base64
import os
import sys

W = 64
MIN_DISTINCT = 16
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def windows(stock):
    raw, b64 = set(), set()
    for i in range(len(stock) - W + 1):
        w = stock[i:i + W]
        if len(set(w)) >= MIN_DISTINCT:
            raw.add(w)
    for j in range(3):                                  # a base64 copy starting at any byte lines up with one of these
        t = base64.b64encode(stock[j:])
        for p in range(0, len(t) - W + 1, 4):
            w = t[p:p + W]
            if len(set(w)) >= MIN_DISTINCT:
                b64.add(w)
    return raw, b64


def scan(data, raw, b64):
    """First (offset, 'raw' | 'base64') of a stock window in data, or None."""
    for i in range(len(data) - W + 1):
        w = data[i:i + W]
        if w in raw:
            return i, 'raw'
        if w in b64:
            return i, 'base64'
    return None


def files(paths):
    for p in paths:
        if os.path.isdir(p):
            for d, dirs, names in os.walk(p):
                dirs[:] = sorted(x for x in dirs if x != '.git')
                for n in sorted(names):
                    yield os.path.join(d, n)
        elif os.path.isfile(p):
            yield p
        else:
            raise SystemExit('no such file or folder: ' + p)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    stock = open(sys.argv[1], 'rb').read()
    paths = sys.argv[2:] or [os.path.join(ROOT, 'dist')]
    raw, b64 = windows(stock)
    print('stock file: %d bytes; %d raw and %d base64 windows of %d bytes to look for' % (len(stock), len(raw), len(b64), W))
    # self-test, in memory: a planted window is found raw and as base64; filler alone is not
    k = next(i for i in range(0x1000, len(stock) - W) if stock[i:i + W] in raw)
    pad = os.urandom(301)
    ok = (scan(pad + stock[k:k + W] + pad, raw, b64) == (301, 'raw')
          and scan(pad + base64.b64encode(os.urandom(2) + stock[k:k + 200]) + pad, raw, b64) is not None
          and scan(b'\xff' * 4096 + b'\x00' * 4096 + b'/' * 4096 + b'A' * 4096, raw, b64) is None
          and len(raw) > len(stock) // 2)
    print(('ok   ' if ok else 'FAIL ') + 'self-test: a planted stock window is found (raw and base64); filler is not')
    found, n, total = [], 0, 0
    for f in files(paths):
        data = open(f, 'rb').read()
        n += 1
        total += len(data)
        hit = scan(data, raw, b64)
        if hit:
            found.append((f, hit))
            print('FAIL %s: a stock window (%s) at byte %d' % (f, hit[1], hit[0]))
    print(('ok   ' if not found else 'FAIL ') + '%d file(s), %d bytes scanned: %s' % (
        n, total, 'no stock bytes' if not found else '%d with stock bytes' % len(found)))
    sys.exit(0 if ok and not found and n else 1)


if __name__ == '__main__':
    main()
