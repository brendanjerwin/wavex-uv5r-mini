#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: the phone page in one file: python3 web/phone/build.py [--check]
page.html with page.css, and ble.js, proto.js, sim.js, app.js as one script (their import / export lines taken out) into
index.html. --check: fails if index.html isn't what the sources make."""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def read(n):
    return open(os.path.join(HERE, n), encoding='utf-8').read()


js = []
for n in ('ble.js', 'proto.js', 'sim.js', 'app.js'):
    t = re.sub(r'^import .*?;\n', '', read(n), flags=re.M)
    t = re.sub(r'^export (?=(class|function|const|async))', '', t, flags=re.M)
    assert 'export ' not in t and not re.search(r'^import ', t, re.M), n
    # each module's own small names stay its own
    names = re.findall(r'^export (?:class|function|const|async function) (\w+)', read(n), re.M)
    js.append(t if n == 'app.js' else '%sconst { %s } = (() => {\n%s\nreturn { %s };\n})();\n' % ('', ', '.join(names), t, ', '.join(names)))
out = read('page.html').replace('/*CSS*/', '\n' + read('page.css')).replace('/*JS*/', '\n'.join(js))
assert '</script' not in '\n'.join(js)
at = os.path.join(HERE, 'index.html')
if '--check' in sys.argv:
    ok = os.path.exists(at) and open(at, encoding='utf-8').read() == out
    print('index.html is up to date' if ok else 'index.html is old: python3 web/phone/build.py')
    sys.exit(0 if ok else 1)
open(at, 'w', encoding='utf-8').write(out)
print('index.html: %d KB' % (len(out.encode()) // 1024))
