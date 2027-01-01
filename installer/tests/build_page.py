#!/usr/bin/env python3
"""The build with WaveX Mini packages built in (tools/build.py).

usage: python3 -I tests/build_page.py PACKAGE.wxmini [OTHER.wxmini ...]
Each package given must be a real one (the pinned update core). Checks: the text is embedded byte for byte with its
SHA-256 in the page's list, newest first whatever the order given, --private marks the page; and the build refuses
(writing nothing) what can't be embedded byte for byte or what the page itself would refuse: </script, <!--, CR,
a byte-order mark, a changed core, an unknown kind, the same version or file twice, too big. Made-up variants of the
given package live in a temporary folder and are deleted. Build options (WAVEX-OPTIONS/1): a made-up block and list on
the given package (tests/options_pkg.py) builds and is listed; every broken variant (a wrong CRC, the block twice, a
list without a block, a block without a list, unaligned, not as built, a newer format) stops the build.
WaveX / wavexradio.com.
"""
import base64
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, 'tools', 'build.py')
sys.path.insert(0, os.path.join(ROOT, 'tests'))
import options_pkg  # noqa: E402  (ours: made-up options blocks for the tests)
fails = []


def check(cond, what):
    print(('ok   ' if cond else 'FAIL ') + what)
    if not cond:
        fails.append(what)


