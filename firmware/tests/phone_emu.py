#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: PHONE on the real image in the emulator (as tests/emu_session.py; no network, python3 -I):
JieLi's controller really starts, advertises, stops and starts again, with the FM radio used in between, and after every
step the memory is looked at:
  - the screen's frame, wherever it is then, is what was sent to the panel (nobody else wrote into it);
  - Bluetooth's heap is whole (its blocks add up), nothing failed to get memory; the FM heap is empty when lent back;
  - what lies around the moving parts is as it was: the DAC's ring and the crash record before the frame's second place,
    the 16 bytes that survive a restart, the main stack's end (how deep it got is told);
  - no write went to an address that isn't there.
Then a phone is made up at the serial service (the emulator has no radio waves): its frames and a programming session go
through the image's own code. Bluetooth's four calls about the link are answered by the test from then on.

    python3 tests/phone_emu.py [OUTDIR]        (about 3 minutes; a pretend radio, nothing is sent)
"""
import os
import re
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, 'tests'))
from emu_session import KEYS, SCREENS, TC, EMU, ISA, png  # noqa: E402

OUT = sys.argv[1] if len(sys.argv) > 1 else '/tmp/wx-phone-emu'
os.makedirs(OUT, exist_ok=True)
# a patched copy of the emulator with a few more commands
COPY = os.path.join(OUT, 'emu')
shutil.rmtree(COPY, ignore_errors=True)
shutil.copytree(os.path.dirname(os.path.dirname(EMU)), COPY)
bc = os.path.join(COPY, 'emu', 'boot_chain.py')
src = open(bc).read()
hook = "            if line.startswith('EXT '):      # the external flash as it is now"
assert src.count(hook) == 1
src = src.replace(hook, '''            if line.startswith('MEM '):
                at, n = (int(x, 16) for x in line.split()[1:])
                print('#mem ' + bus.read(at, n).hex(), flush=True)
                line = ''
            if line.startswith('POKE '):
                w = line.split()
                bus.write(int(w[1], 16), bytes.fromhex(w[2]))
                line = ''
            if line.startswith('UNMAPPED'):
                print('#unmapped ' + ' '.join('%s:%d' % kv for kv in sorted(bus.unmapped.items()) if kv[0][0] == 'w'), flush=True)
                line = ''
            if line.startswith('BLE '):          # a phone at the serial service: 1 there, 0 gone, KEY n the six digits, - none
                w = line.split()
                if w[1] == 'KEY':
                    ble['key'] = int(w[2])
                else:
                    ble['on'] = int(w[1])
                    ble['fake'] = 1
                line = ''
            if line.startswith('BLERX '):
                d = bytes.fromhex(line[6:])
                rw = int.from_bytes(bus.read(ble['ring'] + 2, 2), 'little')
                for x in d:
                    bus.write(ble['ring'] + 8 + (rw & 1023), bytes([x]))
                    rw = rw + 1 & 0xFFFF
                bus.write(ble['ring'] + 2, rw.to_bytes(2, 'little'))
                line = ''
''' + hook)
hook = "        def uart_pause(c):"
src = src.replace(hook, '''        ble = {'fake': 0, 'on': 0, 'key': -1, 'ring': int(os.environ['WX_RING'], 16)}

        def fake(name, f):                       # real until a phone is made up
            m.observe[sysm[name]] = lambda c: f(c) if ble['fake'] else None

        def ble_out(c):
            n = min(c.R[1] & 0xFFFF, 20) if c.pc == sysm['BT_SendStart'] else c.R[1] & 0xFFFF
            if not ble['on']:
                return ret(0xFFFFFFFF)
            print('#ble ' + bus.read(c.R[0], n).hex(), flush=True)
            ret(n if c.pc == sysm['BT_SendStart'] else 0)
        if 'BT_SendStart' in sysm:
            fake('BT_SendStart', ble_out)
            fake('BT_Send', ble_out)
            fake('BT_IsConnected', lambda c: ret(ble['on']))
            fake('BT_Passkey', lambda c: ret(ble['key'] & 0xFFFFFFFF))
            fake('BT_PairState', lambda c: ret(1 if ble['key'] >= 0 else 2 if ble['on'] else 0))

''' + hook, 1)
open(bc, 'w').write(src)

ELF = os.path.join(HERE, 'build', 'emu', 'firmware.elf')
sym = {}
for l in subprocess.run([os.path.join(TC, 'llvm-nm'), ELF], capture_output=True, text=True, check=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3:
        sym[p[2]] = int(p[0], 16)
mapt = open(os.path.join(HERE, 'build', 'system.map')).read()
ring = re.search(r'^\s*([0-9a-f]+)\s+[0-9a-f]+\s+[0-9a-f]+\s+\d+\s+\S*wavex_phone\.o:\(\.btram\.bss\.phone\)', mapt, re.M).group(1)
fbp = None
for m in re.finditer(r'^\s*([0-9a-f]+)\s+[0-9a-f]+\s+[0-9a-f]+\s+\d+\s+\S*wavex_gfx\.o:\(\.(?:s?data)[^)]*\)', mapt, re.M):
    fbp = fbp or int(m.group(1), 16)

FRAME_LOW, FRAME2 = sym['__frame_low'], sym['__frame2']
STACK_LO, STACK_HI = 0xC000, 0xD910
env = dict(os.environ, WX_RING=ring)
p = subprocess.Popen(['unshare', '-rn', 'python3', '-I', bc, '--isa', ISA, '--tools', TC, '--dir', os.path.join(HERE, 'build', 'emu'),
                      '--serve', '--lcd', '--calib', '--ext', os.path.join(HERE, 'build', 'test_ext_text.bin')],
                     env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, cwd='/tmp')
log = open(os.path.join(OUT, 'events.txt'), 'w')
fails = oks = 0
ble = bytearray()
last_px = [None]


def ok(c, what):
    global fails, oks
    if c:
        oks += 1
    else:
        fails += 1
    print(('ok   ' if c else 'FAIL ') + what, flush=True)


def upto():                                      # to the "." that asks for the next line; what came before it
    got = []
    while True:
        l = p.stdout.readline()
        if not l:
            log.flush()
            print('\n'.join(got[-12:]))
            raise SystemExit('the emulator stopped')
        l = l.decode('latin1').rstrip('\n')
        if l == '.' or (l.endswith('.') and len(l) < 40 and not l.startswith('#')):
            return got
        if not l.startswith('#lcd') and not l.startswith('#mem'):
            log.write(l[:300] + '\n')
        if l.startswith('#ble '):
            ble.extend(bytes.fromhex(l[5:]))
        if 'OUTSIDE' in l or 'Traceback' in l:
            ok(False, l)
        got.append(l)


def do(line):
    log.write('>> ' + line[:100] + '\n')
    p.stdin.write((line + '\n').encode())
    p.stdin.flush()
    return upto()


def ticks(n):
    for _ in range(n):
        do('')


def key(k, hold=6):
    do('KEY %d %d' % (KEYS[k], hold))
    ticks(hold + 6)


def mem(at, n):
    out = b''
    while n:
        k = min(n, 0x8000)
        out += bytes.fromhex([l for l in do('MEM %x %x' % (at, k)) if l.startswith('#mem')][0][5:])
        at, n = at + k, n - k
    return out


def u32(name):
    return struct.unpack('<I', mem(sym[name], 4))[0]


def lcd(name=None):
    l = [x for x in do('LCD') if x.startswith('#lcd')][0].split()
    if l[2] != 'same':
        last_px[0] = bytes.fromhex(l[2])
    if name:
        png(os.path.join(OUT, name + '.png'), last_px[0])
    return last_px[0]


def where():
    return SCREENS[int([l for l in do('WHERE') if l.startswith('#where')][0].split()[1])]


upto()
ticks(20)
around = {'the DAC\'s ring to the frame (0x22000)': (sym['__frame2'] - 0x48, 0x48), 'the 16 bytes kept (0x2A8F0)': (0x2A8F0, 0x10)}
do('POKE %x %s' % (0x2A848, 'C3' * 0xA8))        # what is free between the frame's end and those
do('POKE %x %s' % (STACK_LO, '5A' * 0x1000))    # the stack's unused part


def look(what, on):
    base = FRAME2 if on else FRAME_LOW
    for _ in range(8):                           # a pass of the main loop goes by with each command: both of one moment
        px = lcd()
        f = mem(base, 0x8000)
        if lcd() == px:
            break
    # the LCD's rows are the frame's as 16-bit words, high byte first in both
    same = f == px or bytes(b for i in range(0, 0x8000, 2) for b in (f[i + 1], f[i])) == px
    if not same:
        png(os.path.join(OUT, 'frame-' + what.replace(' ', '-') + '.png'), f)
        png(os.path.join(OUT, 'panel-' + what.replace(' ', '-') + '.png'), px)
    ok(same, what + ': the frame at 0x%X is what the panel shows' % base)
    ok(mem(0x2A848, 0xA8) == b'\xC3' * 0xA8, what + ': nothing past the frame\'s end')
    if on:
        a, b = sym['__btram_heap_start'], sym['__btram_heap_end']
        h, at, used, n = mem(a, b - a), 0, 0, 0
        while at + 8 <= len(h):
            size, u = struct.unpack_from('<II', h, at)
            if u > 3 or size > len(h):
                break
            used += (size + 8) if u else 0
            n += 1
            at += 8 + size
        ok(len(h) - 8 < at <= len(h) and used == u32('gBtHeapUsed') and u32('gBtAllocFails') == 0 and u32('gFmAllocFails') == 0,
           what + ': Bluetooth\'s heap is whole: %d blocks, %d of %d bytes used, at most %d' % (n, used, len(h), u32('gBtHeapPeak')))
    u = [l for l in do('UNMAPPED') if l.startswith('#unmapped')][0][9:].strip()
    u = ' '.join(x for x in u.split() if not x.startswith('w001c'))     # 0x1C0000-0x1CFFFF: the Bluetooth baseband's own registers
    ok(not u, what + ': no write where nothing is ' + u)
    ok(u32('gFmResets') == 0, what + ': the library asked for no restart (asserts %d)' % u32('gFmAsserts'))


def bt():
    b = mem(sym['gBtLe'], 20)
    return b[0], struct.unpack_from('<I', b, 4)[0]


look('before', False)
key('EXIT')
do('POKE %x %s' % (sym['gUiWhere'], '00' * 4))
key('MENU')
# Phone's page of the grid: by its tile's place (ui.c), tried page by page
found = False
for page in range(6):
    for k in '123456':
        key(k)
        if where() == 'phone':
            found = True
            break
        while where() != 'apps':
            key('EXIT')
            if where() == 'main':
                key('MENU')
                for _ in range(page):
                    key('0')
    if found:
        break
    key('0')
ok(found, 'Phone is on the grid (page %d, key %s)' % (page + 1, k))
lcd('1-off')
fmsym = u32('gFmHeapPeak')
key('MENU')
ticks(6)
st, starts = bt()
ok(st == 6 and starts == 1, 'MENU: the controller runs (step %d, start %d)' % (st, starts))
ok(b'WaveX N0CALL' == mem(sym['gRadioName'], 12), 'its name has the call sign')
lcd('2-on')
look('on', True)
ticks(40)
look('advertising for a while', True)
adv = mem(sym['gBtLe'] + 12, 4)
key('EXIT')
key('EXIT')
key('1')
look('home while it is on', True)
key('EXIT')
# the FM radio takes the block (the side key), then gives it back
key('=', 10)
ticks(20)
st, _ = bt()
ok(st == 0, 'FM on: the controller is stopped')
px = lcd('3-fm')
look('FM plays', False)
ok(u32('gFmHeapUsed') > 4000, 'the FM radio has its memory (%d bytes)' % u32('gFmHeapUsed'))
key('=', 10)
ticks(20)
st, starts = bt()
ok(st == 6 and starts == 2, 'FM off: it is back by itself (start %d)' % starts)
look('on again', True)
# a phone
do('BLE 1')
ticks(8)
lcd('4-connected')


def crc(b):
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021) & 0xFFFF if c & 0x8000 else c << 1
    return c


def frame(t, seq, d=b''):
    b = bytes([t, seq, len(d)]) + bytes(d)
    return b'\xA5' + b + struct.pack('<H', crc(b))


def frames():
    out, b = [], bytes(ble)
    while b:
        if b[0] != 0xA5 or len(b) < 6 or len(b) < b[3] + 6:
            return out, b
        n = b[3]
        out.append((b[1], b[2], b[4:4 + n], crc(b[1:4 + n]) == struct.unpack_from('<H', b, 4 + n)[0]))
        b = b[n + 6:]
    return out, b


def ask(t, seq, d=b'', n=30):
    ble.clear()
    do('BLERX ' + frame(t, seq, d).hex())
    ticks(n)
    got, rest = frames()
    ok(all(f[3] for f in got) and not rest, 'request %d: whole frames, their CRCs right' % t)
    return [f for f in got if f[0] == t | 0x80 and f[1] == seq], got


a, got = ask(1, 1, [1, 1])
ok(a and a[0][2][0] == 0 and a[0][2].endswith(b'N0CALL'), 'hello')
ok(any(f[0] == 0xC2 for f in got), 'and the status comes by itself')
a, _ = ask(2, 2)
f0 = struct.unpack_from('<I', a[0][2], 11)[0]
a, _ = ask(11, 3, b'\0\0\0\0\0')
a2, _ = ask(2, 4)
f1 = struct.unpack_from('<I', a2[0][2], 11)[0]
ok(a[0][2][0] == 0 and f1 != f0, 'channel up: %.5f to %.5f MHz' % (f0 / 1e5, f1 / 1e5))
a, _ = ask(11, 5, b'\x02' + struct.pack('<I', 14652000))
a, _ = ask(9, 6, struct.pack('<iiB', 4771000, -12233000, 1))
ok(a[0][2][0] == 0, 'the position')
a, _ = ask(10, 7, struct.pack('<HBBBBBb', 2026, 12, 24, 20, 15, 30, -16))
ok(a[0][2][0] == 0, 'the clock')
lcd('5-after-requests')
look('requests', True)
# a text: the modem sends it, the try is told
air0 = open(os.path.join(OUT, 'events.txt')).read().count('#fsk ')
a, got = ask(4, 8, b'TEST FROM THE PHONE', 120)
log.flush()
air = open(os.path.join(OUT, 'events.txt')).read().count('#fsk ') - air0
ok(a and a[0][2] == b'\0', 'a text: taken (%r)' % (a[0][2] if a else None))
ok(air >= 1, 'and on the air (%d packets), on the shown side only' % air)
ok(any(f[0] == 0xC3 and f[2][8] == 1 and f[2][9] == 1 for f in got), 'the phone hears that it is going out')
a, got = ask(5, 9)
ok(a and a[0][2][0] == 0 and any(f[0] == 0xC3 and f[2][9] == 4 for f in got), 'stopped from the phone')
look('sending', True)
for n in range(12):                              # its call sign in Morse closes it (97.119): done when the radio is quiet
    a, _ = ask(2, 100 + n, b'', 60)
    if not struct.unpack_from('<H', a[0][2], 6)[0] & 2:
        break
ok(n < 11, 'the Morse ID after it, then quiet')
# APRS opens for a beacon that can't go (no position for APRS): the radio's words come back
a, _ = ask(12, 10)
ok(a and a[0][2][0] == 1 and b'position' in a[0][2], 'a beacon without a position: ' + repr(bytes(a[0][2][1:])))
a, _ = ask(9, 11, struct.pack('<iiB', 4771000, -12233000, 3))
tx0 = open(os.path.join(OUT, 'events.txt')).read().count('#fsk ')
a, _ = ask(12, 12, b'', 260)
print('     (%s)' % where())
ok(where() == 'aprs', 'the beacon opens APRS on the radio')
# (the emulator's clock stands still between two looks, so the check before the AFSK's timing says no: as from the radio's key 1)
ok(a and bytes(a[0][2]) in (b'\0', b'\x01Timer: no TX'), 'and is sent by its own code: ' + repr(bytes(a[0][2]) if a else None))
lcd('6-aprs')
look('APRS', True)
# the CPS over the same link
x = lambda op, ar, off, n, d=b'': (lambda b: b + struct.pack('<H', crc(b)))(b'X' + bytes([op, ar]) + struct.pack('<IH', off, n) + d)   # noqa: E731
ble.clear()                                      # all at once: the emulator reads its next line only when the session is over
do('BLERX ' + (b'PROGRAMCOLORPROU' + x(0, 0, 0, 0) + x(1, 1, 0, 256) + b'E').hex())
ticks(6)
got = bytes(ble)
ok(got[:1] == b'\x06', 'the programming hello')
info, rec = got[1:44], got[44:311]
ok(info[9:13] == b'WXM2' and crc(info[:-2]) == struct.unpack('<H', info[-2:])[0], 'info')
ok(rec[9:11] == b'WX' and crc(rec[:-2]) == struct.unpack('<H', rec[-2:])[0] and struct.unpack_from('<ii', rec, 9 + 72) == (4771000, -12233000),
   'the settings, with the position the phone set')
look('programming', True)
a, _ = ask(2, 20)
ok(bool(a), 'after it the phone goes on')
# transmitting: what it may send at all is the radio's rules; then the link goes, and Bluetooth off
do('BLE 0')
ticks(6)
do('PTT a 400')
ticks(30)
ok(bt()[0] == 6, 'a transmission by PTT with Bluetooth on')
ticks(60)
look('after PTT', True)
key('EXIT', 6)
while where() != 'phone':
    while where() != 'apps':
        key('EXIT')
        if where() == 'main':
            key('MENU')
    for _ in range(page):
        key('0')
    key(k)
key('MENU')
ticks(8)
ok(bt()[0] == 0, 'off')
look('off', False)
ok(u32('gFmHeapUsed') == 0, 'the FM heap is empty')
key('=', 10)
ticks(20)
ok(u32('gFmHeapUsed') > 4000 and u32('gFmAllocFails') == 0, 'the FM radio after it')
look('FM after it', False)
key('=', 10)
st = mem(STACK_LO, 0x1000)
deep = next((i for i, v in enumerate(st) if v != 0x5A), 0x1000)
ok(deep > 256, 'the main stack: at most %d of %d bytes used' % (STACK_HI - STACK_LO - deep, STACK_HI - STACK_LO))
p.stdin.write(b'QUIT\n')
p.stdin.flush()
print('%d ok, %d FAIL' % (oks, fails))
sys.exit(1 if fails else 0)
