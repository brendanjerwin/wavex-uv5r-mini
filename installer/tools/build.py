#!/usr/bin/env python3
"""Build the one-file WaveX UV-5R Mini installer page (works offline from a download, or served from a site).

usage: python3 -I tools/build.py [--out OUT.html] [--private] [PACKAGE.wxmini ...]

  public installer: python3 -I tools/build.py <build>.wxmini   -> dist/wavex-uv5rmini-installer.html
  a private copy:   python3 -I tools/build.py --private <private build>.wxmini
                                                -> dist-private/wavex-uv5rmini-installer-private.html

The ES modules in lib/ are wrapped one by one into a single inline module script (each keeps its own scope), and
MM9PDY's to-stock patches and licence notice are embedded byte for byte (the page checks the patches' SHA-256 at run
time). Each WaveX Mini package given is first checked by the page's own code (tools/check_packages.mjs: openPackage
for every kind it lists) and then embedded byte for byte, with its SHA-256 in the page's list; the page offers them
newest first in step 3 and checks them again, like a file from the computer, before using one. Only WaveX's own
packages go in: Baofeng's stock firmware is never embedded (each person's own copy stays in their browser).
--private marks the page as a private copy (a badge, the footer and the log say so).
WaveX / wavexradio.com.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
LIB = os.path.join(ROOT, 'lib')
VENDOR = os.path.join(ROOT, 'vendor', 'mm9pdy')
PATCHES = {
    'nrfb-v0.05': 'uv5rmini-fw-to-stock-nrfb-v0.05-hw1.7-1.1.2.patch.json',
    'nrfb-v0.04': 'uv5rmini-fw-to-stock-nrfb-v0.04-hw1.7-1.1.2.patch.json',
    'nrf-v0.27': 'uv5rmini-fw-to-stock-nrf-v0.27-hw1.7-1.1.2.patch.json',
}
PKG_MAX = 4 * 1024 * 1024            # lib/wxpkg.js MAX_TEXT
IMPORT = re.compile(r"^import\s*\{([^}]*)\}\s*from\s*'\./([\w-]+)\.js';\s*$", re.M)
EXPORT = re.compile(r"^export\s+(async\s+function|function|class|const|let)\s+([A-Za-z_$][\w$]*)", re.M)


def load(name):
    src = open(os.path.join(LIB, name + '.js'), encoding='utf-8').read()
    deps = [m.group(2) for m in IMPORT.finditer(src)]
    exports = [m.group(2) for m in EXPORT.finditer(src)]
    if re.search(r'^export\s', EXPORT.sub('', src), re.M):
        raise SystemExit('%s: an export form the bundler does not handle' % name)
    # "export const A = 1, B = 2" would export only A from the bundle: one name per export line
    many = re.search(r'^export\s+(?:const|let)\s+[\w$]+\s*=\s*[^;\n(\[{]*?,\s*[A-Za-z_$][\w$]*\s*=', src, re.M)
    if many:
        raise SystemExit('%s: one name per export line, please (%s)' % (name, many.group(0)))

    def imp(m):
        names = []
        for part in m.group(1).split(','):
            part = part.strip()
            if not part:
                continue
            a = re.match(r'^(\w+)\s+as\s+(\w+)$', part)
            names.append('%s: %s' % (a.group(1), a.group(2)) if a else part)
        return "const { %s } = __M['%s'];" % (', '.join(names), m.group(2))

    body = IMPORT.sub(imp, src)
    body = EXPORT.sub(lambda m: m.group(1) + ' ' + m.group(2), body)
    return deps, exports, body


def bundle(entry='app'):
    order, seen, mods = [], set(), {}

    def visit(n, stack=()):
        if n in seen:
            return
        if n in stack:
            raise SystemExit('import cycle: ' + ' -> '.join(stack + (n,)))
        deps, exports, body = load(n)
        mods[n] = (exports, body)
        for d in deps:
            visit(d, stack + (n,))
        seen.add(n)
        order.append(n)
    visit(entry)
    out = ['// WaveX UV-5R Mini installer. WaveX / wavexradio.com. Modules: ' + ', '.join(order), 'const __M = {};']
    for n in order:
        exports, body = mods[n]
        out.append("__M['%s'] = (() => {\n%s\nreturn { %s };\n})();" % (n, body.rstrip(), ', '.join(exports)))
    return '\n'.join(out), order


def embeddable(raw, what):
    """Text that goes into a <script> element byte for byte: the HTML parser must hand it back unchanged."""
    if raw.startswith(b'\xef\xbb\xbf') or b'\r' in raw or b'\0' in raw:
        raise SystemExit(what + ': has a byte-order mark, CR or NUL; it cannot be embedded byte for byte')
    try:
        text = raw.decode('utf-8')
    except UnicodeDecodeError:
        raise SystemExit(what + ': not UTF-8')
    low = text.lower()
    for bad in ('</script', '<script', '<!--'):
        if bad in low:
            raise SystemExit('%s: contains %s; it cannot be embedded byte for byte' % (what, bad))
    return text


def packages(paths):
    """Check the packages with the page's own code, then return (list for the page, [(id, text)]), newest first."""
    if not paths:
        return [], []
    raws = {}
    for p in paths:
        raw = open(p, 'rb').read()
        if len(raw) > PKG_MAX:
            raise SystemExit(p + ': too big for a WaveX Mini package')
        embeddable(raw, p)
        raws[p] = raw
    r = subprocess.run(['node', os.path.join(HERE, 'check_packages.mjs')] + list(paths), capture_output=True, text=True)
    if r.returncode:
        raise SystemExit('package check failed:\n' + (r.stderr or r.stdout).strip())
    checked = json.loads(r.stdout)
    listing, texts = [], []
    for i, c in enumerate(checked, 1):
        raw = raws[c['file']]
        assert hashlib.sha256(raw).hexdigest() == c['sha256']
        pid = 'wxpkg-%d' % i
        listing.append({'id': pid, 'sha256': c['sha256'], 'name': c['name'], 'version': c['version'], 'kinds': c['kinds'],
                        'size': len(raw)})
        texts.append((pid, raw.decode('utf-8')))
        print('package %s: %s %s for %s, %d bytes, file sha256 %s, app sha256 %s, core %s..., options: %s%s' % (
            pid, c['name'], c['version'], ', '.join(c['kinds']), len(raw), c['sha256'], c['appSha256'],
            c['coreSha256'][:16], c['options'], ' (latest)' if i == 1 else ''))
    return listing, texts


