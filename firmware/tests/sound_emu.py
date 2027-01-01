#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: Pictures, the talking radio and the weather warnings on the real image in the emulator
(tests/emu_session.py with a patched copy of the emulator that knows a few things more: the timer's counts, the DAC's
samples, the sound level at the radio chip). A pretend radio: nothing is sent.

    python3 tests/sound_emu.py pics|talk|alerts OUTDIR        (3, 1 and 2 minutes)

pics: a test card and an uploaded picture go out whole; the tones written to the chip are put back together into the
      picture by their times (OUTDIR/*.png), with the VIS number, the line times, the Morse call sign, and what stops it
talk: what the voice says, into OUTDIR/talk.wav, and that it is silent while a signal is heard or PTT is pressed
alerts: three SAME headers at the modem, the alarm, the card; a weekly test; the background's looks and the 1050 Hz tone
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import wave
import zlib

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
what, OUT = sys.argv[1], os.path.abspath(sys.argv[2])
os.makedirs(OUT, exist_ok=True)
EMU = os.environ.get('WX_EMU', '/tmp/emu-wx/emu/boot_chain.py')
COPY = os.path.join(OUT, 'emu')
shutil.rmtree(COPY, ignore_errors=True)
shutil.copytree(os.path.dirname(os.path.dirname(EMU)), COPY, ignore=shutil.ignore_patterns('build', '__pycache__'))
bc = os.path.join(COPY, 'emu', 'boot_chain.py')
s = open(bc).read()


def put(old, new):
    global s
    assert s.count(old) == 1, (s.count(old), old)
    s = s.replace(old, new)


# the crystal timer's counts (375 a millisecond): each look 64 us later; SYSTEM_Ms goes on from it
put("    m.observe[sysm['SYSTEM_Ms']] = ms\n", """    m.observe[sysm['SYSTEM_Ms']] = ms
    raw = [0]

    def sys_raw(c):
        raw[0] = max(raw[0] + 24, clock[0] * 375)
        clock[0] = raw[0] // 375
        ret(raw[0] & 0xFFFFFFFF)
    m.observe[sysm['SYSTEM_Raw']] = sys_raw
""")
put("        signal = [0]\n", "        signal = [0]\n        level = [30, 0]\n")
put("            return ret(bk.get(c.R[0], 0))\n        m.observe[sysm['BK4819_ReadRegister']] = bk_read\n",
    """            if c.R[0] == 0x6F:                   # the sound's level: LEVEL n [wobble]
                level[1] += 1
                return ret(level[0] + (level[1] * 7 % 13 if len(level) > 2 and level[2] else 0))
            return ret(bk.get(c.R[0], 0))
        m.observe[sysm['BK4819_ReadRegister']] = bk_read
""")
put("            if line.startswith('BATT '):", """            if line.startswith('LEVEL '):
                w = line.split()
                level[:] = [int(w[1]), 0, int(w[2]) if len(w) > 2 else 0]
                line = ''
            if line.startswith('BATT '):""")
put("            r, v = c.R[0], c.R[1]\n            bk[r] = v\n", """            r, v = c.R[0], c.R[1]
            bk[r] = v
            if r in (0x70, 0x71, 0x30, 0x36, 0x7D):
                print('#t %d %02X %04X %d' % (max(raw[0], clock[0] * 375), r, v & 0xFFFF, bk.get(0x38, 0) | bk.get(0x39, 0) << 16), flush=True)
""")
put("        if a.tones and 'FMRX_Tone2' in sysm:\n", """        pcm = {'q': 0, 't': 0}

        def pcm_left():
            pcm['q'] = max(0, pcm['q'] - 8 * (clock[0] - pcm['t']))
            pcm['t'] = clock[0]
            return pcm['q']

        def pcm_put(c):
            n = min(c.R[1], 512 - pcm_left())
            pcm['q'] += n
            print('#pcm %d %s' % (clock[0], bus.read(c.R[0], 2 * n).hex()), flush=True)
            ret(n)
        for n, f in (('FMRX_PcmStart', lambda c: (print('#voice on %d' % clock[0], flush=True), ret(1))), ('FMRX_PcmPut', pcm_put),
                     ('FMRX_PcmQueued', lambda c: ret(pcm_left())), ('FMRX_PcmPump', lambda c: ret()),
                     ('FMRX_PcmStop', lambda c: (print('#voice off %d' % clock[0], flush=True), ret())),
                     ('FMRX_BeepPrepare', lambda c: ret(1)), ('FMRX_BeepOff', lambda c: ret()), ('FMRX_BeepTick', lambda c: ret())):
            m.observe[sysm[n]] = f
        if a.tones and 'FMRX_Tone2' in sysm:
""")
open(bc, 'w').write(s)

sess = open(os.path.join(HERE, 'tests/emu_session.py')).read()       # its script lines, and one more: level N [1]
sess = sess.replace("        elif w[0] == 'fskraw':", "        elif w[0] == 'level':\n            queue.append('LEVEL ' + ' '.join(w[1:]))\n        elif w[0] == 'fskraw':")
sess = sess.replace("HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))", "HERE = %r" % HERE)
sess = sess.replace("sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))", "sys.path.insert(0, %r)" % os.path.join(HERE, 'tests'))
open(os.path.join(OUT, 'session.py'), 'w').write(sess)

bad = 0


def check(ok, text):
    global bad
    bad += not ok
    print(('ok   ' if ok else 'FAIL ') + text, flush=True)


def ext_file(name, x=None, pic=None):
    p = os.path.join(OUT, name)
    subprocess.run([sys.executable, '-I', os.path.join(HERE, 'tests/mk_test_ext.py'), p, '--range', 'full', '--text', 'N0CALL'],
                   check=True, stdout=subprocess.DEVNULL, cwd=HERE)
    e = bytearray(open(p, 'rb').read())
    r = bytearray(256)
    r[0:3] = b'WX\x01'
    r[18:22] = b'\xff' * 4
    r[22:54] = b'\xff' * 32
    for k, v in (x or {}).items():
        r[k] = v
    r[252:256] = zlib.crc32(r[:252]).to_bytes(4, 'little')
    e[0x1F9000:0x1F9100] = r
    if pic:
        e[0x100000:0x100000 + len(pic)] = pic
    open(p, 'wb').write(e)
    return p


def run(name, ext, lines):
    d = os.path.join(OUT, name)
    f = os.path.join(OUT, name + '.txt')
    open(f, 'w').write('args --calib --pins --tones --ext %s\n' % ext + lines)
    r = subprocess.run([sys.executable, os.path.join(OUT, 'session.py'), f, d], env=dict(os.environ, WX_EMU=bc, WX_EMU_IDLE='600'),
                       capture_output=True, text=True)
    print(r.stdout.strip())
    check(r.returncode == 0, name + ': the session')
    return open(os.path.join(d, 'events.txt')).read().split('\n')


HOME = 'batt 700\nrx 0\nwait 170\n'


def grid(app):                               # home to an app: from the grid's end, back
    n = (3 - app // 6) * 10 + 4 + (app // 6 * 6 + 5 - app) + 1     # the dock is passed on every page
    return 'key MENU\nwait 8\n' + 'key UP 25\nwait 3\n' * n + 'expect scr=apps app=%d\nkey MENU\nwait 10\n' % app


# ------------------------------------------------------------------------------------------------- pictures
def ycc(r, g, b):
    return (16 + (65.738 * r + 129.057 * g + 25.064 * b) / 256, 128 + (112.439 * r - 94.154 * g - 18.285 * b) / 256,
            128 + (-37.945 * r - 74.494 * g + 112.439 * b) / 256)


def a_picture():
    y, c = bytearray(), bytearray()
    for n in range(240):
        for x in range(320):
            p = ((x * 255) // 319, n, 255 - n) if (x // 32 + n // 32) & 1 else (220, 190, (x * 3) & 255)
            v = ycc(*p)
            y.append(round(v[0]))
            if not x & 1:
                c.append(round(v[2] if n & 1 else v[1]))
    d = bytes(y + c)
    h = b'WXPC' + bytes([1, 1, 0, 0]) + struct.pack('<HHII', 320, 240, 115200, zlib.crc32(d)) + b'Squares'.ljust(24, b'\0') + bytes(16) + b'DONE'
    return h + d


def off_air(ev, png_name):
    """the tones the chip was given, by their times: VIS, lines, the picture, the Morse after it"""
    on = [(int(a), int(r, 16), int(v, 16), int(f)) for a, r, v, f in
          (m.groups() for m in (re.match(r'#t (\d+) (\w\w) (\w{4}) (\d+)$', l) for l in ev) if m)]
    keyed = [i for i, t in enumerate(on) if t[1] == 0x30 and t[2] == 0xC3FA]
    if not keyed:
        return None
    on = on[keyed[-1]:]
    tones = [(t, w / 10.32444) for t, r, w, _ in on if r == 0x71 and w]
    end = [t for t, r, w, _ in on if r == 0x30 and w != 0xC3FA]
    f0 = on[0][3]
    # the break: the first 1200 Hz
    first = next(i for i, (t, f) in enumerate(tones) if abs(f - 1200) < 5)
    t0 = tones[first][0] - 300 * 375
    ts = [t for t, _ in tones]
    import bisect

    def at(t):
        return tones[max(0, bisect.bisect_right(ts, t) - 1)][1]
    vis = sum((at(t0 + (640 + 30 * k + 15) * 375) < 1200) << k for k in range(8))
    p0 = t0 + 910 * 375
    syncs = [t for t, f in tones if abs(f - 1200) < 5 and t >= p0 - 40]
    if len(syncs) == 239:                    # the first line's sync goes on from the VIS's stop bit: no new tone
        syncs.insert(0, p0)
    late = max(abs(t - (p0 + n * 56250)) for n, t in enumerate(syncs[:240])) if len(syncs) >= 240 else 1 << 30
    val = lambda f: max(0, min(255, (f - 1500) * 255 / 800))
    Y = [[val(at(p0 + n * 56250 + 4500 + (x + .6) * 33000 / 320)) for x in range(320)] for n in range(240)]
    C = [[val(at(p0 + n * 56250 + 39750 + (x + .6) * 16500 / 160)) for x in range(160)] for n in range(240)]
    from PIL import Image
    im = Image.new('RGB', (320, 240))
    px = im.load()
    for n in range(240):
        for x in range(320):
            y, ry, by = 1.164 * (Y[n][x] - 16), C[n & ~1][x // 2] - 128, C[n | 1][x // 2] - 128
            px[x, n] = tuple(max(0, min(255, round(v))) for v in (y + 1.596 * ry, y - .813 * ry - .391 * by, y + 2.018 * by))
    im.resize((640, 480)).save(os.path.join(OUT, png_name))
    key = [(t, w >> 15) for t, r, w, _ in on if r == 0x70 and t > p0 + 240 * 56250]
    return dict(f=f0, vis=vis, late=late / 375, lines=len(syncs), Y=Y, C=C, key=key, per=len([1 for t in ts if p0 <= t < p0 + 240 * 56250]) / 240,
                total=(end[0] - on[0][0]) / 375000 if end else None)


def morse(key):
    CODE = {'.-': 'A', '-...': 'B', '-.-.': 'C', '-..': 'D', '.': 'E', '.-..': 'L', '-.': 'N', '-----': '0'}
    out, sym = '', ''
    for (t, on), (t2, _) in zip(key, key[1:]):
        ms = (t2 - t) / 375
        if on:
            sym += '-' if ms > 120 else '.'
        elif ms > 120 and sym:
            out += CODE.get(sym, '?') + (' ' if ms > 300 else '')
            sym = ''
    return out + CODE.get(sym, '?' if sym else '')


if what == 'pics':
    pic = a_picture()
    e = ext_file('pics.bin', pic=pic)
    freq = 'key 1\nkey 4\nkey 5\nkey 5\nkey 0\nkey 0\nkey #\nwait 10\nexpect freq=14550000\n'
    ev = run('one', e, HOME + freq + grid(20) + 'expect scr=pics\nshot list\nkey MENU\nwait 10\nshot look\nkey MENU 20\nwait 30\nshot sending\nwait 700\nshot sent\n'
             'key EXIT\nwait 5\nshot list2\nnote END\n')
    r = off_air(ev, 'one.png')
    check(bool(r), 'something went out')
    if r:
        check(r['f'] == 14550000, 'on %d' % r['f'])
        check(r['vis'] == 0x88, 'VIS %02X' % r['vis'])
        check(r['lines'] == 240 and r['late'] < 1.0, '%d lines, each at most %.2f ms from its place' % (r['lines'], r['late']))
        d = pic[64:]
        off = sum(abs(r['Y'][n][x] - d[n * 320 + x]) for n in range(240) for x in range(320)) / 76800
        offc = sum(abs(r['C'][n][x] - d[76800 + n * 160 + x]) for n in range(240) for x in range(160)) / 38400
        check(off < 6 and offc < 6, 'the picture sent is the one kept: brightness %.1f, colour %.1f off' % (off, offc))
        check(morse(r['key']) == 'DE N0CALL', 'the ID: "%s"' % morse(r['key']))
        check(r['total'] and 40 < r['total'] < 47, 'keyed for %.1f s, %.0f tones a line here' % (r['total'] or 0, r['per']))
    # the test card; EXIT stops it; a signal's side on GMRS refused; a cable byte ends it
    ev = run('two', e, HOME + freq + grid(20) + 'key DOWN\nkey MENU\nwait 10\nshot card\nkey MENU 20\n' + 'wait 40\npress EXIT 20\nwait 60\nshot stopped\nnote END\n')
    r = off_air(ev, 'two.png')
    check(bool(r) and r['total'] is not None and r['total'] < 15 and not r['key'], 'EXIT: stopped after %.1f s, no more tones' % (r['total'] if r else -1))
    ev = run('three', e, HOME + 'key 4\nkey 6\nkey 2\nkey 6\nkey 2\nkey 5\nkey #\nwait 10\n' + grid(20) + 'key MENU\nwait 10\nshot gmrs\nkey MENU\nwait 20\nnote END\n')
    check(not [l for l in ev if re.match(r'#t \d+ 30 C', l)], 'GMRS: nothing keyed')

# ------------------------------------------------------------------------------------------------- the voice
if what == 'talk':
    e = ext_file('talk.bin', {84: 2, 85: 12, 86: 1})
    ev = run('talk', e, HOME + 'wait 250\nnote UP\nkey UP\nkey UP\nwait 250\nnote AB\nkey AB\nwait 250\nnote CUT\nkey DOWN\nwait 60\nrx 1\nwait 100\nrx 0\nwait 100\n'
             'note HEARD\nrx 1\nwait 20\nkey UP\nwait 200\nrx 0\nwait 100\nnote PTT\nkey UP\nwait 60\nptt a 400\nwait 150\nnote MENU\nkey MENU\nwait 200\nkey DOWN\nwait 200\nkey EXIT\nnote END\n')
    parts, now = {}, 'START'
    t_on = None
    for l in ev:
        if l.startswith('---- '):
            now = l[5:]
        m = re.match(r'#pcm (\d+) (\w*)$', l)
        if m:
            parts.setdefault(now, []).append((int(m[1]), bytes.fromhex(m[2])))
    w = wave.open(os.path.join(OUT, 'talk.wav'), 'wb')
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(8000)
    for k in parts:
        d = b''.join(b for _, b in parts[k])
        w.writeframes(d + bytes(8000))
        one = wave.open(os.path.join(OUT, 'talk-%s.wav' % k), 'wb')
        one.setnchannels(1); one.setsampwidth(2); one.setframerate(8000); one.writeframes(d); one.close()
        print('  %-6s %.1f s' % (k, len(d) / 16000))
    w.close()
    sec = lambda k: sum(len(b) for _, b in parts.get(k, [])) / 16000
    for k in ('START', 'UP', 'AB', 'MENU'):
        check(sec(k) > 0.8, 'it speaks: ' + k)
    check(sec('HEARD') < 0.05, 'silent while a signal is heard')
    check(0 < sec('CUT') < sec('UP'), 'cut short by a signal')
    check(not [l for l in ev if re.match(r'#t \d+ (70|71) ', l) and int(l.split()[3], 16) & 0x8000 and l.split()[2] == '70'], 'never by the radio chip')

# ------------------------------------------------------------------------------------------------- the warnings
def same(text):
    bits = []
    for b in [0xAB] * 12 + list(text.encode()):
        bits += [b >> k & 1 for k in range(8)]
    bits += [0] * (-len(bits) % 16)
    return bytes(sum(bits[i + k] << (7 - k) for k in range(8)) for i in range(0, len(bits), 8)).hex()


if what == 'alerts':
    e = ext_file('alerts.bin', {81: 1, 84: 1, 85: 10})
    H = 'ZCZC-WXR-TOR-020177-020045+0045-3121940-KTOP/NWS-'
    T = 'ZCZC-WXR-RWT-020177-020045+0100-3121900-KTOP/NWS-'
    ev = run('app', e, HOME + 'level 30 1\nrx 16255000\n' + grid(9) + 'expect scr=weather\nwait 60\nshot weather\nnote TEST\n'
             + ('fskraw %s\nwait 160\n' % same(T)) * 3 + 'shot test\nexpect scr=weather\nnote WARN\n'
             + ('fskraw %s\nwait 160\n' % same(H)) * 2 + 'wait 20\nexpect scr=alerts\nshot card\nwait 700\nshot card2\nkey EXIT\nwait 5\nshot list\nkey EXIT\nwait 10\n'
             'expect scr=weather\nnote END\n')
    a, b = (next(i for i, l in enumerate(ev) if l == '---- ' + k) for k in ('TEST', 'WARN'))
    check(not [l for l in ev[a:b] if l.startswith('#dac')], 'a weekly test makes no sound')
    check(len([l for l in ev[b:] if l.startswith('#dac')]) >= 14, 'the alarm sounds')
    check(any(l.startswith('#pcm') for l in ev[b:]), 'the voice says it')
    check(not [l for l in ev if re.match(r'#t \d+ 30 (C1FE|C3FA)', l)], 'nothing was sent')
    e = ext_file('watch.bin', {81: 2, 84: 1})
    ev = run('watch', e, 'batt 700\nlevel 30 1\nrx 16255000\nwait 170\n' + 'wait 2200\nshot home\nexpect scr=main\nnote PTT\nptt a 300\nwait 60\nnote TONE\nlevel 42 0\nwait 1500\nshot tone\n'
             'expect scr=alerts\nwait 500\nkey EXIT\nkey EXIT\nwait 30\nexpect scr=main\nlevel 30 1\nwait 100\nnote END\n')
    f = [int(l.split()[4]) for l in ev if l.startswith('#t ') and l.split()[2] == '30' and l.split()[3] == 'BFF1']
    looks = sum(1 for x, y in zip(f, f[1:]) if y == 16255000 and x != y)
    check(looks >= 2, '%d looks at the weather channel' % looks)
    tx = [int(l.split()[4]) for l in ev if re.match(r'#t \d+ 30 (C1FE|C3FA)', l)]
    check(tx and all(x != 16255000 for x in tx), 'PTT sends on the shown side: %s' % sorted(set(tx)))

print('sound_emu %s: %d FAIL' % (what, bad))
sys.exit(1 if bad else 0)
