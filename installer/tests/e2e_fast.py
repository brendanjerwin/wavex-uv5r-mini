#!/usr/bin/env python3
"""The page's fast update, with a stand-in radio behind navigator.serial (headless Chromium).
usage: python3 -I tests/e2e_fast.py PAGE PACKAGE.wxmini [shots]     WaveX / wavexradio.com"""
import base64, json, os, sys
from playwright.sync_api import sync_playwright
PAGE, PKG = os.path.abspath(sys.argv[1]), json.load(open(sys.argv[2]))
SHOTS = sys.argv[3] if len(sys.argv) > 3 else '/tmp/mini_fast'
os.makedirs(SHOTS, exist_ok=True)
app = base64.b64decode(PKG['app']['base64'])
BUILD = int.from_bytes(app[0x5F14:0x5F18], 'little')
RADIO = r"""(cfg) => {
  const R = window.radio = { ...cfg, inb: [], got: 0, blocks: 0, off: 0, sum: 0, commit: false, ctl: null };
  const crc = b => { let c = 0; for (const x of b) { c ^= x << 8; for (let i = 0; i < 8; i++) c = c & 0x8000 ? (c << 1 ^ 0x1021) & 0xFFFF : c << 1; } return c; };
  const say = a => { if (R.ctl) R.ctl.enqueue(Uint8Array.from(a)); };
  const ID = 'PROGRAMCOLORPROU';
  const eat = () => { for (;;) {
    const b = R.inb; if (!b.length) return;
    if (performance.now() < R.off || R.mute) { b.length = 0; return; }
    if (b[0] === 0x50) { if (b.length < 16) return; b.splice(0, 16); say([6]); continue; }
    if (b[0] === 0x45) { b.shift(); if (R.commit) { R.commit = false; R.off = performance.now() + R.install; if (!R.fails) { R.version = R.next; R.build = R.nextBuild; } } continue; }
    if (b[0] !== 0x58) { b.shift(); continue; }
    if (R.stock) { b.length = 0; return; }
    if (b.length < 9) return;
    const n = b[7] | b[8] << 8, need = 11 + (b[1] === 2 ? n : 0);
    if (b.length < need) return;
    const f = b.splice(0, need);
    if (crc(f.slice(0, -2)) !== (f[need - 2] | f[need - 1] << 8)) { say([0x15]); continue; }
    if (f[1] === 0) {
      const d = new Array(32).fill(0); [...'WXM2'].forEach((c, i) => d[i] = c.charCodeAt(0)); [...R.version].forEach((c, i) => d[4 + i] = c.charCodeAt(0));
      d[20] = R.caps; for (let i = 0; i < 4; i++) d[28 + i] = R.build >>> 8 * i & 255;
      const a = [0x58, 0, 0, 0, 0, 0, 0, 32, 0, ...d], c = crc(a); say([...a, c & 255, c >> 8]);
    } else if (f[1] === 2) { if (R.low) { say([0x15]); continue; } R.blocks++; R.got = (f[3] | f[4] << 8 | f[5] << 16) + n; say([6]); if (R.slow) { const t = performance.now(); while (performance.now() - t < R.slow); } }
    else if (f[1] === 3) { R.commit = !R.refuse; say([R.refuse ? 0x15 : 6]); }
  } };
  const port = { getInfo: () => ({ usbVendorId: 0x1A86, usbProductId: 0x7523 }), addEventListener() {}, async setSignals() {},
    async open(o) { R.baud = o.baudRate; this.readable = new ReadableStream({ start: c => { R.ctl = c; }, cancel: () => { R.ctl = null; } });
      this.writable = new WritableStream({ write: x => { if (R.baud === 115200) { for (const v of x) R.inb.push(v); setTimeout(eat, 0); } } }); },
    async close() { this.readable = null; R.ctl = null; } };
  Object.defineProperty(navigator, 'serial', { configurable: true, value: { requestPort: async () => port, getPorts: async () => [port], addEventListener() {} } });
}"""
fails = 0


