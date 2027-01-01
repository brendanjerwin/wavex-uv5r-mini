#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: the home screen's sides, in the emulator (tests/s_sides.txt), checked.

    python3 tests/check_sides.py [OUTDIR]

S1 PTT-B brings B up and transmits on B's frequency only; S2 A/B brings A up and transmits nothing; S3 dual watch:
a signal on the side not shown lights the island green, nothing sent; S4 PTT-A transmits on A only. The side shown is
read from the page dots (the wider white one), the island from its colour; what was sent from the BK4819 writes.

0.1.1, the timing (the emulator's WX_TICKLOG: a #tick line as each pass of the main loop, APP_Tick, begins, and a
#frame line with it giving how many pixels the pass before changed on the screen): S1 PTT-B from A shown keys the
transmitter within 5 passes of the press (its 40 ms of steady contact are 4 passes) and the new side is drawn in that
same pass, after it, in one frame: no slide frames after it; S2 A/B: one frame for the new side, none after it."""
import os
import re
import subprocess
import sys
import zlib

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = sys.argv[1] if len(sys.argv) > 1 else '/tmp/wx-sides'
env = dict(os.environ, WX_BKLOG='1', WX_TICKLOG='1')
subprocess.run([sys.executable, os.path.join(HERE, 'tests', 'emu_session.py'), os.path.join(HERE, 'tests', 's_sides.txt'),
                out], env=env, check=True, stdout=subprocess.DEVNULL)


def png_px(path):
    """a 3x PNG from emu_session: the 128 x 128 pixels as (r, g, b)"""
    d = open(path, 'rb').read()
    w = int.from_bytes(d[16:20], 'big')
    idat, i = b'', 8
    while i < len(d):
        n = int.from_bytes(d[i:i + 4], 'big')
        if d[i + 4:i + 8] == b'IDAT':
            idat += d[i + 8:i + 8 + n]
        i += 12 + n
    raw = zlib.decompress(idat)
    stride = 1 + w * 3
    return lambda x, y: tuple(raw[(3 * y + 1) * stride + 1 + (3 * x + 1) * 3 + k] for k in range(3))


def side_shown(shot):
    px = png_px(os.path.join(out, shot + '.png'))
    a, b = px(60, 122), px(68, 122)          # the page dots: A at 60, B at 68; the side shown is a white pill
    white = lambda c: min(c) > 220
    return 'A' if white(a) and not white(b) else 'B' if white(b) and not white(a) else '?'


def island_green(shot):
    px = png_px(os.path.join(out, shot + '.png'))
    n = sum(1 for y in range(0, 12) for x in range(20, 108) if px(x, y)[1] > 160 and px(x, y)[0] < 120 and px(x, y)[2] < 140)
    return n


ev = open(os.path.join(out, 'events.txt')).read().splitlines()
sent, sec, regs = {}, None, {}
for l in ev:
    if l.startswith('---- '):
        sec = l[5:].split()[0]
        sent[sec] = []
        continue
    m = re.match(r'#bk (\d+) (..) (....)', l)
    if m:
        regs[m.group(2)] = int(m.group(3), 16)
        if m.group(2) == '30' and m.group(3) == 'C1FE' and sec:
            sent[sec].append(regs.get('38', 0) | regs.get('39', 0) << 16)
fails = 0


def check(c, what):
    global fails
    print(('ok   ' if c else 'FAIL ') + what)
    fails += 0 if c else 1


check(side_shown('s1-a-before') == 'A', 'S1 before: A is shown')
check(sent.get('S1') == [44600625], 'S1 PTT-B transmits on B (446.00625) and nothing else: %s' % sent.get('S1'))
check(side_shown('s1-b-shown') == 'B', 'S1 PTT-B brought B up')
check(not sent.get('S2'), 'S2 A/B transmits nothing')
check(side_shown('s2-a-shown') == 'A', 'S2 A/B brought A up')
g = island_green('s3-island-lit')
check(g > 20, 'S3 dual watch: B heard while A is shown lights the island green (%d green pixels)' % g)
check(not sent.get('S3'), 'S3 nothing transmitted')
check(sent.get('S4') == [14652000], 'S4 PTT-A transmits on A (146.520) and nothing else: %s' % sent.get('S4'))
check(side_shown('s4-a-shown') == 'A', 'S4 A stays up')


def timeline(sec_name, start_prefix, stop_prefix):
    """a section's events from its first line starting start_prefix up to one starting stop_prefix: ('tick',),
    ('tx',) (the transmitter keyed: BK4819 0x30 = C1FE) and ('frame', pixels changed by the pass before)"""
    out, on, cur = [], False, None
    for l in ev:
        if l.startswith('---- '):
            cur = l[5:].split()[0]
            continue
        if cur != sec_name:
            continue
        if not on and l.startswith(start_prefix):
            on = True
            continue
        if on and l.startswith(stop_prefix):
            break
        if not on:
            continue
        if l.startswith('#tick'):
            out.append(('tick',))
        elif l.startswith('#frame'):
            out.append(('frame', int(l.split()[2])))
        elif re.match(r'#bk \d+ 30 C1FE', l):
            out.append(('tx',))
    return out


BIG = 800        # a pass that changes this many pixels redrew the card (A/B between two VFO sides: about 1000; a slide
                 # frame moves the whole card, 6000 and more; the island growing or a meter: a few hundred)
t = timeline('S1', '>> PTT b', '>> LCD')
tx_at = next((i for i, e in enumerate(t) if e[0] == 'tx'), None)
ticks_to_tx = sum(1 for e in t[:tx_at] if e[0] == 'tick') if tx_at is not None else None
check(ticks_to_tx is not None and ticks_to_tx <= 5,
      'S1 timing: PTT-B keys the transmitter %s main-loop passes after the press (40 ms debounce = 4)' % ticks_to_tx)
# the pass that keyed it ends at the next #tick; the #frame right after that tick is what that pass drew
after = t[tx_at + 1:] if tx_at is not None else []
nxt = next((i for i, e in enumerate(after) if e[0] == 'tick'), None)
drawn = after[nxt + 1][1] if nxt is not None and nxt + 1 < len(after) and after[nxt + 1][0] == 'frame' else 0
check(drawn > BIG, 'S1 timing: B is drawn in the pass that keyed the transmitter, after it (%d pixels changed)' % drawn)
nt, slide = 0, []
for e in after[(nxt or 0) + 2:]:
    if e[0] == 'tick':
        nt += 1
        if nt > 6:
            break
    elif e[0] == 'frame' and e[1] > BIG:
        slide.append(e[1])
check(drawn > BIG and not slide, 'S1 timing: no slide frames after it (big changes in the next 6 passes: %s)' % slide)
t = timeline('S2', '>> KEY 3', '>> LCD')
big = [e[1] for e in t if e[0] == 'frame' and e[1] > BIG]
check(len(big) == 1, 'S2 timing: A/B draws the new side in one pass, no slide (passes with big changes: %s)' % big)
print('all passed' if not fails else '%d FAILED' % fails)
sys.exit(1 if fails else 0)
