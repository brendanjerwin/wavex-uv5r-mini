#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: the signalling apps' formats on the air, a second implementation written for the tests
from the public descriptions (not from src/wavex): MDC-1200 bursts as the radio chip's modem hands them over; AX.25
frames for APRS (RFC 1662's table-driven FCS, HDLC stuffing, NRZI, Mic-E), as the modem hands them over and as the
firmware's transmitter sends them (read back from the tone writes of an emulator run). The
firmware's decoders are checked against what this builds (tests/host/sig_host.c's vectors are made here, and the
emulator runs inject them: tests/s_mdc.txt).

    python3 -I tests/sig_wire.py            # the self-test, then the vectors for sig_host.c

MDC-1200 (src/wavex/mdc1200.h says the same): 1200 bit/s MSK on 1200 / 1800 Hz, each bit sent as "the same as the bit
before" (one cycle of 1200 Hz) or "changed" (1.5 cycles of 1800 Hz); a leader of 0x55 bytes, the sync 07 09 2A 44 6F,
a block of 14 bytes (op, arg, unit high, unit low, CRC low, CRC high, 0, then 7 parity bytes of the rate 1/2 code with
taps 0, 2, 5, 6) interleaved 16 x 7; the CRC is CRC-16/KERMIT (reflected 0x1021 from 0), inverted. The chip's FFSK
1200/1800 mode gives 1 for 1200 Hz: the tones, as bits, of the sync's last 32 bits are its sync word, and what follows
the sync is handed over 16 bits a FIFO word, the first byte heard in the word's high half."""
import sys

# ------------------------------------------------------------------------------------------------ MDC-1200
MDC_SYNC = bytes([0x07, 0x09, 0x2A, 0x44, 0x6F])


def rev(v, n):
    return int(format(v, '0%db' % n)[::-1], 2)


def mdc_crc(data):
    """CRC-16/CCITT as the catalogue's KERMIT: input and output reflected, polynomial 0x1021, from 0; then inverted.
    Written the long way round (bytes reflected, shifted out at the top, the result reflected), not as the firmware does."""
    crc = 0
    for b in data:
        crc ^= rev(b, 8) << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return rev(crc, 16) ^ 0xFFFF


