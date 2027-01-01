#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: the screen's fonts, icons and boot art -> src/wavex/assets.c and src/wavex/assets.h.

    python3 tools/gen_assets.py [--preview build/assets-preview.png]

Fonts: Inter, (c) 2016 The Inter Project Authors (https://github.com/rsms/inter), under the SIL Open Font License 1.1
(tools/fonts/OFL.txt), from the @fontsource/inter 5.3.2 package (tools/fonts/*.woff, as published). FreeType renders
every glyph at the size the screen shows it (light hinting: edges snapped vertically only), 16 levels of coverage a
pixel. Digits are the font's tabular figures (zero.tf ...), so numbers line up; kerning pairs that come to a whole
pixel are kept (HarfBuzz reads them from the font). From 0.1.1, for the radio's panel (it blurs and crushes the grey
edges of small text): the sizes up to 10 px a weight heavier, and every size up to 11 px crisp: each glyph moved
sideways by up to 3/8 px to where its stems land on whole pixels (its advance kept), and its coverage stretched so
faint edges drop and stems are solid (crisp(), SHIFTS).

Icons: our own, drawn below as shapes on a 24-unit grid at 16 times the size, then averaged down to 16 levels; from
0.1.1 made crisp the same way (moved by up to 1/4 px to sit on the pixels, the coverage stretched), the simple ones a
little bolder on the tiles (BOLD), the busy ones simpler there.

Boot art: the WaveX logo (tools/art/wavex-logo-1000.png) scaled down here, the "WaveX" word set in
Inter Bold under it, on black; stored as a palette and runs.

Needs: fontTools, freetype-py, uharfbuzz, Pillow."""
import io
import math
import os
import sys

import freetype
import uharfbuzz as hb
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
FONTS = os.path.join(HERE, 'fonts')
BUILD = os.path.join(ROOT, 'build', 'fonts')
PRINT = ''.join(chr(c) for c in range(32, 127))
ELL = '\x7f'                     # the ellipsis is stored at 0x7F
MENU3 = '\x80'                   # the side key below B, marked with three lines: the font's own "=" with a third bar
UPTRI = '\x81'                   # the keypad's arrow keys: triangles, as printed on them
DNTRI = '\x82'                   # (Inter's latin files have no U+2261 or U+25B2 / U+25BC)
DRAWN = (ELL, MENU3, UPTRI, DNTRI)
GAMMA = 0.78                     # coverage^GAMMA: fuller edges (0.1.3: 0.86 -> 0.78, the panel crushes them)
# 0.1.1, crisper on the radio's panel (it blurs and crushes the grey fringe of anti-aliased text, see tests/ui_sheet.py
# --panel): coverage under LO is dropped and over HI is full, the rest stretched between, so stems are solid and the
# fringe thin; and each glyph is moved sideways by up to 3/8 px (its advance kept) to where its stems land on whole
# pixels, as hinting does vertically (FreeType's light hinting already puts the baseline and the x-height on pixels)
CRISP_LO, CRISP_HI = 0.20, 0.72      # (0.1.3) steeper: it still looked a bit blurry on the radio
SHIFTS = (0, -0.125, 0.125, -0.25, 0.25, -0.375, 0.375)

C, H = [], []                    # assets.c, assets.h
SIZES = {}


def ttf(weight):
    os.makedirs(BUILD, exist_ok=True)
    path = os.path.join(BUILD, 'inter-%d.ttf' % weight)
    src = os.path.join(FONTS, 'inter-latin-%d-normal.woff' % weight)
    if not os.path.exists(path) or os.path.getmtime(path) < os.path.getmtime(src):
        f = TTFont(src)
        f.flavor = None
        f.save(path)
    return path


def q4(v):
    a = (v / 255.0) ** GAMMA
    return max(0, min(15, int(a * 15 + 0.5)))


def crisp(v, lo=CRISP_LO, hi=CRISP_HI):
    """coverage 0-255 -> 0-1, stretched: under lo none, over hi full"""
    return max(0.0, min(1.0, (v / 255.0 - lo) / (hi - lo)))


def q4c(v, lo=CRISP_LO, hi=CRISP_HI):
    return max(0, min(15, int(crisp(v, lo, hi) ** GAMMA * 15 + 0.5)))


def sharpness(vals, lo=CRISP_LO, hi=CRISP_HI):
    """how much of the coverage sits in full pixels (1.0: all of it): sum c^2 / sum c"""
    s1 = s2 = 0.0
    for v in vals:
        c = crisp(v, lo, hi)
        s1 += c
        s2 += c * c
    return s2 / s1 if s1 else 0.0


def pack4(vals):
    out = bytearray()
    for i in range(0, len(vals), 2):
        hi = vals[i]
        lo = vals[i + 1] if i + 1 < len(vals) else 0
        out.append(hi << 4 | lo)
    return out


def carr(name, data, ctype='uint8_t', per=24):
    body = ',\n\t'.join(','.join(str(v) for v in data[i:i + per]) for i in range(0, len(data), per))
    return 'const %s %s[%d] = {\n\t%s\n};' % (ctype, name, len(data), body)


# ============================================================================================ fonts
def font(name, weight, px, chars, note, sharp=True, tall=1.0):
    """tall (0.2.0): stretched upwards by this much, for figures that fill the card without getting wider"""
    path = ttf(weight)
    face = freetype.Face(path)
    face.set_char_size(int(px * 64), 0, 72, 72)
    tt = TTFont(path)
    cmap = tt.getBestCmap()
    upem = tt['head'].unitsPerEm
    asc = (face.size.ascender + 32) >> 6
    desc = (-face.size.descender + 32) >> 6
    cap = int(round(tt['OS/2'].sCapHeight * px / upem))
    xh = int(round(tt['OS/2'].sxHeight * px / upem))
    codes = sorted(set(ord(c) for c in chars))
    first, last = codes[0], codes[-1]
    names = {'0': 'zero.tf', '1': 'one.tf', '2': 'two.tf', '3': 'three.tf', '4': 'four.tf', '5': 'five.tf',
             '6': 'six.tf', '7': 'seven.tf', '8': 'eight.tf', '9': 'nine.tf'}
    glyphs, bits, rows = [], bytearray(), []
    num = 0
    flags = freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_LIGHT
    for code in range(first, last + 1):
        ch = chr(code)
        if code not in codes:
            glyphs.append((0, 0, 0, 0, 0, 0))
            continue
        if ch in (UPTRI, DNTRI):
            # a filled triangle as wide as the capitals are high, its tip on a pixel centre, drawn at 16 times the size
            # and averaged down; centred on the middle of the lower-case height
            w = max(5, int(round(cap * 0.95)))
            w += 1 - w % 2
            h = max(3, int(round(w * 0.55)))
            big = Image.new('L', (w * 16, h * 16), 0)
            pts = [(0, h * 16), (w * 8, 0), (w * 16, h * 16)] if ch == UPTRI else [(0, 0), (w * 16, 0), (w * 8, h * 16)]
            ImageDraw.Draw(big).polygon(pts, fill=255)
            vals = [q4(v) for v in big.resize((w, h), Image.BOX).getdata()]
            x0, y0, adv = 1, -int(round(xh / 2 + h / 2)), w + 2
            glyphs.append((len(bits), w, h, x0, y0, adv))
            bits += pack4(vals)
            rows.append((ch, w, h, x0, y0, adv, vals))
            continue
        def load(dx):
            face.set_transform(freetype.Matrix(0x10000, 0, 0, int(0x10000 * tall)), freetype.Vector(int(round(dx * 64)), 0))
            if ch == MENU3:
                face.load_char('=', flags)
            elif ch in names:
                face.load_glyph(face.get_name_index(names[ch].encode()), flags)
            elif ch == ELL:
                face.load_char('\u2026', flags)
            else:
                face.load_char(ch, flags)
            g_ = face.glyph
            b_ = g_.bitmap
            raw_ = [b_.buffer[r * b_.pitch + c] for r in range(b_.rows) for c in range(b_.width)]
            return raw_, b_.width, b_.rows, g_.bitmap_left, g_.bitmap_top, (g_.advance.x + 32) >> 6
        # the sideways place where the stems sit on whole pixels (a shift has to beat no shift clearly to be taken)
        best = None
        for dx in (SHIFTS if sharp else (0,)):
            got = load(dx)
            sc = sharpness(got[0]) - (0 if dx == 0 else 0.02)
            if best is None or sc > best[0]:
                best = (sc, got)
        face.set_transform(freetype.Matrix(0x10000, 0, 0, 0x10000), freetype.Vector(0, 0))
        raw, w, h, left, top, adv = best[1]
        vals = [q4c(v) if sharp else q4(v) for v in raw]
        # trim empty rows and columns so the boxes are tight
        x0, y0 = left, -top
        if w and h:
            rows_ = [vals[r * w:(r + 1) * w] for r in range(h)]
            while rows_ and not any(rows_[0]):
                rows_.pop(0)
                y0 += 1
            while rows_ and not any(rows_[-1]):
                rows_.pop()
            if rows_:
                while not any(r[0] for r in rows_):
                    rows_ = [r[1:] for r in rows_]
                    x0 += 1
                while not any(r[-1] for r in rows_):
                    rows_ = [r[:-1] for r in rows_]
            if ch == MENU3 and rows_:
                # "=" is two bars with a gap: put the first bar and the gap in once more, keeping it centred
                bars, cur = [], []
                for r in rows_:
                    if any(r):
                        cur.append(r)
                    elif cur:
                        bars.append(cur)
                        cur = []
                if cur:
                    bars.append(cur)
                gap = len(rows_) - sum(len(b) for b in bars)
                blank = [[0] * len(rows_[0])]
                grown = bars[0] + blank * gap + rows_
                y0 -= (len(grown) - len(rows_)) // 2
                rows_ = grown
            h = len(rows_)
            w = len(rows_[0]) if rows_ else 0
            vals = [v for r in rows_ for v in r]
        if ch in names:
            num = max(num, adv)
        glyphs.append((len(bits), w, h, x0, y0, adv))
        bits += pack4(vals)
        rows.append((ch, w, h, x0, y0, adv, vals))
    assert len(bits) < 65536
    # kerning: pairs of letters and punctuation (figures are tabular, no kerning)
    blob = hb.Blob.from_file_path(path)
    hface = hb.Face(blob)
    hfont = hb.Font(hface)
    hfont.scale = (upem, upem)
    kern = []
    nominal = {}
    for code in codes:
        ch = chr(code)
        if ch in DRAWN or ch.isdigit() or ch == ' ':
            continue
        nominal[ch] = code
    for a in nominal:
        for b in nominal:
            buf = hb.Buffer()
            buf.add_str(a + b)
            buf.guess_segment_properties()
            hb.shape(hfont, buf, {'kern': True, 'liga': False, 'calt': False})
            pos = buf.glyph_positions
            infos = buf.glyph_infos
            if len(pos) != 2:
                continue
            gid = infos[0].codepoint
            base = tt['hmtx'][tt.getGlyphOrder()[gid]][0]
            k = (pos[0].x_advance - base) * px / upem
            kp = int(math.floor(k + 0.5)) if k > 0 else -int(math.floor(-k + 0.5))
            if kp:
                kern.append((ord(a) << 8 | ord(b), kp))
    kern.sort()
    n = name
    C.append('/* %s: Inter %d at %.1f px (%s) */' % (n, weight, px, note))
    C.append(carr(n + '_bits', bits))
    C.append('static const WxGlyph %s_g[%d] = {\n\t%s\n};' % (
        n, len(glyphs), ',\n\t'.join('{%d,%d,%d,%d,%d,%d}' % g for g in glyphs)))
    if kern:
        C.append(carr(n + '_kp', [k for k, _ in kern], 'uint16_t', 12).replace('const uint16_t', 'static const uint16_t'))
        C.append(carr(n + '_kv', [v for _, v in kern], 'int8_t').replace('const int8_t', 'static const int8_t'))
    C.append('const WxFont %s = { %s_g, %s_bits, %s, %s, %d, %d, %d, %d, %d, %d, %d, %d };' % (
        n, n, n, n + '_kp' if kern else '0', n + '_kv' if kern else '0', len(kern), first, last - first + 1,
        asc, asc + desc, cap, xh, num))
    H.append('extern const WxFont %s;   /* Inter %d, %.1f px: %s */' % (n, weight, px, note))
    SIZES[n] = len(bits) + len(glyphs) * 8 + len(kern) * 3
    return rows, asc, desc


# ============================================================================================ icons
SS = 16


class Pen:
    """Shapes on a 24-unit grid, drawn at SS times the target size."""

    def __init__(self, size, grid=24.0):
        self.size = size
        self.S = size * SS
        self.k = self.S / grid
        self.im = Image.new('L', (self.S, self.S), 0)
        self.d = ImageDraw.Draw(self.im)

    def p(self, x, y):
        return (x * self.k, y * self.k)

    def circle(self, cx, cy, r, v=255):
        x, y = self.p(cx, cy)
        R = r * self.k
        self.d.ellipse((x - R, y - R, x + R, y + R), fill=v)

    def ellipse(self, cx, cy, rx, ry, v=255):
        x, y = self.p(cx, cy)
        self.d.ellipse((x - rx * self.k, y - ry * self.k, x + rx * self.k, y + ry * self.k), fill=v)

    def ring(self, cx, cy, r, w, v=255):
        self.circle(cx, cy, r + w / 2, v)
        self.circle(cx, cy, r - w / 2, 0 if v else 255)

    def rrect(self, x0, y0, x1, y1, r, v=255):
        a, b = self.p(x0, y0)
        c, d = self.p(x1, y1)
        self.d.rounded_rectangle((a, b, c, d), radius=r * self.k, fill=v)

    def rrect_ring(self, x0, y0, x1, y1, r, w, v=255):
        self.rrect(x0 - w / 2, y0 - w / 2, x1 + w / 2, y1 + w / 2, r + w / 2, v)
        self.rrect(x0 + w / 2, y0 + w / 2, x1 - w / 2, y1 - w / 2, max(0.1, r - w / 2), 0 if v else 255)

    def poly(self, pts, v=255):
        self.d.polygon([self.p(x, y) for x, y in pts], fill=v)

    def line(self, pts, w, v=255, caps=True):
        P = [self.p(x, y) for x, y in pts]
        self.d.line(P, fill=v, width=max(1, int(round(w * self.k))), joint='curve')
        if caps:
            for (x, y) in (pts[0], pts[-1]):
                self.circle(x, y, w / 2, v)
            for (x, y) in pts[1:-1]:
                self.circle(x, y, w / 2, v)

    def arc(self, cx, cy, r, a0, a1, w, v=255, caps=True):
        """an arc of radius r (centre line) from a0 to a1 degrees (0 = east, clockwise, as on screen)"""
        n = max(8, int(abs(a1 - a0) / 3))
        outer, inner = [], []
        for i in range(n + 1):
            a = math.radians(a0 + (a1 - a0) * i / n)
            outer.append((cx + (r + w / 2) * math.cos(a), cy + (r + w / 2) * math.sin(a)))
            inner.append((cx + (r - w / 2) * math.cos(a), cy + (r - w / 2) * math.sin(a)))
        self.poly(outer + inner[::-1], v)
        if caps:
            for a in (a0, a1):
                t = math.radians(a)
                self.circle(cx + r * math.cos(t), cy + r * math.sin(t), w / 2, v)

    def mask(self):
        im = self.im.reduce(SS)
        return [q4(v) for v in im.tobytes()], im

    def crisp_mask(self, bold=0, align=True):
        """0.1.1: the icon made bolder by `bold` (1/16 px each side), put where its edges land on whole pixels (moved
        by up to 1/4 px each way), and its coverage stretched as the text's (crisp()): sharper on the radio's panel"""
        big = self.im.filter(ImageFilter.MaxFilter(2 * bold + 1)) if bold else self.im
        best = None
        for dx, dy in (((0, 0), (-4, 0), (4, 0), (0, -4), (0, 4), (-4, -4), (4, -4), (-4, 4), (4, 4)) if align else ((0, 0),)):
            moved = Image.new('L', big.size, 0)
            moved.paste(big, (dx, dy))
            small = moved.reduce(SS)
            sc = sharpness(small.tobytes(), ICON_LO, ICON_HI) - (0 if (dx, dy) == (0, 0) else 0.015)
            if best is None or sc > best[0]:
                best = (sc, small)
        small = best[1]
        return [q4c(v, ICON_LO, ICON_HI) for v in small.tobytes()], small


ICON_LO, ICON_HI = 0.22, 0.75    # (0.1.3) steeper; (0.1.1) the icons' coverage stretched as the text's, a little more
# made bolder on the tiles (1/16 px each side), the ones simple enough to take it; the busy ones were made simpler
BOLD = {'BUBBLE': 3, 'WAVE': 3, 'TOOLS': 3, 'LIGHT': 3, 'BATTERY': 3, 'KEYPAD': 3, 'SNAKE': 3, 'INFO': 3, 'SCOPE': 3,
        'RECENT': 2, 'WEATHER': 2, 'LAPTOP': 2, 'LIST': 2, 'NOTE': 2}


def sw(size, w):
    """a stroke that stays at least ~1.15 px wide at small sizes"""
    return max(w, 1.15 * 24.0 / size)


def ic_radio(p, s):
    p.rrect(7, 7.5, 17.5, 22, 2.6)
    p.rrect(8, 1.5, 10.6, 9, 1.2)                         # the antenna
    p.rrect(9.2, 10, 15.3, 14.2, 1.0, 0)                  # the display
    if s >= 12:
        for y in (16.8, 19.2):
            p.line([(10, y), (14.5, y)], 1.3, 0)
    else:
        p.rrect(9.2, 16.5, 15.3, 19.5, 0.6, 0)


def ic_list(p, s):
    w = sw(s, 2.6)
    for y in (6.5, 12, 17.5):
        p.circle(4.8, y, max(1.7, w * 0.72))
        p.line([(9.5, y), (20.5, y)], w)


def ic_search(p, s):
    w = sw(s, 2.7)
    p.ring(10.2, 10.2, 6.0, w)
    p.line([(14.8, 14.8), (20.2, 20.2)], w * 1.15)


def ic_gear(p, s):
    teeth = 8
    pts = []
    R1, R2 = 10.4, 7.6
    for i in range(teeth * 4):
        a = math.radians(i * 360 / (teeth * 4) - 360 / teeth / 4 + 360 / teeth / 8)
        r = R1 if (i % 4) in (1, 2) else R2
        pts.append((12 + r * math.cos(a), 12 + r * math.sin(a)))
    p.poly(pts)
    p.circle(12, 12, 8.4)
    p.circle(12, 12, 3.4 if s >= 12 else 3.0, 0)


def ic_weather(p, s):
    w = sw(s, 1.9)
    p.circle(9, 9.5, 3.9)
    for i in range(8):
        a = math.radians(i * 45)
        if 20 < i * 45 < 115:
            continue
        p.line([(9 + 6.1 * math.cos(a), 9.5 + 6.1 * math.sin(a)), (9 + 7.9 * math.cos(a), 9.5 + 7.9 * math.sin(a))], w)
    # the cloud, with a dark gap round it
    def cloud(v, g):
        p.circle(12.5, 16.2, 3.9 + g, v)
        p.circle(16.6, 13.6, 4.9 + g, v)
        p.circle(20.0, 17.0, 3.2 + g, v)
        p.rrect(8.6 - g, 16.2 - g, 22.4 + g, 20.2 + g, 2.2 + g, v)
    cloud(0, 1.3)
    cloud(255, 0)


def ic_gauge(p, s):
    w = sw(s, 2.6 if s < 18 else 2.9)
    p.arc(12, 15, 8.6, 180, 360, w)
    p.line([(12, 15), (17.2, 9.0)], w * 0.95)
    p.circle(12, 15, 2.6)
    if 12 <= s < 18:                      # (0.1.1: not on the tiles, where they blurred into the arc)
        for a in (200, 240, 300, 340):
            t = math.radians(a)
            p.line([(12 + 4.8 * math.cos(t), 15 + 4.8 * math.sin(t)), (12 + 5.6 * math.cos(t), 15 + 5.6 * math.sin(t))], 1.2)


def ic_wave(p, s):
    w = sw(s, 2.3)
    p.line([(2.5, 13), (6, 13), (8.3, 6.5), (11.4, 19.5), (14.2, 8.5), (16.4, 15.5), (18.2, 13), (21.5, 13)], w)


def ic_light(p, s):
    p.poly([(6.5, 2.5), (17.5, 2.5), (15.6, 9.5), (8.4, 9.5)])
    p.rrect(6.5, 1.8, 17.5, 4.4, 1.0)
    p.rrect(8.6, 9.0, 15.4, 22.2, 1.6)
    p.circle(12, 13.4, 1.5 if s >= 12 else 1.4, 0)


def ic_tools(p, s):
    w = sw(s, 3.4)
    p.line([(6.0, 18.0), (13.8, 10.2)], w)
    p.circle(15.8, 8.2, 5.6)
    # the jaw: a slot cut into the head
    a = math.radians(-45)
    cx, cy = 18.2, 5.8
    dx, dy = math.cos(a), math.sin(a)
    nx, ny = -dy, dx
    L, Wd = 4.0, 1.9
    p.poly([(cx - dx * L - nx * Wd, cy - dy * L - ny * Wd), (cx + dx * L - nx * Wd, cy + dy * L - ny * Wd),
            (cx + dx * L + nx * Wd, cy + dy * L + ny * Wd), (cx - dx * L + nx * Wd, cy - dy * L + ny * Wd)], 0)
    p.circle(6.0, 18.0, w / 2 + 0.5)


def ic_info(p, s):
    p.circle(12, 5.6, 2.3)
    p.rrect(10.2, 9.4, 13.8, 20.5, 1.2)
    if s >= 12:
        p.rrect(8.4, 9.4, 13.8, 11.6, 0.8)
        p.rrect(8.4, 18.4, 15.6, 20.5, 0.8)


def ic_keypad(p, s):
    r = 2.1 if s >= 12 else 2.4
    for y in (5.5, 12, 18.5):
        for x in (5.5, 12, 18.5):
            p.circle(x, y, r)


def ic_battery(p, s):
    w = sw(s, 1.9)
    p.rrect_ring(3, 7.5, 19, 16.5, 2.6, w)
    p.rrect(20.2, 10.2, 22.2, 13.8, 0.9)
    p.rrect(5.6, 10.1, 13.4, 13.9, 0.9)


def ic_sun(p, s):
    w = sw(s, 2.1)
    p.circle(12, 12, 4.4)
    for i in range(8):
        a = math.radians(i * 45)
        p.line([(12 + 7.0 * math.cos(a), 12 + 7.0 * math.sin(a)), (12 + 9.4 * math.cos(a), 12 + 9.4 * math.sin(a))], w)


def ic_speaker(p, s):
    w = sw(s, 2.1)
    p.poly([(3, 9), (7.5, 9), (12.5, 4.5), (12.5, 19.5), (7.5, 15), (3, 15)])
    p.rrect(3, 9, 7.5, 15, 1)
    p.arc(13.5, 12, 4.2, -42, 42, w)
    p.arc(13.5, 12, 8.0, -45, 45, w)


def ic_moon(p, s):
    p.circle(12, 12, 9)
    p.circle(17, 7.4, 7.6, 0)


def ic_bolt(p, s):
    p.poly([(14.2, 1.5), (4.8, 13.6), (11.0, 13.6), (9.6, 22.5), (19.2, 10.0), (13.0, 10.0)])


def ic_note(p, s):
    w = sw(s, 2.3)
    p.line([(15.6, 4.0), (15.6, 16.5)], w, caps=False)
    p.ellipse(11.8, 17.2, 4.2, 3.4)
    p.poly([(14.5, 3.0), (21, 5.6), (21, 10.2), (14.5, 7.8)])


def ic_timer(p, s):
    w = sw(s, 2.3)
    p.ring(12, 13.8, 7.6, w)
    p.line([(12, 13.8), (12, 9.4)], w)
    p.rrect(9.4, 1.8, 14.6, 4.2, 1.0)
    p.line([(12, 3.5), (12, 6)], w, caps=False)


def ic_lock(p, s):
    w = sw(s, 2.4)
    p.arc(12, 10, 4.6, 180, 360, w, caps=False)
    p.line([(7.4, 10), (7.4, 12)], w, caps=False)
    p.line([(16.6, 10), (16.6, 12)], w, caps=False)
    p.rrect(5.4, 11, 18.6, 21.5, 2.2)
    if s >= 12:
        p.circle(12, 15.4, 1.6, 0)
        p.rrect(11.3, 15.4, 12.7, 18.6, 0.5, 0)


def ic_arrows_lr(p, s):
    w = sw(s, 2.4)
    h = 3.6
    p.line([(4, 8), (19.5, 8)], w)
    p.line([(16, 8 - h), (20, 8), (16, 8 + h)], w)
    p.line([(4.5, 16), (20, 16)], w)
    p.line([(8, 16 - h), (4, 16), (8, 16 + h)], w)


def ic_arrows_ud(p, s):
    w = sw(s, 2.4)
    h = 3.6
    p.line([(8, 20), (8, 4.5)], w)
    p.line([(8 - h, 8), (8, 4), (8 + h, 8)], w)
    p.line([(16, 4), (16, 19.5)], w)
    p.line([(16 - h, 16), (16, 20), (16 + h, 16)], w)


def ic_antenna(p, s):
    w = sw(s, 2.1)
    p.line([(12, 9.5), (8.2, 22)], w)
    p.line([(12, 9.5), (15.8, 22)], w)
    p.line([(9.6, 17.2), (14.4, 17.2)], w * 0.9)
    p.circle(12, 8.6, 2.2)
    p.arc(12, 8.6, 5.2, -50, 50, w)
    p.arc(12, 8.6, 5.2, 130, 230, w)
    if s >= 12:
        p.arc(12, 8.6, 8.8, -45, 45, w)
        p.arc(12, 8.6, 8.8, 135, 225, w)


def ic_squelch(p, s):
    w = sw(s, 2.2)
    hs = [3, 7, 13, 9, 15, 7, 3]
    xs = [3.5, 6.33, 9.17, 12, 14.83, 17.67, 20.5]
    if s < 12:
        hs = [5, 12, 8, 15, 6]
        xs = [4, 8, 12, 16, 20]
    for x, h in zip(xs, hs):
        p.line([(x, 12 - h / 2), (x, 12 + h / 2)], w)


def ic_width(p, s):
    w = sw(s, 2.2)
    p.line([(3, 6), (3, 18)], w)
    p.line([(21, 6), (21, 18)], w)
    p.line([(6.5, 12), (17.5, 12)], w)
    p.line([(10, 8.5), (6.5, 12), (10, 15.5)], w)
    p.line([(14, 8.5), (17.5, 12), (14, 15.5)], w)


def ic_play(p, s):
    p.poly([(7.5, 4.5), (19.5, 12), (7.5, 19.5)])
    p.line([(7.5, 4.5), (19.5, 12), (7.5, 19.5), (7.5, 4.5)], 2.2)


def ic_busy(p, s):
    w = sw(s, 2.5)
    p.ring(12, 12, 8.4, w)
    p.line([(6.6, 17.4), (17.4, 6.6)], w)


def ic_headphones(p, s):
    w = sw(s, 2.3)
    p.arc(12, 13.5, 8.2, 180, 360, w, caps=False)
    p.rrect(2.6, 12.5, 7.6, 21.5, 1.8)
    p.rrect(16.4, 12.5, 21.4, 21.5, 1.8)


def ic_chip(p, s):
    w = sw(s, 1.9)
    p.rrect(6, 6, 18, 18, 2.2)
    p.rrect(9, 9, 15, 15, 1.0, 0)
    for t in (9, 12, 15):
        p.line([(t, 2.5), (t, 6)], w, caps=False)
        p.line([(t, 18), (t, 21.5)], w, caps=False)
        p.line([(2.5, t), (6, t)], w, caps=False)
        p.line([(18, t), (21.5, t)], w, caps=False)


def ic_pin(p, s):
    p.circle(12, 9.5, 7.2)
    p.poly([(5.6, 12.6), (12, 22.5), (18.4, 12.6)])
    p.circle(12, 9.5, 2.8, 0)


def ic_bubble(p, s):
    p.rrect(2.5, 4, 21.5, 16.5, 4.5)
    p.poly([(6.5, 15), (6.5, 21.5), (12.5, 15)])


def ic_led(p, s):
    w = sw(s, 2.2)
    p.ring(12, 12, 8.2, w)
    p.circle(12, 12, 4.2)


def ic_check(p, s):
    w = sw(s, 2.9)
    p.line([(4.5, 12.5), (9.6, 17.6), (19.5, 6.5)], w)


def ic_chev(p, s):
    w = 3.4
    p.line([(8.5, 4), (16, 12), (8.5, 20)], w)


def ic_laptop(p, s):
    w = sw(s, 2.0)
    p.rrect_ring(5, 5, 19, 15, 1.6, w)
    p.rrect(1.8, 17.2, 22.2, 19.6, 1.0)


def ic_signal(p, s):     # three bars, for "signal" in about lists
    for i, h in enumerate((6, 11, 16)):
        x = 5 + i * 6.5
        p.rrect(x - 1.9, 20 - h, x + 1.9, 20, 1.0)


def ic_home(p, s):
    w = sw(s, 2.2)
    p.line([(3, 11.5), (12, 3.8), (21, 11.5)], w)
    p.rrect(5.8, 10.5, 18.2, 21, 1.4)
    p.rrect(10.2, 14.6, 13.8, 21.5, 0.8, 0)


def ic_scan(p, s):      # a sweep: a radar quarter with a dot
    w = sw(s, 2.2)
    p.ring(12, 12, 8.6, w)
    p.ring(12, 12, 4.4, w * 0.95)
    p.line([(12, 12), (18.1, 5.9)], w)
    p.circle(12, 12, 1.9)


def ic_power(p, s):
    w = sw(s, 2.4)
    p.arc(12, 13, 7.8, -55, 235, w)
    p.line([(12, 2.8), (12, 11.2)], w)



def ic_scope(p, s):     # a spectrum: bars with a peak in the middle
    for i, h in enumerate((6, 11, 17.5, 9.5, 5)):
        x = 4 + i * 4
        p.rrect(x - 1.45, 20.5 - h, x + 1.45, 20.5, 1.1)


def ic_finder(p, s):    # a magnifier over a station sending
    w = sw(s, 2.4 if s < 18 else 2.7)
    p.ring(10, 10, 6.6, w)
    p.line([(14.9, 14.9), (20.6, 20.6)], w * 1.25)
    p.circle(10, 11, 1.6 if s < 18 else 2.0)
    if 12 <= s < 18:                      # (0.1.1: the station's wave only in between: on the tile it blurred)
        p.arc(10, 11, 3.9, 215, 325, sw(s, 1.5))


def ic_snake(p, s):     # the game: a snake turning twice, its head with an eye
    w = sw(s, 3.3)
    p.line([(4.2, 18.5), (11, 18.5), (11, 12), (17.5, 12), (17.5, 7.2)], w)
    p.circle(17.5, 6, 3.1)
    if s >= 12:
        p.circle(18.4, 5.3, 0.85, 0)


def ic_recent(p, s):    # a clock with an arrow going back: history
    w = sw(s, 2.2)
    p.arc(12, 12.5, 8, 245, 555, w)
    if s >= 12:
        p.poly([(3.6, 7.6), (6.2, 2.9), (9.6, 7.4)])
    p.line([(12, 12.5), (12, 7.8)], w)
    p.line([(12, 12.5), (15.4, 14.6)], w)

# the newer tool apps (uniq.h)
def ic_share(p, s):     # a QR code: three finder squares and a few modules
    w = sw(s, 1.9)
    for (x, y) in ((3, 3), (14, 3), (3, 14)):
        p.rrect_ring(x + 0.95, y + 0.95, x + 6.05, y + 6.05, 1.3, w)
        p.rrect(x + 2.4, y + 2.4, x + 4.6, y + 4.6, 0.5)
    for (x, y) in ((14.2, 14.2), (18.6, 14.2), (16.4, 16.4), (14.2, 18.6), (18.6, 18.6)):
        p.rrect(x, y, x + 2.3, y + 2.3, 0.4)

def ic_chcheck(p, s):   # channel check: three channels as bars, a check over the quiet one
    for x, h in ((5, 12), (11.5, 5.5), (18, 9)):
        p.rrect(x - 2.1, 21 - h, x + 2.1, 21, 1.1)
    p.line([(8.3, 9.2), (11, 12), (16.6, 4.6)], sw(s, 2.4))


def ic_dfind(p, s):     # direction: a compass ring with a needle pointing up and right
    p.ring(12, 12, 8.4, sw(s, 2.0))
    p.poly([(17.4, 6.6), (13.6, 13.6), (10.4, 10.4)])
    p.poly([(6.6, 17.4), (10.4, 10.4), (13.6, 13.6)], 150)
    p.circle(12, 12, 1.5, 0)


def ic_rptchk(p, s):    # repeater check: a tower with a stopwatch's hand beside it
    w = sw(s, 2.1)
    p.poly([(7.1, 8.5), (8.9, 8.5), (11.2, 21), (4.8, 21)])
    p.circle(8, 6.6, 2.1)
    p.arc(8, 6.6, 4.6, 200, 340, sw(s, 1.6), caps=False)
    p.ring(16.8, 15.4, 4.8, w)
    p.line([(16.8, 15.4), (16.8, 12.2)], sw(s, 1.7))
    p.rrect(15.6, 8.4, 18, 9.7, 0.4)


def ic_rfi(p, s):       # RFI hunter: a light bulb sending out noise
    w = sw(s, 2.0)
    p.circle(9.5, 9.5, 5.2)
    p.rrect(7.2, 13.4, 11.8, 18.8, 1.0)
    p.rrect(6.6, 15.6, 12.4, 16.6, 0.2, 0)
    for r in (8.6, 12.2):
        p.arc(9.5, 9.5, r, -55, 40, w, caps=True)


def ic_tmach(p, s):     # time machine: a clock face with an arrow turning back, over a waterfall's rows
    w = sw(s, 2.0)
    p.arc(12, 11, 7.4, 250, 560, w)
    p.poly([(2.9, 6.4), (5.4, 1.9), (8.6, 6.2)])
    p.line([(12, 11), (12, 7)], sw(s, 1.8))
    p.line([(12, 11), (15, 12.8)], sw(s, 1.8))
    p.rrect(4, 20.2, 20, 21.8, 0.6)


def ic_sat(p, s):       # SAT: a satellite turned on its way, its panels out each side, and its signal
    a = math.radians(-38)

    def R(pts):
        return [(11 + (x - 12) * math.cos(a) - (y - 12) * math.sin(a), 10.5 + (x - 12) * math.sin(a) + (y - 12) * math.cos(a))
                for x, y in pts]
    p.poly(R([(8.2, 7.8), (15.8, 7.8), (15.8, 16.2), (8.2, 16.2)]))          # the body, taller than the panels
    for x0, x1 in ((0.6, 6.2), (17.8, 23.4)):                                  # the panels, split in two cells
        p.poly(R([(x0, 9.6), (x1, 9.6), (x1, 14.4), (x0, 14.4)]))
        p.line(R([((x0 + x1) / 2, 9.2), ((x0 + x1) / 2, 14.8)]), sw(s, 1.0), 0, caps=False)
    p.line(R([(5.8, 12), (8.6, 12)]), sw(s, 1.3), caps=False)                 # the arms
    p.line(R([(15.4, 12), (18.2, 12)]), sw(s, 1.3), caps=False)
    p.arc(11, 10.5, 10.4, 30, 84, sw(s, 2.0))                                  # its signal, down to the ground


# ------------------------------------------------------------------ 0.1.2: the apps that came with GAMES and after
def ic_games(p, s):     # a game controller: the body and its grips, a cross on the left, two buttons on the right
    p.rrect(2, 6.5, 22, 15.5, 4.2)
    p.circle(6.4, 15.2, 4.3)
    p.circle(17.6, 15.2, 4.3)
    p.rrect(4.3, 10.1, 10.3, 12.1, 0.5, 0)
    p.rrect(6.3, 8.1, 8.3, 14.1, 0.5, 0)
    p.circle(16.2, 9.9, 1.35, 0)
    p.circle(18.5, 12.6, 1.35, 0)


def ic_tetris(p, s):    # a T piece: three blocks and one on top
    g = 1.5 if s < 18 else 1.0                       # the gaps between the blocks, wider when small
    b = (21.0 - 2 * g) / 3
    x0, y0 = 1.5, (24 - 2 * b - g) / 2
    for cx, cy in ((0, 1), (1, 1), (2, 1), (1, 0)):
        x, y = x0 + cx * (b + g), y0 + cy * (b + g)
        p.rrect(x, y, x + b, y + b, 1.2)


def ic_counter(p, s):   # a counter's readout: a display with a wave going through it, and the counted digits under it
    w = sw(s, 2.1)
    p.rrect_ring(2.5, 3.5, 21.5, 20.5, 3.2, w)
    p.line([(5.5, 9.6), (7.4, 6.4), (9.3, 9.6), (11.2, 12.8), (13.1, 9.6), (15, 6.4), (16.9, 9.6), (18.6, 12.4)],
           sw(s, 1.7))
    for x in (6.2, 10.6, 15.0):
        p.rrect(x, 14.6, x + 3.0, 17.4, 0.6)


def ic_lists(p, s):     # a bookmark: the lists of frequencies to tune to
    p.poly([(6.2, 4.0), (17.8, 4.0), (17.8, 21.5), (12, 16.6), (6.2, 21.5)])
    p.rrect(6.2, 2.5, 17.8, 7.0, 2.0)


def ic_anchor(p, s):     # marine
    w = sw(s, 2.0)
    p.ring(12, 4.6, 2.2, w * 0.9)
    p.line([(12, 6.8), (12, 20)], w)
    p.line([(7.6, 9.6), (16.4, 9.6)], w)
    p.arc(12, 12.4, 7.4, 20, 160, w)


def ic_plane(p, s):      # the air band: a plane from above
    p.rrect(10.8, 2.0, 13.2, 21.0, 1.2)
    p.poly([(1.5, 13.6), (12, 8.2), (22.5, 13.6), (22.5, 15.6), (12, 12.4), (1.5, 15.6)])
    p.poly([(7.5, 21.5), (12, 18.6), (16.5, 21.5), (16.5, 22.5), (7.5, 22.5)])


def ic_fox(p, s):       # fox hunting: a fox's head, its ears up, the eyes cut out
    p.poly([(3.0, 2.2), (9.2, 7.6), (14.8, 7.6), (21.0, 2.2), (21.6, 11.0), (12.0, 21.8), (2.4, 11.0)])
    p.circle(8.4, 12.2, 1.45, 0)
    p.circle(15.6, 12.2, 1.45, 0)
    p.circle(12.0, 18.6, 1.6, 0)


def ic_2048(p, s):      # the board: four tiles, two of them lit
    w = sw(s, 2.0)
    for i, (x, y) in enumerate(((2.5, 2.5), (13, 2.5), (2.5, 13), (13, 13))):
        if i in (0, 3):
            p.rrect(x, y, x + 8.5, y + 8.5, 2.0)
        else:
            p.rrect_ring(x + w / 2, y + w / 2, x + 8.5 - w / 2, y + 8.5 - w / 2, 1.6, w)



def ic_signals(p, s):   # (0.1.2) SIGNALS: an ID card, a person and the lines beside: who is talking (DTMF, MDC IDs heard)
    w = sw(s, 2.1)
    p.rrect_ring(2.4, 4.8, 21.6, 19.2, 2.8, w)
    p.circle(8.4, 10.0, 2.55 if s >= 18 else 2.7)
    p.rrect(4.6, 13.4, 12.2, 17.0, 1.8)
    if s >= 18:
        p.line([(14.8, 9.8), (18.6, 9.8)], w * 0.95)
        p.line([(14.8, 14.4), (18.6, 14.4)], w * 0.95)
    else:
        p.line([(15.0, 12.0), (18.4, 12.0)], w)


def ic_dtmf(p, s):      # (0.1.2) DTMF: a keypad of nine keys sending (two arcs beside it)
    big = s >= 18
    k, g = (3.6, 1.2) if big else (4.6, 1.4)
    x0 = 2.0 if big else (24 - 3 * k - 2 * g) / 2
    y0 = (24 - 3 * k - 2 * g) / 2
    for r in range(3):
        for c in range(3):
            x, y = x0 + c * (k + g), y0 + r * (k + g)
            p.rrect(x, y, x + k, y + k, 0.9)
    if big:
        w = sw(s, 1.8)
        p.arc(15.4, 12, 4.4, -50, 50, w)
        p.arc(15.4, 12, 7.4, -45, 45, w)


def ic_match(p, s):     # (0.2.0) WHY CAN'T WE TALK: two radios and what is between them
    p.rrect(2.0, 8, 9.2, 22, 1.8); p.rrect(2.8, 2.5, 5.2, 9, 1.0)
    p.rrect(14.8, 8, 22.0, 22, 1.8); p.rrect(18.8, 2.5, 21.2, 9, 1.0)
    p.rrect(3.8, 10, 7.4, 13.6, 0.6, 0); p.rrect(16.6, 10, 20.2, 13.6, 0.6, 0)
    p.circle(12, 4.5, 1.6); p.circle(12, 10.2, 1.6)


def ic_doctor(p, s):    # DOCTOR: a cross on a rounded card
    p.rrect(2.5, 2.5, 21.5, 21.5, 5)
    p.rrect(10.0, 6, 14.0, 18, 0.8, 0)
    p.rrect(6, 10.0, 18, 14.0, 0.8, 0)


def ic_picture(p, s):   # PICTURES: a frame with hills and a sun
    w = sw(s, 2.1)
    p.rrect_ring(2.5, 4.2, 21.5, 19.8, 2.6, w)
    p.circle(8, 9.2, 1.9)
    p.poly([(4.5, 18), (10, 12.4), (13, 15.2), (16.4, 10.6), (19.8, 15), (19.8, 18)])


def ic_phone(p, s):     # PHONE: a phone with two arcs beside it
    w = sw(s, 1.9)
    p.rrect(3.5, 2, 13.5, 22, 2.4)
    p.rrect(5.3, 4.8, 11.7, 17, 0.6, 0)
    p.circle(8.5, 19.4, 1.0, 0)
    p.arc(14.2, 12, 3.6, -50, 50, w)
    p.arc(14.2, 12, 7.0, -45, 45, w)


def ic_alert(p, s):     # weather warnings: a triangle with a mark
    p.poly([(12, 2.2), (23, 21), (1, 21)])
    p.rrect(10.8, 8.2, 13.2, 15.2, 1.0, 0)
    p.circle(12, 18.0, 1.4, 0)


def ic_person(p, s):    # WHO: a person
    p.circle(12, 7.4, 4.9)
    p.rrect(3.4, 14, 20.6, 27, 7)


def ic_relay(p, s):     # RELAY: a mast with arcs both ways
    w = sw(s, 2.0)
    p.circle(12, 9, 2.4)
    p.line([(12, 10), (12, 21.5)], w)
    for a in (0, 180):
        p.arc(12, 9, 5.8, a - 42, a + 42, w)
        p.arc(12, 9, 9.6, a - 38, a + 38, w)


def ic_simple(p, s):    # SIMPLE MODE: one big button
    w = sw(s, 2.2)
    p.ring(12, 12, 9.4, w)
    p.circle(12, 12, 5.4)


def ic_sos(p, s):       # the emergency card: a card with a heart line
    w = sw(s, 2.0)
    p.rrect_ring(2.4, 4.6, 21.6, 19.4, 2.8, w)
    p.line([(4.6, 12.4), (8.4, 12.4), (10.4, 8.4), (13.4, 16.2), (15.4, 12.4), (19.4, 12.4)], w * 0.9)


# ------------------------------------------------------------------ the small set: 9 x 9 pixels, drawn on the pixel grid
# (1 unit = 1 pixel; whole and half units put edges and centres on pixels, so the 9-pixel icons stay sharp)
def s_radio(p):
    p.rrect(5.4, 0, 6.6, 3, 0.4)
    p.rrect(2, 2, 7, 9, 1.1)
    p.rrect(3, 4, 6, 5, 0, 0)
    p.rrect(3, 6, 6, 7, 0, 0)


def s_sun(p):
    p.circle(4.5, 4.5, 2.05)
    for i in range(8):
        a = math.radians(i * 45)
        r0, r1 = 3.3, 4.45 if i % 2 == 0 else 4.2
        p.line([(4.5 + r0 * math.cos(a), 4.5 + r0 * math.sin(a)), (4.5 + r1 * math.cos(a), 4.5 + r1 * math.sin(a))], 1.0)


def s_keypad(p):
    for y in (1.5, 4.5, 7.5):
        for x in (1.5, 4.5, 7.5):
            p.circle(x, y, 0.98)


def s_search(p):
    p.ring(3.8, 3.8, 2.55, 1.15)
    p.line([(5.9, 5.9), (8.2, 8.2)], 1.45)


def s_lr(p):
    p.line([(0.7, 2.5), (8, 2.5)], 1.0, caps=False)
    p.poly([(6, 0.4), (8.6, 2.5), (6, 4.6)])
    p.line([(1, 6.5), (8.3, 6.5)], 1.0, caps=False)
    p.poly([(3, 4.4), (0.4, 6.5), (3, 8.6)])


def s_ud(p):
    p.line([(2.5, 8.3), (2.5, 1)], 1.0, caps=False)
    p.poly([(0.4, 3), (2.5, 0.4), (4.6, 3)])
    p.line([(6.5, 0.7), (6.5, 8)], 1.0, caps=False)
    p.poly([(4.4, 6), (6.5, 8.6), (8.6, 6)])


def s_antenna(p):
    p.circle(4.5, 4.5, 1.25)
    for r in (2.55, 4.05):
        p.arc(4.5, 4.5, r, -48, 48, 0.95, caps=False)
        p.arc(4.5, 4.5, r, 132, 228, 0.95, caps=False)


def s_battery(p):
    p.rrect_ring(0.5, 2.5, 7.5, 6.5, 0.9, 1.0)
    p.rect = None
    p.rrect(7.8, 3.6, 8.9, 5.4, 0.3)
    p.rrect(1.9, 3.9, 5.1, 5.1, 0.1)


def s_info(p):
    p.circle(4.5, 1.5, 1.15)
    p.rrect(3.5, 3.5, 5.5, 8.9, 0.4)
    p.rrect(2.5, 3.5, 5.5, 4.5, 0.2)
    p.rrect(2.5, 8, 6.5, 9, 0.2)


def s_squelch(p):
    for x, h in ((0.5, 2), (2.5, 6), (4.5, 4), (6.5, 8), (8.5, 3)):
        p.rrect(x - 0.55, 4.5 - h / 2, x + 0.55, 4.5 + h / 2, 0.5)


def s_width(p):
    p.rrect(0, 1.5, 1, 7.5, 0.2)
    p.rrect(8, 1.5, 9, 7.5, 0.2)
    p.rrect(2.6, 4, 6.4, 5, 0)
    p.poly([(4.0, 2.3), (1.8, 4.5), (4.0, 6.7)])
    p.poly([(5.0, 2.3), (7.2, 4.5), (5.0, 6.7)])


def s_bolt(p):
    p.poly([(5.6, 0), (1.4, 5.2), (4.3, 5.2), (3.6, 9), (7.7, 3.7), (4.9, 3.7), (5.6, 0)])


def s_note(p):
    p.rrect(5, 0.3, 6.1, 6.8, 0.2)
    p.ellipse(3.6, 6.9, 2.1, 1.75)
    p.poly([(5, 0.2), (8.4, 1.5), (8.4, 3.4), (5, 2.2)])


def s_gear(p):
    pts = []
    for i in range(32):
        a = math.radians(i * 360 / 32 - 360 / 8 / 4 + 360 / 8 / 8)
        r = 4.5 if (i % 4) in (1, 2) else 3.35
        pts.append((4.5 + r * math.cos(a), 4.5 + r * math.sin(a)))
    p.poly(pts)
    p.circle(4.5, 4.5, 3.5)
    p.circle(4.5, 4.5, 1.35, 0)


def s_moon(p):
    p.circle(4.5, 4.6, 4.1)
    p.circle(6.6, 2.7, 3.3, 0)


def s_speaker(p):
    p.poly([(0.3, 3), (2.4, 3), (5, 0.6), (5, 8.4), (2.4, 6), (0.3, 6)])
    p.arc(5.2, 4.5, 2.0, -50, 50, 0.95, caps=False)
    p.arc(5.2, 4.5, 3.6, -50, 50, 0.95, caps=False)


def s_bubble(p):
    p.rrect(0.3, 0.8, 8.7, 6.4, 1.9)
    p.poly([(1.8, 5.8), (1.8, 8.8), (4.8, 5.8)])


def s_phones(p):
    p.arc(4.5, 5.2, 3.55, 180, 360, 1.0, caps=False)
    p.rrect(0.4, 4.6, 2.6, 8.8, 0.7)
    p.rrect(6.4, 4.6, 8.6, 8.8, 0.7)


def s_lock(p):
    p.arc(4.5, 3.6, 2.05, 180, 360, 1.0, caps=False)
    p.rrect(1.95, 3.5, 2.95, 4.6, 0)
    p.rrect(6.05, 3.5, 7.05, 4.6, 0)
    p.rrect(1, 4, 8, 9, 0.9)
    p.rrect(4, 5.5, 5, 7.5, 0.2, 0)


def s_play(p):
    p.poly([(1.8, 0.6), (8.3, 4.5), (1.8, 8.4)])


def s_list(p):
    for y in (1.5, 4.5, 7.5):
        p.circle(1.0, y, 0.95)
        p.rrect(3, y - 0.55, 9, y + 0.55, 0.4)


def s_timer(p):
    p.ring(4.5, 5.2, 3.3, 1.05)
    p.line([(4.5, 5.2), (4.5, 3.4)], 1.0, caps=False)
    p.rrect(3.2, 0, 5.8, 1, 0.3)


def s_busy(p):
    p.ring(4.5, 4.5, 3.75, 1.1)
    p.line([(2.0, 7.0), (7.0, 2.0)], 1.15, caps=False)


def s_pin(p):
    p.circle(4.5, 3.6, 3.3)
    p.poly([(1.6, 5.2), (4.5, 9), (7.4, 5.2)])
    p.circle(4.5, 3.6, 1.25, 0)


def s_chip(p):
    p.rrect(2, 2, 7, 7, 0.8)
    p.rrect(4, 4, 5, 5, 0, 0)
    for a, b in ((3, 4), (5, 6)):
        p.rrect(a, 0.5, b, 2, 0)
        p.rrect(a, 7, b, 8.5, 0)
        p.rrect(0.5, a, 2, b, 0)
        p.rrect(7, a, 8.5, b, 0)


def s_check(p):
    p.line([(1.0, 4.8), (3.5, 7.2), (8.0, 1.8)], 1.35)


def s_light(p):
    p.poly([(1.5, 0.2), (7.5, 0.2), (6.3, 3.6), (2.7, 3.6)])
    p.rrect(2.9, 3.2, 6.1, 9, 0.6)
    p.rrect(4, 4.7, 5, 6.1, 0.2, 0)


def s_gauge(p):
    p.arc(4.5, 6.2, 3.7, 180, 360, 1.1, caps=False)
    p.line([(4.5, 6.2), (6.9, 3.4)], 1.1)
    p.circle(4.5, 6.2, 1.25)


def s_wave(p):
    p.line([(0.3, 5), (2, 5), (3.1, 1.5), (4.8, 8), (6.1, 2.8), (7.1, 5), (8.7, 5)], 1.05)


def s_tools(p):
    p.line([(1.6, 7.4), (5.0, 4.0)], 1.6)
    p.circle(6.1, 2.9, 2.55)
    p.poly([(6.0, 2.8), (8.0, 0.0), (9.4, 1.4), (6.6, 3.4)], 0)
    p.circle(1.6, 7.4, 1.2)


def s_signal(p):
    for i, h in enumerate((3, 5.5, 8)):
        x = 1.5 + i * 3
        p.rrect(x - 1, 9 - h, x + 1, 9, 0.4)


def s_power(p):
    p.arc(4.5, 5.0, 3.3, -60, 240, 1.05, caps=False)
    p.rrect(4, 0.2, 5, 4.6, 0.4)


def s_home(p):
    p.poly([(4.5, 0.2), (9, 4.3), (0, 4.3)])
    p.rrect(1.5, 4, 7.5, 9, 0.5)
    p.rrect(3.6, 6, 5.4, 9.1, 0.2, 0)


def s_scan(p):
    p.ring(4.5, 4.5, 3.75, 1.0)
    p.circle(4.5, 4.5, 1.4)
    p.line([(4.5, 4.5), (7.3, 1.7)], 1.0, caps=False)


def s_led(p):
    p.ring(4.5, 4.5, 3.75, 1.0)
    p.circle(4.5, 4.5, 2.0)


def m_radio(p):            # 12 x 12
    p.rrect(7.3, 0, 8.7, 4, 0.5)
    p.rrect(2.5, 3, 9.5, 12, 1.6)
    p.rrect(4, 5, 8, 6.1, 0.2, 0)
    p.rrect(4, 7.2, 8, 8.3, 0.2, 0)
    p.rrect(4, 9.4, 8, 10.5, 0.2, 0)


def m_tower(p):            # 12 x 12: the WaveX tower and its waves
    p.poly([(5.45, 6.4), (6.55, 6.4), (7.7, 11.3), (4.3, 11.3)])
    p.rrect(3.6, 10.9, 8.4, 12, 0.3)
    p.circle(6, 6.0, 1.35)
    p.arc(6, 6.0, 3.0, 202, 338, 1.0, caps=False)
    p.arc(6, 6.0, 5.2, 206, 334, 1.0, caps=False)


MID = {'RADIO': m_radio, 'TOWER': m_tower}


def s_scope(p):
    for x, top in ((1, 5.5), (3.5, 3), (6, 0.8), (8.5, 4.5)):
        p.rrect(x - 0.95, top, x + 0.95, 9, 0.4)


def s_finder(p):
    p.ring(3.8, 3.8, 2.75, 1.1)
    p.line([(5.9, 5.9), (8.4, 8.4)], 1.5)


def s_snake(p):
    p.line([(1, 7.5), (4.5, 7.5), (4.5, 4.5), (7.5, 4.5), (7.5, 2)], 1.4)
    p.circle(7.5, 1.6, 1.3)


def s_recent(p):
    p.ring(4.5, 4.5, 3.75, 1.05)
    p.line([(4.5, 4.5), (4.5, 2.2)], 1.0)
    p.line([(4.5, 4.5), (6.2, 5.6)], 1.0)


def s_anchor(p):
    p.ring(4.5, 1.45, 1.0, 0.9)
    p.rrect(4.0, 2.3, 5.0, 8.4, 0.3)
    p.rrect(2.2, 3.4, 6.8, 4.3, 0.3)
    p.arc(4.5, 4.9, 3.5, 25, 155, 1.0, caps=False)


def s_plane(p):
    p.rrect(4.0, 0.2, 5.0, 8.6, 0.5)
    p.poly([(0.2, 5.0), (4.5, 2.6), (8.8, 5.0), (8.8, 6.0), (4.5, 4.4), (0.2, 6.0)])
    p.poly([(2.6, 8.8), (4.5, 7.4), (6.4, 8.8)])


def s_sat(p):
    p.rrect(0.0, 1.6, 2.4, 6.4, 0.2)
    p.rrect(6.6, 1.6, 9.0, 6.4, 0.2)
    p.rrect(2.4, 3.5, 6.6, 4.5, 0)
    p.rrect(3.2, 2.6, 5.8, 5.4, 0.5)
    p.circle(4.5, 7.6, 1.15)
    p.rrect(4.0, 5.4, 5.0, 7.0, 0)


SMALL = {
    'RADIO': s_radio, 'SUN': s_sun, 'KEYPAD': s_keypad, 'SEARCH': s_search, 'LR': s_lr, 'UD': s_ud,
    'ANTENNA': s_antenna, 'BATTERY': s_battery, 'INFO': s_info, 'SQUELCH': s_squelch, 'WIDTH': s_width,
    'BOLT': s_bolt, 'NOTE': s_note, 'GEAR': s_gear, 'MOON': s_moon, 'SPEAKER': s_speaker, 'BUBBLE': s_bubble,
    'PHONES': s_phones, 'LOCK': s_lock, 'PLAY': s_play, 'LIST': s_list, 'TIMER': s_timer, 'BUSY': s_busy,
    'PIN': s_pin, 'CHIP': s_chip, 'CHECK': s_check, 'LIGHT': s_light, 'GAUGE': s_gauge, 'WAVE': s_wave,
    'TOOLS': s_tools, 'SIGNAL': s_signal, 'POWER': s_power, 'HOME': s_home, 'LED': s_led,
    'SCOPE': s_scope, 'FINDER': s_finder, 'RECENT': s_recent, 'SNAKE': s_snake,
    'ANCHOR': s_anchor, 'PLANE': s_plane, 'SAT': s_sat,
}


ICONS = [
    # name, function, sizes
    ('RADIO', ic_radio, (9, 12, 18)),
    ('LIST', ic_list, (9, 12, 18)),
    ('SEARCH', ic_search, (9, 12, 18)),
    ('GEAR', ic_gear, (9, 12, 18)),
    ('WEATHER', ic_weather, (9, 18, 26)),
    ('GAUGE', ic_gauge, (9, 18)),
    ('WAVE', ic_wave, (9, 18)),
    ('LIGHT', ic_light, (9, 18)),
    ('TOOLS', ic_tools, (9, 18)),
    ('INFO', ic_info, (9, 18)),
    ('KEYPAD', ic_keypad, (9, 18)),
    ('BATTERY', ic_battery, (9, 18)),
    ('SUN', ic_sun, (9,)),
    ('SPEAKER', ic_speaker, (9,)),
    ('MOON', ic_moon, (9,)),
    ('BOLT', ic_bolt, (9,)),
    ('NOTE', ic_note, (9, 12, 14)),
    ('TIMER', ic_timer, (9, 18)),
    ('LOCK', ic_lock, (7, 9)),
    ('LR', ic_arrows_lr, (9,)),
    ('UD', ic_arrows_ud, (9,)),
    ('ANTENNA', ic_antenna, (9, 18)),
    ('SQUELCH', ic_squelch, (9,)),
    ('WIDTH', ic_width, (9,)),
    ('PLAY', ic_play, (9,)),
    ('BUSY', ic_busy, (9,)),
    ('PHONES', ic_headphones, (9,)),
    ('CHIP', ic_chip, (9,)),
    ('PIN', ic_pin, (9, 18)),
    ('BUBBLE', ic_bubble, (9, 12, 18)),
    ('LED', ic_led, (9,)),
    ('CHECK', ic_check, (9,)),
    ('CHEV', ic_chev, (8,)),
    ('LAPTOP', ic_laptop, (26,)),
    ('SIGNAL', ic_signal, (9,)),
    ('HOME', ic_home, (9,)),
    ('SCAN', ic_scan, (9, 18)),
    ('POWER', ic_power, (9,)),
    ('TOWER', ic_power, (12,)),
    # the newer apps (apps2.c): after the others, so the older icons keep their numbers
    ('SCOPE', ic_scope, (9, 18)),
    ('FINDER', ic_finder, (9, 12, 18)),
    ('RECENT', ic_recent, (9, 12, 18)),
    ('SNAKE', ic_snake, (9, 12, 18)),
    # the newer tool apps (uniq.h)
    ('SHARE', ic_share, (9, 18)),
    ('CHCHECK', ic_chcheck, (9, 18)),
    ('DFIND', ic_dfind, (18,)),
    ('RPTCHK', ic_rptchk, (9, 18)),
    ('RFI', ic_rfi, (18,)),
    ('TMACH', ic_tmach, (9, 18)),
    ('SAT', ic_sat, (9, 18)),
    # 0.1.2 (after the others, so the older icons keep their numbers)
    ('GAMES', ic_games, (18,)),
    ('TETRIS', ic_tetris, (12, 18)),
    ('G2048', ic_2048, (12, 18)),
    ('COUNTER', ic_counter, (9, 18)),
    ('LISTS', ic_lists, (18,)),
    ('ANCHOR', ic_anchor, (9,)),
    ('PLANE', ic_plane, (9,)),
    ('FOX', ic_fox, (18,)),
    # the signalling apps (0.1.2, sig.c): after the others, so the older icons keep their numbers
    ('SIGNALS', ic_signals, (9, 12, 18)),
    ('DTMF', ic_dtmf, (9, 12, 18)),
    # 0.2.0 (after the others)
    ('MATCH', ic_match, (9, 12, 18)),
    ('DOCTOR', ic_doctor, (9, 12, 18)),
    ('PICTURE', ic_picture, (9, 12, 18)),
    ('PHONE', ic_phone, (9, 12, 18)),
    ('ALERT', ic_alert, (9, 12, 18)),
    ('PERSON', ic_person, (9, 12, 18)),
    ('RELAY', ic_relay, (9, 12, 18)),
    ('SIMPLE', ic_simple, (9, 12, 18)),
    ('SOS', ic_sos, (9, 12, 18)),
]


def icons():
    table, data, previews = [], bytearray(), {}
    H.append('/* icons: white shapes (coverage, 4 bits a pixel), drawn on coloured tiles by the screens */')
    H.append('enum {')
    H.append('\t' + ', '.join('IC_%s' % n for n, _, _ in ICONS) + ', IC_COUNT')
    H.append('};')
    for n, fn, sizes in ICONS:
        offs = []
        for s in sizes:
            if s == 9 and n in SMALL:
                pen = Pen(9, grid=9.0)
                SMALL[n](pen)
                vals, im = pen.crisp_mask(align=False)          # drawn on the pixel grid already
            elif s == 12 and n in MID:
                pen = Pen(12, grid=12.0)
                MID[n](pen)
                vals, im = pen.crisp_mask(align=False)
            else:
                pen = Pen(s)
                fn(pen, s)
                vals, im = pen.crisp_mask(bold=BOLD.get(n, 0) if s >= 12 else 0)
            offs.append((s, len(data)))
            data += pack4(vals)
            previews[(n, s)] = im
        table.append(offs)
    C.append('/* icons: our own, tools/gen_assets.py */')
    C.append(carr('wx_icon_bits', data))
    ent = []
    for i, offs in enumerate(table):
        for s, o in offs:
            ent.append('{%d,%d,%d}' % (i, s, o))
    C.append('const WxIcon wx_icons[%d] = {\n\t%s\n};' % (len(ent), ',\n\t'.join(ent)))
    H.append('typedef struct { uint8_t id, size; uint16_t off; } WxIcon;')
    H.append('extern const uint8_t wx_icon_bits[];')
    H.append('extern const WxIcon wx_icons[];')
    H.append('#define WX_ICONS_N %d' % len(ent))
    SIZES['icons'] = len(data) + len(ent) * 4
    return previews


# ============================================================================================ boot art
def boot_art():
    """the tower and its three waves from the logo, on black (the badge behind them left out), and the word "WaveX" set
    in Inter Bold under them"""
    src = Image.open(os.path.join(HERE, 'art', 'wavex-logo-1000.png')).convert('RGB')
    px = src.load()
    W, Hh = src.size
    navy = [(11, 15, 20), (16, 24, 34), (18, 30, 44)]

    def ink(c):
        return min(sum(abs(c[i] - n[i]) for i in range(3)) for n in navy) > 60
    m = Image.new('L', src.size, 0)
    mp = m.load()
    x0, y0, x1, y1 = W, Hh, 0, 0
    for y in range(0, 780):                       # above the art's own lettering
        for x in range(W):
            if ink(px[x, y]):
                mp[x, y] = 255
                x0, y0, x1, y1 = min(x0, x), min(y0, y), max(x1, x), max(y1, y)
    black = Image.new('RGB', src.size, (0, 0, 0))
    shapes = Image.composite(src, black, m).crop((x0, y0, x1 + 1, y1 + 1))
    EH = 50
    EW = int(round(shapes.width * EH / shapes.height))
    em = shapes.resize((EW, EH), Image.LANCZOS)
    # the word
    face = freetype.Face(ttf(700))
    face.set_char_size(int(19 * 64), 0, 72, 72)
    pen, glyphs = 0, []
    asc = (face.size.ascender + 32) >> 6
    for ch in 'WaveX':
        face.load_char(ch, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_LIGHT)
        g = face.glyph
        bm = g.bitmap
        glyphs.append((pen + g.bitmap_left, asc - g.bitmap_top, bm.width, bm.rows, bytes(bm.buffer), bm.pitch))
        pen += (g.advance.x + 32) >> 6
    wordw = pen
    WW = max(EW, wordw) + 2
    top_word = EH + 5
    canvas = Image.new('RGB', (WW, top_word + 17), (0, 0, 0))
    canvas.paste(em, ((WW - EW) // 2, 0))
    cp = canvas.load()
    ox = (WW - wordw) // 2
    oy = top_word - (asc - 14)            # cap height of 19 px Inter Bold is ~14 px: the caps start at top_word
    for (gx, gy, w, h, buf, pitch) in glyphs:
        for r in range(h):
            for c in range(w):
                a = buf[r * pitch + c] / 255.0
                X, Y = ox + gx + c, oy + gy + r
                if 0 <= X < canvas.width and 0 <= Y < canvas.height and a > 0:
                    o = cp[X, Y]
                    cp[X, Y] = tuple(int(242 * a + o[i] * (1 - a) + 0.5) for i in range(3))
    # tight box
    bbox = canvas.getbbox()
    return canvas.crop((0, 0, canvas.width, bbox[3] + 1))


def rle_image(name, im):
    w, h = im.size
    q = im.quantize(colors=96, method=Image.MEDIANCUT, dither=Image.NONE)
    pal = q.getpalette()[:96 * 3]
    idx = list(q.tobytes())
    runs = bytearray()
    i = 0
    while i < len(idx):
        j = i
        while j < len(idx) and idx[j] == idx[i] and j - i < 255:
            j += 1
        runs += bytes((j - i, idx[i]))
        i = j
    colors = []
    for k in range(96):
        r, g, b = pal[k * 3:k * 3 + 3]
        colors.append((r * 31 + 127) // 255 << 11 | (g * 63 + 127) // 255 << 5 | (b * 31 + 127) // 255)
    C.append(carr(name + '_pal', colors, 'uint16_t', 12).replace('const uint16_t', 'static const uint16_t'))
    C.append(carr(name + '_runs', runs).replace('const uint8_t', 'static const uint8_t'))
    C.append('const WxImage %s = { %s_pal, %s_runs, %d, %d, %d };' % (name, name, name, len(runs) // 2, w, h))
    H.append('extern const WxImage %s;' % name)
    SIZES[name] = len(runs) + 192
    return q.convert('RGB')


# ============================================================================================ corner coverage
def corners():
    """coverage of a quarter disc of radius r, r x r pixels, 4 bits: rounded cards, pills, dots"""
    data, offs = bytearray(), []
    vals_all = []
    for r in range(1, 17):
        offs.append(len(vals_all))
        for y in range(r):
            for x in range(r):
                # pixel (x, y) counted from the corner's outer edge; the disc's centre at (r, r)
                n = 0
                for sy in range(8):
                    for sx in range(8):
                        px_ = x + (sx + 0.5) / 8
                        py_ = y + (sy + 0.5) / 8
                        if (px_ - r) ** 2 + (py_ - r) ** 2 <= r * r:
                            n += 1
                vals_all.append(min(15, (n * 15 + 32) // 64))
    data = bytes(vals_all)
    C.append('/* corner coverage of a quarter disc, radius 1-16: r x r values 0-15 */')
    C.append(carr('wx_corner', list(data)))
    C.append(carr('wx_corner_off', offs, 'uint16_t', 16))
    H.append('extern const uint8_t wx_corner[];')
    H.append('extern const uint16_t wx_corner_off[16];   /* radius r at wx_corner + wx_corner_off[r - 1] */')
    SIZES['corners'] = len(data) + 32


def main():
    preview = None
    if '--preview' in sys.argv:
        preview = sys.argv[sys.argv.index('--preview') + 1]
    H.extend(['/* WaveX Mini / wavexradio.com: generated by tools/gen_assets.py, do not edit.',
              ' * Fonts: Inter (c) 2016 The Inter Project Authors, SIL Open Font License 1.1 (tools/fonts/OFL.txt).',
              ' * Icons and the rest: WaveX. */',
              '#ifndef WAVEX_ASSETS_H', '#define WAVEX_ASSETS_H', '#include <stdint.h>', '',
              '/* a glyph: 4-bit coverage, w x h, packed two to a byte; x, y: its top left from the pen on the baseline */',
              'typedef struct { uint16_t off; uint8_t w, h; int8_t x, y; uint8_t adv; } WxGlyph;',
              'typedef struct {',
              '\tconst WxGlyph *g; const uint8_t *bits; const uint16_t *kp; const int8_t *kv; uint16_t nk;',
              '\tuint8_t first, count, asc, height, cap, xh, num;   /* num: the tabular figures\' advance */',
              '} WxFont;',
              'typedef struct { const uint16_t *pal; const uint8_t *runs; uint16_t nruns; uint8_t w, h; } WxImage;',
              '#define WX_ELL "\\x7f"   /* the ellipsis */',
              '#define WX_MENU3 "\\x80" /* the side key below B (three lines; the "=" key in the code) */',
              '#define WX_UP "\\x81"    /* the keypad\'s up and down arrow keys */',
              '#define WX_DOWN "\\x82"', ''])
    C.extend(['/* WaveX Mini / wavexradio.com: generated by tools/gen_assets.py, do not edit.',
              ' * Fonts: Inter (c) 2016 The Inter Project Authors, SIL Open Font License 1.1 (tools/fonts/OFL.txt). */',
              '#include "wavex/assets.h"', ''])
    T = PRINT + ''.join(DRAWN)
    fonts = {}
    # 0.1.1: a weight heavier for the sizes up to 10 px (the radio's panel thins and blurs them), all of them crisp
    # (crisp(), SHIFTS above); the large ones as before
    fonts['F_TINY'] = font('F_TINY', 600, 7.0, '0123456789+-S /.:ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz',
                           'the meter\'s scale, small labels')
    fonts['F_SMALL'] = font('F_SMALL', 600, 9.0, T, 'labels, hints, units')
    fonts['F_SMALLB'] = font('F_SMALLB', 700, 9.0, T, 'pills, the selected app')
    fonts['F_BODY'] = font('F_BODY', 600, 10.0, T, 'values, second lines')
    fonts['F_BODYB'] = font('F_BODYB', 700, 10.0, T, 'list rows that need the room, names')
    fonts['F_ROW'] = font('F_ROW', 600, 11.0, T, 'list rows, the top line')
    fonts['F_TITLE'] = font('F_TITLE', 700, 15.0, T, 'titles')   # (0.1.3) crisp too
    fonts['F_NUM'] = font('F_NUM', 600, 22.0, ' -.0123456789:', 'the main frequency', sharp=False)
    font('F_TALL', 700, 22.0, '0123456789.-', "home's tall figures", tall=1.75)
    font('F_BIG', 700, 17.0, PRINT, "home's big channel name, simple mode")
    previews = icons()
    corners()
    art = boot_art()
    q = rle_image('wx_emblem', art)
    H.extend(['', '#endif'])
    with open(os.path.join(ROOT, 'src', 'wavex', 'assets.h'), 'w') as f:
        f.write('\n'.join(H) + '\n')
    with open(os.path.join(ROOT, 'src', 'wavex', 'assets.c'), 'w') as f:
        f.write('\n'.join(C) + '\n')
    total = sum(SIZES.values())
    print('assets: %d bytes (%s)' % (total, ', '.join('%s %d' % kv for kv in SIZES.items())))
    if preview:
        make_preview(preview, previews, q)


def make_preview(path, previews, art):
    cols = 10
    keys = sorted(previews.keys(), key=lambda k: (k[1], k[0]))
    S = 4
    W = 1000
    im = Image.new('RGB', (W, 900), (40, 40, 44))
    d = ImageDraw.Draw(im)
    x, y, rowh = 8, 8, 0
    tiles = [(10, 132, 255), (48, 209, 88), (255, 69, 58), (255, 159, 10), (191, 90, 242), (64, 200, 224), (142, 142, 147)]
    for i, k in enumerate(keys):
        m = previews[k]
        s = m.size[0]
        pad = max(2, s // 4)
        t = Image.new('RGB', (s + 2 * pad, s + 2 * pad), tiles[i % len(tiles)])
        t.paste((255, 255, 255), (pad, pad), m)
        t = t.resize((t.width * S, t.height * S), Image.NEAREST)
        if x + t.width > W - 8:
            x = 8
            y += rowh + 18
            rowh = 0
        im.paste(t, (x, y))
        d.text((x, y + t.height + 2), '%s %d' % k, fill=(200, 200, 200))
        x += t.width + 10
        rowh = max(rowh, t.height)
    y += rowh + 24
    im.paste(art.resize((art.width * S, art.height * S), Image.NEAREST), (8, y))
    im.save(path)
    print('preview:', path)


if __name__ == '__main__':
    main()
