#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: what each section of an emulator run transmitted (from WX_BKLOG register lines).
    python3 tests/tx_report.py EVENTS [--times]      --times: when (emulated ms) each transmission started and ended"""
import re
import sys
ev = open(sys.argv[1]).read().splitlines()
sec, regs, rows = None, {}, []
on_at = [None]
def flush():
    if sec:
        rows.append((sec, cur))
cur = []
for l in ev:
    if l.startswith('---- '):
        flush()
        sec, cur = l[5:], []
        continue
    m = re.match(r'#bk (\d+) (..) (....)', l)
    if m:
        regs[m.group(2)] = int(m.group(3), 16)
        if m.group(2) == '30' and m.group(3) == 'C1FE':
            f = regs.get('38', 0) | regs.get('39', 0) << 16
            on_at[0] = int(m.group(1))
            cur.append('TX on %.5f MHz' % (f / 1e5) + (' at %s ms' % m.group(1) if '--times' in sys.argv else ''))
        elif m.group(2) == '30' and on_at[0] is not None:
            if '--times' in sys.argv:
                cur.append('TX off at %s ms (%d ms on)' % (m.group(1), int(m.group(1)) - on_at[0]))
            on_at[0] = None
        if m.group(2) == '36' and m.group(3) != '007F':
            cur.append('PA 0x%s' % m.group(3))
        if m.group(2) == '33' and int(m.group(3), 16) & 0x18:
            cur.append('band GPIO 0x%s' % m.group(3))
    if l.startswith('#pr'):
        cur.append('TX LED ' + ('on' if l.endswith('03') else 'off'))
flush()
for s, c in rows:
    print(s)
    print('    ' + (', '.join(dict.fromkeys(c)) if c else 'nothing sent'))
