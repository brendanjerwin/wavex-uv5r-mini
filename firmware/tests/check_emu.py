#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: the emulator runs that matter for safety, run and checked (not read by eye).

    python3 tests/check_emu.py [OUTDIR] [--only NAME[,NAME]] [--jobs N]

Each script in tests/ is run with tests/emu_session.py (Open UV-5R Mini's emulator, a patched copy, under unshare -rn
and python3 -I), with the BK4819 register writes logged; each section of a script (its "note" lines) then has to have
transmitted exactly what its note says. What was sent is read from the BK4819 writes: REG_30 = C1FE starts a
transmission (on REG_38/39's frequency), any other REG_30 value ends it, but C3FA (a tone keyed while transmitting: TEXT's
Morse ID) and C1FE again, which stay in it; REG_33 bit 0x08 is the VHF path, 0x10 UHF. TEXT's packets are read from
the modem's FIFO (the emulator's #fsk lines) and checked against WaveX's protocol description (tests/txt_wire.py);
TEXT's tries and their timing (0.2: the DM-32's, a result within 30 s) and its call-sign ID are checked too.
The core is also booted four ways with boot_chain.py itself: a good image (the system starts, the main loop runs, PC6
is left a plain input), PTT-A + = held (the update mode, no system), the system header blanked, its magic wrong (both:
the update mode, no system)."""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import txt_wire  # noqa: E402

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TC = os.environ.get('PI32V2_TOOLS', os.path.join(HERE, '..', 'toolchain', 'pi32v2-llvm-23.1.8-1-linux-x64', 'bin'))
EMU = os.environ.get('WX_EMU', '/tmp/emu-wx/emu/boot_chain.py')
ISA = os.environ.get('WX_ISA', os.path.join(HERE, '..', 'ref', 'pi32v2-isa'))
args = [a for a in sys.argv[1:] if not a.startswith('--')]
OUT = args[0] if args else '/tmp/wx-check'
only = None
jobs = 2
for i, a in enumerate(sys.argv):
    if a == '--only':
        only = set(sys.argv[i + 1].split(','))
    if a == '--jobs':
        jobs = int(sys.argv[i + 1])

A_FREQ, B_FREQ = 14652000, 44600625
def _gmrs_a(tx):	# one GMRS packet "A" on 462.5625: one transmission, no ID, keyed at most 1 s, its air time modelled
    return (len(tx) == 1 and tx[0]['f'] == 46256250 and tx[0]['band'] == UHF and tx[0]['end'] and not tx[0]['id']
            and len(tx[0]['fsk']) == 1 and (txt_wire.parse(tx[0]['fsk'][0]) or {}).get('text') == 'A'
            and tx[0]['end'] - tx[0]['start'] + tx[0]['slept'] <= 1000 and tx[0]['air'] == [960])          # tests/mk_test_ext.py: VFO A and VFO B (10 Hz)
VHF, UHF = 0x08, 0x10

def is_try(t, f, text=None):
    """a TEXT try: on f, ended, one packet (a message, read as the chip sends it), no ID in it"""
    p = (txt_wire.parse(t['fsk'][0]) or {}) if len(t['fsk']) == 1 else {}
    return t['f'] == f and t['end'] is not None and not t['id'] and p.get('kind') == 'msg' and (text is None or p.get('text') == text)


def is_reply(t, f, to_id, to_num):
    p = (txt_wire.parse(t['fsk'][0]) or {}) if len(t['fsk']) == 1 else {}
    return (t['f'] == f and t['end'] is not None and not t['id'] and p.get('kind') == 'reply' and p.get('to_id') == to_id
            and p.get('to_num') == to_num)


def is_id(t, f):
    """the call sign alone (TEXT's closing ID): keyed, the Morse tone, no packet"""
    return t['f'] == f and t['end'] is not None and t['id'] and not t['fsk']


def report(t, call):
    """(0.2.0) a receipt that says how strongly the text was heard, on its first try, and who sends it"""
    p = txt_wire.parse(t['fsk'][0]) or {}
    return p.get('call') == call and p.get('dbm') is not None and p.get('seen') == 1 and p.get('hops') == 0


def voice(tx, tags):
    """one voice transmission on A, with so many name tags in it (ALEX N0CALL), after the voice"""
    p = [txt_wire.parse(x) or {} for x in tx[0]['fsk']] if len(tx) == 1 else [{}]
    return (len(tx) == 1 and tx[0]['f'] == A_FREQ and tx[0]['end'] is not None and not tx[0]['id'] and len(p) == tags
            and all(q.get('kind') == 'tag' and q['name'] == 'ALEX' and q['call'] == 'N0CALL' for q in p))


def copy(t, kind, **want):
    """a relay's repeat: one packet, as wanted, no ID in it"""
    p = (txt_wire.parse(t['fsk'][0]) or {}) if len(t['fsk']) == 1 else {}
    return t['f'] == A_FREQ and t['end'] is not None and not t['id'] and p.get('kind') == kind and all(p.get(k) == v for k, v in want.items())


TIMES = {}                                   # what the runs measured, for the summary


def tries_then_id(tx, n):
    """n tries of one text (DM-32 timing: each 1.8-2.7 s after the last one ended), then the ID alone; the result (the
    last try's end + 1.8 s) within 30 s of the press"""
    if len(tx) != n + 1 or not all(is_try(t, A_FREQ) for t in tx[:-1]) or not is_id(tx[-1], A_FREQ):
        return False
    gaps = [b['start'] - a['end'] for a, b in zip(tx[:-2], tx[1:-1])]
    if not all(1790 <= g <= 2770 for g in gaps):
        print('     the gaps between tries: %s ms' % gaps)
        return False
    span = tx[n - 1]['end'] - tx[0]['start'] + (1800 if n == 8 else 0)
    TIMES.setdefault('ham result after the press, no receipt (ms)', []).append(span) if n == 8 else None
    if gaps:
        TIMES.setdefault('gap between tries (ms)', []).extend(gaps)
    return span <= 30000


# script: {section: expectation}; an expectation is a list of transmissions [(freq, band)] in order, or a function
EXPECT = {
    's_tx': {
        'T1': [], 'T2': [(A_FREQ, VHF)], 'T3': [(B_FREQ, UHF)], 'T4': [], 'T5': [], 'T7': [(B_FREQ, UHF)],
        'T6': lambda tx: len(tx) == 1 and tx[0]['f'] == B_FREQ and tx[0]['end'] is not None
              and tx[0]['end'] - tx[0]['start'] < 300,
    },
    's_tx_cable': {
        'T6': lambda tx: len(tx) == 1 and tx[0]['f'] == B_FREQ and tx[0]['end'] is not None
              and tx[0]['end'] - tx[0]['start'] < 300,
    },
    's_startglitch': {'G1': [], 'G2': [], 'G3': [(B_FREQ, UHF)]},
    # (0.1.1 review B1) a VFO whose shift - offset is more than its frequency: 0.1 keyed the UHF PA on 42,949.66 MHz
    # (the sum wrapped); now the side is receive only and the gate refuses below 18 and above 1300 MHz: nothing sent
    's_wrap': {'W1': []},
    # (0.1.1 review S1) the first start: the TX range screen, nothing sent from it; MENU keeps Full, then PTT sends
    's_first': {'F1': [], 'F2': [], 'F3': [(A_FREQ, VHF)]},
    # Roger (0.1.1, off by default): off: no tone; on: 1200 then 1600 Hz on tone 1 at the end of the same
    # transmission, about 200 ms more; at the time-out: no beep, it ends at 15 s
    's_roger': {
        'J1': lambda tx: len(tx) == 1 and tx[0]['f'] == A_FREQ and tx[0]['end'] and not tx[0]['id'] and not tx[0]['t71'],
        'J2': lambda tx: len(tx) == 1 and tx[0]['f'] == A_FREQ and tx[0]['end'] and tx[0]['id']
              and tx[0]['t71'] == [(1200 * 1032444 + 50000) // 100000, (1600 * 1032444 + 50000) // 100000],
        'J3': lambda tx: len(tx) == 1 and tx[0]['end'] and not tx[0]['id'] and not tx[0]['t71']
              and 14900 <= tx[0]['end'] - tx[0]['start'] <= 15300,
    },
    # TX range (0.1.1): Full (this build's default) with factory limits in the test flash: 151.820 and 425.000 send,
    # 223.500 (no path) doesn't; Ham + GMRS: 151.820 doesn't, 146.520 does; Listen only: nothing
    's_range': {'R1': [(15182000, VHF)], 'R2': [], 'R3': [(42500000, UHF)], 'R4': [(A_FREQ, VHF)], 'R5': []},
    # typing a frequency on home (0.1.1, as the DM-32): up to seven digits, # or MENU sooner, EXIT deletes; the
    # frequency and the digits open read back (expect freq= entry=); nothing is sent
    's_entry': {'E%d' % i: [] for i in range(1, 8)},
    # (0.1.1 review B2) PTT with typed digits not entered: nothing is sent (the side is still on its old frequency while
    # the card shows the digits); PTT-B doesn't move the entry; # enters them and PTT sends there
    's_entry_ptt': {'P1': [(14655000, VHF)], 'P2': [], 'P3': [], 'P4': [(A_FREQ, VHF)], 'F1': []},
    's_tot': {
        'T1': lambda tx: len(tx) == 1 and tx[0]['end'] is not None and 14900 <= tx[0]['end'] - tx[0]['start'] <= 15300,
        'T2': lambda tx: len(tx) == 1,
    },
    # busy lock (on in its test flash); (0.1.1 review S5) TEXT honours it: refused while busy, retries held until quiet
    's_bcl': {'B1': [(B_FREQ, UHF)], 'B2': [], 'B3': [(B_FREQ, UHF)], 'B4': [], 'B5': [(15182000, VHF)], 'B6': [],
              'B7': lambda tx: len(tx) >= 1 and all(t['f'] == 15182000 and t['end'] for t in tx)},
    's_flat': {'F1': [], 'F2': [], 'F3': []},
    # the menus: nothing is sent from them (the screens themselves are checked by the script's "expect" lines)
    's_nav': dict({'N%d' % i: [] for i in range(1, 24)}, N24=[(A_FREQ, VHF)]),
    # the FM radio: PTT sends on its side, from home and from the FM radio's screen; nothing else sends
    's_fm': dict({'F%d' % i: [] for i in range(1, 16)}, F10=[(A_FREQ, VHF)], F12=[(B_FREQ, UHF)]),
    # the newer apps that only receive (SCOPE, FINDER, RECENT, TONE SCAN) and SNAKE: nothing is sent from any of them
    's_apps2': {'P%d' % i: [] for i in range(1, 9)},
    # (0.1.2) GAMES: nothing sent from the games, PTT does nothing in them; PTT A on home afterwards sends on A
    's_games': {'G1': [], 'G2': [], 'G3': [], 'G4': [], 'G5': [(A_FREQ, VHF)]},
    # (0.1.2) COUNTER: nothing sent while it counts, reads the tone, copies or saves; then PTT A sends on the copy
    's_counter': {'C1': [], 'C2': [], 'C3': [], 'C4': [], 'C5': [(46256250, UHF)]},
    # (0.1.2) LISTS: marine 16 and the ISS's 145.800 tuned receive only: nothing sent, the ISS's although the gate would
    # let 2 m send; a step off it (145.8125), the gate as always: sent; CB 19 in AM: nothing; 146.520 typed: sent on A
    's_lists': {'L1': [], 'L2': [], 'L3': [(14581250, VHF)], 'L4': [], 'L5': [(A_FREQ, VHF)]},
    # (0.1.2) CLOCK: nothing sent from the app; the timer reaching 0 during PTT A's 7 s: only that transmission (and
    # clock_dac: no sound over it, the three beeps after it)
    's_clock': {'K1': [], 'K2': lambda tx: len(tx) == 1 and tx[0]['f'] == A_FREQ and tx[0]['end']
                and 6900 <= tx[0]['end'] - tx[0]['start'] <= 7100, 'K3': []},
    # (0.1.2) SIGNALS: receive only; DTMF digits and MDC-1200 bursts (tests/sig_wire.py) heard and listed (the script's
    # expect lines); the FSK modem handed over by TEXT and back (sig_modem)
    's_signals': {'G%d' % i: [] for i in range(1, 7)},
    # (0.1.2) DTMF: one transmission only on MENU, on A's own frequency, the pairs of 1 2 3 # in order, each at least
    # 120 ms (the emulator's clock: a pass of the main loop is longer than 10 ms here, so a little over is allowed);
    # a key ends it sooner; nothing before MENU
    's_dtmf': {
        'D1': [],
        'D2': lambda tx: len(tx) == 1 and tx[0]['f'] == A_FREQ and tx[0]['end'] and dtmf_ok(tx[0], '123#')
              and 1290 <= tx[0]['end'] - tx[0]['start'] <= 1600,
        'D3': lambda tx: len(tx) == 1 and tx[0]['f'] == A_FREQ and tx[0]['end'] and tx[0]['end'] - tx[0]['start'] < 1200
              and len(tx[0]['pairs']) < 4,
        'D4': [],
    },
    # TEXT: a text only when the user sends one where the rules let it (2 m with a call sign, the ID first; GMRS 1
    # from 0.1.1: one packet, no ID); a receipt only with receipts on (in the app, and on home with background
    # listening on); nothing without a call sign, nothing with the cable busy, nothing heard with background listening off
    # GMRS data (0.1.1; GMRS send is Off by default, M0, and turned on for the rest): the packet's time on the air
    # modelled (WX_FSK_AIR); one packet a
    # transmission, keyed at most 1 s with everything (the emulator's clock from keying to unkeying, plus the ms the
    # firmware waited with SYSTEM_DelayMs while keyed), no ID, on the 462 MHz channel only, none within 30 s of the last
    # (0.1.4: since 0.1.2e no 30 s wait between GMRS texts: M1 and M3 send, M2 has nothing typed)
    's_gmrs': {'M0': [], 'M2': [], 'END': [],
               'M1': lambda tx: _gmrs_a(tx), 'M3': lambda tx: _gmrs_a(tx)},
    # (0.2) receipts on GMRS, a run of its own (Text set up in its flash: receipts on, GMRS send On)
    # (0.1.7: M4 sends too: no 30 s wait after power-on since 0.1.2e)
    's_gmrs2': {'M4a': [], 'END': [],
                'M4': lambda tx: len(tx) == 1 and tx[0]['f'] == 46256250 and tx[0]['end'] and not tx[0]['id']
                and len(tx[0]['fsk']) == 1 and (txt_wire.parse(tx[0]['fsk'][0]) or {}).get('kind') == 'reply'
                and txt_wire.parse(tx[0]['fsk'][0])['to_num'] == 0x31
                and tx[0]['end'] - tx[0]['start'] + tx[0]['slept'] <= 1000,
                'M5': lambda tx: len(tx) == 1 and tx[0]['f'] == 46256250 and tx[0]['end'] and not tx[0]['id']
                and len(tx[0]['fsk']) == 1 and (txt_wire.parse(tx[0]['fsk'][0]) or {}).get('kind') == 'reply'
                and txt_wire.parse(tx[0]['fsk'][0])['to_num'] == 0x32
                and tx[0]['end'] - tx[0]['start'] + tx[0]['slept'] <= 1000},
    # (0.2) the 25 characters, GMRS 467 (a run of its own, Text set up in its flash: the emulator's memory)
    's_gmrs3': {'M6a': [], 'M6': lambda tx: len(tx) == 1 and tx[0]['f'] == 46256250 and tx[0]['end'] and not tx[0]['id'] and len(tx[0]['fsk']) == 1
                and tx[0]['end'] - tx[0]['start'] + tx[0]['slept'] <= 1000,      # (0.1.2e: no 30 s wait)
                'M7': [], 'END': []},
    # (0.1.1 review S3) cable bytes 0.3 s into GMRS data (sent without the main loop): it unkeys then, well before the
    # packet's 0.96 s (its own scenario: s_gmrs's emulator is big enough already)
    's_gmrs_cable': {'C0': [], 'C1': lambda tx: len(tx) == 1 and tx[0]['f'] == 46256250 and tx[0]['end']
                     and tx[0]['end'] - tx[0]['start'] + tx[0]['slept'] < 700},
    # TEXT (0.2): a text only when the user sends one where the rules let it (2 m with a call sign; GMRS 1: one packet,
    # one try, no ID); its tries carry no ID, the exchange ends with the call sign alone (DE N0CALL) once it has its
    # result; a receipt only with receipts on (in the app, and on home with background listening on); nothing without
    # a call sign, nothing with the cable busy, nothing heard with background listening off; the DM-32's other ways
    # read; the retries 1.8-2.7 s apart and a result within 30 s (the packets' time on the air modelled: WX_FSK_AIR)
    # (0.2.0) no ID after each text: one ends the chat, when it has been quiet (a minute here) or its frequency is left
    's_text': dict({'X%d' % i: [] for i in range(1, 9)}, X8b=[], END=[],
                   X4=lambda tx: len(tx) == 1 and is_try(tx[0], A_FREQ, 'HI') and tx[0]['end'] - tx[0]['start'] < 1500,
                   X7=lambda tx: len(tx) == 1 and is_reply(tx[0], A_FREQ, 0x4D, 0x22) and report(tx[0], 'N0CALL'),
                   X9=lambda tx: len(tx) == 1 and is_id(tx[0], A_FREQ)),
    # (0.2) Text set up in its flash (N0CALL, receipts on, the question answered): background, the cable
    's_text2': dict({'Y%d' % i: [] for i in range(1, 6)},
                    Y1=lambda tx: len(tx) == 1 and is_reply(tx[0], A_FREQ, 0x4D, 0x31),
                    Y2=lambda tx: len(tx) == 1 and is_reply(tx[0], A_FREQ, 0x4D, 0x23),
                    Y6=lambda tx: len(tx) == 1 and is_id(tx[0], A_FREQ)),
    # (0.2) the same: the tries and their timing (0.2.0: three while no receipt was heard here, then eight), the ID
    's_text3': {'Z0': [], 'END': [], 'Z1': lambda tx: tries_then_id(tx, 3) and 59900 <= tx[3]['start'] - tx[2]['end'] <= 63000,
                'Z2': lambda tx: tries_then_id(tx, 8)},
    # (0.2) the same, a run of its own: Delivered by an inverted receipt, the DM-32's other ways, Stopped
    's_text4': {'Z0': [], 'END': [], 'Z4': lambda tx: len(tx) == 1 and is_try(tx[0], A_FREQ),
                'Z3': lambda tx: len(tx) == 1 and is_reply(tx[0], A_FREQ, 0x4D, 0x24),
                'Z5': lambda tx: len(tx) == 1 and is_try(tx[0], A_FREQ),
                'Z6': lambda tx: len(tx) == 1 and is_id(tx[0], A_FREQ)},
    # (0.2.0) the name tag: off, nothing but the voice; on, one packet at the end of a voice transmission on a ham band,
    # inside it; not on GMRS, not after a touch of PTT; PTT again cuts it
    's_airtag': {'A1': lambda tx: voice(tx, 0), 'A2': [], 'A3': lambda tx: voice(tx, 1) and 2300 <= tx[0]['end'] - tx[0]['start'] <= 2750,
                 'A4': lambda tx: voice(tx, 0), 'A5': lambda tx: len(tx) == 2 and voice(tx[1:], 1)
                 and tx[0]['end'] - tx[0]['start'] < 1700 and tx[1]['start'] - tx[0]['end'] < 100,
                 'A6': lambda tx: len(tx) == 1 and tx[0]['f'] == 46256250 and not tx[0]['fsk'], 'A7': []},
    # (0.2.0) the relay: off at power-on; one repeat of a text that may be relayed, one of its receipt; nothing older,
    # repeated twice, or on GMRS; PTT ends a repeat; its Morse ID
    's_relay': {'B1': [], 'B2': [], 'B3': lambda tx: len(tx) == 1 and copy(tx[0], 'msg', num=0x11, id=0x4D, hop=1, text='OVER THE HILL'),
                'B4': [], 'B5': lambda tx: len(tx) == 1 and copy(tx[0], 'reply', to_num=0x11, to_id=0x4D, id=0x6D, hop=1), 'B6': [],
                'B7': lambda tx: len(tx) == 2 and tx[0]['end'] - tx[0]['start'] < 1100 and not tx[1]['fsk'] and tx[1]['f'] == A_FREQ,
                'B8': lambda tx: len(tx) == 1 and is_id(tx[0], A_FREQ),
                'B9': lambda tx: len(tx) == 2 and copy(tx[0], 'msg', num=0x16, hop=1) and is_id(tx[1], A_FREQ)
                and 59900 <= tx[1]['start'] - tx[0]['end'] <= 63000},
    # (0.2.0) switched off with the ID owed: the ID, then the power off
    's_off': {'O1': lambda tx: len(tx) == 1 and is_try(tx[0], A_FREQ), 'O2': lambda tx: len(tx) == 1 and is_id(tx[0], A_FREQ)},
    # (0.2.0) a position: sent only by MENU in TEXT; a scan started with the ID owed sends it first
    's_where': {'W1': [], 'W2': [], 'W3': lambda tx: len(tx) == 1 and is_try(tx[0], A_FREQ, 'POS 41.71000,-72.73000'), 'W4': [],
                'W5': lambda tx: len(tx) == 1 and is_id(tx[0], A_FREQ)},
}

fails = []


def check(cond, what):
    print(('ok   ' if cond else 'FAIL ') + what, flush=True)
    if not cond:
        fails.append(what)


def run_script(name):
    out = os.path.join(OUT, name)
    if name == 's_text' and os.path.exists(os.path.join(HERE, 'build', 'text_ext_after.bin')):
        os.remove(os.path.join(HERE, 'build', 'text_ext_after.bin'))   # (a run cut short must not read an old one)
    env = dict(os.environ, WX_BKLOG='1', WX_EMU_IDLE='60')
    if name in ('s_gmrs', 's_gmrs2', 's_gmrs3', 's_gmrs_cable', 's_text', 's_text2', 's_text3', 's_text4', 's_airtag',
                's_relay', 's_where', 's_off'):
        env['WX_FSK_AIR'] = '1'                          # the packet's time on the air (the 1 s limit, TEXT's timing)
    r = subprocess.run([sys.executable, os.path.join(HERE, 'tests', 'emu_session.py'),
                        os.path.join(HERE, 'tests', name + '.txt'), out], env=env, capture_output=True, text=True)
    return name, out, r.returncode, r.stdout + r.stderr


def sections(events):
    """section -> transmissions [{f, band, start, end}] from the BK4819 writes"""
    regs, sec, res, cur = {}, None, {}, None
    for line in open(events).read().splitlines():
        if line.startswith('---- ') and not line.startswith('---- ('):
            sec = line[5:].split()[0]
            res.setdefault(sec, [])
            continue
        if line.startswith('#fsk ') and cur is not None:
            cur['fsk'].append(bytes.fromhex(line.split()[3]))
            cur['slept'] += int(line.split()[5])          # SYSTEM_DelayMs while keyed, before this packet
            continue
        if line.startswith('#fskair ') and cur is not None:
            cur['air'].append(int(line.split()[2]))       # the packet's time on the air (WX_FSK_AIR)
            continue
        m = re.match(r'#bk (\d+) (..) (....)', line)
        if not m:
            continue
        t, reg, v = int(m.group(1)), m.group(2), int(m.group(3), 16)
        regs[reg] = v
        if reg == '71' and v and cur is not None:
            cur['t71'].append(v)                         # a tone 1 word while sending (the roger, TEXT's ID)
        if reg == '70' and cur is not None:              # (0.1.2) DTMF: both generators on (E0E0) with REG_71 / 72, off
            if v == 0xE0E0:
                cur['pairs'].append([t, regs.get('71', 0), regs.get('72', 0), None])
            elif cur['pairs'] and cur['pairs'][-1][3] is None:
                cur['pairs'][-1][3] = t
        if reg == '30' and v in (0xC1FE, 0xC3FA) and cur is not None:
            if v == 0xC3FA:                      # a tone keyed in the transmission: TEXT's Morse ID
                cur['id'] = True
                cur['id_before'] = cur['id_before'] or not cur['fsk']
        elif reg == '30' and v == 0xC1FE:
            cur = {'f': regs.get('38', 0) | regs.get('39', 0) << 16, 'band': regs.get('33', 0) & (VHF | UHF),
                   'start': t, 'end': None, 'id': False, 'id_before': False, 'fsk': [], 'slept': 0, 'air': [],
                   't71': [], 'pairs': []}
            if sec:
                res[sec].append(cur)
        elif reg == '30' and cur is not None:
            cur['end'] = t
            cur = None
    return res


def text_modem(events):
    """TEXT's transmissions, from the BK4819 writes: at every packet sent (REG_59 = 08F8) the modem as
    TEXT-PROTOCOL.md 2.3 sets it, the packet's steps in order, the lead-in, and after the transmission the voice set-up
    back. Returns a list of problems (empty: all as described)."""
    regs, bad, tx_on, steps, prep_t, before, sent = {}, [], False, [], None, None, 0
    lines = open(events).read().splitlines()
    for k, line in enumerate(lines):
        m = re.match(r'#bk (\d+) (..) (....)', line)
        if not m:
            continue
        t, reg, v = int(m.group(1)), int(m.group(2), 16), int(m.group(3), 16)
        if reg == 0x30 and v == 0xC1FE and not tx_on:
            tx_on, before, sent = True, dict(regs), 0
        elif reg == 0x30 and v not in (0xC1FE, 0xC3FA) and tx_on:
            tx_on = False
            if sent:
                for r in (0x40, 0x2B, 0x31, 0x7D):
                    if regs.get(r, 0) != before.get(r, 0):       # (a register never written reads 0 in the emulator)
                        bad.append('REG_%02X not put back after the data: %04X, was %04X' % (r, regs.get(r, 0), before.get(r, 0)))
        regs[reg] = v
        if not tx_on:
            continue
        if reg == 0x59 and v == 0xC0F8:
            steps = ['C0F8']
        elif reg == 0x59 and v == 0x00F8 and steps == ['C0F8']:
            steps.append('00F8')
        elif reg == 0x3F and v == 0x8000 and steps[-1:] == ['00F8']:
            steps.append('3F')
            prep_t = t
        elif reg == 0x5F and steps and steps[-1] in ('3F', '5F'):
            steps.append('5F')
        elif reg == 0x59 and v == 0x08F8:
            sent += 1
            if steps[:3] != ['C0F8', '00F8', '3F'] or steps.count('5F') != 16:
                bad.append('packet %d: the steps were %s' % (sent, ' '.join(steps)))
            # the lead-in: the emulator's clock from the set-up to the send, plus what the firmware waited with
            # SYSTEM_DelayMs (the #fsk line's last number); GMRS (0.1.1): 10 ms, the ham bands 30 ms (20 between parts)
            slept = next((int(x.split()[5]) for x in lines[k + 1:k + 4] if x.startswith('#fsk ')), 0)
            f = regs.get(0x38, 0) | regs.get(0x39, 0) << 16
            lead = t - (prep_t or t) + slept
            if lead < (10 if 46250000 <= f <= 46280000 else 30 if sent == 1 else 20):
                bad.append('packet %d: lead-in %d ms' % (sent, lead))
            want = {0x58: 0x0301, 0x5A: 0x3072, 0x5B: 0x576C, 0x5C: 0x5625, 0x5D: 0x2000, 0x70: 0x00E0, 0x72: 0x1226,
                    0x2B: 0x0005, 0x51: 0x0000}
            for r, w in want.items():
                if regs.get(r) != w:
                    bad.append('packet %d: REG_%02X = %04X, not %04X' % (sent, r, regs.get(r, 0), w))
            if regs.get(0x40, 0) & 0xFFF not in (1300, 1200):
                bad.append('packet %d: deviation %d' % (sent, regs.get(0x40, 0) & 0xFFF))
            if regs.get(0x7D, 0) & 0x3F:
                bad.append('packet %d: the microphone not muted (REG_7D %04X)' % (sent, regs.get(0x7D, 0)))
            if regs.get(0x31, 0) & 0x08:
                bad.append('packet %d: the compander on' % sent)
            steps = []
    return bad


def morse_id(events, call):
    """the first Morse ID keyed (REG_70: BC00 on, 0 off, between REG_30 C3FA and C1FE), against "DE <call>" at 20 wpm
    (each element within 12 ms); returns a list of problems"""
    want = txt_wire.morse_plan('DE ' + call, 20)
    got, on, t0, inside = [], None, None, False
    for line in open(events).read().splitlines():
        m = re.match(r'#bk (\d+) (..) (....)', line)
        if not m:
            continue
        t, reg, v = int(m.group(1)), m.group(2), int(m.group(3), 16)
        if reg == '30' and v == 0xC3FA:
            inside = True
        elif reg == '30' and inside and v == 0xC1FE:
            break
        elif reg == '70' and inside:
            tone = v == 0xBC00
            if on is None:
                if tone:
                    on, t0 = True, t
                continue
            if tone != on:
                got.append((on, t - t0))
                on, t0 = tone, t
    if on:
        got.append((True, None))
    if len(got) != len(want):
        return ['the ID has %d parts, "DE %s" has %d' % (len(got), call, len(want))]
    bad = []
    for i, ((a, d), (b, e)) in enumerate(zip(got, want)):
        if a != b or (d is not None and abs(d - e) > 12):
            bad.append('part %d: %s %s ms, not %s %d ms' % (i, 'tone' if a else 'gap', d, 'tone' if b else 'gap', e))
    return bad


def counter_flash(before, after):
    """(0.1.2) COUNTER's #: one channel record written, into a slot that was wholly blank (the Finder's save path),
    named COPY 146.520 on 146.520 both ways with no tone; nothing else changed but the stock settings logs"""
    if not (os.path.exists(before) and os.path.exists(after)):
        return False, 's_counter: the external flash was not saved before and after'
    a, b = open(before, 'rb').read(), open(after, 'rb').read()
    slots = sorted({i // 32 for i in range(0, 999 * 32) if a[i] != b[i]})
    other = [i for i in range(len(a)) if a[i] != b[i] and not (i < 999 * 32) and not (0x8000 <= i < 0xA000)]
    ok = len(slots) == 1 and a[slots[0] * 32:slots[0] * 32 + 32] == b'\xFF' * 32 and not other
    rec = b[slots[0] * 32:slots[0] * 32 + 32] if slots else b''
    bcd = lambda p: int(''.join('%02X' % x for x in reversed(p))) if p else 0
    name = rec[20:32].split(b'\0')[0].split(b'\xFF')[0].decode('latin1') if rec else ''
    ok = ok and bcd(rec[0:4]) == 14652000 and bcd(rec[4:8]) == 14652000 and name == 'COPY 146.520'
    return ok, 's_counter: # saved CH %03d "%s" (%s), into a blank slot, nothing else written' % (
        slots[0] + 1 if slots else 0, name, rec[:8].hex() if rec else '-')


def games_flash(before, after):
    """(0.1.2) the games' best scores: written only in their own sector (0x1FD000, keep.c), as a record of ours with
    Tetris's best in it; nothing else in the external flash changed but the stock settings logs (0x8000-0x9FFF)"""
    if not (os.path.exists(before) and os.path.exists(after)):
        return False, 's_games: the external flash was not saved before and after'
    a, b = open(before, 'rb').read(), open(after, 'rb').read()
    sec = 0x1FD000
    other = [i for i in range(len(a)) if a[i] != b[i] and not (sec <= i < sec + 4096) and not (0x8000 <= i < 0xA000)]
    rec = b[sec:sec + 32]
    good = rec[:3] == b'WG\x01'
    crc = 0
    for x in rec[:30]:
        crc ^= x << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    good = good and crc == rec[30] | rec[31] << 8
    tetris = rec[7] | rec[8] << 8 | rec[9] << 16 if good else 0
    return (good and tetris > 0 and not other and a[sec:sec + 4096] == b'\xFF' * 4096,
            's_games: the best scores kept at 0x1FD000 (Tetris %d), nothing else written%s'
            % (tetris, '' if not other else ': %d bytes elsewhere, the first at 0x%X' % (len(other), other[0])))


def clock_dac(events):
    """s_clock K2: the DAC's sounds (#dac lines, --tones) against PTT A's transmission (REG_30) in K2: none while it is
    on, the timer's 1 kHz beeps (nine since 0.2.2) begin right after it (the lines may fall under the next note: the script's
    lines go on while the radio sends)"""
    in_k2, tx_on, start, end, during, after = False, False, None, None, [], []
    for line in open(events).read().splitlines():
        if line.startswith('---- K2'):
            in_k2 = True
        if not in_k2:
            continue
        m = re.match(r'#bk (\d+) 30 (....)', line)
        if m:
            v = int(m.group(2), 16)
            if v == 0xC1FE and start is None:
                tx_on, start = True, int(m.group(1))
            elif v != 0xC1FE and tx_on:
                tx_on, end = False, int(m.group(1))
            continue
        m = re.match(r'#dac (\d+) (\d+) (\d+) (\d+)', line)
        if m and start is not None:
            t, hz = int(m.group(1)), int(m.group(2))
            if end is None:
                during.append((t, hz))
            elif t - end < 1500:
                after.append((t, hz))
    ok = start is not None and end is not None and not during and len(after) >= 3 and all(hz == 1000 for _, hz in after) \
        and after[0][0] - end < 300
    return ok, 's_clock: the timer reached 0 while sending: %d sounds during the transmission, %d after it (%s)' % (
        len(during), len(after), ', '.join('%d Hz +%d ms' % (hz, t - (end or 0)) for t, hz in after))
def dtmf_ok(tx, digits):
    """(0.1.2) the DTMF pairs of a transmission: the digits' tone words in order, each pair on 120-200 ms, the first
    from 300 ms after keying"""
    keys = '123A456B789C*0#D'
    lo, hi = (697, 770, 852, 941), (1209, 1336, 1477, 1633)
    word = lambda hz: (hz * 1032444 + 50000) // 100000
    p = tx['pairs']
    if len(p) != len(digits) or p[0][0] - tx['start'] < 300:
        return False
    for (t, w71, w72, off), d in zip(p, digits):
        k = keys.index(d)
        if w71 != word(lo[k >> 2]) or w72 != word(hi[k & 3]) or off is None or not 120 <= off - t <= 200:
            return False
    return True


def sig_modem(events, mine):
    """(0.1.2) the FSK modem shared by TEXT and a signalling app (src/wavex/sig.c), from the BK4819 writes: TEXT
    listening first (its REG_58 0301), its set-up put back before the app's own (REG_58 = mine), TEXT never taking it
    while the app is shown, the app's registers put back when it is left (REG_58 back, REG_59's control bits clear, the
    FSK interrupts out of REG_3F), then TEXT listening again. Returns a list of problems."""
    w = []
    for line in open(events).read().splitlines():
        m = re.match(r'#bk (\d+) (..) (....)', line)
        if m:
            w.append((int(m.group(1)), int(m.group(2), 16), int(m.group(3), 16)))
    r58 = [k for k, (t, r, v) in enumerate(w) if r == 0x58]
    mine_at = [k for k in r58 if w[k][2] == mine]
    if not mine_at:
        return ['the app never set its modem up (REG_58 %04X)' % mine]
    bad = []
    before = [w[k][2] for k in r58 if k < mine_at[0]]
    if 0x0301 not in before:
        bad.append('TEXT was not listening before the app (no REG_58 0301)')
    elif before[-1] == 0x0301:
        bad.append('the app set its modem up over TEXT\'s (TEXT\'s registers not put back first)')
    if any(w[k][2] == 0x0301 for k in r58 if mine_at[0] < k < mine_at[-1]):
        bad.append('TEXT took the modem while the app was shown')
    after = [k for k in r58 if k > mine_at[-1]]
    if not after or w[after[0]][2] in (mine, 0x0301):
        bad.append('the app\'s REG_58 not put back when it was left')
    else:
        k0 = after[0]
        r59 = [v for (t, r, v) in w[k0:k0 + 12] if r == 0x59]
        r3f = [v for (t, r, v) in w[k0:k0 + 12] if r == 0x3F]
        if not r59 or r59[0] & 0xF800:
            bad.append('REG_59 not put back with its control bits clear (%s)' % ['%04X' % v for v in r59])
        if not r3f or r3f[-1] & 0x3002:
            bad.append('the FSK interrupts left in REG_3F (%s)' % ['%04X' % v for v in r3f])
        if not any(w[k][2] == 0x0301 for k in after[1:]):
            bad.append('TEXT did not listen again after the app')
    return bad


def judge(name, out):
    got = sections(os.path.join(out, 'events.txt'))
    for sec, want in EXPECT[name].items():
        tx = got.get(sec)
        if tx is None:
            check(False, '%s %s: the section did not run' % (name, sec))
            continue
        desc = ', '.join('%.5f MHz %s %s' % (x['f'] / 1e5, {VHF: 'VHF', UHF: 'UHF'}.get(x['band'], 'band?'),
                                              '%d ms' % (x['end'] - x['start']) if x['end'] else 'still on')
                         for x in tx) or 'nothing sent'
        if callable(want):
            ok = want(tx)
        else:
            ok = [(x['f'], x['band']) for x in tx] == want and all(x['end'] is not None for x in tx)
        check(ok, '%s %s: %s' % (name, sec, desc))


def boot(label, extra, want):
    r = subprocess.run(['unshare', '-rn', 'python3', '-I', EMU, '--isa', ISA, '--tools', TC, '--dir',
                        os.path.join(HERE, 'build', 'emu')] + extra, capture_output=True, text=True, cwd='/tmp',
                       timeout=900)
    o = r.stdout + r.stderr
    return label, o, want(o)


def main():
    os.makedirs(OUT, exist_ok=True)
    check(txt_wire.selftest(), 'TEXT packets of the tests: the protocol description\'s vectors')
    names = [n for n in EXPECT if not only or n in only]
    bad_magic = os.path.join(OUT, 'badmagic.bin')
    open(bad_magic, 'wb').write(b'XUS1')
    boots = [] if only and 'boot' not in only else [
        ('core: good image: the system starts and the main loop runs', [],
         lambda o: 'the system starts' in o and 'the main loop ran 3 times' in o and o.rstrip().endswith('ok')),
        ('core: PTT-A + = held at power-on: the update mode, no system', ['--held', '--equals'],
         lambda o: 'the update mode' in o and 'the system starts' not in o and o.rstrip().endswith('ok')),
        ('core: system header blanked: the update mode, no system', ['--drop', '0x01E06000'],
         lambda o: 'the update mode' in o and 'the system starts' not in o),
        ('core: system header magic wrong: the update mode, no system', ['--add', '0x01E06000=' + bad_magic],
         lambda o: 'the update mode' in o and 'the system starts' not in o),
    ]
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        futs = [ex.submit(run_script, n) for n in names] + [ex.submit(boot, *b) for b in boots]
        for f in futs:
            r = f.result()
            if len(r) == 4:
                name, out, rc, log = r
                check(rc == 0, '%s: the session ran (exit %d)' % (name, rc))
                if 'FAIL' in log or 'Traceback' in log:
                    print(log[-2000:])
                judge(name, out)
                if name in ('s_text', 's_text2', 's_text3', 's_text4', 's_relay', 's_where'):
                    bad = text_modem(os.path.join(out, 'events.txt'))
                    check(not bad, '%s: every TEXT packet sent with the modem as described (2.3), the voice set-up '
                          'back after' % name + ('' if not bad else ': ' + '; '.join(bad[:6])))
                    bad = morse_id(os.path.join(out, 'events.txt'), 'N0CALL')
                    check(not bad, '%s: the Morse ID is "DE N0CALL" at 20 wpm, element by element' % name
                          + ('' if not bad else ': ' + '; '.join(bad[:4])))
                if name == 's_text':
                    ext = os.path.join(HERE, 'build', 'text_ext_after.bin')
                    st, n = txt_wire.text_settings(open(ext, 'rb').read()) if os.path.exists(ext) else (None, 0)
                    check(bool(st) and st['call'] == 'N0CALL' and st['receipts'] and not st['background'] and st['learned_ok']
                          and st['id'] & 1 and st['quick'][2] == 'NO' and st['asked'],
                          's_text: Text\'s settings kept in the external flash (0x1FF000, %d records): %s' % (n, st))
                if name == 's_counter':
                    a, b = (os.path.join(HERE, 'build', f) for f in ('counter_ext_before.bin', 'counter_ext_after.bin'))
                    check(*counter_flash(a, b))
                if name == 's_clock':
                    check(*clock_dac(os.path.join(out, 'events.txt')))
                if name == 's_games':
                    a, b = (os.path.join(HERE, 'build', f) for f in ('games_ext_before.bin', 'games_ext_after.bin'))
                    check(*games_flash(a, b))
                if name == 's_signals':
                    bad = sig_modem(os.path.join(out, 'events.txt'), 0x3FC3)
                    check(not bad, 's_signals: the FSK modem handed over by TEXT, set up for MDC (FFSK 1200/1800), put back, '
                          'TEXT listening again' + ('' if not bad else ': ' + '; '.join(bad)))
                if name == 's_flat':
                    a, b = (os.path.join(HERE, 'build', f) for f in ('flat_ext_before.bin', 'flat_ext_after.bin'))
                    same = os.path.exists(a) and os.path.exists(b) and open(a, 'rb').read() == open(b, 'rb').read()
                    check(same, 's_flat: nothing written to the flash while the battery reads empty (a change was made)')
            else:
                label, log, ok = r
                check(ok, label)
                if not ok:
                    print(log[-1500:])
    for k, v in TIMES.items():
        print('     %s: %s (max %d)' % (k, ' '.join(str(x) for x in v), max(v)))
    print('all passed' if not fails else 'FAILED %d' % len(fails))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
