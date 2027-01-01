#!/usr/bin/env python3
"""The talking radio's words, as the radio decodes them, given to a speech recogniser (not run by run_host.sh: it needs
sherpa-onnx and its whisper-tiny.en model, both free downloads).

    python3 tests/voice_check.py RAWDIR MODELDIR [REFDIR]     RAWDIR: what build/voice_host RAWDIR wrote

Each word is said as the radio does (words joined with their pauses) inside short phrases, through a small speaker's
band (350-3500 Hz) with a little noise; what the recogniser writes is printed beside what was said."""
import os
import sys

import numpy as np
import sherpa_onnx
from scipy import signal

raw, md = sys.argv[1], sys.argv[2]
ref = sys.argv[3] if len(sys.argv) > 3 else None
w = {f[:-4]: np.fromfile(os.path.join(raw, f), '<i2').astype(float) for f in os.listdir(raw) if f.endswith('.raw')}
if ref:
    r = []
    for k, y in w.items():
        x = np.load(os.path.join(ref, 'ref-%s.npy' % k))
        y = y[128:128 + len(x)] if len(y) >= 128 + len(x) else np.pad(y[128:], (0, len(x) - len(y[128:])))
        r.append((10 * np.log10((x ** 2).sum() / ((x - y) ** 2).sum()), k))
    r.sort()
    print('SNR median %.1f dB, worst' % np.median([a for a, _ in r]), ', '.join('%s %.1f' % (k, a) for a, k in r[:6]))
g = lambda n: os.path.join(md, 'tiny.en-%s' % n)
rec = sherpa_onnx.OfflineRecognizer.from_whisper(encoder=g('encoder.onnx'), decoder=g('decoder.onnx'), tokens=g('tokens.txt'))
sp = signal.butter(2, [350, 3500], 'bp', fs=8000, output='sos')
rng = np.random.default_rng(1)


def hear(ph):
    x = np.concatenate([np.concatenate([w[t][64:], np.zeros(480)]) for t in ph.split()])
    x = signal.sosfilt(sp, x) + rng.normal(0, 150, len(x))
    x = np.concatenate([np.zeros(2400), x, np.zeros(4000)])
    x = signal.resample_poly(x, 2, 1) / 32768
    s = rec.create_stream()
    s.accept_waveform(16000, x.astype(np.float32))
    rec.decode_stream(s)
    return s.result.text.strip()


P = ['channel 1 2', 'channel 3 4 5', '1 4 6 point 5 2', '4 4 6 point 0 0 6 2 5', 'channel 7 8 9', 'battery 8 0 percent',
     '7 point 4 volts', 'weather warning', 'new text message', 'scan on', 'scan off', 'locked', 'unlocked', 'squelch 3',
     'monitor on', 'menu', 'high power', 'low power', 'minus offset', 'plus offset', 'tone', 'receive only', 'transmit',
     '3 hours 2 5 minutes left', 'simple mode on', 'hello wavex radio', 'zone 2', 'frequency', 'settings', 'display',
     'sound', 'keys', 'dual watch', 'about', 'scope', 'finder', 'recent', 'lists', 'fox', 'direction', 'games', 'tools',
     'match', 'doctor', 'pictures', 'phone', 'warnings', 'position', 'satellites', 'flashlight', 'clock', 'counter',
     'radio', 'f m radio', 'a p r s', 's o s', 'light', 'volume', 'repeater', 'simplex', 'emergency', 'home',
     'weather radio', 'call sign', 'hours', 'message', 'severe storm', 'tornado warning', 'flood', 'fire', 'winter wind', 'side a', 'alert', 'w 7 a b c', 'k d 6 e f g',
     'h i j', 'l m n o', 'p q r s t', 'u v w x y z']
for p in P:
    print('%-28s %s' % (p, hear(p)))
# one number: how many of the words said were written, counting numbers as digits
import difflib
import re
NUM = dict(zip('zero one two three four five six seven eight nine'.split(), '0123456789'))
LET = {'hi': 'high', 'noah': 'noaa', 'towing': 'tone', 'list': 'lists', 'cue': 'q', 'satellite': 'satellites', 'squelge': 'squelch', 'squelched': 'squelch', 'vox': 'fox'}
ok = tot = 0
miss = []
for p in P:
    h = re.sub(r'(\d)\.(\d)', r'\1 point \2', hear(p).lower().replace('-', ' '))
    h = re.sub(r"[^a-z0-9' ]", ' ', h)
    t = []
    for q in h.split():
        q = LET.get(q, NUM.get(q, q))
        t += list(q) if q.isdigit() else [q]
    a = [LET.get(q, q) for q in p.replace('wavex', 'wave x').split()]
    n = sum(b.size for b in difflib.SequenceMatcher(None, a, t, autojunk=False).get_matching_blocks())
    if n < len(a):
        miss.append(p)
    ok += n
    tot += len(a)
print('SCORE %d of %d words written as said; not whole: %s' % (ok, tot, ' | '.join(miss)))
