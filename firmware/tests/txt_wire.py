"""WaveX Mini / wavexradio.com: TEXT packets for the tests, written from WaveX's protocol description
(research/TEXT-PROTOCOL.md section 3), apart from the firmware's own code (src/wavex/txt.c), so each checks the other."""

SEQ = []
_r = 0xA5
for _ in range(32):                      # 3.3: the register starts at 0xA5; shift left, XOR 0x1D on a carry
    SEQ.append(_r)
    _r = ((_r << 1) ^ (0x11D if _r & 0x80 else 0)) & 0xFF


def whiten(p):
    return bytes(b ^ s for b, s in zip(p, SEQ))


def checksum(p):
    return (0x5A + sum(p[:29])) & 0xFF


def _seal(p):
    p[29] = checksum(p)
    p[30] = p[31] = 0x55
    return whiten(p)


def message(sender, num, text):
    """the packets of a text (1 or 2), whitened, in the order they go out"""
    t = text.encode('ascii')[:50]
    parts = 1 if len(t) <= 25 else 2
    out = []
    for k in range(parts):
        p = bytearray(32)
        p[0], p[1], p[2], p[3] = 0xB5, sender & 0xFF, num & 0xFF, k << 4 | parts
        chunk = t[k * 25:(k + 1) * 25]
        p[4:4 + len(chunk)] = chunk
        out.append(_seal(p))
    return out


def reply(replier, to_id, to_num):
    p = bytearray(32)
    p[0], p[1], p[4], p[5] = 0xB5, replier & 0xFF, to_id & 0xFF, to_num & 0xFF
    return _seal(p)


FILL = {0: b'\x99\x66', 1: b'\xaa\xaa', 2: b'\x66\x99'}


def mark(wire, hop):
    """(0.2.0, docs/AIR-020.md) a text's last packet, or a receipt, with the relay mark"""
    p = bytearray(whiten(wire))
    if p[3] == 0 or p[25] == 0:
        p[26:29] = b'WR' + bytes([hop])
        return _seal(p)
    p[30:32] = FILL[hop]
    return whiten(p)


def tag(sender, name, call):
    """(0.2.0) a name tag"""
    p = bytearray(32)
    p[0], p[1], p[3], p[24] = 0xB5, sender, 0x0F, 1
    p[4:14] = name.encode()[:10].ljust(10, b'\0')
    p[14:24] = call.encode()[:10].ljust(10, b'\0')
    return _seal(p)


def _hop(p):
    if p[3] == 0 or p[25] == 0:
        return p[28] if p[26:28] == b'WR' else None
    return next((h for h, f in FILL.items() if p[30:32] == f), None)


def way(wire, k):
    """a packet as a chip receiver would hand it over when the sender used way k (the WaveX DM-32's software modem
    before it has heard a WaveX radio): 1 every bit inverted, 2 the byte pairs swapped, 3 both"""
    return bytes(wire[i ^ 1 if k & 2 else i] ^ (0xFF if k & 1 else 0) for i in range(32))


def parse(wire):
    """a packet as heard (whitened): None if bad, else a dict"""
    p = whiten(wire)
    if len(p) != 32 or p[0] != 0xB5 or checksum(p) != p[29]:
        return None
    if p[3] == 0:
        r = {'kind': 'reply', 'id': p[1], 'to_id': p[4], 'to_num': p[5], 'filler': p[30:32], 'hop': _hop(p)}
        if p[6:8] == b'WX':
            r.update(dbm=p[9] - 200 if p[9] else None, seen=p[10], hops=p[21],
                     call=bytes(p[11:21]).split(b'\0')[0].decode('ascii', 'replace'))
        return r
    if p[3] == 0x0F and p[24] == 1:
        return {'kind': 'tag', 'id': p[1], 'filler': p[30:32],
                'name': bytes(p[4:14]).split(b'\0')[0].decode('ascii', 'replace'),
                'call': bytes(p[14:24]).split(b'\0')[0].decode('ascii', 'replace')}
    parts, part = p[3] & 15, p[3] >> 4
    if parts not in (1, 2) or part >= parts:
        return None
    text = bytes(p[4:29]).split(b'\0')[0].decode('ascii', 'replace')
    return {'kind': 'msg', 'id': p[1], 'num': p[2], 'part': part, 'parts': parts, 'text': text, 'filler': p[30:32],
            'hop': _hop(p)}


