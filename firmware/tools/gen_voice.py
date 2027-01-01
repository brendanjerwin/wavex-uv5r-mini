#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: makes src/wavex/voicedata.c, the talking radio's words (talk.c, voice.c).

    python3 tools/gen_voice.py --work DIR [--voice af_heart] [--quality Q]     (needs kokoro-onnx, soundfile, scipy)

The words are spoken by Kokoro-82M (hexgrad, Apache License 2.0), an open text-to-speech model, through kokoro-onnx
(MIT; its release "model-files-v1.0": DIR holds kokoro-v1.0.int8.onnx and voices-v1.0.bin), here on the PC. Nothing of
the engine or its voice file goes into the firmware: only the sound made for our own list of words, which the licence
lets anyone use and pass on. No word comes from a radio maker's voice prompts.

How they are kept: 8 kHz, a small transform coder of our own (voice.c has the decoder): a 256-point MDCT every 16 ms
(128 lines, sine window), one step size a frame that follows the loudness, whole numbers coded by a binary range coder
whose probabilities come from fixed tables, worked out here over all the words. Each word is decoded on its own.
"""
import argparse
import math
import os

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# word: how it is written in the phrases (talk.c), then how it is said when that differs
WORDS = [(d, s) for d, s in zip('0123456789', 'zero one two three four five six seven eight nine'.split())]
WORDS += [(c, c.upper()) for c in 'abcdefghijklmnopqrstuvwxyz']
SAY = {'a': 'eigh', 'w': 'double you', 'z': 'zee', 'c': 'see', 'q': 'cue', 'y': 'why', 'u': 'you', 'i': 'eye', 'p': 'pea',
       'b': 'bee', 'd': 'dee', 'g': 'gee', 't': 'tea', 'r': 'are', 'o': 'oh', 'k': 'kay', 'j': 'jay', 'e': 'ee', 'v': 'vee',
       'x': 'ex', 's': 'ess', 'n': 'en', 'm': 'em', 'l': 'ell', 'f': 'eff', 'h': 'aitch',
       'wavex': 'wave ex', 'noaa': 'Noah', 'cant': "can't"}
WORDS = [(w, SAY.get(w, s)) for w, s in WORDS]
WORDS += [(w, SAY.get(w, w)) for w in '''
point channel zone frequency battery percent volts low high power scan on off locked unlocked squelch monitor menu plus
minus offset tone transmit receive only new text message weather warning hours minutes left simple mode hello wavex
call sign
settings display sound keys dual watch about scope finder recent lists fox direction games tools match doctor
pictures phone warnings position satellites flashlight clock counter radio light volume side
repeater simplex emergency home alert
tornado flood severe storm fire wind winter
key check lock talk cant name step signal
'''.split()]

FS, N = 8000, 128
SLOW = 'tone phone lists tools clock match fox light'.split()   # said slower: short words are hard to catch
STEP0 = 3.0                                  # step of gain index 1; every index is 3 dB
GMAX = 15


def synth(work, voice, speed):
    import soundfile as sf
    d = os.path.join(work, 'wav-%s-%.2f' % (voice, speed))
    os.makedirs(d, exist_ok=True)
    k = None
    out = []
    for w, s in WORDS:
        p = os.path.join(d, w + ('-slow.wav' if w in SLOW else '.wav'))
        if not os.path.exists(p):
            if k is None:
                from kokoro_onnx import Kokoro
                k = Kokoro(os.path.join(work, 'kokoro-v1.0.int8.onnx'), os.path.join(work, 'voices-v1.0.bin'))
            a, sr = k.create(s + '.', voice=voice, speed=speed * (0.85 if w in SLOW else 1), lang='en-us')
            sf.write(p, a, sr)
        a, sr = sf.read(p)
        out.append((w, a, sr))
    return out


TRIM, TAIL = 0.04, 70                      # where a word ends: this part of its loudest, and so many samples after


def prepare(a, sr):
    """to 8 kHz, without the lows a small speaker can't give, the quiet ends off, all words as loud"""
    from scipy import signal
    x = signal.resample_poly(a, FS, sr)
    x = signal.sosfiltfilt(signal.butter(2, 220, 'hp', fs=FS, output='sos'), x)
    # presence: the consonants a little up (a shelf from about 1.8 kHz)
    y = signal.lfilter([1, -0.55], [1], x)
    x = 0.55 * x + 0.75 * y
    n = 80
    e = np.sqrt(np.convolve(x * x, np.ones(n) / n, 'same'))
    on = np.nonzero(e > e.max() * TRIM)[0]
    lo, hi = max(0, on[0] - 60), min(len(x), on[-1] + TAIL)
    x = x[lo:hi].copy()
    # a slow compressor: the quiet ends of a word up a little
    e = np.sqrt(np.convolve(x * x, np.ones(240) / 240, 'same')) + 1e-6
    x = x * (e / e.max()) ** -0.25
    f = min(40, len(x) // 4)
    x[:f] *= np.linspace(0, 1, f)
    x[-80:] *= np.linspace(1, 0, 80)
    act = np.sort(np.abs(x))[len(x) // 2:]
    x = x / np.sqrt((act ** 2).mean()) * 6300
    return np.tanh(x / 26000) * 26000


# ------------------------------------------------------------------------------------------------- the coder
def mdct(x):
    x = np.concatenate([np.zeros(N), x, np.zeros(2 * N - len(x) % N)])
    n = np.arange(2 * N)
    w = np.sin(np.pi / (2 * N) * (n + .5))
    c = np.cos(np.pi / N * np.outer(np.arange(N) + .5, n + .5 + N / 2))
    fr = [2 / N * c @ (w * x[i:i + 2 * N]) for i in range(0, len(x) - 2 * N + 1, N)]
    return np.array(fr)


def weight():
    """the noise allowed along the spectrum, 1/16: more at the ends, where the speaker is weak"""
    k = np.arange(N) * FS / 2 / N
    w = np.interp(k, [0, 250, 500, 2600, 3500, 4000], [2.2, 1.35, 1, 1, 1.7, 2.4])
    return np.round(w * 16).astype(int)


def quantise(X, q, W):
    """gain index and whole numbers for every frame"""
    out = []
    for f in X:
        r = math.sqrt((f ** 2).sum() + 1e-9)
        s = q * (r / 6000 + 1e-6) ** 0.62 * 430
        g = int(round(2 * math.log2(max(s, 1e-3) / STEP0))) + 1
        if r < 90:
            out.append((0, np.zeros(N, int)))
            continue
        g = max(1, min(GMAX, g))
        st = STEP0 * 2 ** ((g - 1) / 2) * W / 16
        v = np.sign(f) * np.floor(np.abs(f) / st + 0.37)
        v[122:] = 0
        v = np.clip(v, -200, 200).astype(int)
        out.append((g, v) if v.any() else (0, v))
    while len(out) > 1 and out[-1][0] == 0:
        out.pop()
    return out


ZQ = [0, 1, 2, 3, 3, 4, 4, 5, 5, 5, 6, 6, 6, 6, 6]


def ctx(v, p, k):
    m = 2 * (abs(v[k - 1]) if k else 0) + (abs(v[k - 2]) if k > 1 else 0)
    m += 2 * abs(p[k]) + (abs(p[k - 1]) if k else 0) + (abs(p[k + 1]) if k + 1 < N else 0)
    return ZQ[m] if m < 15 else 7


def zone(k):
    return 0 if k < 12 else 1 if k < 40 else 2 if k < 80 else 3


NCTX = 32 + 8 + 8 + 16 + 4                  # zero? by zone and neighbours; one? ; more? ; gain up/down ; gain same


def walk(frames, emit):
    """every decision in order: emit(context or None for an even one, bit)"""
    p = [0] * N
    pg = 0
    for g, v in frames:
        v = [int(t) for t in v]
        # the gain: the same as before? else up or down, then how many more steps
        same = 64 + (0 if pg == 0 else 1)
        emit(same, int(g != pg))
        if g != pg:
            up = int(g > pg)
            if 0 < pg:
                emit(48 + 0, up)
            d = abs(g - pg) - 1
            lim = (GMAX - pg if up else pg) - 1
            i = 0
            while i < lim:
                c = 49 + min(i, 6) + (7 if up else 0)
                emit(c, int(d > i))
                if d <= i:
                    break
                i += 1
        pg = g
        if g:
            for k in range(122):
                c = ctx(v, p, k)
                a = abs(v[k])
                emit(zone(k) * 8 + c, int(a > 0))
                if a:
                    emit(32 + c, int(a > 1))
                    if a > 1:
                        i = 2
                        while True:
                            emit(40 + min(c, 7), int(a > i))
                            if a <= i:
                                break
                            i += 1
                    emit(None, int(v[k] < 0))
            p = v
        else:
            p = [0] * N


class Enc:                                   # a carry-propagating binary range coder (LZMA's), 8-bit probabilities of a 0
    def __init__(self):
        self.low, self.rng, self.cache, self.n, self.out = 0, 0xFFFFFFFF, 0, 1, bytearray()

    def shift(self):
        if self.low < 0xFF000000 or self.low > 0xFFFFFFFF:
            c = self.low >> 32
            for i in range(self.n):
                self.out.append(((self.cache if i == 0 else 0xFF) + c) & 0xFF)
            self.n = 0
            self.cache = self.low >> 24 & 0xFF
        self.n += 1
        self.low = (self.low & 0x00FFFFFF) << 8

    def bit(self, p0, b):
        bound = (self.rng >> 8) * p0
        if b:
            self.low += bound
            self.rng -= bound
        else:
            self.rng = bound
        while self.rng < 1 << 24:
            self.rng = self.rng << 8 & 0xFFFFFFFF
            self.shift()

    def done(self):
        for _ in range(5):
            self.shift()
        o = self.out[1:]                     # its first byte is always 0
        while o and o[-1] == 0:              # the decoder reads zeros past a word's end
            o.pop()
        return bytes(o)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--work', required=True)
    ap.add_argument('--voice', default='af_heart')
    ap.add_argument('--speed', type=float, default=1.12)
    ap.add_argument('--quality', type=float, default=1.2, help='the step sizes: smaller is better and bigger')
    ap.add_argument('--out', default=os.path.join(HERE, 'src/wavex/voicedata.c'))
    ap.add_argument('--trim', type=float, default=TRIM)
    ap.add_argument('--tail', type=int, default=TAIL)
    a = ap.parse_args()
    globals().update(TRIM=a.trim, TAIL=a.tail)
    W = weight()
    coded, secs = [], 0
    for w, x, sr in synth(a.work, a.voice, a.speed):
        y = prepare(x, sr)
        secs += len(y) / FS
        np.save(os.path.join(a.work, 'ref-%s.npy' % w), y)
        coded.append((w, quantise(mdct(y), a.quality, W)))
    n = np.ones((NCTX, 2))
    for _, f in coded:
        walk(f, lambda c, b: n.__setitem__((c, b), n[c, b] + 1) if c is not None else None)
    P = np.clip(np.round(256 * n[:, 0] / n.sum(1)), 2, 254).astype(int)
    data, idx = bytearray(), []
    for w, f in sorted(coded):
        e = Enc()
        walk(f, lambda c, b: e.bit(128 if c is None else int(P[c]), b))
        s = e.done()
        idx.append((w, len(data), len(f), max(map(lambda t: int(abs(t[1]).max()), f))))
        data += s
    with open(a.out, 'w') as o:
        o.write('/* WaveX Mini / wavexradio.com: the talking radio\'s words. Made by tools/gen_voice.py: don\'t edit.\n'
                ' * Spoken by Kokoro-82M (hexgrad, Apache License 2.0), voice %s, for this list of words; %d words, %.1f s,\n'
                ' * %d bytes. system.ld puts this file\'s constants in flash2. */\n#include "wavex/voice.h"\n\n' % (a.voice, len(idx), secs, len(data)))
        o.write('const uint16_t VOICE_N = %d;\n' % len(idx))
        o.write('const char VOICE_NAME[] =              /* in this order (sorted), each ended by a 0 */\n')
        line = ''
        for w, *_ in idx:
            line += w + '\\000'
            if len(line) > 100:
                o.write('\t"%s"\n' % line)
                line = ''
        o.write('\t"%s";\n' % line)
        o.write('const uint32_t VOICE_AT[] = {          /* where its bytes start | its frames of 16 ms << 20 */\n\t')
        o.write(', '.join('0x%X' % (at | fr << 20) for _, at, fr, _ in idx) + ', 0x%X\n};\n' % len(data))
        o.write('const uint8_t VOICE_P[%d] = {\n\t%s\n};\n' % (NCTX, ', '.join(map(str, P))))
        o.write('const uint8_t VOICE_W[128] = {\n\t%s\n};\n' % ', '.join(map(str, W)))
        q = [round(16384 * math.cos(2 * math.pi * i / 1024)) for i in range(257)]
        o.write('const int16_t VOICE_COS[257] = {        /* (1.0.6) a quarter turn: voice.c cosq */\n')
        for i in range(0, 257, 16):
            o.write('\t' + ', '.join(map(str, q[i:i + 16])) + ',\n')
        o.write('};\nconst uint8_t VOICE_DATA[] = {\n')
        for i in range(0, len(data), 24):
            o.write('\t' + ','.join('%d' % b for b in data[i:i + 24]) + ',\n')
        o.write('};\n')
    print('%d words, %.1f s, %d bytes of sound, %.2f kbit/s' % (len(idx), secs, len(data), len(data) * 8 / secs / 1000))


if __name__ == '__main__':
    main()