def mdc_block_bits(four):
    """the block's 112 data bits in the order they go out: four bytes, their CRC, a 0, the parity; interleaved"""
    d = list(four)
    c = mdc_crc(bytes(d))
    d += [c & 0xFF, c >> 8, 0]
    u = [(d[i] >> j) & 1 for i in range(7) for j in range(8)]          # least significant bit first
    p = [u[t] ^ (u[t - 2] if t >= 2 else 0) ^ (u[t - 5] if t >= 5 else 0) ^ (u[t - 6] if t >= 6 else 0) for t in range(56)]
    bits = u + p
    out = [0] * 112
    for n in range(112):
        out[16 * (n % 7) + n // 7] = bits[n]
    return out


def mdc_burst_bits(op, arg, unit, second=None, leader=7):
    """the data bits of a whole burst: the leader, the sync, the block(s); second: (b0, b1, caller) for ops 35 / 55"""
    bits = []
    for b in bytes([0x55] * leader) + MDC_SYNC:
        bits += [(b >> (7 - i)) & 1 for i in range(8)]                 # most significant bit first
    bits += mdc_block_bits([op, arg, unit >> 8, unit & 0xFF])
    if second:
        b0, b1, caller = second
        bits += mdc_block_bits([b0, b1, caller >> 8, caller & 0xFF])
    return bits


def tones(bits, before=0):
    """the precoding: 1 (1200 Hz) where a bit is the same as the one before, 0 (1800 Hz) where it changed"""
    out, prev = [], before
    for b in bits:
        out.append(1 if b == prev else 0)
        prev = b
    return out


def pack(bits):
    return bytes(sum(bits[i + j] << (7 - j) for j in range(8)) for i in range(0, len(bits) - len(bits) % 8, 8))


def mdc_chip(op, arg, unit, second=None, leader=7):
    """(the chip's sync word as 32 tone bits, the bytes the chip hands over after it), for 1200 Hz = 1"""
    t = tones(mdc_burst_bits(op, arg, unit, second, leader))
    start = leader * 8 + 8                                             # the sync's last 32 bits
    sync = int(''.join(map(str, t[start:start + 32])), 2)
    return sync, pack(t[start + 32:])


def fifo_hex(data):
    """the emulator's FSK line (boot_chain.py: word k = byte 2k | byte 2k+1 << 8, a transmitter's FIFO): the chip puts the
    first byte heard in a word's high half, so each pair goes the other way round"""
    out = bytearray()
    for i in range(0, len(data), 2):
        out += bytes([data[i + 1] if i + 1 < len(data) else 0, data[i]])
    return out.hex()


def mdc_decode(raw, prev=1, inv=False):
    """a decoder of our own for the self-test: the precoding, the interleaving, the code (by trying every single and
    double data-bit fix, a different method from the firmware's majority logic), the CRC"""
    r = [(raw[i // 8] >> (7 - i % 8)) & 1 for i in range(112)]
    if inv:
        r = [x ^ 1 for x in r]
    d, p0 = [], prev
    for x in r:
        p0 = p0 if x else p0 ^ 1
        d.append(p0)
    bits = [d[16 * (n % 7) + n // 7] for n in range(112)]
    u, p = bits[:56], bits[56:]

    def ok(u):
        return all(p[t] == u[t] ^ (u[t - 2] if t >= 2 else 0) ^ (u[t - 5] if t >= 5 else 0) ^ (u[t - 6] if t >= 6 else 0)
                   for t in range(56))

    def crc_ok(u):
        b = [sum(u[i * 8 + j] << j for j in range(8)) for i in range(6)]
        return mdc_crc(bytes(b[:4])) == b[4] | b[5] << 8, b
    cands = [u] if ok(u) else []
    if not cands:
        for i in range(48):
            v = u[:]
            v[i] ^= 1
            if ok(v):
                cands.append(v)
    for v in cands:
        good, b = crc_ok(v)
        if good:
            return {'op': b[0], 'arg': b[1], 'unit': b[2] << 8 | b[3], 'last': d[111]}
    good, b = crc_ok(u)                                                # parity bits wrong only: the CRC decides
    return {'op': b[0], 'arg': b[1], 'unit': b[2] << 8 | b[3], 'last': d[111]} if good else None


def flip(raw, *bits):
    b = bytearray(raw)
    for i in bits:
        b[i // 8] ^= 0x80 >> (i % 8)
    return bytes(b)


def selftest():
    ok = True
    ok &= mdc_crc(b'123456789') == 0x2189 ^ 0xFFFF                     # the catalogue's KERMIT check value, inverted
    sync, raw = mdc_chip(0x01, 0x80, 0x1234)
    ok &= sync == 0x724099A7 and len(raw) == 14
    got = mdc_decode(raw)
    ok &= got is not None and (got['op'], got['arg'], got['unit']) == (0x01, 0x80, 0x1234)
    # one data bit wrong = two tones wrong (the precoding); found by the code
    ok &= (mdc_decode(flip(raw, 40, 41)) or {}).get('unit') == 0x1234
    # the whole stream inverted: the same with inv
    ok &= (mdc_decode(bytes(x ^ 0xFF for x in raw), inv=True) or {}).get('unit') == 0x1234
    # two blocks: the second's "before" is the first block's last bit
    sync2, raw2 = mdc_chip(0x35, 0x89, 0x1400, (0x83, 0x0D, 0x1701))
    a = mdc_decode(raw2[:14])
    b = mdc_decode(raw2[14:28], prev=a['last'])
    ok &= sync2 == sync and a['unit'] == 0x1400 and b['unit'] == 0x1701 and (b['op'], b['arg']) == (0x83, 0x0D)
    # AX.25: the FCS's check value (CRC catalogue, X-25), RFC 1662's good residue, a frame through stuffing and NRZI
    ok &= fcs16(b'123456789') == 0x906E
    f = ax25_frame('APRS', 'N0CALL-9', ['WIDE2-1'], '!4903.50N/07201.75W-Test 001234')
    reg = 0xFFFF
    for c in f:
        reg = (reg >> 8) ^ FCSTAB[(reg ^ c) & 0xFF]
    ok &= reg == 0xF0B8
    got = unnrzi_hdlc(nrzi(hdlc_bits(f)))
    ok &= len(got) == 1 and ax25_read(got[0]) == ('APRS', 'N0CALL-9', ['WIDE2-1'], '!4903.50N/07201.75W-Test 001234')
    ok &= unnrzi_hdlc(nrzi(hdlc_bits(f), 0)) == got                  # either polarity
    # the chip's view: after the two flags of its sync word, the tones of the rest: flags begin it
    ok &= aprs_chip(f)[:1] in (b'\x01', b'\xfe')
    # Mic-E: APRS101's figures (33 25.64 N, 112 07.74 W) as our encoder makes them
    dst, info = mic_e(33 + 25.64 / 60, -(112 + 7.74 / 60), 20, 251, '[', '/')
    ok &= dst == 'S3RUVT' and info[1:4] == chr(12 + 28) + chr(7 + 28) + chr(74 + 28)
    return ok


# ------------------------------------------------------------------------------------------------ AX.25 / APRS
def _fcs_table():
    t = []
    for b in range(256):
        v = b
        for _ in range(8):
            v = (v >> 1) ^ 0x8408 if v & 1 else v >> 1
        t.append(v)
    return t


FCSTAB = _fcs_table()


def fcs16(data):
    """RFC 1662 appendix C: the table-driven FCS-16, from 0xFFFF, the complement sent low byte first"""
    fcs = 0xFFFF
    for c in data:
        fcs = (fcs >> 8) ^ FCSTAB[(fcs ^ c) & 0xFF]
    return fcs ^ 0xFFFF


def addr(call, last=False, c_bit=False):
    base, _, ssid = call.partition('-')
    b = bytes(ord(ch) << 1 for ch in base.ljust(6))
    return b + bytes([0x60 | (int(ssid or 0) << 1) | (0x80 if c_bit else 0) | (1 if last else 0)])


def ax25_frame(dst, src, path, info):
    """a UI frame with its FCS: the destination (its C bit set: a command), the source, the path, control, PID, info"""
    calls = [dst, src] + list(path)
    f = b''.join(addr(c, i == len(calls) - 1, i == 0) for i, c in enumerate(calls))
    f += bytes([0x03, 0xF0]) + (info.encode('latin1') if isinstance(info, str) else info)
    c = fcs16(f)
    return f + bytes([c & 0xFF, c >> 8])


def hdlc_bits(frame, lead=8, tail=3):
    """flags, the frame least significant bit first with a 0 after five 1s, flags"""
    flag = [(0x7E >> i) & 1 for i in range(8)]
    bits = flag * lead
    ones = 0
    for byte in frame:
        for i in range(8):
            b = (byte >> i) & 1
            bits.append(b)
            ones = ones + 1 if b else 0
            if ones == 5:
                bits.append(0)
                ones = 0
    return bits + flag * tail


def nrzi(bits, tone=1):
    """a 0 changes the tone, a 1 keeps it (1 mark 1200 Hz, 0 space 2200 Hz)"""
    out = []
    for b in bits:
        if not b:
            tone ^= 1
        out.append(tone)
    return out


def aprs_chip(frame, lead=8, tail=3, tone=1):
    """the bytes the chip hands over after its 16-bit sync (two flags as tones): the tones that follow, the first heard
    in the most significant bit, as many whole bytes as there are"""
    t = nrzi(hdlc_bits(frame, lead, tail), tone)
    return pack(t[16:])


def unnrzi_hdlc(tones):
    """tones back to the frames in them (a decoder of our own for what the firmware sends): NRZI, flags, unstuffing,
    FCS; returns the good frames (without the FCS)"""
    bits = [1 if a == b else 0 for a, b in zip(tones, tones[1:])]
    frames, cur, ones, inside = [], [], 0, False
    for b in bits:
        if b:
            ones += 1
            if ones > 6:
                inside, cur = False, []
            continue
        if ones == 6:                                  # a flag (its leading 0 was taken as data: dropped)
            if cur:
                cur.pop()
            if inside and len(cur) % 8 == 0 and len(cur) >= 8 * 18:
                f = bytes(sum(cur[i + j] << j for j in range(8)) for i in range(0, len(cur), 8))
                if fcs16(f[:-2]) == f[-2] | f[-1] << 8:
                    frames.append(f[:-2])
            inside, cur, ones = True, [], 0
            continue
        if inside:
            cur += [1] * ones
            if ones != 5:
                cur.append(0)
        ones = 0
    return frames


def ax25_read(f):
    """(destination, source, [path], info) of a UI frame"""
    calls, i = [], 0
    while True:
        a = f[i:i + 7]
        call = ''.join(chr(x >> 1) for x in a[:6]).strip()
        ssid = (a[6] >> 1) & 15
        calls.append(call + ('-%d' % ssid if ssid else '') + ('*' if a[6] & 0x80 and len(calls) >= 2 else ''))
        i += 7
        if a[6] & 1:
            break
    assert f[i] == 0x03 and f[i + 1] == 0xF0
    return calls[0], calls[1], calls[2:], f[i + 2:].decode('latin1')


def mic_e(lat, lon, speed, course, sym_code, sym_table, msg_bits=(1, 0, 1), text=''):
    """(destination, information) for a Mic-E position: lat / lon in degrees (north / east positive), msg_bits A B C
    (standard messages: 1 = P-Z), from APRS101 chapter 10's tables"""
    la, lo = abs(lat), abs(lon)
    deg = int(la)
    mh = round((la - deg) * 6000)
    digits = '%02d%04d' % (deg, mh)
    dst = ''
    for i, ch in enumerate(digits):
        d = int(ch)
        flag = (i < 3 and msg_bits[i]) or (i == 3 and lat >= 0) or (i == 4 and (lo >= 100 or lo < 10)) or (i == 5 and lon < 0)
        dst += chr(ord('P') + d) if flag else ch
    d = int(lo)
    m = round((lo - d) * 6000)
    mm, hh = divmod(m, 100)
    if d < 10:
        dd = d + 90
    elif d < 100:
        dd = d
    elif d < 110:
        dd = d + 80 - 100
    else:
        dd = d - 100
    sp, dc, se = speed // 10, (speed % 10) * 10 + course // 100, course % 100
    info = '`' + ''.join(chr(x + 28) for x in (dd, mm, hh, sp, dc, se)) + sym_code + sym_table + text
    return dst, info


# ------------------------------------------------------------------------------------------------ test flashes
def crc16_xmodem(b):
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def text_record(call='N0CALL', background=True, receipts=False, tid=0x57):
    """TEXT's settings record (src/wavex/txtradio.c, layout 1): 0-1 WT, 2 layout, 3 flags (1 receipts, 2 background,
    8 learned), 4 its ID, 6-7 the receive offset, 8-19 the call sign, 20-219 the quick replies (empty here), 254-255 the
    CRC-16/XMODEM of 0-253"""
    r = bytearray(b'\xff' * 256)
    r[0:3] = b'WT\x01'
    r[3] = (1 if receipts else 0) | (2 if background else 0)
    r[4], r[5] = tid, 0
    r[6:8] = (-550).to_bytes(2, 'little', signed=True)
    r[8:20] = call.encode().ljust(12, b'\0')
    r[20:220] = bytes(200)
    c = crc16_xmodem(bytes(r[:254]))
    r[254], r[255] = c & 0xFF, c >> 8
    return bytes(r)


def make_ext(src, dst, **kw):
    """the emulator's test flash (tests/mk_test_ext.py) with TEXT's settings: the made-up call N0CALL, listening in
    the background (so the runs see TEXT let the modem go to MDC ID and APRS, and take it back after)"""
    ext = bytearray(open(src, 'rb').read())
    ext[0x1FF000:0x1FF100] = text_record(**kw)
    open(dst, 'wb').write(ext)


# the APRS frames of the tests (made-up stations, the APRS101 examples' positions; never anyone's real place)
def aprs_vectors():
    me = mic_e(33 + 25.64 / 60, -(112 + 7.74 / 60), 20, 251, '[', '/', (1, 0, 1), ']Mobile=')
    me2 = mic_e(51.5, -(7 / 60.0), 0, 0, '>', '/', (0, 0, 0), '')
    return [
        ('plain', 'APRS', 'N0CALL-9', ['WIDE2-1'], '!4903.50N/07201.75W-Test 001234'),
        ('compressed', 'APRS', 'N0CALL-12', [], '=/5L!!<*e7>7P['),
        ('mic-e', me[0], 'N0CALL-5', ['WIDE1-1*'], me[1]),
        ('mic-e-emergency', me2[0], 'N0CALL-6', [], me2[1]),
        ('object', 'APRS', 'N0CALL-9', [], ';LEADER   *092345z4903.50N/07201.75W>088/036'),
        ('message', 'APRS', 'N0CALL-3', ['WIDE2-1'], ':N0CALL-7 :Hello there{42'),
        ('ack', 'APRS', 'N0CALL-3', [], ':N0CALL-7 :ack5'),
        ('third-party', 'APRS', 'N0CALL-10', ['WIDE2-1'], '}N0CALL-3>APRS,TCPIP,N0CALL-10*::N0CALL-7 :via the net{7'),
        ('status', 'APRS', 'N0CALL-9', [], '>092345zNet at 7'),
        ('weather', 'APRS', 'N0CALL-4', [], '_10090556c220s004g005t077r000p000P000h50b09900'),
    ]


def aprs_frame_of(v):
    name, dst, src, path, info = v
    calls = [dst, src] + [c.rstrip('*') for c in path]
    f = b''.join(addr(c, i == len(calls) - 1, i == 0) for i, c in enumerate(calls))
    if any(c.endswith('*') for c in path):                         # a digipeater that has repeated it: its H bit
        f = bytearray(f)
        for k, c in enumerate(path):
            if c.endswith('*'):
                f[(k + 2) * 7 + 6] |= 0x80
        f = bytes(f)
    f += bytes([0x03, 0xF0]) + info.encode('latin1')
    c = fcs16(f)
    return f + bytes([c & 0xFF, c >> 8])


def c_bytes(b):
    return ', '.join('0x%02X' % x for x in b)


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] == '--ext':
        make_ext(sys.argv[2], sys.argv[3])
        sys.exit(0)
    if not selftest():
        print('sig_wire: self-test FAILED')
        sys.exit(1)
    if '--aprs-c' in sys.argv:                                      # the C table of tests/host/sig_host.c
        for v in aprs_vectors():
            f = aprs_frame_of(v)
            print('\t{ "%s", "%s",\n\t  "%s" },' % (v[0], aprs_chip(f).hex(), f[:-2].hex()))
        sys.exit(0)
    if '--aprs-tx' in sys.argv:                                     # what our sender must send for one frame, tone by tone
        f = ax25_frame('APZWXM', 'N0CALL-7', ['WIDE1-1', 'WIDE2-1'], '=4903.50N/07201.75W[Hi')
        t = nrzi(hdlc_bits(f, 4, 2), 1)
        print('#define TX_FRAME "%s"' % f.hex())
        print('#define TX_NTONES %d' % len(t))
        print('#define TX_TONES "%s"' % ''.join(map(str, t)))
        sys.exit(0)
    if '--aprs-emu' in sys.argv:                                    # the emulator's fskraw lines
        for v in aprs_vectors():
            print('# %s: %s>%s%s:%s' % (v[0], v[2], v[1], ''.join(',' + c for c in v[3]), v[4]))
            print('fskraw ' + fifo_hex(aprs_chip(aprs_frame_of(v))))
        sys.exit(0)
    print('sig_wire: self-test ok')
    for name, args in (('PTT ID 1234 (01 80)', (0x01, 0x80, 0x1234)), ('emergency 0423 (00 80)', (0x00, 0x80, 0x0423)),
                       ('call 1701 > 1400 (35 89, 83 0D)', (0x35, 0x89, 0x1400, (0x83, 0x0D, 0x1701)))):
        sync, raw = mdc_chip(*args)
        print('%-34s sync %08X  raw { %s }' % (name, sync, c_bytes(raw)))
        print('%-34s emulator fskraw %s' % ('', fifo_hex(raw)))
