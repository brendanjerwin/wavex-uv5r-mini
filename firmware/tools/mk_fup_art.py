#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: FAST UPDATE's words, one bit a point -> src/wavex/fup/fup_art.inc (Inter, OFL: tools/fonts)."""
import io, os
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont
H = os.path.dirname(os.path.abspath(__file__))


def face(w, px):
    f = TTFont(os.path.join(H, 'fonts', 'inter-latin-%d-normal.woff' % w))
    f.flavor = None
    b = io.BytesIO()
    f.save(b)
    b.seek(0)
    return ImageFont.truetype(b, px)


def art(rows):
    out, at = b'', []
    for text, w, px, h in rows:
        im = Image.new('1', (128, h), 0)
        d = ImageDraw.Draw(im)
        d.fontmode = '1'
        f = face(w, px)
        x0, y0, x1, y1 = d.textbbox((0, 0), text, font=f)
        assert x1 - x0 <= 126, (text, x1 - x0)
        d.text(((128 - x1 + x0) // 2 - x0, 0), text, font=f, fill=1)
        at.append(len(out) // 16)
        out += im.tobytes()
    return out, at


a, ra = art([('Updating WaveX', 700, 15, 20), ('Do not switch off', 600, 13, 17)])
b, rb = art([('Update stopped', 700, 15, 20), ('Switch off and on', 600, 13, 17)])
s = '/* made by tools/mk_fup_art.py */\n#define ART_Y 34u\n#define ART_H %du\n#define ART_ROW2 %du\n' % (len(a) // 16, ra[1])
s += 'static const uint8_t ART[2][%d] = {\n' % len(a)
for x in (a, b):
    s += '\t{ ' + ', '.join('0x%02X' % v for v in x) + ' },\n'
open(os.path.join(H, '..', 'src/wavex/fup/fup_art.inc'), 'w').write(s + '};\n')
im = Image.new('1', (128, 90))
im.paste(Image.frombytes('1', (128, len(a) // 16), a), (0, 0)); im.paste(Image.frombytes('1', (128, len(b) // 16), b), (0, 45))
im.resize((512, 360)).save('/tmp/fupart.png')