def build(out, *args):
    r = subprocess.run([sys.executable, '-I', BUILD, '--out', out] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def scripts(html):
    """id -> text of every <script id=...> element, as the HTML parser would hand it back (no escapes inside)."""
    return {m.group(1): m.group(2) for m in re.finditer(r'<script id="([^"]+)" type="application/json">(.*?)</script>', html, re.S)}


if len(sys.argv) < 2:
    sys.exit(__doc__)
PKGS = sys.argv[1:]
tmp = tempfile.mkdtemp(prefix='wx-buildtest-')
try:
    # ---------------------------------------------------------------------------------------------- no package
    out0 = os.path.join(tmp, 'none.html')
    code, log = build(out0)
    html = open(out0, encoding='utf-8').read() if code == 0 else ''
    sc = scripts(html)
    check(code == 0 and json.loads(sc.get('wxpkg-list', 'null')) == [] and 'wxpkg-1' not in sc, 'no package: the page lists none')
    check('data-edition="public"' in html, 'no --private: the page is the public copy')
    # every link the page itself carries (outside the WaveX packages' own credit texts) is a known one: our site,
    # the projects we credit, MM9PDY's licence, and for the stock file only Open UV-5R Mini's project page
    allowed = {'https://wavexradio.com', 'https://github.com/MegaTheLEGEND/Open-UV5R-Mini',
               'https://github.com/MegaTheLEGEND/Open-UV5R-Mini#which-radio', 'https://github.com/pskillen/mm9pdy-firmware',
               'https://github.com/pskillen/codeplug-studio', 'https://github.com/jakegarrett13-afk/UV-5R_MINI_RADIO_MOD',
               'https://creativecommons.org/licenses/by-sa/4.0/'}

    def links(h):
        out = h[:h.index('<script id="wxpkg-list"')] + h[h.index('<script type="module">'):]
        return set(re.findall(r'https?://[^\s"\'<>)`\\]+', out))
    got = links(html)
    check(got and got <= allowed and 'https://github.com/MegaTheLEGEND/Open-UV5R-Mini#which-radio' in got,
          'every link in the page is a known one, the stock file\'s only Open UV-5R Mini\'s page' +
          ('' if got <= allowed else ': ' + ', '.join(sorted(got - allowed))))
    check(not re.search(r'mega\.(nz|io|co)|mediafire|drive\.google|dropbox', html, re.I), 'no file-host link anywhere in the page')

    # ---------------------------------------------------------------------------------------------- the packages given
    out1 = os.path.join(tmp, 'given.html')
    code, log = build(out1, *PKGS)
    check(code == 0, 'the given package(s) build: ' + log.strip().splitlines()[-1])
    html = open(out1, encoding='utf-8').read() if code == 0 else ''
    sc = scripts(html)
    listing = json.loads(sc.get('wxpkg-list', '[]'))
    check(len(listing) == len(PKGS), '%d package(s) in the page\'s list' % len(listing))
    by_sha = {hashlib.sha256(open(p, 'rb').read()).hexdigest(): p for p in PKGS}
    for e in listing:
        raw = open(by_sha.get(e['sha256'], os.devnull), 'rb').read()
        check(e['sha256'] in by_sha and sc.get(e['id'], '').encode('utf-8') == raw,
              '%s: %s %s is the file byte for byte (%d bytes)' % (e['id'], e['name'], e['version'], len(raw)))
        pk = json.loads(raw)
        check(e['name'] == pk['name'] and e['version'] == pk['version'] and e['kinds'] == pk['kinds'] and e['size'] == len(raw),
              '%s: name, version, kinds and size in the list' % e['id'])
    check(not re.search(r'@@[A-Za-z_:.0-9-]*@@', html.split('<script id="wxpkg-list"')[0]), 'no placeholder left')
    check(links(html) <= allowed, 'with the package(s) built in, still only the known links outside their own credits')
    out1p = os.path.join(tmp, 'given-private.html')
    code, log = build(out1p, '--private', *PKGS)
    check(code == 0 and 'data-edition="private"' in open(out1p, encoding='utf-8').read() and 'PRIVATE copy' in log,
          '--private: the page is marked as a private copy')

    # ---------------------------------------------------------------------------------------------- made-up variants
    base_path = PKGS[0]
    base = json.load(open(base_path))

    def variant(name, change=None, text=None):
        d = json.loads(json.dumps(base))
        if change:
            change(d)
        path = os.path.join(tmp, name)
        with open(path, 'wb') as f:
            f.write(text(json.dumps(d, indent=1)) if text else json.dumps(d, indent=1).encode())
        return path

    newer = variant('newer.wxmini', lambda d: d.update(version='99.0 (test)'))
    out2 = os.path.join(tmp, 'two.html')
    for order in ([base_path, newer], [newer, base_path]):
        code, log = build(out2, *order)
        sc = scripts(open(out2, encoding='utf-8').read()) if code == 0 else {}
        lst = json.loads(sc.get('wxpkg-list', '[]'))
        check(code == 0 and [e['version'] for e in lst] == ['99.0 (test)', base['version']] and lst[0]['id'] == 'wxpkg-1',
              'two packages, given %s: newest first (%s)' % ('oldest first' if order[0] == base_path else 'newest first',
                                                             ', '.join(e['version'] for e in lst)))

    def app_changed(d):
        app = bytearray(base64.b64decode(d['app']['base64']))
        app[0x100] ^= 1                                   # one byte of the update core
        d['app'].update(base64=base64.b64encode(bytes(app)).decode(), sha256=hashlib.sha256(bytes(app)).hexdigest())

    refused = [
        ('a "</script" in the credits', variant('script.wxmini', lambda d: d.update(credits=d['credits'] + ' </script> x')), '</script'),
        ('a "<script" in the name', variant('script2.wxmini', lambda d: d.update(name='<SCRIPT>')), '<script'),
        ('a "<!--" in the licence', variant('comment.wxmini', lambda d: d.update(licence='<!-- x')), '<!--'),
        ('CR LF line ends', variant('crlf.wxmini', text=lambda t: t.replace('\n', '\r\n').encode()), 'CR'),
        ('a byte-order mark', variant('bom.wxmini', text=lambda t: b'\xef\xbb\xbf' + t.encode()), 'byte-order mark'),
        ('not UTF-8', variant('latin.wxmini', text=lambda t: t.replace('"WaveX Mini"', '"WaveX Mini \xe9"', 1).encode('latin-1')), 'not UTF-8'),
        ('one changed byte in the update core', variant('core.wxmini', app_changed), "known update core"),
        ('an unknown kind', variant('kind.wxmini', lambda d: d.update(kinds=['nrfb-v9.99'])), "doesn't know"),
        ('a SHA-256 mismatch', variant('sha.wxmini', lambda d: d['app'].update(sha256='ab' * 32)), 'SHA-256 differs'),
        ('too big', variant('big.wxmini', lambda d: d.update(licence='x' * (4 * 1024 * 1024))), 'too big'),
    ]
    for what, path, why in refused:
        out = os.path.join(tmp, 'refused.html')
        code, log = build(out, path)
        check(code != 0 and why in log and not os.path.exists(out), 'refused, nothing written: %s (%s)' % (what, why))
    same = variant('same-version.wxmini', lambda d: d.update(credits=d['credits'] + ' (another build)'))
    code, log = build(os.path.join(tmp, 'dup.html'), base_path, same)
    check(code != 0 and 'build each version once' in log, 'refused: the same version twice')
    code, log = build(os.path.join(tmp, 'dup2.html'), base_path, base_path)
    check(code != 0 and 'the same file' in log, 'refused: the same file twice')

    # ---------------------------------------------------------------------------------------------- build options
    opt = os.path.join(tmp, 'options.wxmini')
    at = options_pkg.make(base_path, opt)
    out3 = os.path.join(tmp, 'options.html')
    code, log = build(out3, opt)
    check(code == 0 and ('options: block at 0x%x, %d apps, %d features, TX range default 0' % (at, len(options_pkg.APPS), len(options_pkg.FEATURES))) in log,
          'a package with an options block and list builds; the build says where the block is')
    raw = open(opt, 'rb').read()
    sc = scripts(open(out3, encoding='utf-8').read()) if code == 0 else {}
    check(sc.get('wxpkg-1', '').encode() == raw, 'and it is embedded byte for byte')
    check('options: none' in build(os.path.join(tmp, 'plain.html'), base_path)[1], 'a package without options: "options: none"')
    for bad, why in [('crc', 'CRC-32 is wrong'), ('twice', 'there 2 times'), ('none', 'carries no options block'),
                     ('nodecl', 'does not list its options'), ('misaligned', '4-byte aligned'),
                     ('notbuilt', 'not as the build leaves it'), ('format', 'newer kind'),
                     ('sendson', "transmits by itself but doesn't start Off")]:
        path = os.path.join(tmp, 'opt-%s.wxmini' % bad)
        options_pkg.make(base_path, path, bad=bad)
        out = os.path.join(tmp, 'opt-refused.html')
        code, log = build(out, path)
        check(code != 0 and "build options can't be used" in log and why in log and not os.path.exists(out),
              'refused, nothing written: options %s (%s)' % (bad, why))
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print('\n%s' % ('FAILED: %d' % len(fails) if fails else 'all passed'))
sys.exit(1 if fails else 0)
