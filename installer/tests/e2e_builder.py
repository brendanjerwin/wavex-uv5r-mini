#!/usr/bin/env python3
"""The builder's options (WAVEX-OPTIONS/1) with a real stock file (headless Chromium, real mode, no radio).

usage: python3 -I tests/e2e_builder.py STOCK.ufw REAL.wxmini [--shots D]
REAL.wxmini is a real WaveX Mini package (the pinned core). Its versions so far carry no options block, so the test
makes one (tests/options_pkg.py: a block as built in the system part's filler and a made-up app list), builds pages with
it in a temporary folder (TX range default Ham + GMRS, and one with Full), and checks: the
options shown with the version's defaults; Full's warning; a bad call sign builds nothing; the image the page builds
equals the one the installer code builds in Node for the same choices (defaults: the package as it is; options: only the
block patched); "Download .ufw" gives exactly the built image (the file holds the stock file's bytes: it is read for its
SHA-256 and deleted at once); back to the defaults; and changed copies of the page whose block can't be used (a wrong
CRC, twice, missing, no list, unaligned, not as built, a newer format) say "No options in this version" and build the
package as it is. The stock file stays outside this repo. WaveX / wavexradio.com.
"""
import argparse
import base64
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tests'))
import options_pkg  # noqa: E402  (ours)

ap = argparse.ArgumentParser()
ap.add_argument('stock')
ap.add_argument('package')
ap.add_argument('--shots', default='/tmp/mini_shots_builder')
A = ap.parse_args()
os.makedirs(A.shots, exist_ok=True)
STOCK_BYTES = open(A.stock, 'rb').read()
fails = []


def check(cond, what):
    print(('ok   ' if cond else 'FAIL ') + what)
    if not cond:
        fails.append(what)


def wait_text(page, sel, text, timeout=30):
    end = time.time() + timeout
    while time.time() < end:
        t = page.text_content(sel) or ''
        if text in t:
            return t
        time.sleep(0.2)
    return page.text_content(sel) or ''


NODE = """
const [L, stockPath, pkgPath, choiceJson] = process.argv.slice(1);
const { readFileSync } = await import('node:fs');
const U = await import(L + 'ufw.js'), C = await import(L + 'checks.js'), P = await import(L + 'patch.js');
const O = await import(L + 'options.js'), W = await import(L + 'wxpkg.js');
const K = (await import(L + 'kinds.js')).KINDS['nrfb-v0.05'];
const ref = await C.prepareToStock(K, new Uint8Array(readFileSync(stockPath)),
  P.checkPatch(JSON.parse(readFileSync(L + '../vendor/mm9pdy/' + K.patch.file, 'utf8'))));
const pkg = await W.openPackage(readFileSync(pkgPath, 'utf8'), K, U.readUfw(ref).appLen);
let app = pkg.app;
const choice = JSON.parse(choiceJson);
if (choice && pkg.options.state === 'ok') {
  const b = O.makeBlock(choice, pkg.options);
  if (b) { const r = O.patchApp(app, pkg.options.off, b); if (!r.ok) throw new Error(r.why); app = r.app; }
}
console.log(await U.sha256(U.make88Safe(U.putApp(ref, app))));
"""


def node_sha(pkg_path, choice=None):
    """The image the installer code builds in Node for a package and a choice ({tx, home, call, off}) or None."""
    return subprocess.run(['node', '--input-type=module', '-e', NODE, ROOT + '/lib/', A.stock, pkg_path, json.dumps(choice)],
                          capture_output=True, text=True, check=True).stdout.strip()


DROP_JS = """([name, b64]) => {
    const bin = atob(b64), u = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i);
    const dt = new DataTransfer(); dt.items.add(new File([u], name));
    for (const type of ['dragenter', 'dragover', 'drop']) document.body.dispatchEvent(new DragEvent(type, { bubbles: true, cancelable: true, dataTransfer: dt }));
}"""


def image_sha(page):
    m = re.search(r'Image SHA-256 ([0-9a-f]{64})', page.text_content('#fwOut') or '')
    return m.group(1) if m else ''


def wait_sha(page, want, timeout=30):
    end = time.time() + timeout
    while time.time() < end:
        if image_sha(page) == want:
            return True
        time.sleep(0.2)
    return False


