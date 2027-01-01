#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: drive the image in Open UV-5R Mini's emulator (a patched copy, emu/boot_chain.py
--serve --lcd) with a script of keys, PTT presses and signals, saving screenshots as PNG. Runs it without network access
(unshare -rn) and with python3 -I, as the project's rules ask for third-party tools.

    python3 tests/emu_session.py SCRIPT OUTDIR

SCRIPT lines: wait N | key NAME [polls held] | press NAME polls (held, the script goes on) | ptt a|b|ab|- [ms] |
              switch off|on (0.2.0: the power switch) |
              rx 0|1|FREQ | rssi N | ctcss N (0.1 Hz, 0 none) | batt N | shot NAME | cable HEX | note TEXT |
              fskmsg SENDER NUM TEXT (a TEXT message at the modem, its packets one after the other; hex IDs) |
              fskreply REPLIER (the receipt for the last TEXT packet the radio sent) | fskraw HEX (one packet) |
              fskway K fskmsg|fskreply ... (0.2: the same, sent the k-th way: 1 inverted, 2 byte pairs swapped,
              3 both, as the WaveX DM-32's software modem may send before it has heard a WaveX radio) |
              expect K=V ... (where the screens are now, src/wavex/ui.c gUiWhere: scr=NAME app=N page=N side=a|b
              fm=off|play|held|tx khz=N freq=N (the shown side's, 10 Hz) entry=N (digits being typed);
              in TEXT also texts=N sent=none|sending|delivered|failed|stopped|sent|noreply|notconf|busy unread=N
              txr=idle|listen|receiving|sending|id view=thread|browse|msg|pick|ask (0.2); each one not as expected
              is a FAIL line, and the run ends
              "expect: n ok, m FAIL")
"""
import os
import queue as queue_mod
import struct
import subprocess
import sys
import threading
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import txt_wire  # noqa: E402  (TEXT packets, tests/txt_wire.py)

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# the toolchain, Open UV-5R Mini's emulator (a patched copy, patched: tests/emu-boot_chain.patch) and the instruction
# set it needs: beside the repo unless set
TC = os.environ.get('PI32V2_TOOLS', os.path.join(HERE, '..', 'toolchain', 'pi32v2-llvm-23.1.8-1-linux-x64', 'bin'))
EMU = os.environ.get('WX_EMU', '/tmp/emu-wx/emu/boot_chain.py')
ISA = os.environ.get('WX_ISA', os.path.join(HERE, '..', 'ref', 'pi32v2-isa'))
# the screens (src/wavex/wx.h Screen_t) and the FM radio's states (fm.c), as "expect" names them
SCREENS = ['main', 'apps', 'channels', 'scan', 'weather', 'smeter', 'light', 'settings', 'keytest', 'about', 'signal',
           'tools', 'battery', 'fm', 'text', 'scope', 'finder', 'recent', 'tonescan', 'edit', 'snake', 'range',
           'share', 'chcheck', 'dfind', 'rptchk', 'rfi', 'tmach', 'sat',   # the newer tool apps (src/wavex/uniq.h)
           'games', 'tetris', 'g2048', 'counter', 'lists', 'clock', 'fox',
           'zones', 'signals', 'dtmf', 'aprs',
           'match', 'doctor', 'simple', 'pics', 'phone', 'alerts', 'where', 'sos']   # 0.2.0: ext.h        # (0.1.2: apps3.h; 0.1.3 aprs)
ZPAGES = ['zones', 'zone', 'zch', 'pick', 'menu', 'edit', 'zpick', 'name', 'find']    # src/wavex/zui.c P_*
FMSTATE = ['off', 'play', 'held', 'tx']
TXSTATE = {0: 'heard', 1: 'sending', 2: 'delivered', 3: 'failed', 4: 'stopped', 5: 'sent', 6: 'noreply', 7: 'notconf',
           8: 'busy', 255: 'none'}                                                         # wx.h TXM_*
TVIEW = ['thread', 'browse', 'msg', 'pick', 'ask']                                        # apps2.c TV_*
TXRSTATE = ['idle', 'listen', 'receiving', 'sending', 'id']                                    # wx.h TXR_*
KEYS = {'=': 0, 'VM': 2, 'AB': 3, 'LAMP': 4, 'MENU': 5, 'UP': 6, 'DOWN': 7, 'EXIT': 8, '1': 9, '2': 10, '3': 11,
        '*': 12, '4': 13, '5': 14, '6': 15, '0': 16, '7': 17, '8': 18, '9': 19, '#': 20}


def png(path, px, scale=3):
    w = h = 128
    rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            v = px[(y * w + x) * 2] << 8 | px[(y * w + x) * 2 + 1]
            rgb = bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
            row += rgb * scale
        for _ in range(scale):
            rows.append(b'\x00' + bytes(row))
    raw = b''.join(rows)
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w * scale, h * scale, 8, 2, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def main():
    script, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    extra = []
    lines = [l.strip() for l in open(script) if l.strip() and not l.startswith('#')]
    if lines and lines[0].startswith('args '):
        # paths under build/ are the repo's (the emulator runs in /tmp)
        extra = [os.path.join(HERE, a) if a.startswith('build/') else a for a in lines.pop(0)[5:].split()]
    cmd = ['unshare', '-rn', 'python3', '-I', EMU, '--isa', ISA, '--tools', TC, '--dir',
           os.path.join(HERE, 'build', 'emu'), '--serve', '--lcd'] + extra
    env = dict(os.environ)
    p = subprocess.Popen(cmd, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd='/tmp')
    events = open(os.path.join(out, 'events.txt'), 'w')
    queue = []
    expects = []
    exp_ok = exp_bad = 0
    for l in lines:
        w = l.split()
        if w[0] == 'wait':
            queue += [''] * int(w[1])
        elif w[0] == 'key':
            hold = int(w[2]) if len(w) > 2 else 60          # polls the key is held (a long press: 140)
            queue.append('KEY %d %d' % (KEYS[w[1]], hold))
            queue += [''] * (hold + 15)
        elif w[0] == 'press':
            queue.append('KEY %d %d' % (KEYS[w[1]], int(w[2])))
        elif w[0] == 'ptt':
            queue.append('PTT ' + ' '.join(w[1:]))
        elif w[0] == 'switch':                  # (0.2.0) the power switch: off (the run ends as the power goes) or on
            queue.append('SWITCH ' + ('1000000' if w[1] == 'off' else '0'))      # (off for so many looks at the pin)
        elif w[0] == 'rx':
            queue.append('RX ' + w[1])
        elif w[0] == 'rssi':
            queue.append('RSSI ' + w[1])
        elif w[0] == 'ctcss':                   # (0.1.2) the signal's CTCSS tone, 0.1 Hz (the chip's tone scan hears it)
            queue.append('CTCSS ' + w[1])
        elif w[0] == 'dtmf':                     # (0.1.2) DTMF digits heard while there is a signal (rx 1)
            queue.append('DTMF ' + w[1])
        elif w[0] == 'batt':
            queue.append('BATT ' + w[1])
        elif w[0] == 'shot':
            queue.append('LCD:' + w[1])
        elif w[0] == 'cable' and w[1].startswith('EXT:'):     # the external flash as it is now, into a file
            queue.append('EXT ' + (os.path.join(HERE, w[1][4:]) if w[1][4:].startswith('build/') else w[1][4:]))
        elif w[0] == 'cut':                     # a power cut at the n-th flash erase or program from now: the flash
            queue.append('CUT %s %s' % (w[1], os.path.join(HERE, w[2]) if w[2].startswith('build/') else w[2]))
        elif w[0] == 'cable':
            queue.append(w[1])
        elif w[0] == 'note':
            queue.append('NOTE:' + ' '.join(w[1:]))
        elif w[0] in ('fskmsg', 'fskway') and (w[0] == 'fskmsg' or w[2] == 'fskmsg'):
            # the packets 0.4 s apart (a word every 35.6 ms, 16 words, the lead-in); fskway K: the k-th way (txt_wire.way)
            k_way, a = (int(w[1]), w[3:]) if w[0] == 'fskway' else (0, w[1:])
            for k, pk in enumerate(txt_wire.message(int(a[0], 16), int(a[1], 16), ' '.join(a[2:]))):
                if k:
                    queue += [''] * 40
                queue.append('FSK ' + txt_wire.way(pk, k_way).hex())
        elif w[0] == 'fskreply' or (w[0] == 'fskway' and w[2] == 'fskreply'):
            queue.append('FSKREPLY ' + (w[1] if w[0] == 'fskreply' else w[3] + ' ' + w[1]))
        elif w[0] == 'ring':                   # (1.0.6) words on the air at the chip's rate, into its ring of 8
            queue.append('RING ' + w[1])
        elif w[0] == 'fskraw':
            queue.append('FSK ' + w[1])
        elif w[0] == 'expect':
            queue.append('WHERE')
            expects.append(dict(x.split('=', 1) for x in w[1:]))
    shots = 0
    pending = None
    last = None
    last_fsk = None                              # the payload of the last TEXT packet the radio sent (#fsk)
    # the emulator's lines through a queue, so a run that goes quiet (the radio waiting dark after an empty battery
    # asks for no more input) is stopped after WX_EMU_IDLE seconds of silence instead of hanging
    lineq = queue_mod.Queue()

    def reader():
        for l in p.stdout:
            lineq.put(l)
        lineq.put(None)
    threading.Thread(target=reader, daemon=True).start()
    idle = float(os.environ.get('WX_EMU_IDLE', '120'))
    while True:
        try:
            line = lineq.get(timeout=idle)
        except queue_mod.Empty:
            events.write('---- (no output from the emulator for %d s: stopped)\n' % idle)
            print('no output from the emulator for %d s: stopped' % idle)
            p.kill()
            break
        if line is None:
            break
        line = line.rstrip('\n')
        # the radio's own cable bytes (an ACK, 0x06) are written out as they are, so the emulator's "." that asks for
        # the next line can follow them on the same line: keep the bytes as an event, and answer the "."
        if len(line) > 1 and line.endswith('.') and any(ord(ch) < 32 or ord(ch) > 126 for ch in line[:-1]):
            events.write('#cable-out ' + line[:-1].encode('latin1').hex() + '\n')
            line = '.'
        if line.startswith('#lcd'):
            parts = line.split()
            if parts[2] != 'same':
                last = bytes.fromhex(parts[2])
            # asked for (LCD), or taken at a time set in WX_SHOT_AT (the boot screen: no cable polls then)
            png(os.path.join(out, (pending or 'at-%s' % parts[1]) + '.png'), last)
            shots += 1
            pending = None
            continue
        if line.startswith('#where') and expects:
            v = [int(x) for x in line.split()[1:]]
            now = {'scr': SCREENS[v[0]] if v[0] < len(SCREENS) else str(v[0]), 'app': str(v[1]), 'page': str(v[2]),
                   'side': 'ab'[v[3] & 1], 'fm': FMSTATE[v[4]] if v[4] < len(FMSTATE) else str(v[4]), 'khz': str(v[5])}
            if len(v) >= 8:                      # (0.1.1) the shown side's frequency (10 Hz) and the digits being typed
                now.update(freq=str(v[6]), entry=str(v[7]))
            if now['scr'] == 'zones':            # ZONES, the channel menu and editor: src/wavex/zui.c ZUI_Where
                w = v[5]
                now.update(zpage=ZPAGES[w & 15] if (w & 15) < len(ZPAGES) else str(w & 15), zsel=str((w >> 4 & 0xFFF) - 1),
                           ask=str(w >> 21 & 7), zone=str(w >> 24 & 31))
            if now['scr'] == 'text':             # TEXT: src/wavex/txtradio.c TXR_Where
                w = v[5]
                now.update(texts=str(w & 255), sent=TXSTATE.get(w >> 8 & 255, str(w >> 8 & 255)),
                           unread=str(w >> 16 & 255), txr=TXRSTATE[w >> 24 & 7] if (w >> 24 & 7) < 5 else '?',
                           view=TVIEW[w >> 27 & 7] if (w >> 27 & 7) < len(TVIEW) else '?')
            if now['scr'] == 'signals':          # SIGNALS: src/wavex/sig_signals.c sg_where
                w = v[5]
                now.update(lines=str(w & 15), good=str(w >> 4 & 15), bad=str(w >> 8 & 3), rx=str(w >> 10 & 1),
                           ready=str(w >> 11 & 1), inv=str(w >> 12 & 1), digits=str(w >> 13 & 15),
                           last='0123456789ABCD*#'[w >> 17 & 15], unit='%03X' % (w >> 21 & 0x7FF))
            if now['scr'] == 'aprs':             # APRS: src/wavex/sig_aprs.c ap_where
                w = v[5]
                now.update(stations=str(w & 15), view=['list', 'card', 'msgs', 'set'][w >> 4 & 3], frames=str(w >> 6 & 63),
                           sent=str(w >> 12 & 15), rx=str(w >> 16 & 1), msgs=str(w >> 17 & 15), inv=str(w >> 21 & 1))
            if now['scr'] == 'dtmf':             # DTMF: src/wavex/sig_dtmf.c dm_where
                w = v[5]
                now.update(digits=str(w & 31), sending=str(w >> 5 & 1), sent=str(w >> 6 & 15), at=str(w >> 10 & 15))
            want = expects.pop(0)
            bad = ['%s=%s (is %s)' % (k, x, now.get(k)) for k, x in want.items() if now.get(k) != x]
            if bad:
                exp_bad += 1
                msg = 'FAIL expect ' + ', '.join(bad)
                print(msg)
            else:
                exp_ok += 1
                msg = 'ok   expect ' + ' '.join('%s=%s' % kv for kv in want.items())
            events.write(line + '\n' + msg + '\n')
            continue
        if line.startswith('#fsk '):
            last_fsk = bytes.fromhex(line.split()[3])
        if line != '.':
            events.write(line + '\n')
            if 'FAIL' in line or 'Traceback' in line or 'Error' in line:
                print(line)
            continue
        # the emulator waits for the next line
        while queue and queue[0].startswith('NOTE:'):
            events.write('---- ' + queue.pop(0)[5:] + '\n')
        if not queue:
            p.stdin.write('QUIT\n')
            p.stdin.flush()
            break
        item = queue.pop(0)
        if item.startswith('FSKREPLY '):          # the receipt for what the radio just sent (sent the k-th way: FSKREPLY ID K)
            got = txt_wire.parse(last_fsk) if last_fsk and len(last_fsk) == 32 else None
            if got and got['kind'] == 'msg':
                f = item.split()
                item = 'FSK ' + txt_wire.way(txt_wire.reply(int(f[1], 16), got['id'], got['num']),
                                             int(f[2]) if len(f) > 2 else 0).hex()
                events.write('---- (receipt for %02X/%02X)\n' % (got['id'], got['num']))
            else:
                events.write('---- (no TEXT packet sent to answer)\n')
                item = ''
        if item.startswith('LCD:'):
            pending = item[4:]
            item = 'LCD'
        events.write('>> ' + item + '\n')
        p.stdin.write(item + '\n')
        p.stdin.flush()
    p.wait(timeout=60)
    if expects:                                  # asked for, never answered: the run ended early
        exp_bad += len(expects)
        events.write('FAIL expect: %d never answered\n' % len(expects))
        print('FAIL expect: %d never answered' % len(expects))
    if exp_ok or exp_bad:
        events.write('expect: %d ok, %d FAIL\n' % (exp_ok, exp_bad))
        print('expect: %d ok, %d FAIL' % (exp_ok, exp_bad))
    events.close()
    print('shots:', shots)
    return 1 if exp_bad else 0


if __name__ == '__main__':
    sys.exit(main())
