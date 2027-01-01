#!/usr/bin/env python3
"""The installer page with a real stock file (headless Chromium, real mode, no radio).

usage: python3 -I tests/e2e_real_stock.py STOCK.ufw [--core core.bin] [--package X.wxmini] [--page P] [--shots D]
Answers NRFB / V0.05 / V1.7, gives the stock file once and checks the page builds the pinned to-stock image; then the
remembered file: used again after a reload without asking, Forget, given again by dropping it on the page, a changed
copy refused, a kept copy one byte changed or one byte longer dropped with a message, a file dropped in practice mode
kept for real mode, a file dropped before step 1. With --package (a real WaveX Mini package): WaveX from that file,
dropped, and, if the page has it built in, from the version dropdown, each checked to build exactly the image the
installer code builds in Node; with the stock file remembered, WaveX is ready with no file to pick at all. With --core
(the pinned update core, e.g. the WaveX build's build/core.bin) a made-up system on it goes the same way.
The stock file is Baofeng's: it stays outside this repo; the test hands its bytes to the page in memory only.
WaveX / wavexradio.com.
"""
import argparse
import base64
import hashlib
import json
import os
import random
import struct
import subprocess
import sys
import time
from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser()
ap.add_argument('stock')
ap.add_argument('--core', help='the pinned update core (core.bin): a made-up system on it is installed the WaveX way')
ap.add_argument('--package', help='a real WaveX Mini package (.wxmini)')
ap.add_argument('--page', default=os.path.join(ROOT, 'dist', 'wavex-uv5rmini-installer.html'))
ap.add_argument('--shots', default='/tmp/mini_shots_real')
A = ap.parse_args()
STOCK, PAGE, SHOTS = A.stock, A.page, A.shots
os.makedirs(SHOTS, exist_ok=True)
FLASHABLE = '6d5e478d4aa6ff80324d766289d5f9ba4e1377404cfc8665abf13d5f1fad0322'
STOCK_BYTES = open(STOCK, 'rb').read()
STOCK_SHA = hashlib.sha256(STOCK_BYTES).hexdigest()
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


DROP_JS = """([files, sel]) => {
    const dt = new DataTransfer();
    for (const [name, b64] of files) {
        const bin = atob(b64), u = new Uint8Array(bin.length);
        for (let i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i);
        dt.items.add(new File([u], name));
    }
    const at = document.querySelector(sel);
    for (const type of ['dragenter', 'dragover', 'drop']) at.dispatchEvent(new DragEvent(type, { bubbles: true, cancelable: true, dataTransfer: dt }));
}"""


def drop(page, name, data, sel='#s1'):
    page.evaluate(DROP_JS, [[[name, base64.b64encode(data).decode()]], sel])


IDB_JS = """async ([op, key, arg]) => {
    const db = await new Promise((res, rej) => {
        const r = indexedDB.open('wavex-uv5rmini', 1);
        r.onupgradeneeded = () => { r.result.createObjectStore('stock'); r.result.createObjectStore('backups', { autoIncrement: true }); };
        r.onsuccess = () => res(r.result); r.onerror = () => rej(r.error);
    });
    const tx = (mode, fn) => new Promise((res, rej) => {
        const t = db.transaction('stock', mode); const r = fn(t.objectStore('stock'));
        t.oncomplete = () => res(r && r.result); t.onerror = () => rej(t.error);
    });
    let out = 'ok';
    if (op === 'get') {
        const rec = await tx('readonly', s => s.get(key));
        out = rec === undefined ? null : { kind: rec.kind, size: rec.size, sha256: rec.sha256, name: rec.name, bytes: rec.bytes ? rec.bytes.length : -1 };
    } else if (op === 'flip') {                       // change one byte of the kept file
        const rec = await tx('readonly', s => s.get(key));
        rec.bytes[arg] ^= 1;
        await tx('readwrite', s => s.put(rec, key));
    } else if (op === 'grow') {                       // one byte more
        const rec = await tx('readonly', s => s.get(key));
        const b = new Uint8Array(rec.bytes.length + 1); b.set(rec.bytes); rec.bytes = b;
        await tx('readwrite', s => s.put(rec, key));
    } else if (op === 'del') await tx('readwrite', s => s.delete(key));
    db.close();
    return out;
}"""