def check(c, what):
    global fails
    fails += not c
    print(('ok   ' if c else 'FAIL ') + what)


def run(ctx, cfg, go=True, during=None):
    page = ctx.new_page()
    errs = []
    page.on('pageerror', lambda e: errs.append(str(e)))
    base = dict(version='0.2.7 test', build=1, caps=0x1F, next=PKG['version'], nextBuild=BUILD, install=17000)
    base.update(cfg)
    page.add_init_script('(%s)(%s)' % (RADIO, json.dumps(base)))
    page.goto('file://' + PAGE)
    page.click('#fastAsk')
    page.wait_for_function("!document.querySelector('#fastAsk').disabled", timeout=30000)
    t = page.inner_text('#fastOut')
    if go and page.is_visible('#fastGo'):
        name = page.inner_text('#fastGo')
        page.click('#fastGo')
        if during:
            during(page)
        page.wait_for_function("!document.querySelector('#ovClose').classList.contains('hidden')", timeout=200000)
        t = page.inner_text('#ovTitle') + ' | ' + page.inner_text('#ovResult') + ' | ' + name
    r = page.evaluate('({got: radio.got, blocks: radio.blocks})')
    check(not errs, 'no script errors %s' % errs)
    return page, t, r


with sync_playwright() as pw:
    b = pw.chromium.launch()
    ctx = b.new_context(viewport={'width': 1100, 'height': 900})
    n = len(app) - 0x5F00
    total = (n + 31 & ~31) + 4096 + 16

    def shot(p):
        p.wait_for_function("parseInt(document.querySelector('#ovPct').textContent) > 20")
        p.screenshot(path=SHOTS + '/2-sending.png')
        p.wait_for_function("/installing/.test(document.querySelector('#ovStage').textContent)", timeout=60000)
        p.screenshot(path=SHOTS + '/3-installing.png')
    p, t, r = run(ctx, {}, during=shot)
    check(t.startswith('Done') and 'runs WaveX Mini ' in t and r['got'] == total, 'an update: %s %s' % (t, r))
    p.screenshot(path=SHOTS + '/4-done.png')
    p.click('#ovClose')
    p.screenshot(path=SHOTS + '/5-page.png')
    p.locator('#s1').screenshot(path=SHOTS + '/6-step1.png')
    p, t, r = run(ctx, {'build': BUILD, 'version': PKG['version']}, go=False)
    check('Install again' in p.inner_text('#fastGo') and 'the version this page has' in t, 'the same version: Install again')
    p.screenshot(path=SHOTS + '/1-ready.png')
    p, t, r = run(ctx, {'version': '0.2.6 test', 'caps': 0x0F})
    check('one last time the usual way' in t and p.is_hidden('#fastGo') and not r['blocks'], '0.2.6: once more the usual way')
    p, t, r = run(ctx, {'stock': True})
    check("doesn't run WaveX yet" in t and p.is_hidden('#fastGo'), "Baofeng's own: the steps below")
    p, t, r = run(ctx, {'mute': True})
    check('did not answer' in t and p.is_hidden('#fastGo'), 'no answer: %s' % t[:60])
    p, t, r = run(ctx, {'low': True})
    check('battery may be under 20' in t and not r['blocks'], 'a low battery')
    p, t, r = run(ctx, {'refuse': True})
    check('did not take it' in t and 'Nothing was changed' in t, 'refused at the end: nothing changed')

    def stop(p):
        p.wait_for_function("radio.blocks > 20")
        p.click('#ovStop')
        check('keeps what it has' in p.inner_text('#ovStop'), 'Stop asks once more')
        p.click('#ovStop')
    p, t, r = run(ctx, {'slow': 5}, during=stop)
    check(t.startswith('Stopped') and r['got'] < total, 'stopped: %s' % t[:60])
    p, t, r = run(ctx, {'fails': True})
    check('kept the version it had' in t, 'it comes back with the old one: said so')
    b.close()
print('%d FAIL' % fails)
sys.exit(fails > 0)
