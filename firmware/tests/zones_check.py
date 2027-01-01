#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: the channel editor's records, the zone table and the journal on the PC
(src/wavex/chrec.c, zone.c, wxj.c, with Open UV-5R Mini's store/channels.c, built here as a library with a model of the
external flash: tests/host/zones_host.c). Made-up data only.

    python3 -I tests/zones_check.py          (tests/run_host.sh runs it under unshare -rn)

  A. records: every field written as stock and CHIRP's UV-5R Mini driver keep it (an independent encoder here, from the
     record's published layout), read back, and an edit changes that field's bytes only (the rest of a record byte for
     byte, the bytes WaveX doesn't model and CHIRP's raw forms included); the same bytes as Open UV-5R Mini's
     CHANNEL_Encode where both model a field; the editor's limits and typing
  B. the zone table: Codeplug Studio's published MMZ1 v1 and MMZS v1 vectors (read from its source, WX_CPS, default
     ../ref/cps-studio beside the repo; skipped without it), byte for byte; tables written here read by an independent
     decoder written from the format and by Open UV-5R Mini's own reader (its store/zones.c, WX_OPEN, default
     ../ref/open-uv5r); the scan sets kept through edits; the reader's refusals
  C. the journal: a power cut at every erase and program of a channel save and of a zone write (and during the
     recovery after one), each left half done in four ways: afterwards the sector holds the old contents or the new,
     byte for byte, nothing else changed; nothing written on an empty battery, while sending or outside the fence;
     another firmware's data never erased without the user's yes
  D. the zones on the radio: Up / Down within a zone, choosing one, each side's zone kept in the settings bytes
"""
import ctypes
import json
import os
import random
import re
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CPS = os.environ.get('WX_CPS', os.path.join(ROOT, '..', 'ref', 'cps-studio'))
OPEN = os.environ.get('WX_OPEN', os.path.join(ROOT, '..', 'ref', 'open-uv5r'))
FIX = os.path.join(CPS, 'src', 'integrations', 'radio-io', 'radios', 'uv5r-mini', '__fixtures__')
OUT = os.path.join(ROOT, 'build', 'host')
fails = []
counts = {'ok': 0}


def check(cond, what):
    if cond:
        counts['ok'] += 1
        print('ok   ' + what, flush=True)
    else:
        fails.append(what)
        print('FAIL ' + what, flush=True)


def build():
    os.makedirs(OUT, exist_ok=True)
    hinc = os.path.join(ROOT, 'build', 'hostinc')
    os.makedirs(os.path.join(hinc, 'bsp'), exist_ok=True)
    for a, b in (('src/open/board.h', 'board.h'), ('tests/host/bsp/ac695n.h', 'bsp/ac695n.h')):
        open(os.path.join(hinc, b), 'wb').write(open(os.path.join(ROOT, a), 'rb').read())
    so = os.path.join(OUT, 'zones_wx.so')
    src = ['tests/host/zones_host.c', 'src/wavex/zone.c', 'src/wavex/wxj.c', 'src/wavex/chrec.c', 'src/wavex/util.c',
           'src/open/store/channels.c', 'src/open/store/settings.c', 'src/open/radio/tones.c', 'src/open/app/scratch.c']
    subprocess.run(['gcc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fPIC', '-shared', '-D_DEFAULT_SOURCE',
                    '-I', hinc, '-I', os.path.join(ROOT, 'src/shim'), '-I', os.path.join(ROOT, 'src/open'),
                    '-I', os.path.join(ROOT, 'src')] + [os.path.join(ROOT, s) for s in src] + ['-o', so], check=True)
    lib = ctypes.CDLL(so)
    lib.host_flash.restype = ctypes.c_void_p
    lib.host_side.restype = ctypes.c_void_p
    lib.host_zone.restype = ctypes.c_void_p
    for f in ('CR_TypedFreq', 'CR_TypedOffset', 'CR_StdOffset', 'CR_TxFrom', 'XJ_Crc32'):
        getattr(lib, f).restype = ctypes.c_uint32
    lib.CR_TypedTone.restype = ctypes.c_uint16
    lib.CR_ToneFlip.restype = ctypes.c_uint16
    lib.ZN_Crc16.restype = ctypes.c_uint16
    lib.ZN_Live.restype = ctypes.c_uint16
    lib.CR_Problem.restype = ctypes.c_char_p
    lib.ZN_Why.restype = ctypes.c_char_p
    for f in ('CR_RxOk', 'CR_TxOk', 'CR_NameOk', 'CR_Read', 'CR_Same', 'ZN_Has', 'ZN_InScan', 'ZN_HasScanSets',
              'ZN_Use', 'ZN_Label', 'ZN_Show', 'ZN_SectorIsTable', 'ZN_ImageOk'):
        getattr(lib, f).restype = ctypes.c_bool
    for f in ('ZN_State', 'ZN_Count'):
        getattr(lib, f).restype = ctypes.c_uint8
    return lib


def build_open():
    """Open UV-5R Mini's own zone reader (store/zones.c, its store/channels.c), as its tests/zones_host.py builds it"""
    src = os.path.join(OPEN, 'src')
    if not os.path.exists(os.path.join(src, 'store', 'zones.c')):
        return None
    so = os.path.join(OUT, 'zones_open.so')
    subprocess.run(['gcc', '-std=c11', '-O1', '-w', '-fPIC', '-shared', '-DCHANNELS_HOST_TEST', '-DSETTINGS_ENABLE_SAVE=0',
                    '-I', src] + [os.path.join(src, p) for p in ('store/zones.c', 'store/channels.c', 'radio/tones.c')]
                   + ['-o', so], check=True)
    return ctypes.CDLL(so)


lib = build()
FL = lib.host_flash()
FLASH_LEN = 0x200000


def rd(a, n):
    return ctypes.string_at(FL + a, n)


def wr(a, b):
    ctypes.memmove(FL + a, bytes(b), len(b))


def snapshot():
    return rd(0, FLASH_LEN)


def restore(img):
    ctypes.memmove(FL, img, FLASH_LEN)


class ChFields(ctypes.Structure):
    _fields_ = [('rx', ctypes.c_uint32), ('tx', ctypes.c_uint32), ('rx_tone', ctypes.c_uint16), ('tx_tone', ctypes.c_uint16),
                ('low', ctypes.c_bool), ('narrow', ctypes.c_bool), ('scan', ctypes.c_bool), ('bcl', ctypes.c_bool),
                ('name', ctypes.c_char * 13)]

    def t(self):
        return (self.rx, self.tx, self.rx_tone, self.tx_tone, self.low, self.narrow, self.scan, self.bcl, self.name)


class Channel(ctypes.Structure):          # store/channels.h Channel_t (36 bytes)
    _fields_ = [('rx', ctypes.c_uint32), ('tx', ctypes.c_uint32), ('rx_tone', ctypes.c_uint16), ('tx_tone', ctypes.c_uint16),
                ('low_power', ctypes.c_bool), ('narrow', ctypes.c_bool), ('scan', ctypes.c_bool), ('ptt_id', ctypes.c_uint8),
                ('has_ext', ctypes.c_bool), ('mode', ctypes.c_uint8), ('mod', ctypes.c_uint8), ('step', ctypes.c_uint8),
                ('squelch', ctypes.c_uint8), ('name', ctypes.c_char * 13), ('mode_idx', ctypes.c_uint8)]


assert ctypes.sizeof(Channel) == 36

CTCSS = [630, 670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230,
         1273, 1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928,
         1966, 1995, 2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541]