def idb(page, op, key, arg=None):
    return page.evaluate(IDB_JS, [op, key, arg])


def answer(page, suffix='NRFB', fw='V0.05', hw='V1.7'):
    """Step 1's three questions: the Hardware line, the firmware version, the hold-8 screen."""
    for pre, v in (('hw', hw), ('fw', fw), ('sx', suffix)):
        page.check('#%s-%s' % (pre, v.lower().replace('.', '_')))
    page.wait_for_timeout(300)


def fresh(b):
    ctx = b.new_context(viewport={'width': 1280, 'height': 900})      # its own storage: nothing remembered
    page = ctx.new_page()
    errs = []
    page.on('pageerror', lambda e: errs.append(str(e)))
    page.on('console', lambda m: errs.append(m.text) if m.type == 'error' else None)
    page.goto('file://' + PAGE)
    page.wait_for_timeout(400)
    return ctx, page, errs


def ready_sha(page, want, label, timeout=30):
    t = wait_text(page, '#fwOut', 'Image SHA-256 ' + want, timeout)
    return ('Image SHA-256 ' + want) in t


with sync_playwright() as p:
    b = p.chromium.launch()
    check(STOCK_SHA == '054bddccd181b615b6f367179fada95f67b4f1b8611153e4f3d2836b86222772', 'the stock file given is NRFB V0.05\'s')

    # ---------------------------------------------------------------------------------------------- give it once
    ctx, page, errors = fresh(b)
    check('locked' in (page.get_attribute('#s3', 'class') or ''), 'step 3 locked before the radio is chosen')
    answer(page)
    check('NRFB' in page.inner_text('#kindOut') and 'V0.05' in page.inner_text('#kindOut'), 'kind NRFB V0.05 chosen')
    check('locked' not in (page.get_attribute('#s3', 'class') or ''), 'step 3 open')
    if page.evaluate("() => !!document.querySelector('#pkgPick option')"):     # WaveX is the first choice; the button names it
        check('sel' in page.get_attribute('#chWavex', 'class') and 'sel' not in page.get_attribute('#chStock', 'class')
              and page.inner_text('#goBtn').startswith('Install WaveX Mini'), 'WaveX is chosen first, and the button says so')
    page.click('#chStock')
    check(page.inner_text('#goBtn') == 'Go back to Baofeng stock', 'back to stock by hand: the button says so')
    check('You give it once' in page.inner_text('#stockMem') and page.is_visible('#whereBox') and page.is_hidden('#stockForget'),
          'no stock file yet: the page asks for it once, with "Where do I get it?"')
    page.set_input_files('#stockFile', STOCK)
    t = wait_text(page, '#fwOut', 'Ready: back to stock')
    check('Ready: back to stock' in t, 'the page builds the to-stock image from the real stock file')
    check(('Image SHA-256 ' + FLASHABLE) in t, 'the image SHA-256 shown is the pinned one')
    check('Remembered in this browser' in page.inner_text('#stockMem') and page.is_visible('#stockForget')
          and page.is_hidden('#whereBox') and page.is_hidden('#stockLoad'), 'it says the file is remembered here; Forget shows')
    rec = idb(page, 'get', 'nrfb-v0.05')
    check(rec and rec['sha256'] == STOCK_SHA and rec['size'] == rec['bytes'] == len(STOCK_BYTES) and rec['kind'] == 'nrfb-v0.05',
          'IndexedDB holds the file under its kind, with its SHA-256 and size')
    check('locked' not in (page.get_attribute('#flashPart', 'class') or ''), 'step 4\'s flash part opens')
    st = page.evaluate("() => Object.fromEntries([...document.querySelectorAll('#statusBar .st')].map(x => "
                       "[x.querySelector('small').textContent, x.querySelector('b').textContent]))")
    check(st.get('Stock file') == 'remembered' and st.get('Firmware') == 'built' and st.get('Checks', '').endswith('passed'),
          'the status panel: stock remembered, built, checks passed')
    check(page.is_disabled('#goBtn'), 'Install stays off until the ticks are set')
    page.screenshot(path=os.path.join(SHOTS, 'real-stock.png'), full_page=True)
    # a changed copy is refused, and the remembered one stays in use
    bad = bytearray(STOCK_BYTES)
    bad[5000] ^= 1
    drop(page, 'stock-nrfb-v0.05-hw1.7.ufw', bytes(bad))
    t = wait_text(page, '#stockMsg', 'not a stock file this installer knows')
    check('not a stock file this installer knows' in t and 'still the one used' in t, 'a changed copy is refused by its SHA-256')
    check(ready_sha(page, FLASHABLE, '') and idb(page, 'get', 'nrfb-v0.05')['sha256'] == STOCK_SHA,
          'the remembered file stays in use and in this browser, unchanged')

    # ---------------------------------------------------------------------------------------------- remembered
    page.reload()
    page.wait_for_timeout(400); page.click('#chStock')       # (the page starts on WaveX; this part is about stock)
    page.wait_for_timeout(300)
    check(ready_sha(page, FLASHABLE, '') and 'Ready: back to stock' in page.inner_text('#fwOut'),
          'after a reload: ready at once from the remembered file, nothing picked')
    check('Remembered in this browser' in page.inner_text('#stockMem') and 'checked again just now' in page.inner_text('#stockMem'),
          'it says the remembered file was checked again')
    page.click('#logShow')
    check('Using the stock file this browser keeps for nrfb-v0.05' in page.inner_text('#logBox'), 'the log says so')
    page.click('#logShow')
    page.click('#stockForget')
    t = wait_text(page, '#stockMsg', 'Forgotten')
    check('Forgotten' in t and idb(page, 'get', 'nrfb-v0.05') is None, 'Forget it: removed from this browser')
    check('You give it once' in page.inner_text('#stockMem') and page.is_visible('#whereBox') and page.is_disabled('#goBtn')
          and 'Ready' not in page.inner_text('#fwOut'), 'and the page asks for it again; nothing is ready')
    page.reload()
    page.wait_for_timeout(400); page.click('#chStock')       # (the page starts on WaveX; this part is about stock)
    page.wait_for_timeout(500)
    check('You give it once' in page.inner_text('#stockMem') and 'Ready' not in page.inner_text('#fwOut'), 'still asks after a reload')
    # given again by dropping it anywhere on the page
    drop(page, 'whatever-name.bin', STOCK_BYTES, '#help')
    check(ready_sha(page, FLASHABLE, '') and idb(page, 'get', 'nrfb-v0.05')['sha256'] == STOCK_SHA,
          'dropped anywhere on the page (any name): known by its pin, ready, remembered')
    page.screenshot(path=os.path.join(SHOTS, 'real-stock-dropped.png'), full_page=True)

    # ---------------------------------------------------------------------------------------------- kept files that changed
    idb(page, 'flip', 'nrfb-v0.05', 0x30000)
    page.reload()
    page.wait_for_timeout(400); page.click('#chStock')       # (the page starts on WaveX; this part is about stock)
    t = wait_text(page, '#stockMsg', 'was removed')
    check('The kept stock file was removed' in t and 'its SHA-256 changed' in t and idb(page, 'get', 'nrfb-v0.05') is None
          and 'Ready' not in page.inner_text('#fwOut'), 'a remembered copy with one changed byte: removed with a message, nothing built')
    drop(page, 'stock.ufw', STOCK_BYTES)
    check(ready_sha(page, FLASHABLE, ''), 'given again: ready')
    # the real file with one byte more, kept: its size no longer matches the pin, so it is dropped with a message
    idb(page, 'grow', 'nrfb-v0.05')
    page.reload()
    page.wait_for_timeout(400); page.click('#chStock')       # (the page starts on WaveX; this part is about stock)
    t = wait_text(page, '#stockMsg', 'was removed')
    check('was removed' in t and 'its size changed' in t and idb(page, 'get', 'nrfb-v0.05') is None and 'Ready' not in page.inner_text('#fwOut'),
          'a remembered copy one byte longer: removed with a message, nothing built')
    # practice mode keeps a dropped real stock file for later, and uses its own made-up one
    page.click('#pracBtn')
    page.wait_for_timeout(800)
    drop(page, 'stock.ufw', STOCK_BYTES)
    t = wait_text(page, '#stockMsg', 'Kept for real mode')
    check('Kept for real mode' in t and idb(page, 'get', 'nrfb-v0.05')['sha256'] == STOCK_SHA, 'dropped in practice mode: kept for real mode')
    page.click('#pracBtn')
    page.wait_for_timeout(500)
    check(ready_sha(page, FLASHABLE, ''), 'back in real mode: ready from the remembered file')
    check(not errors, 'no page errors' + (': ' + '; '.join(errors[:3]) if errors else ''))
    ctx.close()

    # a file dropped before step 1 is answered
    ctx, page, errs = fresh(b)
    drop(page, 'x.ufw', STOCK_BYTES, '#s1')
    t = wait_text(page, '#stockMsg', 'recognised')
    check('Stock file recognised' in t and 'Answer step 1' in t, 'dropped before step 1: recognised, waits for the answers')
    answer(page)
    page.click('#chStock')
    check(ready_sha(page, FLASHABLE, ''), 'answered: ready')
    check(not errs, 'no page errors' + (': ' + '; '.join(errs[:3]) if errs else ''))
    ctx.close()

    # ---------------------------------------------------------------------------------------------- WaveX Mini
    def node_image_sha(app_path):
        js = ("const L='%s/lib/';const {readFileSync}=await import('node:fs');"
              "const U=await import(L+'ufw.js');const C=await import(L+'checks.js');const P=await import(L+'patch.js');"
              "const K=(await import(L+'kinds.js')).KINDS['nrfb-v0.05'];"
              "const st=new Uint8Array(readFileSync(process.argv[1]));const app=new Uint8Array(readFileSync(process.argv[2]));"
              "const pt=P.checkPatch(JSON.parse(readFileSync(L+'../vendor/mm9pdy/'+K.patch.file,'utf8')));"
              "const ref=await C.prepareToStock(K,st,pt);const img=U.make88Safe(U.putApp(ref,app));"
              "console.log(await U.sha256(img));") % ROOT
        return subprocess.run(['node', '--input-type=module', '-e', js, STOCK, app_path], capture_output=True, text=True,
                              check=True).stdout.strip()

    def want_sha(app):
        app_path = os.path.join(SHOTS, 'test-app.bin')
        open(app_path, 'wb').write(app)
        want = node_image_sha(app_path)
        os.remove(app_path)
        return want

    def wavex_flow(label, pkg_path, app, how):
        """how: 'file' (the file button), 'drop' (dropped on the page) or 'builtin' (the version dropdown)."""
        want = want_sha(app)
        check(len(want) == 64, label + ': the expected WaveX image SHA-256 computed in Node')
        ctx, page, errs = fresh(b)
        answer(page)
        page.click('#chWavex')
        if how == 'file':
            page.select_option('#pkgPick', 'file')
            page.set_input_files('#pkgFile', pkg_path)
        elif how == 'drop':
            drop(page, os.path.basename(pkg_path), open(pkg_path, 'rb').read(), '#s4')
        t = wait_text(page, '#fwOut', 'Now load the stock file')
        where = {'file': 'file ', 'drop': 'file ', 'builtin': 'built into this page'}[how]
        check('Now load the stock file' in t and 'core + WaveX system' in (page.text_content('#pkgOut') or '')
              and where in (page.text_content('#pkgOut') or ''), label + ': the package, before the stock file, waits for it')
        check(page.is_disabled('#goBtn'), label + ': nothing can be sent yet')
        drop(page, 'stock.ufw', STOCK_BYTES)
        t = wait_text(page, '#fwOut', 'Ready: WaveX Mini')
        check('Ready: WaveX Mini' in t and '0x88-safe' in t, label + ': then the WaveX image is ready, 0x88-safe')
        check(('Image SHA-256 ' + want) in t, label + ': the page built exactly the image the installer code builds in Node')
        check('known update core' in t and 'system header is for this radio' in t, label + ': the core and system-header checks are listed')
        check('locked' not in (page.get_attribute('#flashPart', 'class') or ''), label + ': step 4\'s flash part opens')
        page.screenshot(path=os.path.join(SHOTS, label.replace(' ', '-') + '.png'), full_page=True)
        page.click('#chStock')
        t = wait_text(page, '#fwOut', 'Ready: back to stock')
        check(('Image SHA-256 ' + FLASHABLE) in t, label + ': back to stock gives the pinned to-stock image again')
        page.click('#chWavex')
        t = wait_text(page, '#fwOut', 'Ready: WaveX Mini')
        check(('Image SHA-256 ' + want) in t, label + ': and WaveX again (the package was kept)')
        if how == 'builtin':
            # the next update: the stock file remembered, WaveX built in: nothing to pick at all
            page.reload()
            page.wait_for_timeout(300)
            page.click('#chWavex')
            check(ready_sha(page, want, ''), label + ': after a reload, WaveX is ready with no file picked (stock remembered, '
                  'package built in)')
            page.screenshot(path=os.path.join(SHOTS, 'wavex-nothing-to-pick.png'), full_page=True)
        check(not errs, label + ': no page errors' + (': ' + '; '.join(errs[:3]) if errs else ''))
        ctx.close()

    if A.core:
        core = open(A.core, 'rb').read()
        core = core + b'\xff' * (0x5F00 - len(core))
        check(hashlib.sha256(core).hexdigest() == '85b3a5ec175b635cb7d9a125804b4c1a69b80a42f50c735f6cd64c7234552ba9',
              'the --core file is the pinned update core')
        rnd = random.Random(5)
        app = bytearray(core + bytes(rnd.getrandbits(8) for _ in range(200000 - 0x5F00)))
        sys_at = 0x5F00
        app[sys_at:sys_at + 64] = bytes(64)
        struct.pack_into('<5I', app, sys_at, 0x3153554F, 4, 2, 0x01E06040, 0x01E00100 + len(app))
        app[sys_at + 24:sys_at + 24 + 14] = b'wavex-mini 0.1'
        app[sys_at + 0x200:sys_at + 0x200 + 19] = b'WAVEX-UPDATE-MODE/1'
        app = bytes(app)
        pkg = {'format': 'wavex-uv5rmini-app', 'formatVersion': 1, 'name': 'WaveX Mini', 'version': '0.1 (test)',
               'kinds': ['nrfb-v0.05'], 'use88Safe': True, 'credits': 'made-up test system', 'licence': '',
               'app': {'size': len(app), 'sha256': hashlib.sha256(app).hexdigest(), 'base64': base64.b64encode(app).decode()}}
        pkg_path = os.path.join(SHOTS, 'test.wxmini')
        json.dump(pkg, open(pkg_path, 'w'))
        wavex_flow('made-up system on the real core', pkg_path, app, 'file')
    if A.package:
        raw = open(A.package, 'rb').read()
        pk = json.loads(raw)
        app = base64.b64decode(pk['app']['base64'])
        wavex_flow('real WaveX package from a file', A.package, app, 'file')
        wavex_flow('real WaveX package dropped', A.package, app, 'drop')
        listing = json.loads(open(PAGE, encoding='utf-8').read().split('<script id="wxpkg-list" type="application/json">')[1].split('</script>')[0])
        if listing and listing[0]['sha256'] == hashlib.sha256(raw).hexdigest():
            wavex_flow('real WaveX package built in', A.package, app, 'builtin')
        else:
            print('     (the page\'s newest built-in package is not --package: the built-in flow is skipped)')
    if not A.core and not A.package:
        print('     (WaveX flow skipped: give --core or --package)')
    b.close()

print(f"\n{'FAILED: ' + str(len(fails)) if fails else 'all passed'}")
sys.exit(1 if fails else 0)
