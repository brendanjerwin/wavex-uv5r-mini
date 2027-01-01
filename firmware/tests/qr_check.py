#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: reads the QR codes the firmware's encoder made (tests/host/qr_host.c, and the SHARE
screens drawn by tests/ui_preview.sh) two ways, and checks they hold what was put in:
  - a strict reader of our own, written from the standard and not from the encoder: every function pattern where it
    belongs, the format information in both places a valid BCH word, the codewords read back in the zigzag and
    unmasked, every Reed-Solomon block with zero syndromes (not corrected: a single wrong module fails), byte mode,
    the terminator and the 0xEC 0x11 padding;
  - OpenCV's QR decoder (cv2.QRCodeDetector), as a phone would read it, for the text payloads.
Run with python3 -I.

    python3 -I tests/qr_check.py build/qr            # the encoder's codes (manifest.txt)
    python3 -I tests/qr_check.py --screens build/ui  # SHARE's screens (share-expect.txt)
"""
import os
import sys

import cv2
import numpy as np

TOTAL = {1: 26, 2: 44, 3: 70, 4: 100, 5: 134}
EC = {(1, 'L'): (7, 1), (1, 'M'): (10, 1), (2, 'L'): (10, 1), (2, 'M'): (16, 1), (3, 'L'): (15, 1), (3, 'M'): (26, 1),
      (4, 'L'): (20, 1), (4, 'M'): (18, 2), (5, 'L'): (26, 1), (5, 'M'): (24, 2)}


def gf_tables():
    exp, log = [0] * 512, [0] * 256
    x = 1
    for i in range(255):
        exp[i] = x
        log[x] = i
        x <<= 1
        if x & 0x100:
            x ^= 0x11D
    for i in range(255, 512):
        exp[i] = exp[i - 255]
    return exp, log


EXP, LOG = gf_tables()


def gmul(a, b):
    return 0 if a == 0 or b == 0 else EXP[LOG[a] + LOG[b]]


def syndromes_zero(block, nec):
    for i in range(nec):
        s = 0
        for c in block:                      # Horner at alpha^i
            s = gmul(s, EXP[i]) ^ c
        if s:
            return False
    return True


def format_word(ecl, mask):
    d = {'L': 1, 'M': 0, 'Q': 3, 'H': 2}[ecl] << 3 | mask
    r = d << 10
    for i in range(14, 9, -1):               # polynomial division by 0x537
        if r & (1 << i):
            r ^= 0x537 << (i - 10)
    return ((d << 10) | r) ^ 0x5412


def mask_fn(m, r, c):                        # r: row (y), c: column (x)
    return [(r + c) % 2 == 0, r % 2 == 0, c % 3 == 0, (r + c) % 3 == 0, (r // 2 + c // 3) % 2 == 0,
            (r * c) % 2 + (r * c) % 3 == 0, ((r * c) % 2 + (r * c) % 3) % 2 == 0,
            ((r + c) % 2 + (r * c) % 3) % 2 == 0][m]


def strict_read(M):
    """M[r][c] booleans (dark). Returns (version, ecl, mask, payload bytes) or raises ValueError."""
    n = len(M)
    v = (n - 17) // 4
    if n != 17 + 4 * v or not 1 <= v <= 5:
        raise ValueError('size %d' % n)
    func = [[False] * n for _ in range(n)]

    def expect(r, c, dark, what):
        if M[r][c] != dark:
            raise ValueError('%s wrong at row %d col %d' % (what, r, c))
        func[r][c] = True

    # finders with their separators
    for (r0, c0) in ((0, 0), (0, n - 7), (n - 7, 0)):
        for dr in range(-1, 8):
            for dc in range(-1, 8):
                r, c = r0 + dr, c0 + dc
                if 0 <= r < n and 0 <= c < n:
                    ring = max(abs(dr - 3), abs(dc - 3))
                    expect(r, c, ring in (0, 1, 3), 'finder')
    # timing
    for i in range(8, n - 8):
        expect(6, i, i % 2 == 0, 'timing row')
        expect(i, 6, i % 2 == 0, 'timing column')
    # alignment (versions 2-5: one, at n-7)
    if v >= 2:
        a = n - 7
        for dr in range(-2, 3):
            for dc in range(-2, 3):
                expect(a + dr, a + dc, max(abs(dr), abs(dc)) != 1, 'alignment')
    expect(n - 8, 8, True, 'dark module')
    # format information, both copies
    f1 = [(8, i) for i in range(6)] + [(8, 7), (8, 8), (7, 8)] + [(14 - i, 8) for i in range(9, 15)]
    f2 = [(n - 1 - i, 8) for i in range(8)] + [(8, n - 15 + i) for i in range(8, 15)]
    # (as (column, row) pairs: bit i of the word)
    def word(pos):
        w = 0
        for i, (c, r) in enumerate(pos):
            func[r][c] = True
            if M[r][c]:
                w |= 1 << i
        return w
    w1, w2 = word(f1), word(f2)
    found = None
    for ecl in 'LMQH':
        for m in range(8):
            if format_word(ecl, m) == w1:
                found = (ecl, m)
    if not found or w1 != w2:
        raise ValueError('format information %04x / %04x' % (w1, w2))
    ecl, mask = found
    if ecl not in 'LM':
        raise ValueError('level %s' % ecl)
    # the codewords in the zigzag, unmasked
    bits = []
    right = n - 1
    while right >= 1:
        if right == 6:
            right = 5
        for vert in range(n):
            for j in range(2):
                c = right - j
                upward = ((right + 1) & 2) == 0
                r = n - 1 - vert if upward else vert
                if not func[r][c]:
                    bits.append(int(M[r][c]) ^ int(mask_fn(mask, r, c)))
        right -= 2
    total = TOTAL[v]
    if len(bits) != total * 8 + (0 if v == 1 else 7):
        raise ValueError('%d data modules' % len(bits))
    cw = [int(''.join(map(str, bits[i * 8:i * 8 + 8])), 2) for i in range(total)]
    nec, nb = EC[(v, ecl)]
    nd = total - nec * nb
    per = nd // nb
    blocks = [[] for _ in range(nb)]
    k = 0
    for i in range(per):
        for b in range(nb):
            blocks[b].append(cw[k])
            k += 1
    for i in range(nec):
        for b in range(nb):
            blocks[b].append(cw[k])
            k += 1
    for b in blocks:
        if not syndromes_zero(b, nec):
            raise ValueError('Reed-Solomon block not clean')
    data = [x for b in blocks for x in b[:per]]
    s = ''.join('{:08b}'.format(x) for x in data)
    if s[:4] != '0100':
        raise ValueError('mode %s' % s[:4])
    ln = int(s[4:12], 2)
    payload = bytes(int(s[12 + 8 * i:20 + 8 * i], 2) for i in range(ln))
    rest = s[12 + 8 * ln:]
    term = min(4, len(rest))
    if rest[:term] != '0' * term:
        raise ValueError('terminator')
    pos = 12 + 8 * ln + term
    pad_to = (pos + 7) // 8 * 8
    if s[pos:pad_to] != '0' * (pad_to - pos):
        raise ValueError('bit padding')
    for i, x in enumerate(data[pad_to // 8:]):
        if x != (0xEC if i % 2 == 0 else 0x11):
            raise ValueError('pad codeword %02x' % x)
    return v, ecl, mask, payload


def modules_from_pgm(path, border=4, scale=4):
    img = cv2.imread(path, cv2.IMREAD_GRAYSCALE)
    n = img.shape[0] // scale - 2 * border
    return [[img[(r + border) * scale + scale // 2, (c + border) * scale + scale // 2] < 128 for c in range(n)]
            for r in range(n)], img


def opencv_read(img, fx=2):
    """what OpenCV's two QR readers make of it: the classic one and the newer one (its finder search with ArUco's
    methods)"""
    big = cv2.resize(img, None, fx=fx, fy=fx, interpolation=cv2.INTER_NEAREST)
    return cv2.QRCodeDetector().detectAndDecode(big)[0], cv2.QRCodeDetectorAruco().detectAndDecode(big)[0]


def check_codes(d):
    fails = n = cv = 0
    best_mask = set(open(os.path.join(d, 'best.txt')).read().split())
    for line in open(os.path.join(d, 'manifest.txt')):
        name, ver, ecl, mask, hexd = line.split()
        want = bytes.fromhex(hexd)
        M, img = modules_from_pgm(os.path.join(d, name))
        try:
            got = strict_read(M)
            if got != (int(ver), ecl, int(mask), want):
                print('FAIL %s: read %s, expected %s-%s mask %s %r' % (name, got[:3], ver, ecl, mask, want))
                fails += 1
        except ValueError as e:
            print('FAIL %s: %s' % (name, e))
            fails += 1
        if all(32 <= b < 127 for b in want):  # OpenCV gives text: the printable payloads
            # the codes the firmware makes (the best mask): both OpenCV readers; a mask forced for the test (some
            # make finder-like shapes, which is why the encoder scores them): at least one of them
            t = opencv_read(img)
            best = name in best_mask
            if (t[0] != want.decode() or t[1] != want.decode()) if best else want.decode() not in t:
                print('FAIL %s: OpenCV read %r, expected %r' % (name, t, want.decode()))
                fails += 1
            cv += 1
        n += 1
    print(('FAILED %d of %d' % (fails, n)) if fails else
          'ok   %d codes read back exactly by the strict reader (format, patterns, RS syndromes, padding), %d by OpenCV'
          % (n, cv))
    return fails


def check_screens(d):
    """SHARE's screens: the 128 x 128 picture as the panel shows it, read by OpenCV and by the strict reader (the
    module size and position found from the finder in the top left)"""
    fails = 0
    for line in open(os.path.join(d, 'share-expect.txt')):
        name, url = line.split(None, 1)
        url = url.strip()
        raw = open(os.path.join(d, name + '.ppm'), 'rb').read()
        px = np.frombuffer(raw[raw.index(b'255\n') + 4:], dtype=np.uint8).reshape(128, 128, 3)
        grey = px.mean(axis=2).astype(np.uint8)
        dark = grey < 128
        ys, xs = np.nonzero(dark)
        x0, y0, x1, y1 = xs.min(), ys.min(), xs.max(), ys.max()
        # the finder's top left run of dark gives the module size (7 modules wide)
        run = 0
        while dark[y0, x0 + run]:
            run += 1
        mod = run // 7
        n = (x1 - x0 + 1) // mod
        M = [[bool(dark[y0 + r * mod + mod // 2, x0 + c * mod + mod // 2]) for c in range(n)] for r in range(n)]
        border_ok = x0 >= 2 * mod and y0 >= 2 * mod and 127 - x1 >= 2 * mod and 127 - y1 >= 2 * mod
        light = grey[max(0, y0 - 2 * mod):y0, x0:x1 + 1].min() > 200 if y0 >= 1 else False
        try:
            v, ecl, mask, payload = strict_read(M)
            ok = payload.decode() == url
        except ValueError as e:
            ok, v, ecl = False, 0, '?'
            print('FAIL %s: %s' % (name, e))
        t1, t2 = opencv_read(grey, 4)
        text = t1 if t1 == t2 else (t1, t2)
        if not ok or text != url or mod < 3 or not border_ok or not light:
            print('FAIL %s: strict %s, OpenCV %r, module %d px, border %s, expected %r' % (
                name, ok, text, mod, border_ok and light, url))
            fails += 1
        else:
            print('ok   %s: version %d-%s, %d px a module, read by both: %s' % (name, v, ecl, mod, url))
    return fails


if __name__ == '__main__':
    if sys.argv[1] == '--screens':
        sys.exit(1 if check_screens(sys.argv[2]) else 0)
    sys.exit(1 if check_codes(sys.argv[1]) else 0)
