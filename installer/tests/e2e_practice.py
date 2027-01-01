#!/usr/bin/env python3
"""End-to-end test of the installer page in practice mode (headless Chromium).

usage: python3 -I tests/e2e_practice.py [page.html] [shots_dir]
Goes through backup, restore, install, the 0x88 fix, a pulled battery and Continue, and Stop, WaveX from the version
dropdown, a file dropped during an update; then in real mode (no radio): the WaveX Mini packages built into the page
(the dropdown, refused for another kind, a damaged or bad built-in package in a changed copy of the page), bad
packages from a file, drag-and-drop anywhere on the page, and kept stock files that are damaged (dropped with a
message). Saves screenshots. WaveX / wavexradio.com.
"""
import base64
import hashlib
import json
import os
import re
import sys
import time
from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAGE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'dist', 'wavex-uv5rmini-installer.html')
SHOTS = sys.argv[2] if len(sys.argv) > 2 else '/tmp/mini_shots'
os.makedirs(SHOTS, exist_ok=True)
fails = []


def check(cond, what):
    print(('ok   ' if cond else 'FAIL ') + what)
    if not cond:
        fails.append(what)


def wait_blocks(page, n, timeout=180):
    """Wait until the update view says block N or more."""
    import re
    end = time.time() + timeout
    while time.time() < end:
        m = re.search(r'block (\d+) of', page.inner_text('#ovBlocks'))
        if m and int(m.group(1)) >= n:
            return int(m.group(1))
        time.sleep(0.05)
    return None


def wait_text(page, sel, text, timeout=180):
    end = time.time() + timeout
    while time.time() < end:
        t = page.inner_text(sel)
        if text in t:
            return t
        time.sleep(0.25)
    return page.inner_text(sel)


DROP_JS = """([files, sel]) => {
    const dt = new DataTransfer();
    for (const [name, b64] of files) {
        const bin = atob(b64), u = new Uint8Array(bin.length);
        for (let i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i);
        dt.items.add(new File([u], name));
    }
    const at = document.querySelector(sel);
    const ev = type => { const e = new DragEvent(type, { bubbles: true, cancelable: true, dataTransfer: dt }); at.dispatchEvent(e); return e; };
    ev('dragenter');
    const shown = document.body.classList.contains('dropping');
    const over = ev('dragover'), drop = ev('drop');
    return { shown, over: over.defaultPrevented, drop: drop.defaultPrevented, after: document.body.classList.contains('dropping') };
}"""


def status(page):
    """The status panel: label -> value, as the page holds them (not as CSS shows them)."""
    return page.evaluate("() => Object.fromEntries([...document.querySelectorAll('#statusBar .st')].map(x => "
                         "[x.querySelector('small').textContent, x.querySelector('b').textContent]))")


def drop(page, files, sel='#help'):
    """Drop files (name, bytes) on an element of the page, as a drag from the desktop would."""
    return page.evaluate(DROP_JS, [[[n, base64.b64encode(b).decode()] for n, b in files], sel])


IDB_JS = """async ([op, key, val]) => {
    const db = await new Promise((res, rej) => {
        const r = indexedDB.open('wavex-uv5rmini', 1);
        r.onupgradeneeded = () => { r.result.createObjectStore('stock'); r.result.createObjectStore('backups', { autoIncrement: true }); };
        r.onsuccess = () => res(r.result); r.onerror = () => rej(r.error);
    });
    const value = val === null ? null : val === 'garbage' ? { bytes: 'not bytes', name: 'x' }
        : val === 'nan' ? { v: 2, bytes: new Uint8Array(504832).fill(7), at: NaN, name: 'x' }
        : val && val.zeros ? { bytes: new Uint8Array(val.zeros), name: 'x.ufw', at: Date.now() } : val;
    const out = await new Promise((res, rej) => {
        const t = db.transaction('stock', op === 'get' ? 'readonly' : 'readwrite'), st = t.objectStore('stock');
        const r = op === 'get' ? st.get(key) : op === 'del' ? st.delete(key) : st.put(value, key);
        t.oncomplete = () => res(op === 'get' ? (r.result === undefined ? 'none' : 'some') : 'ok'); t.onerror = () => rej(t.error);
    });
    db.close();
    return out;
}"""