# CHIRP's DTCS codes for this driver: the 104 standard ones and 645, in order (octal as written)
DCS = [0o023, 0o025, 0o026, 0o031, 0o032, 0o036, 0o043, 0o047, 0o051, 0o053, 0o054, 0o065, 0o071, 0o072, 0o073, 0o074,
       0o114, 0o115, 0o116, 0o122, 0o125, 0o131, 0o132, 0o134, 0o143, 0o145, 0o152, 0o155, 0o156, 0o162, 0o165, 0o172,
       0o174, 0o205, 0o212, 0o223, 0o225, 0o226, 0o243, 0o244, 0o245, 0o246, 0o251, 0o252, 0o255, 0o261, 0o263, 0o265,
       0o266, 0o271, 0o274, 0o306, 0o311, 0o315, 0o325, 0o331, 0o332, 0o343, 0o346, 0o351, 0o356, 0o364, 0o365, 0o371,
       0o411, 0o412, 0o413, 0o423, 0o431, 0o432, 0o445, 0o446, 0o452, 0o454, 0o455, 0o462, 0o464, 0o465, 0o466, 0o503,
       0o506, 0o516, 0o523, 0o526, 0o532, 0o546, 0o565, 0o606, 0o612, 0o624, 0o627, 0o631, 0o632, 0o645, 0o654, 0o662,
       0o664, 0o703, 0o712, 0o723, 0o731, 0o732, 0o734, 0o743, 0o754]
assert len(DCS) == 105 and DCS == sorted(DCS)


# ------------------------------------------------------------------------------------------------- an independent
# record codec, from the layout CHIRP's UV-5R Mini driver and Codeplug Studio document (no code of either)
def bcd_le(f):
    s = '%08d' % f
    return bytes(int(s[i:i + 2], 16) for i in (6, 4, 2, 0))


def ref_fields(rec, base):
    """the bytes of one record with the fields of rec (a dict) written over base"""
    r = bytearray(base)
    r[0:4] = bcd_le(rec['rx'])
    r[4:8] = b'\xFF' * 4 if rec['tx'] == 0 else bcd_le(rec['tx'])
    r[8:10] = struct.pack('<H', rec['rxt'])
    r[10:12] = struct.pack('<H', rec['txt'])
    r[14] = (r[14] & ~3) | (1 if rec['low'] else 0)
    r[15] = (r[15] & ~0x4C) | (0x40 if rec['narrow'] else 0) | (0x08 if rec['bcl'] else 0) | (0x04 if rec['scan'] else 0)
    r[20:32] = rec['name'].encode().ljust(12, b'\0')
    return bytes(r)


def chirp_decode(r):
    """what CHIRP's UV-5R Mini driver makes of a record (its rules as documented: lbcd frequencies, tones u16 with
    0x258 and up CTCSS x 10, else a DTCS index from 1 (normal) and 0x6A (reversed), lowpower bits 0-1, wide bit 6 = NFM,
    bcl bit 3, scan bit 2, the name to a 0x00 or 0xFF)"""
    def lbcd(b):
        return int(''.join('%02x' % x for x in reversed(b)))
    def tone(v):
        if v in (0, 0xFFFF):
            return None
        if v >= 0x258:
            return ('Tone', v / 10)
        return ('DTCS', DCS[v - 0x6A] if v > 0x69 else DCS[v - 1], 'R' if v > 0x69 else 'N')
    name = r[20:32].split(b'\0')[0].split(b'\xFF')[0].decode('ascii')
    return {'freq': lbcd(r[0:4]) * 10, 'tx': None if r[4:8] == b'\xFF' * 4 else lbcd(r[4:8]) * 10,
            'rxtone': tone(struct.unpack_from('<H', r, 8)[0]), 'txtone': tone(struct.unpack_from('<H', r, 10)[0]),
            'power': 'Low' if r[14] & 3 else 'High', 'mode': 'NFM' if r[15] & 0x40 else 'FM',
            'skip': '' if r[15] & 0x04 else 'S', 'bcl': bool(r[15] & 0x08), 'name': name.rstrip()}


def fields(rec):
    f = ChFields(rec['rx'], rec['tx'], rec['rxt'], rec['txt'], rec['low'], rec['narrow'], rec['scan'], rec['bcl'],
                 rec['name'].encode())
    return f


def rand_tone(rng):
    k = rng.randrange(4)
    return 0 if k == 0 else rng.choice(CTCSS) if k == 1 else rng.randrange(1, 211)