def saved_sha(page):
    """Download .ufw: the SHA-256 of the file, which is deleted at once (it holds the stock file's bytes)."""
    with page.expect_download() as d:
        page.click('#ufwSave')
    dl = d.value
    data = open(dl.path(), 'rb').read()
    dl.delete()
    return hashlib.sha256(data).hexdigest(), dl.suggested_filename


tmp = tempfile.mkdtemp(prefix='wx-buildertest-')
try:
    pkg0 = os.path.join(tmp, 'options-ham.wxmini')
    pkg1 = os.path.join(tmp, 'options-full.wxmini')
    options_pkg.make(A.package, pkg0, tx_default=0)
    options_pkg.make(A.package, pkg1, tx_default=1)
    pages = {}
    for name, pkg in [('ham', pkg0), ('full', pkg1)]:
        out = os.path.join(tmp, name + '.html')
        r = subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'tools', 'build.py'), '--out', out, pkg], capture_output=True, text=True)
        check(r.returncode == 0, 'a page with the made-up options package (%s default) builds' % name)
        pages[name] = out
    plain_sha = node_sha(pkg0)
    with sync_playwright() as p:
        b = p.chromium.launch()

        def open_page(path):
            ctx = b.new_context(viewport={'width': 1280, 'height': 900}, accept_downloads=True)
            page = ctx.new_page()
            errs = []
            page.on('pageerror', lambda e: errs.append(str(e)))
            page.on('console', lambda m: errs.append(m.text) if m.type == 'error' else None)
            page.goto('file://' + path)
            page.wait_for_timeout(400)
            for sel in ('#hw-v1_7', '#fw-v0_05', '#sx-nrfb'):
                page.check(sel)
            page.evaluate(DROP_JS, ['stock.ufw', base64.b64encode(STOCK_BYTES).decode()])
            page.click('#chWavex')
            return ctx, page, errs

        # ------------------------------------------------------------------------------------------ Ham + GMRS default
        ctx, page, errs = open_page(pages['ham'])
        t = wait_text(page, '#fwOut', 'Ready: WaveX Mini 0.1.9')
        check(page.is_visible('#optBox') and page.is_checked('input[name=optTx][value="0"]') and page.is_checked('input[name=optHome][value="0"]')
              and page.is_checked('input[name=optApps][value=all]') and page.input_value('#optCall') == '',
              'options shown with the version\'s defaults: Ham + GMRS, Normal, all apps, no call sign')
        check(len(page.query_selector_all('#optAppList input')) == len(options_pkg.APPS), 'the app list comes from the package (%d apps)' % len(options_pkg.APPS))
        check(wait_sha(page, plain_sha) and "this version's defaults" in t,
              'defaults: the page builds the package as it is (the same image as Node, nothing patched)')
        sha, name = saved_sha(page)
        check(sha == plain_sha and name.endswith('-own-build.ufw'), 'Download .ufw gives exactly the built image (%s), deleted after the check' % name)
        page.check('input[name=optTx][value="1"]')
        check(page.is_visible('#optFullWarn') and 'Full: your licence decides.' in page.inner_text('#optFullWarn'), 'Full: the public firmware\'s warning shows')
        page.fill('#optCall', 'kk7abc/p')
        page.check('input[name=optHome][value="1"]')
        page.check('input[name=optApps][value=pick]')
        page.uncheck('#optAppList input[data-app="0"]')
        page.uncheck('#optAppList input[data-app="100"]')
        # features: a switch off, the experimental one on, two dropdowns, one transmitting feature switched on
        check(not page.is_checked('[data-feat="8"]') and page.eval_on_selector('select[data-feat="9"]', 'e => e.value') == '0',
              'the features that transmit by themselves start Off')
        page.uncheck('[data-feat="1"]')
        page.check('[data-feat="2"]')
        page.select_option('select[data-feat="5"]', '255')
        page.check('[data-feat="8"]')
        feat = {'1': 0, '2': 1, '3': 1, '5': 255, '7': 1, '8': 1, '9': 0}
        want = node_sha(pkg0, {'tx': 1, 'home': 1, 'call': 'KK7ABC/P', 'off': [0, 100], 'feat': feat})
        check(want != plain_sha and wait_sha(page, want), 'options (Full, Simple, KK7ABC/P, Text and Games hidden, four feature changes): '
              'the page builds exactly the image Node builds with only the options block patched')
        t = page.text_content('#fwOut')
        check('Your options' in t and 'only its 128-byte options block changed' in t and 'Ready' in t, 'the checks say only the options block changed')
        ver = page.evaluate("() => document.querySelector('#stVer b').textContent")
        check(ver.endswith(', your options'), 'the status panel says "your options": ' + ver)
        sha, name = saved_sha(page)
        check(sha == want and '-options-' in name, 'Download .ufw of the build with options: exactly the built image, deleted after the check')
        page.screenshot(path=os.path.join(A.shots, 'builder-options.png'), full_page=True)
        page.fill('#optCall', 'kk7 abc')
        t = wait_text(page, '#fwOut', "call sign can't be used")
        check("call sign can't be used" in t and image_sha(page) == '' and page.is_disabled('#ufwSave'), 'a call sign with a space: nothing built')
        page.fill('#optCall', 'kk7abc/p')
        check(wait_sha(page, want), 'corrected: the same build again')
        page.check('input[name=optApps][value=usual]')
        usual_off = sorted(a['id'] for a in options_pkg.APPS if not a['usual'])
        check(wait_sha(page, node_sha(pkg0, {'tx': 1, 'home': 1, 'call': 'KK7ABC/P', 'off': usual_off, 'feat': feat})),
              'the usual ones: the extra apps hidden, as in Node')
        page.click('#featReset')
        check(wait_sha(page, node_sha(pkg0, {'tx': 1, 'home': 1, 'call': 'KK7ABC/P', 'off': usual_off})) and not page.is_checked('[data-feat="8"]'),
              '"Reset to the defaults": the features back (the transmitting one Off), the other choices kept')
        page.click('#optReset')
        check(wait_sha(page, plain_sha) and page.is_checked('input[name=optTx][value="0"]') and page.input_value('#optCall') == '',
              'back to this version\'s defaults: the package as it is again')
        check(not errs, 'no page errors' + (': ' + '; '.join(errs[:3]) if errs else ''))
        ctx.close()

        # ------------------------------------------------------------------------------------------ Full default
        ctx, page, errs = open_page(pages['full'])
        wait_text(page, '#fwOut', 'Ready: WaveX Mini 0.1.9')
        check(page.is_checked('input[name=optTx][value="1"]') and page.is_visible('#optFullWarn'),
              'a build whose default is Full: Full preselected, with its warning')
        check(wait_sha(page, node_sha(pkg1)), 'its defaults: the package as it is')
        page.check('input[name=optTx][value="0"]')
        check(wait_sha(page, node_sha(pkg1, {'tx': 0, 'home': 0, 'call': '', 'off': []})), 'Ham + GMRS chosen there: tx_range 0 patched, as in Node')
        check(not errs, 'no page errors' + (': ' + '; '.join(errs[:3]) if errs else ''))
        ctx.close()

        # ------------------------------------------------------------------------------------------ blocks that can't be used
        html = open(pages['ham'], encoding='utf-8').read()
        listing = json.loads(html.split('<script id="wxpkg-list" type="application/json">')[1].split('</script>')[0])
        m = re.search(r'(<script id="wxpkg-1" type="application/json">)(.*?)(</script>)', html, re.S)
        for bad, why in [('crc', 'CRC-32 is wrong'), ('twice', 'there 2 times'), ('none', 'carries no options block'),
                         ('nodecl', 'does not list its options'), ('misaligned', '4-byte aligned'),
                         ('notbuilt', 'not as the build leaves it'), ('format', 'newer kind'),
                         ('sendson', "transmits by itself but doesn't start Off")]:
            vp = os.path.join(tmp, 'bad-%s.wxmini' % bad)
            options_pkg.make(A.package, vp, bad=bad)
            text = open(vp, encoding='utf-8').read()
            h = html[:m.start(2)] + text + html[m.end(2):]
            h = h.replace(listing[0]['sha256'], hashlib.sha256(text.encode()).hexdigest(), 1)
            path = os.path.join(tmp, 'page-%s.html' % bad)
            open(path, 'w', encoding='utf-8').write(h)
            ctx, page, errs = open_page(path)
            t = wait_text(page, '#optNone', 'No options in this version')
            check('No options in this version' in t and why in t and page.is_hidden('#optBox') and wait_sha(page, node_sha(vp)),
                  'a page whose package block is %s: "No options in this version (%s)", built as it is' % (bad, why))
            check(not errs, 'no page errors' + (': ' + '; '.join(errs[:3]) if errs else ''))
            ctx.close()
        b.close()
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print(f"\n{'FAILED: ' + str(len(fails)) if fails else 'all passed'}")
sys.exit(1 if fails else 0)
