#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: pictures of the screens (build/ui/*.ppm or PNGs) into one sheet, nearest-neighbour.

    python3 tests/ui_sheet.py SRC_DIR OUT.png [SCALE] [COLS] [--panel]

--panel: the panel view, the screens as the radio's own panel shows them (0.1.1), to judge the screens by: the
ST7735S on these radios crushes dark greys (a steeper curve than a PC's, over a faint navy glow where black should be),
and its pixels and the cover glass soften the picture a little. Modelled from photos of WaveX Mini 0.1 on
his radio: #1C1C1E cards vanished into the black, #636366 hints were nearly gone, #8E8E93 read dim, white and the
coloured pills were fine. The model: each channel c (0-1) comes out as glow + (1 - glow) * c ^ 2.9, shown on a PC
screen (gamma 2.2), blurred by 0.45 px at 1:1, then scaled up smoothly."""
import glob
import os
import sys

from PIL import Image, ImageDraw, ImageFilter

PANEL_GAMMA = 2.9                 # the panel's curve (a PC's is about 2.2)
PANEL_GLOW = (0.010, 0.012, 0.024)   # black on the panel: a faint navy (the backlight through it)
PANEL_BLUR = 0.45                 # px at 1:1


def panel(im):
    """a 128 x 128 RGB screen as the radio's panel shows it, still 128 x 128 (see the notes above)"""
    lut = []
    for ch in range(3):
        g = PANEL_GLOW[ch]
        lut += [int(round(255 * (g + (1 - g) * (v / 255.0) ** PANEL_GAMMA) ** (1 / 2.2))) for v in range(256)]
    return im.convert('RGB').point(lut).filter(ImageFilter.GaussianBlur(PANEL_BLUR))


def scaled(im, cell, panel_view):
    if panel_view:
        return panel(im).resize((cell, cell), Image.BICUBIC)
    return im.resize((cell, cell), Image.NEAREST)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    panel_view = '--panel' in sys.argv
    src, dst = args[0], args[1]
    scale = int(args[2]) if len(args) > 2 else 4
    cols = int(args[3]) if len(args) > 3 else 6
    names = sorted(glob.glob(os.path.join(src, '*.ppm')) + glob.glob(os.path.join(src, '*.png')))
    names = [n for n in names if not n.endswith('-sheet.png')]
    cell = 128 * scale
    pad, lab = 10, 18
    rows = (len(names) + cols - 1) // cols
    S = Image.new('RGB', (cols * (cell + pad) + pad, rows * (cell + pad + lab) + pad), (34, 34, 38))
    d = ImageDraw.Draw(S)
    for i, n in enumerate(names):
        im = Image.open(n).convert('RGB')
        if im.size != (128, 128):
            im = im.resize((128, 128), Image.NEAREST)
        x = pad + (i % cols) * (cell + pad)
        y = pad + (i // cols) * (cell + pad + lab)
        S.paste(scaled(im, cell, panel_view), (x, y + lab))
        d.text((x, y + 3), os.path.splitext(os.path.basename(n))[0] + (' (panel view)' if panel_view else ''),
               fill=(220, 220, 220))
    S.save(dst)
    print(dst, S.size, len(names))


if __name__ == '__main__':
    main()