def main():
    ap = argparse.ArgumentParser(description='Build the WaveX UV-5R Mini installer page.')
    ap.add_argument('packages', nargs='*', help='WaveX Mini packages (.wxmini) to build into the page')
    ap.add_argument('--out', help='default: dist/wavex-uv5rmini-installer.html, or with --private '
                    'dist-private/wavex-uv5rmini-installer-private.html (kept apart from the public files)')
    ap.add_argument('--private', action='store_true', help="mark the page as a private copy")
    a = ap.parse_args()
    for p in a.packages:
        if not p.endswith('.wxmini'):
            raise SystemExit('%s: not a .wxmini package (the page itself goes to --out)' % p)
    out_path = a.out or (os.path.join(ROOT, 'dist-private', 'wavex-uv5rmini-installer-private.html') if a.private
                         else os.path.join(ROOT, 'dist', 'wavex-uv5rmini-installer.html'))
    page = open(os.path.join(HERE, 'page.html'), encoding='utf-8').read()
    code, order = bundle()
    if '</script' in code.lower():
        raise SystemExit('the code contains </script')
    for kid, fn in PATCHES.items():
        raw = open(os.path.join(VENDOR, fn), 'rb').read()
        if b'\r' in raw or b'</script' in raw.lower():
            raise SystemExit(fn + ': cannot be embedded byte for byte')
        json.loads(raw)
        page = page.replace('@@PATCH:%s@@' % kid, raw.decode('utf-8'))
        print('embedded %s  sha256 %s' % (fn, hashlib.sha256(raw).hexdigest()))
    lic = open(os.path.join(VENDOR, 'LICENSE.md'), encoding='utf-8').read()
    if '</script' in lic.lower():
        raise SystemExit('licence text contains </script')
    page = page.replace('@@MM9PDY_LICENCE@@', lic.replace('\r', ''))
    page = page.replace('@@EDITION@@', 'private' if a.private else 'public')
    page = page.replace('@@BUNDLE@@', code)
    if page.count('@@PACKAGES@@') != 1:
        raise SystemExit('page.html must have one @@PACKAGES@@')
    if '@@' in page.replace('@@PACKAGES@@', ''):
        raise SystemExit('a placeholder was left: ' + re.search(r'@@[^@]*@@', page.replace('@@PACKAGES@@', '')).group(0))
    # the packages go in last, so nothing in their text is ever taken for a placeholder
    listing, texts = packages(a.packages)
    blocks = ['<script id="wxpkg-list" type="application/json">%s</script>' % json.dumps(listing).replace('<', '\\u003c')]
    blocks += ['<script id="%s" type="application/json">%s</script>' % (pid, text) for pid, text in texts]
    page = page.replace('@@PACKAGES@@', '\n'.join(blocks))
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    open(out_path, 'w', encoding='utf-8', newline='\n').write(page)
    print('modules:', ', '.join(order))
    print('%s copy, %d WaveX Mini package(s) built in' % ('PRIVATE' if a.private else 'public', len(texts)))
    print('wrote %s (%d bytes)' % (out_path, len(page.encode('utf-8'))))


if __name__ == '__main__':
    main()
