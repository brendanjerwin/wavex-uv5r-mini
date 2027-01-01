#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: the firmware package the WaveX installer takes (CONTRACT.md):
build/WaveX-Mini-<version>.wxmini, JSON with the plain app (core + system from 0x01E00100), its size and SHA-256,
the kinds it is for, and the credits and licence. No Baofeng bytes: the installer builds the radio image from the
owner's own stock file."""
import base64
import hashlib
import json
import os
import re

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
app = open(os.path.join(HERE, 'build', 'app.bin'), 'rb').read()
ver = re.search(rb'WaveX Mini ([0-9][^\0]*)\0', app[0x5F18:0x5F40]).group(1).decode()      # as the radio says it
assert b'WAVEX-UPDATE-MODE/1' in app and len(app) <= 0x77D4C
assert app[0x5F00:0x5F04] == b'OUS1'
fup = open(os.path.join(HERE, 'build', 'fup.bin'), 'rb').read()      # the fast update's own sector (src/wavex/fup)
assert len(fup) == 4096 and fup[:4] == b'OUS1'
licence = open(os.path.join(HERE, 'LICENSE-open-uv5r.md')).read()
ofl = open(os.path.join(HERE, 'LICENSE-fonts-OFL.txt')).read()
jieli = open(os.path.join(HERE, 'LICENSE-jieli.txt')).read()
credits = ('WaveX Mini ' + ver + ' by WaveX (wavexradio.com). Built on Open UV-5R Mini by MegaTheLEGEND and the Open '
           'UV-5R Mini contributors, https://github.com/MegaTheLEGEND/Open-UV5R-Mini: its core (start-up and the cable '
           'update mode), drivers, stores and start-up code are used unchanged or adapted under its licence (MIT with '
           'the Commons Clause and a credit condition: free to use and share, never for sale). The radio logic, screens '
           'and apps are WaveX\'s own, Text (TEXT messages) included, written from WaveX\'s own description of the '
           'format. The FM radio uses Open UV-5R Mini\'s FM receiver glue and JieLi Technology\'s FM '
           'receiver and DAC libraries, Bluetooth its Bluetooth layer and JieLi\'s controller library (cpu.a, media.a, btctrler.a from https://github.com/Jieli-Tech/fw-AC63_BT_SDK, unchanged), '
           'under the Apache License 2.0. The voice: words spoken by Kokoro-82M (hexgrad, voice af_heart, Apache License 2.0). Font: Inter, (c) 2016 The Inter Project Authors, https://github.com/rsms/inter, '
           'under the SIL Open Font License 1.1.')
pkg = {
    'format': 'wavex-uv5rmini-app', 'formatVersion': 1,
    'name': 'WaveX Mini', 'version': ver.replace(' test', ' (test)'),
    'kinds': ['nrfb-v0.05'],
    'app': {'size': len(app), 'sha256': hashlib.sha256(app).hexdigest(), 'base64': base64.b64encode(app).decode()},
    'fast': {'size': len(fup), 'sha256': hashlib.sha256(fup).hexdigest(), 'base64': base64.b64encode(fup).decode()},
    'use88Safe': True,
    'credits': credits,
    'licence': ('Open UV-5R Mini licence (it covers the Open UV-5R Mini parts of this image):\n\n' + licence
                + '\n\n---\n\nThe font in the screens, Inter (The Inter Project Authors), is under the SIL Open Font '
                'License 1.1:\n\n' + ofl
                + '\n\n---\n\n' + jieli),
}
name = 'WaveX-Mini-%s.wxmini' % ver.replace(' ', '-')
out = os.path.join(HERE, 'build', name)
with open(out, 'w') as f:
    json.dump(pkg, f, indent=1)
print(name, os.path.getsize(out), 'bytes; app', len(app), 'bytes, sha256', pkg['app']['sha256'])