def idb(page, op, key, val=None):
    """The stock store of the page's IndexedDB: get (none / some), put a value, del."""
    return page.evaluate(IDB_JS, [op, key, val])


with sync_playwright() as p:
    b = p.chromium.launch()
    ctx = b.new_context(viewport={'width': 1280, 'height': 900}, accept_downloads=True)
    page = ctx.new_page()
    errors = []
    page.on('pageerror', lambda e: errors.append(str(e)))
    page.on('console', lambda m: errors.append(m.text) if m.type == 'error' else None)
    page.goto('file://' + PAGE)
    page.wait_for_timeout(400)
    page.screenshot(path=os.path.join(SHOTS, '01-start.png'), full_page=True)
    check('UV-5R Mini Installer' in page.inner_text('h1'), 'page opens')

    # practice mode
    page.click('#pracBtn')
    page.wait_for_timeout(800)
    check('Practice radio' in page.inner_text('#kindOut'), 'practice radio chosen in step 1')
    page.click('#chStock')                # (the page starts on WaveX where it has it; this part is about stock)
    page.wait_for_timeout(500)
    check('Ready: back to stock' in page.inner_text('#fwOut'), 'practice firmware prepared and checked')
    st = status(page)
    check(st.get('Radio') == 'practice radio' and st.get('Stock file') == 'made up (practice)' and st.get('Version') == 'back to stock'
          and st.get('Firmware') == 'built' and st.get('Checks', '').endswith('passed') and st.get('Backup') == 'not yet',
          'the status panel: radio, stock file, version, firmware built, checks, backup: ' + str(st))

    # backup
    page.click('#prNormal')
    page.wait_for_timeout(300)
    with page.expect_download(timeout=120000) as dl:
        page.click('#bkBtn')
    d = dl.value
    path = os.path.join(SHOTS, 'backup.json')
    d.save_as(path)
    bk = json.load(open(path))
    check(bk['format'] == 'wavex-uv5rmini-backup' and bk['identical'], 'backup file downloaded, both reads agree')
    t = wait_text(page, '#bkOut', 'Backup done', 60)
    check('Backup done' in t and 'FRS 1' in t, 'backup summary shows the channels')
    check(status(page).get('Backup') == 'done', 'the status panel says the backup is done')
    page.screenshot(path=os.path.join(SHOTS, '02-backup.png'), full_page=True)

    # restore: change one channel name in the backup, open it, compare, restore
    import base64
    import hashlib
    img = bytearray(base64.b64decode(bk['image']))
    img[20:28] = b'RESTORED'
    bk2 = dict(bk, image=base64.b64encode(bytes(img)).decode(), sha256=hashlib.sha256(bytes(img)).hexdigest())
    p2 = os.path.join(SHOTS, 'backup-changed.json')
    json.dump(bk2, open(p2, 'w'))
    page.set_input_files('#bkFile', p2)
    page.wait_for_timeout(600)
    check('opened from' in page.inner_text('#bkOut') and 'RESTORED' in page.inner_text('#bkOut'), 'a backup file opens')
    page.click('#restoreBox summary')
    page.wait_for_timeout(2500)          # the last session ends 2 s after its last byte
    page.click('#rsCheck')
    t = wait_text(page, '#rsOut', 'differ', 60)
    check('1 of 521 blocks differ' in t, 'compare finds the one changed block: ' + t[:80])
    page.wait_for_timeout(2500)
    page.click('#rsGo')
    check('Yes, write' in page.inner_text('#rsGo'), 'restore asks once more before writing')
    page.click('#rsGo')
    t = wait_text(page, '#rsOut', 'Restored', 60)
    check('Restored' in t and '1 blocks written' in t, 'restore writes and reads back: ' + t[:60].replace(chr(10), ' '))
    ext = page.evaluate("() => 0")
    page.screenshot(path=os.path.join(SHOTS, '03-restore.png'), full_page=True)

    # install
    for c in page.query_selector_all('input.pre'):
        c.check()
    check(page.is_enabled('#goBtn'), 'Install is enabled once every box is ticked')
    page.click('#prOff')
    page.click('#goBtn')
    page.wait_for_timeout(1500)
    check(page.is_visible('#over'), 'the full-screen view opens')
    page.click('#prUpdate')
    wait_blocks(page, 300, 120)
    page.screenshot(path=os.path.join(SHOTS, '04-writing.png'))
    t = wait_text(page, '#ovTitle', 'Done', 180)
    check(t == 'Done', 'install ends in Done')
    page.screenshot(path=os.path.join(SHOTS, '05-done.png'))
    page.click('#ovClose')
    page.wait_for_timeout(2500)
    check('normal' in page.inner_text('#prScr'), 'the pretend radio starts normally afterwards')

    # the 0x88 problem and its fix
    page.check('#pr88')
    page.click('#prOff')
    page.click('#goBtn')
    page.wait_for_timeout(1500)
    page.click('#prUpdate')
    t = wait_text(page, '#ovTitle', '0x88', 240)
    check('last check failed (0x88)' in t, 'first clean 0x88: the page asks to send it again first: ' + t)
    check(page.is_visible('#doCont') and not page.is_visible('#doFix'), 'no fix offered after one failure')
    page.click('#doCont')
    page.wait_for_timeout(1500)
    page.click('#prOff')
    page.click('#prNoKeys')
    t = wait_text(page, '#ovTitle', 'Known V0.05', 240)
    check('Known V0.05 problem (0x88)' in t, 'second clean 0x88: the known V0.05 problem: ' + t)
    page.screenshot(path=os.path.join(SHOTS, '06-0x88.png'))
    check(page.is_disabled('#doFix'), 'the fix waits for the tick')
    page.check('#fixSure')
    check(page.is_enabled('#doFix'), 'the tick enables the fix')
    page.click('#doFix')
    page.wait_for_timeout(1500)
    page.click('#prOff')
    page.click('#prNoKeys')
    t = wait_text(page, '#ovTitle', 'Done', 240)
    check(t == 'Done', 'the 0x88 fix ends in Done')
    page.screenshot(path=os.path.join(SHOTS, '07-fixed.png'))
    page.click('#ovClose')
    page.uncheck('#pr88')
    page.wait_for_timeout(2500)

    # a pulled battery half-way, then Continue
    page.click('#prOff')
    page.click('#goBtn')
    page.wait_for_timeout(1500)
    page.click('#prUpdate')
    check(wait_blocks(page, 200, 120) is not None, 'writing reached block 200')
    page.click('#prCut')
    t = wait_text(page, '#ovTitle', 'stopped answering', 60)
    check('stopped answering' in t, 'a pulled battery is reported: ' + t)
    check(page.is_visible('#doCont'), 'Continue is offered')
    page.screenshot(path=os.path.join(SHOTS, '08-cut.png'))
    page.click('#doCont')
    page.wait_for_timeout(1500)
    page.click('#prNoKeys')
    t = wait_text(page, '#ovTitle', 'Done', 240)
    check(t == 'Done', 'Continue finishes the update')
    page.click('#ovClose')
    page.wait_for_timeout(2500)

    # Stop part-way, then Continue
    pkg_before = page.inner_text('#pkgOut')   # (the built-in WaveX may be shown there already)
    page.click('#prOff')
    page.click('#goBtn')
    page.wait_for_timeout(1500)
    page.click('#prUpdate')
    check(wait_blocks(page, 100, 120) is not None, 'writing reached block 100')
    pkg_text = json.dumps({'format': 'wavex-uv5rmini-app', 'formatVersion': 1, 'kinds': ['practice']}).encode()
    d = drop(page, [('dropped.wxmini', pkg_text), ('dropped.ufw', os.urandom(5000))], '#over')
    page.wait_for_timeout(300)
    check(d['over'] and d['drop'] and not d['shown'], 'a file dropped during the update: the page keeps it from opening, '
          'shows no drop zone')
    check('Writing' in page.inner_text('#ovStage') and page.url.startswith('file://') and page.url.endswith('.html'),
          'the update goes on, on the same page')
    page.click('#ovStop')
    check('Yes, stop' in page.inner_text('#ovStop'), 'Stop asks once more')
    page.click('#ovStop')
    t = wait_text(page, '#ovTitle', 'You stopped', 60)
    check('You stopped' in t and page.is_visible('#doCont'), 'Stop reports and offers Continue')
    page.click('#doCont')
    page.wait_for_timeout(1500)
    page.click('#prOff')
    page.click('#prNoKeys')
    t = wait_text(page, '#ovTitle', 'Done', 240)
    check(t == 'Done', 'Continue after Stop finishes')
    page.click('#ovClose')
    page.click('#logShow')
    check('dropped while the radio was busy: ignored' in page.inner_text('#logBox'), 'the log says the dropped files were ignored')
    check(page.inner_text('#pkgOut') == pkg_before and 'Kept for real mode' not in page.inner_text('#stockMsg'), 'nothing was taken from them')
    page.click('#logShow')

    # no radio
    page.click('#prOff')
    page.click('#goBtn')
    t = wait_text(page, '#ovTitle', 'No radio', 60)
    check('No radio' in t, 'no radio in update mode is reported')
    page.click('#ovClose')

    # a double click on Install starts one session, not two
    page.click('#prOff')
    page.dblclick('#goBtn')
    t = wait_text(page, '#ovTitle', 'No radio', 60)
    page.click('#ovClose')
    page.click('#logShow')
    logs = page.inner_text('#logBox')
    n = logs.count('Installing stock firmware: image')
    check(n == 6, 'a double click started one session (%d sessions so far)' % n)

    # WaveX Mini: a pretend package on the pretend radio. The radio is an affected V0.05 one, and the 0x88-safe
    # directory takes it through at once.
    check(page.eval_on_selector_all('#pkgPick option', 'os => os.map(o => o.value)') == ['practice'],
          'practice mode: the dropdown holds only the made-up package')
    page.click('#chWavex')
    check(page.eval_on_selector('#pkgPick', 'e => e.value') == 'practice' and page.is_hidden('#pkgLoad'),
          'WaveX chosen: the made-up package is picked in the dropdown, no file to load')
    t = wait_text(page, '#fwOut', 'Ready: WaveX Mini', 30)
    check('Ready: WaveX Mini 0.0 (practice)' in t and '0x88-safe' in t, 'the pretend package is ready, with the 0x88-safe line')
    check(page.is_hidden('#opt88'), 'no separate 0x88 tick for WaveX (it is 0x88-safe already)')
    check(page.is_enabled('#goBtn'), 'Install is enabled')
    # the builder's options (the made-up package carries an options block and a list)
    check(page.is_visible('#optBox') and page.is_checked('input[name=optTx][value="0"]') and page.is_checked('input[name=optApps][value=all]'),
          'options: the version\'s defaults are set (Ham + GMRS, all apps)')
    check('this version\'s defaults' in page.inner_text('#fwOut'), 'built with the defaults: nothing patched')
    page.check('input[name=optTx][value="1"]')
    check(page.is_visible('#optFullWarn') and 'Full: your licence decides.' in page.inner_text('#optFullWarn'),
          'Full shows the public firmware\'s warning ("Full: your licence decides.")')
    page.check('input[name=optTx][value="2"]')
    check(page.is_hidden('#optFullWarn'), 'and the warning goes with another row')
    page.fill('#optCall', 'k7 abc')
    t = wait_text(page, '#fwOut', "call sign can't be used", 20)
    check("call sign can't be used" in t and page.is_disabled('#goBtn') and "can't be used" in page.inner_text('#optCallMsg'),
          'a call sign with a space: refused, nothing built, nothing can be sent')
    page.fill('#optCall', 'kk7abc')
    page.check('input[name=optApps][value=pick]')
    check(page.is_visible('#optAppList'), 'Pick shows the app list')
    page.uncheck('#optAppList input[data-app="12"]')
    page.check('input[name=optApps][value=usual]')
    # FEATURES from the package: grouped, a switch or a dropdown each, the experimental and transmitting ones marked
    ft = page.inner_text('#featList')
    check(page.is_visible('#featBox') and 'RECEIVE' in ft.upper() and 'Experimental' in page.text_content('#featList')
          and 'It transmits by itself: a short "got it" message back' in ft,
          'FEATURES: grouped, EXPERIMENTAL marked, the transmitting one says plainly what it sends')
    check(not page.is_checked('[data-feat="4"]') and page.is_checked('[data-feat="1"]'), 'the transmitting switch starts Off; the others at their defaults')
    page.check('[data-feat="2"]')
    page.select_option('select[data-feat="3"]', '2')
    page.check('[data-feat="4"]')
    page.click('#featReset')
    page.wait_for_timeout(300)
    check(not page.is_checked('[data-feat="4"]') and not page.is_checked('[data-feat="2"]') and page.eval_on_selector('select[data-feat="3"]', 'e => e.value') == '1',
          '"Reset to the defaults": every feature back, the transmitting one Off again')
    page.check('[data-feat="2"]')
    page.select_option('select[data-feat="3"]', '2')
    t = wait_text(page, '#fwOut', 'Your options', 20)
    check('Your options' in t and 'only those 128 bytes differ' in t and 'only its 128-byte options block changed' in page.text_content('#fwOut'),
          'built with the options: only the options block differs from the verified package (in the checks too)')
    check(status(page).get('Version', '').endswith(', your options') and page.is_enabled('#goBtn'), 'the status says so; Install is enabled')
    page.screenshot(path=os.path.join(SHOTS, '10b-options.png'), full_page=True)
    page.screenshot(path=os.path.join(SHOTS, '10-wavex-ready.png'), full_page=True)
    page.check('#pr88')
    page.click('#prOff')
    page.click('#goBtn')
    page.wait_for_timeout(1500)
    check('Installing WaveX Mini' in page.inner_text('#ovTitle'), 'the full-screen view says Installing WaveX Mini')
    page.click('#prUpdate')
    t = wait_text(page, '#ovTitle', 'Done', 240)
    check(t == 'Done', 'WaveX install ends in Done on an affected radio, no 0x88')
    check('WaveX' in page.inner_text('#ovStage') and 'WaveX Mini 0.0 (practice)' in page.inner_text('#ovResult'),
          'Done names WaveX Mini')
    page.screenshot(path=os.path.join(SHOTS, '11-wavex-done.png'))
    page.click('#ovClose')
    page.uncheck('#pr88')
    page.wait_for_timeout(2500)
    check('normal' in page.inner_text('#prScr'), 'the pretend radio starts afterwards')
    page.click('#chStock')
    t = wait_text(page, '#fwOut', 'Ready: back to stock', 30)
    check('Ready: back to stock' in t, 'back to stock is ready again')

    with page.expect_download() as dl:
        page.click('#logSave')
    lp = os.path.join(SHOTS, 'log.txt')
    dl.value.save_as(lp)
    logtxt = open(lp).read()
    check('byte log' in logtxt and 'Result: Done [result 0x00]' in logtxt, 'the log saves with the byte log')
    check('Installing WaveX Mini 0.0 (practice): image' in logtxt, 'the log names the WaveX install')
    check(re.search(r'Installing WaveX Mini 0\.0 \(practice\): image SHA-256 [0-9a-f]{64} \(0x88-safe directory\), mode normal, '
                    r'options: TX range row Listen only, home normal, call KK7ABC, 3 app\(s\) hidden, 2 feature change\(s\) \(2=1 3=2\), '
                    r'block 57415645', logtxt),
          'the log names the options that went to the radio (Listen only, KK7ABC, three apps hidden, features 2=1 3=2)')
    page.screenshot(path=os.path.join(SHOTS, '09-end.png'), full_page=True)

    # real mode, no radio: WaveX packages that must be refused, the built-in ones, drag-and-drop, kept stock files
    page.click('#pracBtn')
    page.wait_for_timeout(500)
    listing = json.loads(page.text_content('#wxpkg-list') or '[]')
    # every combination of the three answers, as cards
    fwids = lambda: page.eval_on_selector_all('input[name=qFw]', 'xs => xs.map(x => x.value)')
    page.evaluate("localStorage.setItem('wx-mini-answers', JSON.stringify({hardware:'V1.0', firmware:'V0.27', suffix:'NRF'}))")
    page.reload()
    page.wait_for_timeout(400)
    check(page.eval_on_selector_all('#s1 input[type=radio]:checked', 'x => x.length') == 0 and 'locked' in page.get_attribute('#s2', 'class'),
          'answers kept from an older page for a radio that is not tested: not taken')
    check(page.eval_on_selector_all('#s1 input[type=radio]:not([disabled])', 'x => x.map(e => e.value)') == ['V1.7', 'V0.05', 'NRFB'],
          'only V1.7, V0.05 and NRFB can be picked')
    soon = page.eval_on_selector_all('#s1 .qc.off', "x => x.map(e => e.innerText.replace(/\\s+/g, ' ').trim())")
    check(soon == ['V1.0 Coming soon', 'V0.27 Coming soon', 'V0.04 Coming soon', '5RMINI NRF Coming soon'], 'the others say Coming soon: %s' % soon)
    check(page.eval_on_selector('#s1 .soonred', 'e => getComputedStyle(e).color') == 'rgb(255, 123, 123)', 'in red')
    for x in ('#hw-v1_0', '#fw-v0_27', '#fw-v0_04', '#sx-nrf'):
        page.click(x, force=True)
    page.locator('#hw-v1_7').focus()
    for key in ('ArrowDown', 'ArrowRight', 'Tab', ' ', 'ArrowDown', 'Tab', ' ', 'ArrowLeft', 'Enter'):
        page.keyboard.press(key)
    got = page.eval_on_selector_all('#s1 input[type=radio]:checked', 'x => x.map(e => e.value)')
    check(set(got) <= {'V1.7', 'V0.05', 'NRFB'}, 'a click or the keys never pick one of them: %s' % got)
    page.locator('#s1').screenshot(path=os.path.join(SHOTS, '10-soon.png'))
    keyset = lambda: page.eval_on_selector_all('.keysTxt', 'xs => [...new Set(xs.map(x => x.textContent))]')
    page.check('#hw-v1_7')
    page.check('#fw-v0_05')
    page.check('#sx-nrfb')
    page.wait_for_timeout(300)
    check(keyset() == ['PTT-A'], 'NRFB V0.05 on V1.7: the page says PTT-A')
    opts = page.eval_on_selector_all('#pkgPick option', 'os => os.map(o => [o.value, o.textContent])')
    check(opts and opts[-1][0] == 'file' and len(opts) == len(listing) + 1, 'real mode: the dropdown lists the %d built-in '
          'package(s) and "a .wxmini file from this computer"' % len(listing))
    check('Answer step 1' not in page.inner_text('#stockMem') and page.is_visible('#whereBox')
          and 'Where do I get it?' in page.inner_text('#whereBox') and '054bddcc' in page.inner_text('#whereBox'),
          'no stock file yet: "Where do I get it?" shows the file this kind needs (size, SHA-256)')
    wt = page.inner_text('#whereBox')
    check("Baofeng doesn't publish this file" in wt and '504,832 bytes' in wt and '520,192 bytes' not in wt
          and 'firmware V0.05 (your radio)' in wt, '"Where do I get it?": Baofeng publishes none; the exact size per kind, '
          'yours marked')
    check(page.eval_on_selector_all('#whereBox a', 'as => as.map(a => a.href)') == ['https://github.com/MegaTheLEGEND/Open-UV5R-Mini#which-radio']
          and page.is_hidden('#stockForget'), 'its only link is Open UV-5R Mini\'s README ("Which radio"); no Forget yet')
    check('You give it once' in page.inner_text('#stockMem') and 'remembers it' in page.inner_text('#stockMem'),
          'the stock step says it is asked for once and remembered in this browser')
    page.click('#chWavex')
    if listing:
        vers = [o[1] for o in opts[:-1]]
        check(vers[0].endswith(' (latest)') and page.eval_on_selector('#pkgPick', 'e => e.value') == opts[0][0]
              and all(' (latest)' not in v for v in vers[1:]), 'the newest built-in package is preselected: ' + vers[0])
        t = wait_text(page, '#pkgOut', 'built into this page', 20)
        newest = listing[0]
        check(('%s %s' % (newest['name'], newest['version'])) in t and 'core + WaveX system' in t,
              'WaveX chosen: the built-in package opens with every check: ' + t[:90].replace('\n', ' '))
        check('Now load the stock file' in page.inner_text('#fwOut') and page.is_disabled('#goBtn'),
              'it waits for the stock file; nothing can be sent')
        check(page.is_hidden('#optBox') and 'No options in this version' in page.inner_text('#optNone'),
              'a version without an options block: "No options in this version", it installs as it is')
        st = status(page)
        check(st.get('Stock file') == 'not given' and st.get('Firmware') == 'not built' and st.get('Checks') == '-',
              'the status panel: no stock file, not built, no checks')
        page.screenshot(path=os.path.join(SHOTS, '12-builtin.png'), full_page=True)
    else:
        print('     (this page has no built-in package: the built-in checks are skipped)')
    page.select_option('#pkgPick', 'file')
    check(page.is_visible('#pkgLoad') and 'Choose the .wxmini file' in page.inner_text('#pkgOut') and page.is_disabled('#goBtn'),
          '"A .wxmini file from this computer": the file button shows, nothing is ready')
    mark = b'WAVEX-UPDATE-MODE/1'

    def pkg_file(name, app, **kw):
        d = {'format': 'wavex-uv5rmini-app', 'formatVersion': 1, 'name': 'WaveX Mini', 'version': '0.1 (test)',
             'kinds': ['nrfb-v0.05'], 'use88Safe': True, 'credits': 'test package', 'licence': '',
             'app': {'size': len(app), 'sha256': hashlib.sha256(app).hexdigest(), 'base64': base64.b64encode(app).decode()}}
        for k, v in kw.items():
            if k.startswith('app_'):
                d['app'][k[4:]] = v
            else:
                d[k] = v
        path = os.path.join(SHOTS, name)
        json.dump(d, open(path, 'w'))
        return path

    app = bytearray(os.urandom(150000))
    app[0x500:0x500 + len(mark)] = mark
    app = bytes(app)
    nomark = app[:0x500] + bytes(len(mark)) + app[0x500 + len(mark):]
    big = mark + bytes(0x77D4C + 1 - len(mark))
    b64 = base64.b64encode(app).decode()
    cases = [
        ('wrong-kind.wxmini', pkg_file('wrong-kind.wxmini', app, kinds=['nrf-v0.27']), 'not for your radio'),
        ('too-big.wxmini', pkg_file('too-big.wxmini', big), 'slot holds'),
        ('sha.wxmini', pkg_file('sha.wxmini', app, app_sha256='ab' * 32), 'SHA-256 differs'),
        ('no-marker.wxmini', pkg_file('no-marker.wxmini', nomark), 'does not declare the WaveX cable update mode'),
        ('truncated.wxmini', pkg_file('truncated.wxmini', app, app_base64=b64[:-8]), 'damaged'),
        ('no-core.wxmini', pkg_file('no-core.wxmini', app), "doesn't carry the known update core"),
    ]
    for name, path, want in cases:
        page.set_input_files('#pkgFile', path)
        t = wait_text(page, '#pkgOut', want, 20)
        check(want in t and 'Ready' not in page.inner_text('#fwOut') and page.is_disabled('#goBtn'),
              'refused: %s (%s)' % (name, t[:70].replace(chr(10), ' ')))
    check(page.is_disabled('#goBtn') and 'locked' in (page.get_attribute('#flashPart', 'class') or ''), 'nothing can be sent')
    page.screenshot(path=os.path.join(SHOTS, '13-refused-packages.png'), full_page=True)
    if listing:
        page.select_option('#pkgPick', listing[0]['id'])
        t = wait_text(page, '#pkgOut', 'built into this page', 20)
        check('built into this page' in t and page.is_hidden('#pkgLoad'), 'picking the built-in package again: it opens again')

    # drag-and-drop anywhere on the page: what a file is comes from its content
    page.click('#chStock')
    d = drop(page, [('my-file.wxmini', open(os.path.join(SHOTS, 'wrong-kind.wxmini'), 'rb').read())])
    t = wait_text(page, '#pkgOut', 'not for your radio', 20)
    check(d['shown'] and d['over'] and d['drop'] and not d['after'], 'a drop: the drop zone shows, then goes; the browser '
          'does not open the file')
    check('not for your radio' in t and page.eval_on_selector('#pkgPick', 'e => e.value') == 'file'
          and 'sel' in (page.get_attribute('#chWavex', 'class') or ''), 'a dropped .wxmini goes to WaveX as a file and is checked')
    drop(page, [('stock-nrfb-v0.05-hw1.7.ufw', os.urandom(504832))], '#s1')
    t = wait_text(page, '#stockMsg', 'not a stock file this installer knows', 20)
    check('not a stock file this installer knows' in t and '054bddcc' in t, 'a dropped file named like the stock file but '
          'not it: refused by its SHA-256, whatever its name')
    check(idb(page, 'get', 'nrfb-v0.05') == 'none', 'and it is not kept')
    drop(page, [('backup.json', open(os.path.join(SHOTS, 'backup.json'), 'rb').read())])
    t = wait_text(page, '#bkOut', 'practice backup', 20)
    check('practice backup' in t, 'a dropped backup goes to step 2 (a practice backup is refused in real mode)')
    page.screenshot(path=os.path.join(SHOTS, '14-dropped.png'), full_page=True)

    # kept stock files that no longer match their pin are dropped with a plain message (the real file: e2e_real_stock)
    for what, val, why in [('not bytes', 'garbage', 'it could not be read'), ('nothing', None, 'it could not be read'),
                           ('504,832 zero bytes', {'zeros': 504832}, 'its SHA-256 changed'),
                           ('1,000 bytes', {'zeros': 1000}, 'its size changed'),
                           ('a record with an odd time', 'nan', 'its SHA-256 changed')]:
        idb(page, 'put', 'nrfb-v0.05', val)
        page.reload()
        page.wait_for_timeout(300)
        t = wait_text(page, '#stockMsg', 'removed', 20)
        check('The kept stock file was removed' in t and why in t and idb(page, 'get', 'nrfb-v0.05') == 'none'
              and page.is_visible('#whereBox') and page.is_disabled('#goBtn'),
              'a kept stock file that is %s: removed with a message (%s), nothing built' % (what, why))
    page.reload()
    page.wait_for_timeout(500)
    check(page.inner_text('#stockMsg') == '' and 'Drop Baofeng' in page.inner_text('#stockMem'), 'next time: just asks for the file')
    page.screenshot(path=os.path.join(SHOTS, '15-kept-removed.png'), full_page=True)

    # changed copies of this page: a damaged built-in package, and bad ones whose SHA-256 in the page's list was
    # changed to match (so only the package checks can stop them): the same checks as a file from the computer
    if listing:
        html = open(PAGE, encoding='utf-8').read()
        pid = listing[0]['id']
        m = re.search(r'(<script id="%s" type="application/json">)(.*?)(</script>)' % pid, html, re.S)
        text = m.group(2)

        def variant(name, new_text, fix_list=True):
            h = html[:m.start(2)] + new_text + html[m.end(2):]
            if fix_list:
                h = h.replace(listing[0]['sha256'], hashlib.sha256(new_text.encode()).hexdigest(), 1)
            path = os.path.join(SHOTS, name)
            open(path, 'w', encoding='utf-8').write(h)
            return path

        pk = json.loads(text)
        raw = bytearray(base64.b64decode(pk['app']['base64']))
        raw[0x100] ^= 1
        core = dict(pk, app=dict(pk['app'], base64=base64.b64encode(bytes(raw)).decode(), sha256=hashlib.sha256(bytes(raw)).hexdigest()))
        nm = base64.b64decode(pk['app']['base64']).replace(b'WAVEX-UPDATE-MODE/1', bytes(19))
        nomark = dict(pk, app=dict(pk['app'], base64=base64.b64encode(nm).decode(), sha256=hashlib.sha256(nm).hexdigest()))
        i = text.index('"base64": "') + 20
        tampered = [
            ('damaged (one base64 character)', variant('page-damaged.html', text[:i] + ('B' if text[i] != 'B' else 'C') + text[i + 1:], False),
             "differs from the page's own SHA-256"),
            ('a changed core byte, list fixed', variant('page-core.html', json.dumps(core, indent=1)), "doesn't carry the known update core"),
            ('another kind, list fixed', variant('page-kind.html', json.dumps(dict(pk, kinds=['nrf-v0.27']), indent=1)), 'not for your radio'),
            ('a wrong app SHA-256, list fixed', variant('page-sha.html', json.dumps(dict(pk, app=dict(pk['app'], sha256='00' * 32)), indent=1)), 'SHA-256 differs'),
            ('no update-mode marker, list fixed', variant('page-mark.html', json.dumps(nomark, indent=1)), 'does not declare the WaveX cable update mode'),
        ]
        for what, path, want in tampered:
            page.goto('file://' + path)
            page.wait_for_timeout(300)
            page.click('#chWavex')
            t = wait_text(page, '#pkgOut', want, 20)
            check(want in t and page.is_disabled('#goBtn'), 'a changed page, built-in package %s: refused (%s)' % (what, t[:60].replace('\n', ' ')))
            os.remove(path)
        page.goto('file://' + PAGE)
    check(not errors, 'no page errors: ' + '; '.join(errors[:5]))
    b.close()

print('\n%d failed' % len(fails))
sys.exit(1 if fails else 0)