MORSE = {'A': '.-', 'B': '-...', 'C': '-.-.', 'D': '-..', 'E': '.', 'F': '..-.', 'G': '--.', 'H': '....', 'I': '..',
         'J': '.---', 'K': '-.-', 'L': '.-..', 'M': '--', 'N': '-.', 'O': '---', 'P': '.--.', 'Q': '--.-', 'R': '.-.',
         'S': '...', 'T': '-', 'U': '..-', 'V': '...-', 'W': '.--', 'X': '-..-', 'Y': '-.--', 'Z': '--..',
         '0': '-----', '1': '.----', '2': '..---', '3': '...--', '4': '....-', '5': '.....', '6': '-....',
         '7': '--...', '8': '---..', '9': '----.', '/': '-..-.'}


def morse_plan(text, wpm=20):
    """[(on, ms)] for the international code: a dot 1200 / wpm ms, a dash 3 dots; 1 dot between a letter's parts,
    3 between letters, 7 between words"""
    dot = 1200 // wpm
    out, gap = [], 0
    for ch in text.upper():
        if ch == ' ':
            gap = 7 * dot if out else 0
            continue
        for k, e in enumerate(MORSE[ch]):
            if out:
                out.append((False, gap if k == 0 and gap else dot))
            out.append((True, 3 * dot if e == '-' else dot))
        gap = 3 * dot
    return out


def crc16_xmodem(b):
    c = 0
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021) if c & 0x8000 else c << 1
            c &= 0xFFFF
    return c


def text_settings(ext):
    """Text's settings in an external flash image: the newest valid record of the log at 0x1FF000
    (src/wavex/txtradio.c), as a dict, or None; also how many records the log holds"""
    best, n = None, 0
    for k in range(16):
        r = ext[0x1FF000 + 256 * k:0x1FF000 + 256 * (k + 1)]
        if r == b'\xff' * 256:
            break
        n += 1
        if r[0:2] == b'WT' and r[2] == 1 and crc16_xmodem(r[:254]) == r[254] | r[255] << 8:
            best = {'receipts': bool(r[3] & 1), 'background': bool(r[3] & 2), 'high': bool(r[3] & 4),
                    'learned_ok': bool(r[3] & 8), 'gmrs_on': bool(r[3] & 32), 'asked': bool(r[3] & 64), 'id': r[4], 'learned': int.from_bytes(r[6:8], 'little', signed=True),
                    'call': r[8:19].split(b'\0')[0].decode('ascii', 'replace'),
                    'quick': [r[20 + 25 * q:45 + 25 * q].split(b'\0')[0].decode('ascii', 'replace') for q in range(8)]}
    return best, n


def selftest():
    """the description's vectors 8.1 and 8.3"""
    w = message(0x2B, 0x07, 'HELLO')[0]
    assert w.hex() == '107ca940ca5c7e28878d070e1c3870e0dda753a651a259b279f2f9efc32d7e03', w.hex()
    r = reply(0x4D, 0x2B, 0x07)
    assert r.hex() == '101aae41a91e3264c88d070e1c3870e0dda753a651a259b279f2f9efc3157e03', r.hex()
    assert parse(w)['text'] == 'HELLO' and parse(r)['to_num'] == 7
    assert way(way(w, 3), 3) == w and parse(way(w, 1)) is None
    assert [d for _, d in morse_plan('DE N0CALL')][:7] == [180, 60, 60, 60, 60, 180, 60]
    assert parse(mark(message(1, 2, 'HI')[0], 1))['hop'] == 1 and parse(message(1, 2, 'HI')[0])['hop'] is None
    assert parse(mark(message(1, 2, 'X' * 25)[0], 2))['hop'] == 2 and parse(tag(1, 'ALEX', 'N0CALL'))['call'] == 'N0CALL'
    return True


if __name__ == '__main__':
    print('txt_wire selftest:', selftest())