def rand_freq(rng, tx=False):
    while True:
        f = rng.choice([rng.randrange(1800000, 100000000), rng.randrange(13600000, 17400000) // 125 * 125,
                        rng.randrange(40000000, 52000000) // 625 * 625])
        if tx or not (66000000 < f < 84000000):
            return f


def rand_rec(rng):
    rx = rand_freq(rng)
    return {'rx': rx, 'tx': rng.choice([0, rx, rand_freq(rng, True)]), 'rxt': rand_tone(rng), 'txt': rand_tone(rng),
            'low': rng.random() < .5, 'narrow': rng.random() < .5, 'scan': rng.random() < .5, 'bcl': rng.random() < .5,
            'name': ''.join(rng.choice('ABCXYZ019 -/.') for _ in range(rng.randrange(13))).rstrip()}


def new_rec(f):
    out = (ctypes.c_uint8 * 32)()
    lib.CR_New(out, ctypes.byref(f))
    return bytes(out)


def read_rec(raw):
    f = ChFields()
    ok = lib.CR_Read((ctypes.c_uint8 * 32)(*raw), ctypes.byref(f))
    return ok, f


def write_rec(raw, was, now, all_=False):
    out = (ctypes.c_uint8 * 32)()
    lib.CR_Write(out, (ctypes.c_uint8 * 32)(*raw), ctypes.byref(was), ctypes.byref(now), all_)
    return bytes(out)


def part_a():
    rng = random.Random(1)
    print('== A. records: the stock layout, CHIRP\'s reading, edits, limits')
    examples = [
        {'rx': 14652000, 'tx': 14652000, 'rxt': 0, 'txt': 0, 'low': False, 'narrow': False, 'scan': True, 'bcl': False,
         'name': 'CALL 2M'},
        {'rx': 44600625, 'tx': 44600625, 'rxt': 1 + 105, 'txt': 1000, 'low': True, 'narrow': True, 'scan': False,
         'bcl': True, 'name': 'PMR 1'},
        {'rx': 46267500, 'tx': 46767500, 'rxt': 1413, 'txt': 1413, 'low': True, 'narrow': True, 'scan': True,
         'bcl': False, 'name': 'GMRS RPT 20'},
        {'rx': 16255000, 'tx': 0, 'rxt': 0, 'txt': 0, 'low': False, 'narrow': False, 'scan': False, 'bcl': False,
         'name': 'ABCDEFGHIJKL'},
        {'rx': 99999999, 'tx': 1800000, 'rxt': 105, 'txt': 210, 'low': False, 'narrow': True, 'scan': True, 'bcl': True,
         'name': ''},
    ]
    zero = bytes(32)
    ok = all(new_rec(fields(e)) == ref_fields(e, zero) for e in examples)
    check(ok, 'A1 a new record: every field where stock and CHIRP keep it, other bytes 0 (5 examples)')
    bad = 0
    for _ in range(3000):
        e = rand_rec(rng)
        if new_rec(fields(e)) != ref_fields(e, zero):
            bad += 1
    check(not bad, 'A1 3,000 random new records: byte for byte the independent encoder\'s (%d differ)' % bad)
    bad = 0
    for _ in range(3000):
        e = rand_rec(rng)
        good, f = read_rec(new_rec(fields(e)))
        want = fields(e)
        if not good or f.t() != want.t():
            bad += 1
    check(not bad, 'A2 every field reads back as written (3,000 records; %d differ)' % bad)
    bad = []
    for e in examples + [rand_rec(rng) for _ in range(2000)]:
        c = chirp_decode(new_rec(fields(e)))
        tone = lambda v: None if not v else ('Tone', v / 10) if v >= 600 else ('DTCS', DCS[(v - 1) % 105], 'R' if v > 105 else 'N')
        want = {'freq': e['rx'] * 10, 'tx': None if not e['tx'] else e['tx'] * 10, 'rxtone': tone(e['rxt']),
                'txtone': tone(e['txt']), 'power': 'Low' if e['low'] else 'High', 'mode': 'NFM' if e['narrow'] else 'FM',
                'skip': '' if e['scan'] else 'S', 'bcl': e['bcl'], 'name': e['name']}
        if c != want:
            bad.append((e, c))
    check(not bad, 'A3 CHIRP\'s reading of them (frequency, TX or none, CTCSS and DTCS with N/R, power, NFM, skip, BCL, '
          'name): as edited (2,005 records)%s' % (': ' + repr(bad[0]) if bad else ''))
    # one field edited: only its bytes change; unmodelled bytes and raw forms stay
    names = ['rx', 'tx', 'rxt', 'txt', 'low', 'narrow', 'scan', 'bcl', 'name']
    span = {'rx': range(0, 4), 'tx': range(4, 8), 'rxt': range(8, 10), 'txt': range(10, 12), 'low': [14], 'narrow': [15],
            'scan': [15], 'bcl': [15], 'name': range(20, 32)}
    bits = {'low': (14, 0x03), 'narrow': (15, 0x40), 'scan': (15, 0x04), 'bcl': (15, 0x08)}
    bad = []
    for _ in range(2000):
        e = rand_rec(rng)
        base = bytearray(rng.randrange(256) for _ in range(32))
        raw = bytearray(ref_fields(e, base))
        if rng.random() < .3 and e['tx'] == e['rx']:
            raw[4:8] = b'\0\0\0\0'                  # CHIRP's simplex form
        if rng.random() < .3 and not e['rxt']:
            raw[8:10] = b'\xFF\xFF'                 # tone none as 0xFFFF
        if rng.random() < .3 and e['low']:
            raw[14] = (raw[14] & ~3) | rng.choice([2, 3])   # Low as 2 or 3
        if rng.random() < .3 and len(e['name']) < 12:
            raw[20:32] = e['name'].encode().ljust(12, b' ')  # padded with spaces
        good, was = read_rec(bytes(raw))
        if not good:
            bad.append(('read', e))
            continue
        same = write_rec(bytes(raw), was, was)
        if same != bytes(raw):
            bad.append(('nothing edited changed bytes', e))
        k = rng.choice(names)
        now = ChFields.from_buffer_copy(was)
        if k == 'rx':
            now.rx = rand_freq(rng)
        elif k == 'tx':
            now.tx = rng.choice([0, rand_freq(rng, True)])
        elif k == 'rxt':
            now.rx_tone = rand_tone(rng)
        elif k == 'txt':
            now.tx_tone = rand_tone(rng)
        elif k == 'name':
            now.name = ''.join(rng.choice('QWERTY 12') for _ in range(rng.randrange(1, 13))).rstrip().encode() or b'Q'
        else:
            setattr(now, k, not getattr(was, k))
        out = write_rec(bytes(raw), was, now)
        changed = [i for i in range(32) if out[i] != raw[i]]
        allowed = set(span[k]) | (set(range(4, 8)) if k == 'rx' and raw[4:8] == b'\0\0\0\0' else set())
        if any(i not in allowed for i in changed):
            bad.append(('bytes outside the field changed', k, changed))
        if k in bits:
            i, m = bits[k]
            if (out[i] ^ raw[i]) & ~m & 0xFF:
                bad.append(('bits outside the field changed', k))
        good, back = read_rec(out)
        if not good or back.t() != now.t():
            bad.append(('reads back other', k))
    check(not bad, 'A4 one field edited (2,000 records with random other bytes, CHIRP\'s raw forms: TX 00 00 00 00, tone '
          '0xFFFF, power 2 / 3, names padded with spaces): only that field\'s bytes change (and TX "as RX" when RX '
          'does), it reads back%s'
          % (': ' + repr(bad[:2]) if bad else ''))
    # Open UV-5R Mini's CHANNEL_Encode: the same bytes where both model the field (canonical records)
    bad = 0
    for _ in range(2000):
        e = rand_rec(rng)
        base = bytearray(rng.randrange(256) for _ in range(32))
        base[16:20] = b'\0\0\0\0'
        raw = ref_fields(e, base)
        good, was = read_rec(raw)
        now = ChFields.from_buffer_copy(was)
        now.rx = rand_freq(rng)
        now.tx = rng.choice([0, now.rx, rand_freq(rng, True)])
        now.rx_tone, now.tx_tone, now.low, now.scan = rand_tone(rng), rand_tone(rng), not was.low, not was.scan
        now.name = b'NEW NAME'
        ours = write_rec(raw, was, now)
        c = Channel()
        lib.CHANNEL_Decode((ctypes.c_uint8 * 32)(*raw), ctypes.byref(c))
        c.rx, c.tx, c.rx_tone, c.tx_tone, c.low_power, c.scan, c.name = (now.rx, now.tx, now.rx_tone, now.tx_tone,
                                                                         now.low, now.scan, now.name)
        out = (ctypes.c_uint8 * 32)()
        lib.CHANNEL_Encode(out, ctypes.byref(c), (ctypes.c_uint8 * 32)(*raw))
        bad += bytes(out) != ours
    check(not bad, 'A5 the same bytes as Open UV-5R Mini\'s CHANNEL_Encode for the fields both model (2,000; %d differ)' % bad)
    # limits
    check([bool(lib.CR_RxOk(f)) for f in (1799999, 1800000, 66000000, 66000001, 83999999, 84000000, 99999999, 100000000)]
          == [False, True, True, False, False, True, True, False],
          'A6 receive: 18 MHz to 660 and 840 to 999.99999 MHz, as typing on home')
    check([bool(lib.CR_TxOk(f)) for f in (1799999, 1800000, 70000000, 99999999, 100000000)] == [False, True, True, True, False],
          'A6 transmit: any frequency the record holds from 18 MHz (the transmit gate decides what is sent)')
    check([bool(lib.CR_NameOk(s)) for s in (b'', b'ABCDEFGHIJKL', b'ABCDEFGHIJKLM', b'A\x01', b'a b~')]
          == [True, True, False, False, True], 'A6 names: 0-12 printable characters')

    def problem(e):
        r = lib.CR_Problem(ctypes.byref(fields(e)))
        return r.decode() if r else None
    e = dict(examples[0])
    check(problem(e) is None and problem(dict(e, rx=70000000)) == 'Receive: out of range'
          and problem(dict(e, tx=1700000)) == 'Transmit: out of range' and problem(dict(e, rxt=211)) == 'Not a tone',
          'A6 what can\'t be saved, and why')
    tf = lambda s: lib.CR_TypedFreq(s.encode(), len(s))
    check([tf(s) for s in ('146520', '462562', '4625625', '4460062', '1465225', '1465', '999999', '', '12345678')]
          == [14652000, 46256250, 46256250, 44600625, 14652250, 14650000, 99999900, 0, 0],
          'A7 a frequency typed as on home: 6 digits on the 5 / 6.25 kHz grid, 7 as typed (6.25 kHz within 50 Hz)')
    to = lambda s: lib.CR_TypedOffset(s.encode(), len(s))
    check([to(s) for s in ('600', '5000', '1600', '0', '', '1234567')] == [60000, 500000, 160000, 0, 0, 0],
          'A7 an offset typed in kHz')
    tt = lambda s: lib.CR_TypedTone(s.encode(), len(s))
    good = all(tt('%d' % t) == t for t in CTCSS)
    good &= all(tt('%d' % (t // 10)) == t for t in CTCSS if t % 10 == 0)
    good &= all(tt('%03o' % c) == i + 1 for i, c in enumerate(DCS))
    good &= tt('0') == 0 and all(tt(s) == 0xFFFF for s in ('999', '12345', '254', '18', '800'))
    clash = [s for s in ('%03d' % v for v in range(1000)) if all(c in '01234567' for c in s)
             and int(s, 8) in DCS and (int(s) in CTCSS or int(s) * 10 in CTCSS)]
    check(good and not clash, 'A7 a tone typed: all 51 CTCSS tones (tenths, and whole Hz), all 105 DCS codes (3 octal '
          'digits), 0 off, no number both a tone and a code%s' % (': ' + repr(clash[:3]) if clash else ''))
    check(all(lib.CR_ToneFlip(i + 1) == i + 106 and lib.CR_ToneFlip(i + 106) == i + 1 for i in range(105))
          and lib.CR_ToneFlip(885) == 885 and lib.CR_ToneFlip(0) == 0, 'A7 * turns a DCS code over (N <-> I), nothing else')
    check([lib.CR_StdOffset(f) for f in (14652000, 22350000, 44600000, 46256250, 91500000)]
          == [60000, 160000, 500000, 500000, 1200000], 'A7 the usual offset: 600 kHz, 1.6 MHz, 5 MHz, 5 MHz, 12 MHz')
    check([lib.CR_TxFrom(f, d, o) for f, d, o in ((14652000, 1, 60000), (14652000, -1, 60000), (1850000, -1, 60000),
                                                  (99990000, 1, 60000), (14652000, 0, 999), (14652000, 2, 0))]
          == [14712000, 14592000, 0, 0, 14652000, 0], 'A7 transmit from an offset: never below 18 MHz or past 999.99999')


# ------------------------------------------------------------------------------------------------- the zone table:
# an independent reader, written from the format (MMZ1 v1, MMZS v1) as Codeplug Studio's docs describe its rules
ZE_NEW, ZE_RENAME, ZE_DELETE, ZE_MEMBERS, ZE_CHANNEL = 1, 2, 3, 4, 5
ZS_NOCHIP, ZS_BLANK, ZS_TABLE, ZS_FOREIGN = 0, 1, 2, 3


def crc16(b, c=0):
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def mmz1(sec):
    if sec[0:4] != b'MMZ1' or sec[4] != 1 or sec[6] or sec[5] > 24 or struct.unpack_from('<H', sec, 8)[0] != 999:
        return None
    n = sec[5]
    names = [sec[0x200 + 16 * i:0x210 + 16 * i] for i in range(n)]
    maps = [sec[0x400 + 128 * i:0x480 + 128 * i] for i in range(n)]
    for r in names:
        nm = r[:12]
        end = nm.find(0)
        end = 12 if end < 0 else end
        if end < 1 or any(not 0x20 <= c <= 0x7E for c in nm[:end]) or any(nm[end:]):
            return None
    if any(m[124] & 0x80 or any(m[125:]) for m in maps):
        return None
    crc = crc16(sec[:62] + b''.join(names) + b''.join(maps))
    if crc != struct.unpack_from('<H', sec, 62)[0]:
        return None
    return [(names[i][:12].split(b'\0')[0].decode(), [s for s in range(999) if maps[i][s >> 3] >> (s & 7) & 1])
            for i in range(n)], crc


def gen(crc):
    return 1 if crc == 0 else 0xFFFE if crc == 0xFFFF else crc


def mmzs(sec):
    """each zone's scan set (a set of slots), or None when the sector has no good scan sets"""
    t = mmz1(sec)
    if not t:
        return None
    zones, crc = t
    st = sec[0x40:0x200] + sec[0x380:0x400]
    if st[:4] != b'MMZS' or st[4] != 1 or st[5] != len(zones) or st[6] or st[7] or st[12] or st[13]:
        return None
    if struct.unpack_from('<H', st, 8)[0] != gen(crc):
        return None
    L = struct.unpack_from('<H', st, 10)[0]
    kinds = [(st[16 + (i >> 2)] >> (2 * (i & 3))) & 3 for i in range(24)]
    if L > 554 or any(k > 1 for k in kinds[:len(zones)]) or any(kinds[len(zones):]):
        return None
    used = sum(len(z[1]) for i, z in enumerate(zones) if kinds[i] == 1)
    if (used + 7) // 8 != L or (used % 8 and st[21 + L] >> (used % 8)):
        return None
    if crc16(st[:14] + st[16:22 + L]) != struct.unpack_from('<H', st, 14)[0]:
        return None
    out, b = [], 0
    for i, (name, slots) in enumerate(zones):
        inc = set()
        for sl in slots:
            if kinds[i] == 0 or st[22 + (b >> 3)] >> (b & 7) & 1:
                inc.add(sl)
            b += kinds[i] == 1
        out.append(inc)
    return out


def fill(members, want):
    """Studio's fill rule for the scan sets: a zone whose members all scan needs no bits; the others, in order, while
    the 4,432 bits last; one that doesn't fit scans all its members (later ones are still tried)"""
    used, out = 0, []
    for m, w in zip(members, want):
        m = set(m)
        if m <= w or used + len(m) > 4432:
            out.append(m)
        else:
            used += len(m)
            out.append(w & m)
    return out


def bits_of(slots):
    b = bytearray(128)
    for x in slots:
        b[x >> 3] |= 1 << (x & 7)
    return bytes(b)


def build_edit(old, old_table, op, z=0, name=b'', slots=None, ch=0, inn=0, mask=0):
    out = (ctypes.c_uint8 * 4096)()
    work = (ctypes.c_uint8 * 1152)()
    bits = (ctypes.c_uint8 * 128)(*bits_of(slots)) if slots is not None else None
    r = lib.h_build(op, z, name, bits, ch, inn, mask, (ctypes.c_uint8 * 4096)(*old), old_table, out, work)
    return r, bytes(out)


def make_table(zones):
    sec, table = b'\xFF' * 4096, False
    if not zones:                                   # no zones: a header that says so (a new one, then deleted)
        sec = build_edit(build_edit(sec, False, ZE_NEW, 0, b'X', [])[1], True, ZE_DELETE, 1)[1]
    for name, slots in zones:
        r, sec = build_edit(sec, table, ZE_NEW, 0, name.encode(), slots)
        assert r == 0, r
        table = True
    return sec


def load_zone_sector(sec):
    wr(0xC000, sec)
    lib.ZN_Check()


def ts_vectors():
    path = os.path.join(FIX, 'mmz1Vectors.ts')
    if not os.path.exists(path):
        return None
    t = open(path).read()
    out = {}
    for name in ('empty', 'one', 'full24', 'all999', 'name12'):
        m = re.search(r'\n  %s: \{(.*?)\n  \},' % name, t, re.S)
        blk = m.group(1)
        zones = [(zm.group(1), [int(x) for x in re.findall(r'\d+', zm.group(2))])
                 for zm in re.finditer(r"name: '([^']*)',\s*slotIndexes: \[([^\]]*)\]", blk, re.S)]
        sector = bytes.fromhex(re.search(r"sectorHex:\s*'([0-9a-f]+)'", blk).group(1))
        out[name] = (zones, sector.ljust(4096, b'\xFF'), int(re.search(r'\bcrc: (\d+)', blk).group(1)))
    return out


def channels(filled):
    wr(0, b'\xFF' * (999 * 32))
    for n in filled:
        wr(32 * n, bcd_le(14500000 + 2500 * n) + b'\xFF' * 4 + bytes(24))   # made-up channels, scan off


def part_b():
    print('== B. the zone table: Codeplug Studio\'s vectors, Open UV-5R Mini\'s reader, the scan sets')
    wr(0, b'\xFF' * 0x10000)
    channels(range(999))
    vec = ts_vectors()
    if vec is None:
        print('skipped: Codeplug Studio\'s vectors (WX_CPS: %s)' % CPS)
    else:
        bad = [n for n, (z, sec, crc) in vec.items() if make_table(z) != sec]
        check(not bad, 'B1 tables made here, zone by zone, are Codeplug Studio\'s MMZ1 v1 vectors byte for byte (empty, '
              'one, full24, all999, name12)%s' % (': ' + ', '.join(bad) if bad else ''))
        bad = []
        for n, (zones, sec, crc) in vec.items():
            load_zone_sector(sec)
            got = [(None, None)] * 0
            okz = lib.ZN_State() == ZS_TABLE and lib.ZN_Count() == len(zones)
            for i, (name, slots) in enumerate(zones):
                b = ctypes.create_string_buffer(13)
                lib.ZN_Name(i + 1, b)
                okz &= b.value.decode() == name
                okz &= [x for x in range(999) if lib.ZN_Has(i + 1, x)] == sorted(slots)
            if not okz:
                bad.append(n)
        check(not bad, 'B2 the radio reads every vector: the count, the names, every slot of every zone%s'
              % (': ' + ', '.join(bad) if bad else ''))
    # the reader's refusals: anything not a whole table is "another firmware's data", never shown, never written over
    sec = make_table([('HOME', [0, 5, 9]), ('GMRS', [100, 101])])
    load_zone_sector(sec)
    ok = lib.ZN_State() == ZS_TABLE and lib.ZN_Count() == 2

    def refused(mod):
        b = bytearray(sec)
        mod(b)
        load_zone_sector(bytes(b))
        return lib.ZN_State() == ZS_FOREIGN and lib.ZN_Count() == 0
    ok &= refused(lambda b: b.__setitem__(0x400, b[0x400] ^ 1))            # a bit of a bitmap: the CRC
    ok &= refused(lambda b: b.__setitem__(0x200, 0))                        # an empty name
    ok &= refused(lambda b: b.__setitem__(0x47C, b[0x47C] | 0x80))          # channel 999's bit
    ok &= refused(lambda b: b.__setitem__(4, 2))                            # version 2
    ok &= refused(lambda b: b.__setitem__(5, 25))                           # 25 zones
    ok &= refused(lambda b: b.__setitem__(6, 1))                            # a flag
    ok &= refused(lambda b: b.__setitem__(0, 0xFF) or b.__setitem__(1, 0xFF))   # a header half gone
    load_zone_sector(b'\xFF' * 4096)
    ok &= lib.ZN_State() == ZS_BLANK
    load_zone_sector(b'\xFF' * 4095 + b'\x00')
    ok &= lib.ZN_State() == ZS_FOREIGN
    check(ok, 'B3 the reader takes only a whole table (a changed bit, an empty name, channel 999, version 2, 25 zones, a '
          'flag, half a header: another firmware\'s data); blank is blank; one byte not blank is not')
    # the scan sets
    path = os.path.join(FIX, 'mmzs-v1.json')
    if not os.path.exists(path):
        print('skipped: Codeplug Studio\'s scan-set vectors')
    else:
        d = json.load(open(path))
        bad = []
        sectors = {}
        for n, v in d['vectors'].items():
            secb = bytearray(b'\xFF' * 4096)
            for f in v['frames']:
                secb[f['addr'] - 0xC000:f['addr'] - 0xC000 + 64] = bytes.fromhex(f['hex'])
            sectors[n] = bytes(secb)
            load_zone_sector(bytes(secb))
            if not lib.ZN_HasScanSets():
                bad.append((n, 'no sets'))
                continue
            gz = (ctypes.c_uint8 * 2).from_address(lib.host_zone())
            for i, z in enumerate(v['zones']):
                skip = v['skipped'][i] or []
                gz[0] = i + 1
                want = [k not in skip or v['kinds'][i] == 0 for k in range(len(z['slots']))]
                got = [bool(lib.ZN_InScan(0, x)) for x in z['slots']]
                if got != want:
                    bad.append((n, z['name']))
            gz[0] = 0
        check(not bad, 'B4 Codeplug Studio\'s scan-set vectors (all kind 0, two kind 1, crossing 0xC380, exactly 4,432 '
              'bits, over capacity): each member in its zone\'s scan or not, as Studio wrote it%s' % (bad and ': %r' % bad or ''))
        bad = []
        for n, v in d['rejects'].items():
            sec = bytearray(make_table([(z['name'], z['slots']) for z in v['zones']]))
            st = bytes.fromhex(v['stream_hex'])
            sec[0x40:0x200] = st[:448]
            sec[0x380:0x400] = st[448:]
            load_zone_sector(bytes(sec))
            if lib.ZN_State() != ZS_TABLE or lib.ZN_Count() != len(v['zones']) or lib.ZN_HasScanSets():
                bad.append(n)
        check(not bad, 'B4 their rejected blocks (stale generation, bad CRC, kind 3, wrong length, pad bits, N mismatch): '
              'the zones load, the sets don\'t%s' % (': ' + ', '.join(bad) if bad else ''))
        # edits keep them
        bad = []
        for n, sec in sectors.items():
            zones, _ = mmz1(sec)
            before = mmzs(sec)
            r, s2 = build_edit(sec, True, ZE_RENAME, 1, b'RENAMED')
            if r or mmzs(s2) != before:
                bad.append((n, 'rename'))
            for i, (name, slots) in enumerate(zones):
                free = next((x for x in range(999) if x not in slots), None)
                if free is not None:
                    r, s3 = build_edit(sec, True, ZE_CHANNEL, 0, b'', None, free, 1 << i, 1 << i)
                    members = [sl + [free] if k == i else sl for k, (_, sl) in enumerate(zones)]
                    want = fill(members, [b_ | {free} if k == i else b_ for k, b_ in enumerate(before)])
                    if r or mmzs(s3) != want:
                        bad.append((n, 'add to', name))
                gone = slots[len(slots) // 2]
                r, s4 = build_edit(sec, True, ZE_CHANNEL, 0, b'', None, gone, 0, 1 << i)
                members = [[x for x in sl if x != gone] if k == i else sl for k, (_, sl) in enumerate(zones)]
                if r or mmzs(s4) != fill(members, [b_ - {gone} if k == i else b_ for k, b_ in enumerate(before)]):
                    bad.append((n, 'take out of', name))
            r, s5 = build_edit(sec, True, ZE_DELETE, 1)
            if r or mmzs(s5) != before[1:]:
                bad.append((n, 'delete'))
            r, s6 = build_edit(sec, True, ZE_NEW, 0, b'NEW', [500, 501]) if len(zones) < 24 else (0, None)
            if s6 is not None and (r or mmzs(s6) != before + [{500, 501}]):
                bad.append((n, 'new'))
            for s_ in (s2, s3, s4, s5):
                load_zone_sector(s_)
                if not lib.ZN_HasScanSets():
                    bad.append((n, 'not read back'))
        check(not bad, 'B5 a table changed here keeps Studio\'s scan sets, stamped anew (a rename; a channel added to a '
              'zone scans; one taken out, the rest keep their marks; a zone that no longer fits the 4,432 bits scans all, '
              'as Studio fills them; a zone deleted; a new zone scans all): read back by '
              'an independent reader and by the radio%s' % (bad and ': %r' % bad[:3] or ''))
    # random edits: what the table says, read by the independent reader and by Open UV-5R Mini's own
    rng = random.Random(7)
    lop = build_open()
    olib_flash = bytearray(b'\xFF' * 0x10000)
    if lop:
        cb_t = ctypes.CFUNCTYPE(None, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8), ctypes.c_uint32)

        def rdo(a, buf, n):
            ctypes.memmove(buf, bytes(olib_flash[a:a + n]), n)
        cb = cb_t(rdo)
        lop.zones_host_read.argtypes = [cb_t]
        lop.zones_host_read(cb)
        for x in range(999):
            olib_flash[32 * x:32 * x + 4] = bcd_le(14500000 + 2500 * x)
    bad = []
    opened = 0
    for run in range(150):
        model, sec, table = [], b'\xFF' * 4096, False
        for step in range(12):
            op = rng.choice([ZE_NEW, ZE_NEW, ZE_RENAME, ZE_DELETE, ZE_MEMBERS, ZE_CHANNEL]) if model else ZE_NEW
            name = ''.join(rng.choice('ABC xyz019-') for _ in range(rng.randrange(1, 13)))
            if not name.strip():
                name = 'Z'
            z = rng.randrange(len(model)) if model else 0
            if op == ZE_NEW and len(model) < 24:
                slots = sorted(rng.sample(range(999), rng.randrange(0, 40)))
                r, sec = build_edit(sec, table, op, 0, name.encode(), slots)
                model.append((name, set(slots)))
            elif op == ZE_RENAME:
                r, sec = build_edit(sec, table, op, z + 1, name.encode())
                model[z] = (name, model[z][1])
            elif op == ZE_DELETE:
                r, sec = build_edit(sec, table, op, z + 1)
                del model[z]
            elif op == ZE_MEMBERS:
                slots = sorted(rng.sample(range(999), rng.randrange(0, 60)))
                r, sec = build_edit(sec, table, op, z + 1, b'', slots)
                model[z] = (model[z][0], set(slots))
            elif op == ZE_CHANNEL:
                ch = rng.randrange(999)
                mask = rng.getrandbits(24) & ((1 << len(model)) - 1)
                inn = rng.getrandbits(24)
                r, sec = build_edit(sec, table, op, 0, b'', None, ch, inn, mask)
                for i in range(len(model)):
                    if mask >> i & 1:
                        (model[i][1].add if inn >> i & 1 else model[i][1].discard)(ch)
            else:
                continue
            table = True
            got = mmz1(sec)
            want = [(n_, sorted(s_)) for n_, s_ in model]
            if r or not got or got[0] != want:
                bad.append((run, step, op))
                break
            if any(x != 0xFF for x in sec[0x40:0x200] + sec[0x380:0x400]):
                bad.append((run, step, 'a stream where there was none'))
                break
        if lop and not bad:
            olib_flash[0xC000:0xD000] = sec
            n = lop.ZONES_Check()
            okk = n == len(model)
            for i, (name, slots) in enumerate(model):
                b = ctypes.create_string_buffer(13)
                lop.ZONES_Name(i, b)
                okk &= b.value.decode() == name
                okk &= {x for x in range(999) if lop.ZONES_Has(i, x) & 1} == slots
            opened += okk
            if not okk:
                bad.append((run, 'Open'))
    check(not bad, 'B6 150 runs of 12 random edits (new, rename, delete, a zone\'s channels, a channel in and out of '
          'zones): each table as the edits say, read by an independent reader; no scan-set stream invented%s'
          % (bad and ': %r' % bad[:3] or ''))
    if lop:
        check(opened == 150, 'B6 the same 150 tables read by Open UV-5R Mini\'s own reader (its store/zones.c): the '
              'count, every name, every slot (%d of 150)' % opened)
    else:
        print('skipped: Open UV-5R Mini\'s reader (WX_OPEN: %s)' % OPEN)
    r, _ = build_edit(make_table([('Z%d' % i, [i]) for i in range(24)]), True, ZE_NEW, 0, b'ONE MORE', [1])
    r2, _ = build_edit(b'\xFF' * 4096, False, ZE_NEW, 0, b'   ', [1])
    r3, _ = build_edit(b'\xFF' * 4096, False, ZE_NEW, 0, b'THIRTEEN CHAR', [1])
    r4, _ = build_edit(make_table([('A', [1])]), True, ZE_RENAME, 2, b'B')
    check((r, r2, r3, r4) == (21, 22, 22, 23), 'B7 refused: a 25th zone, a name of spaces, 13 characters, no such zone')


# ------------------------------------------------------------------------------------------------- the journal
XJ_OK, XJ_NOCHIP, XJ_BATTERY, XJ_SENDING, XJ_FOREIGN, XJ_TARGET, XJ_FAILED = range(7)
XJO_FREE, XJO_OURS, XJO_FOREIGN = range(3)
LOG, IMG = 0x1FA000, 0x1FB000
CUT = -999


def base_flash(rng, zones=True):
    """a radio's flash, made up: channels, the settings logs, DTMF, theme, a zone table, the calibration, things above;
    the journal's two sectors blank"""
    img = bytearray(rng.randrange(256) for _ in range(0x10000))
    img[0:999 * 32] = b''.join(ref_fields(rand_rec(rng), bytes(rng.randrange(256) for _ in range(32)))
                               if rng.random() < .7 else b'\xFF' * 32 for _ in range(999))
    img[0xC000:0xD000] = make_table([('HOME', [0, 1, 2, 40]), ('GMRS', list(range(100, 130)))]) if zones else b'\xFF' * 4096
    restore(bytes(FLASH_LEN))
    wr(0, b'\xFF' * FLASH_LEN)
    wr(0, bytes(img))
    wr(0x180000, bytes(rng.randrange(256) for _ in range(0x1000)))      # someone's data in the apps area
    return snapshot()


def outside(a, b, target):
    """the flash outside the target sector and the journal's two sectors is the same"""
    t = target
    return (a[:t] == b[:t] and a[t + 0x1000:LOG] == b[t + 0x1000:LOG] and a[IMG + 0x1000:] == b[IMG + 0x1000:])


def rec_bytes(rng):
    return ref_fields(rand_rec(rng), bytes(rng.randrange(256) for _ in range(32)))


def sweep(base, op, target, modes=(0, 1, 2, 3)):
    """op() with the power cut at each erase and program, each left half done four ways; after a restart's recovery
    the target is old or new, nothing else changed. Returns (cases, outcomes, problems)"""
    restore(base)
    lib.host_cut(-1, 0)
    r = op()
    total = lib.host_ops()
    new = snapshot()
    assert r == XJ_OK, r
    old_t, new_t = base[target:target + 0x1000], new[target:target + 0x1000]
    outcomes = {'old': 0, 'new': 0}
    problems = []
    for k in range(total):
        for mode in modes:
            restore(base)
            lib.host_cut(k, mode)
            r = op()
            if r != CUT:
                problems.append((k, mode, 'not cut', r))
                continue
            lib.host_cut(-1, 0)
            rr = lib.h_recover()                  # the next start
            st = snapshot()
            t = st[target:target + 0x1000]
            if not outside(base, st, target):
                problems.append((k, mode, 'something else changed'))
            if t == old_t:
                outcomes['old'] += 1
            elif t == new_t:
                outcomes['new'] += 1
            else:
                problems.append((k, mode, 'half of each'))
            if rr != XJ_OK or lib.h_pending():
                problems.append((k, mode, 'still pending', rr))
    return total, outcomes, problems


def part_c():
    rng = random.Random(3)
    print('== C. the journal: the fence, the battery, power cuts at every step, another firmware\'s data')
    lib.host_battery(780)
    lib.host_sending(0)
    base = base_flash(rng)
    # a channel saved: that record, the rest of its sector as it was, nothing else (the journal's sectors aside)
    bad = []
    for n in (0, 1, 127, 128, 500, 998):
        restore(base)
        rec = rec_bytes(rng)
        r = lib.h_put_record(n, rec)
        st = snapshot()
        sec = (32 * n) & ~0xFFF
        want = bytearray(base[sec:sec + 0x1000])
        want[32 * n - sec:32 * n - sec + 32] = rec
        if r != XJ_OK or st[sec:sec + 0x1000] != bytes(want) or not outside(base, st, sec) or lib.host_bad():
            bad.append(n)
    check(not bad, 'C1 a channel saved (slots 1, 2, 128, 129, 501, 999): its 32 bytes, the other 127 records of its '
          'sector byte for byte, nothing else but the journal; never outside the fence%s' % (bad and ': %r' % bad or ''))
    restore(base)
    r1 = lib.h_put_record(5, rec_bytes(rng))
    st1 = snapshot()
    ok = r1 == XJ_OK and lib.h_owner() == XJO_OURS
    restore(base)
    lib.host_battery(590)
    ok &= lib.h_put_record(5, rec_bytes(rng)) == XJ_BATTERY and snapshot() == base
    lib.host_battery(780)
    lib.host_sending(1)
    ok &= lib.h_put_record(5, rec_bytes(rng)) == XJ_SENDING and snapshot() == base
    lib.host_sending(0)
    os.environ['ZH_NOCHIP'] = '1'
    ok &= lib.h_put_record(5, rec_bytes(rng)) == XJ_NOCHIP and snapshot() == base
    del os.environ['ZH_NOCHIP']
    ok &= lib.h_put_record(999, rec_bytes(rng)) == XJ_TARGET and snapshot() == base
    check(ok, 'C2 nothing written on an empty battery (5.90 V), while sending, without the memory chip, or past slot 999')
    tgt = (ctypes.c_uint8 * 4096)(*(b'\x00' * 4096))
    ok = all(lib.h_write(t, tgt) == XJ_TARGET for t in (0x8000, 0x9000, 0xA000, 0xB000, 0xD000, 0xE000, 0xF000, 0x7001,
                                                        LOG, IMG, 0x100000)) and snapshot() == base
    check(ok, 'C2 a journaled write is refused for any sector but a channel sector and the zone table (the settings logs, '
          'DTMF, theme, 0xD000-0xEFFF, the calibration at 0xF000, the journal itself, the apps area)')
    # nothing written for a record that is already so
    restore(st1)
    lib.host_cut(-1, 0)
    r = lib.h_put_record(5, bytes(rd(5 * 32, 32)))
    check(r == XJ_OK and lib.host_ops() == 0 and snapshot() == st1, 'C3 a save that changes nothing writes nothing')
    # power cuts: a channel save
    restore(base)
    rec = rec_bytes(rng)
    total, out, probs = sweep(base, lambda: lib.h_put_record(300, rec), (300 * 32) & ~0xFFF)
    check(not probs and out['old'] and out['new'], 'C4 a channel save cut at each of its %d erases and programs, each '
          'left half done four ways (%d cases): after the next start\'s recovery its sector is the old one (%d) or the new '
          'one (%d), byte for byte, never half of each; nothing else changed%s'
          % (total, total * 4, out['old'], out['new'], probs and ': %r' % probs[:3] or ''))
    # a zone write
    restore(base)
    total, out, probs = sweep(base, lambda: lib.h_edit(ZE_NEW, 0, 0, b'NEW ZONE', (ctypes.c_uint8 * 128)(*bits_of([7, 8])),
                                                       0, 0, 0), 0xC000)
    check(not probs and out['old'] and out['new'], 'C5 a zone write cut at each of its %d steps, four ways (%d cases): the '
          'old table (%d) or the new (%d), never half; nothing else changed%s'
          % (total, total * 4, out['old'], out['new'], probs and ': %r' % probs[:3] or ''))
    # after a cut and its recovery, the radio reads the table it finds (old or new), and writes again
    bad = 0
    for k in range(0, total, 3):
        restore(base)
        lib.host_cut(k, 0)
        lib.h_edit(ZE_NEW, 0, 0, b'NEW ZONE', None, 0, 0, 0)
        lib.host_cut(-1, 0)
        lib.h_load(None)
        n = lib.ZN_Count()
        bad += lib.ZN_State() != ZS_TABLE or n not in (2, 3)
        bad += lib.h_edit(ZE_RENAME, 1, 0, b'AGAIN', None, 0, 0, 0) != XJ_OK
    check(not bad, 'C5 after each cut and the start-up\'s recovery the radio reads a whole table (2 zones or 3) and a '
          'new write goes through')
    # a cut during the recovery itself, then another start
    restore(base)
    lib.host_cut(-1, 0)
    lib.h_put_record(300, rec)
    total = lib.host_ops()
    new = snapshot()
    probs = []
    for k1 in range(total - 6, total):           # cuts after the record is in the log: the sector ends new
        restore(base)
        lib.host_cut(k1, 0)
        lib.h_put_record(300, rec)
        mid = snapshot()
        lib.host_cut(-1, 0)
        lib.h_recover()
        rec_ops = lib.host_ops()
        for k2 in range(rec_ops):
            restore(mid)
            lib.host_cut(k2, 0)
            lib.h_recover()
            lib.host_cut(-1, 0)
            lib.h_recover()
            st = snapshot()
            if st[0x2000:0x3000] != new[0x2000:0x3000] or lib.h_pending():
                probs.append((k1, k2))
    check(not probs, 'C6 cut again during the recovery (every step of it, for the last 6 cuts of a save): the next start '
          'finishes it: new%s' % (probs and ': %r' % probs[:3] or ''))
    # the log fills and starts again; cuts through that
    restore(base)
    recs = [rec_bytes(rng) for _ in range(70)]
    ok = all(lib.h_put_record(600 + i % 10, recs[i]) == XJ_OK for i in range(70))
    ok &= all(rd(32 * (600 + i), 32) == recs[60 + i] for i in range(10)) and lib.h_owner() == XJO_OURS
    check(ok, 'C7 70 saves in a row: the log (63 records) starts again, every save lands')
    restore(base)
    for i in range(63):                          # the log's 63 records used: the next save starts it again
        lib.h_put_record(600, recs[i % 2])
    full = snapshot()
    total, out, probs = sweep(full, lambda: lib.h_put_record(601, rec), (601 * 32) & ~0xFFF)
    asks = []
    for k in range(total):
        for mode in range(4):
            restore(full)
            lib.host_cut(k, mode)
            lib.h_put_record(601, rec)
            lib.host_cut(-1, 0)
            lib.h_recover()
            if lib.h_owner() == XJO_FOREIGN:
                asks.append((k, mode))
    check(not probs, 'C7 the save that starts the log again, cut at each of its %d steps four ways: old (%d) or new (%d), '
          'never half%s' % (total, out['old'], out['new'], probs and ': %r' % probs[:3] or ''))
    check(len(asks) <= 3 and len({k for k, _ in asks}) <= 1, 'C7 only a cut inside the log\'s own erase (once in 63 '
          'saves) can leave its sectors for the user to clear on the screen ("MENU erase"); a cut while the log is claimed '
          'again does not (%d of %d cases: %r)' % (len(asks), total * 4, asks))
    # the very first save on a radio, cut while the log is claimed: no question afterwards
    restore(base)
    firsts = []
    for mode in range(3):
        restore(base)
        lib.host_cut(0, mode)
        lib.h_put_record(5, rec)
        lib.host_cut(-1, 0)
        lib.h_recover()
        firsts.append(lib.h_owner() != XJO_FOREIGN and lib.h_put_record(5, rec) == XJ_OK)
    check(all(firsts), 'C7 the first save on a radio, cut while its claim on the two sectors is written: the claim is '
          'written again, no question')
    # another firmware's data in the journal's sectors or the zone sector: never erased without the user's yes
    restore(base)
    junk = bytes(rng.randrange(256) for _ in range(64))
    wr(LOG, junk)
    before = snapshot()
    ok = lib.h_put_record(5, rec_bytes(rng)) == XJ_FOREIGN and snapshot() == before and lib.h_owner() == XJO_FOREIGN
    ok &= lib.h_edit(ZE_RENAME, 1, 0, b'X', None, 0, 0, 0) == XJ_FOREIGN and snapshot() == before
    restore(base)
    wr(IMG + 100, b'\x00')                       # the log blank, the image not: not ours either
    before = snapshot()
    ok &= lib.h_put_record(5, rec_bytes(rng)) == XJ_FOREIGN and snapshot() == before
    ok &= lib.h_take() == XJ_OK and lib.h_owner() == XJO_OURS
    r5 = rec_bytes(rng)
    ok &= lib.h_put_record(5, r5) == XJ_OK and rd(160, 32) == r5
    check(ok, 'C8 the journal\'s sectors holding something else (in the log, or only in the image): nothing written, '
          'nothing erased, the radio asks; after the user\'s "MENU erase" (XJ_Take) they are claimed and saving works')
    restore(base)
    wr(0xC000, bytes(rng.randrange(256) for _ in range(4096)))
    before = snapshot()
    lib.ZN_Check()
    ok = lib.ZN_State() == ZS_FOREIGN and lib.h_edit(ZE_NEW, 0, 0, b'MINE', None, 0, 0, 0) == 20 and snapshot() == before
    ok &= lib.h_edit(ZE_NEW, 0, 1, b'MINE', (ctypes.c_uint8 * 128)(*bits_of([3])), 0, 0, 0) == XJ_OK
    t = mmz1(rd(0xC000, 4096))
    ok &= bool(t) and t[0] == [('MINE', [3])]
    check(ok, 'C9 the zone sector holding something else: shown as such, never written; with the user\'s "MENU erase" '
          '(fresh) a new table starts there')
    # a write pending, then someone else's table in the sector (programmed over the cable under another firmware)
    restore(base)
    lib.host_cut(-1, 0)
    lib.h_edit(ZE_NEW, 0, 0, b'MINE', None, 0, 0, 0)
    total = lib.host_ops()
    restore(base)
    lib.host_cut(total - 4, 0)                   # cut while the sector itself is written: pending
    lib.h_edit(ZE_NEW, 0, 0, b'MINE', None, 0, 0, 0)
    theirs = make_table([('THEIRS', [9, 10])])
    wr(0xC000, theirs)
    lib.host_cut(-1, 0)
    lib.h_recover()
    check(rd(0xC000, 4096) == theirs and not lib.h_pending(), 'C10 a write left pending, then a whole table written '
          'there by someone else: the recovery leaves theirs')
    check(lib.host_bad() == 0, 'C11 no erase or program outside the fence in all of the above')


# ------------------------------------------------------------------------------------------------- the zones on the radio
def part_d():
    print('== D. the zones on the radio: Up / Down, choosing one, the settings bytes')
    rng = random.Random(5)
    lib.host_battery(780)
    wr(0, b'\xFF' * 0x10000)
    channels([3, 10, 20, 30, 40, 900])
    load_zone_sector(make_table([('A', [10, 30, 40, 50]), ('EMPTY', [50, 51]), ('B', [3, 900])]))
    gz = (ctypes.c_uint8 * 2).from_address(lib.host_zone())
    nxt = lambda n, d: lib.ZN_Next(0, n, d)
    gz[0] = 1
    ok = [nxt(10, 1), nxt(30, 1), nxt(40, 1), nxt(10, -1), nxt(20, 1), nxt(-1, -1)] == [30, 40, 10, 40, 30, 40]
    gz[0] = 2
    ok &= nxt(10, 1) == 20                       # no channel left in it: all of them
    gz[0] = 0
    ok &= nxt(10, 1) == 20 and nxt(3, -1) == 900
    check(ok, 'D1 Up / Down in a zone: its channels in order, round, the empty slot 50 skipped; a zone with none left and '
          'All channels: every channel')
    lib.host_set_side(0, 0, 0)
    lib.host_active(0)
    ok = lib.ZN_Use(0, 1) and gz[0] == 1 and lib.host_side_mode(0) == 1 and lib.host_side_ch(0) == 10
    lib.host_set_side(0, 1, 40)
    ok &= lib.ZN_Use(0, 1) and lib.host_side_ch(0) == 40
    ok &= lib.ZN_Use(0, 3) and lib.host_side_ch(0) == 3
    ok &= not lib.ZN_Use(0, 2) and gz[0] == 3
    lib.host_set_side(0, 0, 20)
    ok &= lib.ZN_Use(0, 0) and gz[0] == 0 and lib.host_side_mode(0) == 1 and lib.host_side_ch(0) == 20
    check(ok, 'D2 choosing a zone: channel mode on its first channel, or on the side\'s own if it is in it; a zone with no '
          'channel left is refused; All channels keeps the channel')
    ext = (ctypes.c_uint8 * 30)()
    ext[2], ext[5], ext[8] = 1 | 3 << 1, 0 | 1 << 1, 1 | 1 << 1
    lib.h_load(ext)
    ok = list(gz) == [3, 1] and not lib.ZN_Show()
    ext2 = (ctypes.c_uint8 * 30)()
    ext2[2], ext2[5], ext2[8] = 1, 0, 1
    lib.ZN_Save(ext2)
    ok &= (ext2[2], ext2[5], ext2[8]) == (1 | 3 << 1, 1 << 1, 1 | 1 << 1)
    ext[2] = 1 | 9 << 1                          # past the table's count: All channels
    lib.h_load(ext)
    ok &= list(gz) == [0, 1]
    lib.h_load(None)
    ok &= list(gz) == [0, 0] and lib.ZN_Show()
    check(ok, 'D3 each side\'s zone and Show zone kept in bits 1-5 of the settings bytes 2 and 5 and bit 1 of byte 8 '
          '(the other bits as they were); a zone past the table\'s count, or no WaveX bytes: All channels, shown')
    gz[0], gz[1] = 3, 2
    ok = lib.h_edit(ZE_DELETE, 2, 0, None, None, 0, 0, 0) == XJ_OK and list(gz) == [2, 0]
    check(ok, 'D4 a zone deleted: a side in it goes to All channels, a side in a later one keeps its zone')
    wr(30 * 32 + 15, b'\x04')
    gz[0] = 1
    lib.ZN_Check()
    ok = lib.ZN_InScan(0, 30) and not lib.ZN_InScan(0, 10) and not lib.ZN_HasScanSets()
    check(ok, 'D5 without Studio\'s scan sets a zone scans its channels marked for scan (store/channels.h), as before')
    ok = lib.h_edit(ZE_CHANNEL, 0, 0, None, None, 998, 0b11, 0b11) == XJ_OK
    t = mmz1(rd(0xC000, 4096))
    ok &= bool(t) and all(998 in sl for _, sl in t[0]) and all(rd(0xC400 + 128 * i + 124, 4)[0] & 0x80 == 0 for i in range(2))
    check(ok, 'D6 channel 999 into two zones at once: its bit, nothing past it')


part_a()
part_b()
part_c()
part_d()
print('zones_check: %d ok, %d FAIL' % (counts['ok'], len(fails)))
sys.exit(1 if fails else 0)
