// WaveX Mini / wavexradio.com: the phone page (web/phone/index.html) in headless Chrome.
//   1. its pretend radio, a tour of every tab at phone and desktop size
//   2. the real thing as far as a PC goes: a made-up navigator.bluetooth whose serial service is the radio's own link code
//      (build/phone_host: phlink.c, prog.c, proglink.c): so ble.js, proto.js, app.js and the C code talk to each other. The
//      link drops and comes back; the CPS's programming hello goes over ble.js's byte calls
//   3. browsers without Bluetooth: iPhone, Safari, Firefox
// No network, no console errors, nothing wider than the screen.   node tests/phone_page.cjs [SHOTS]
const puppeteer = require(process.env.PUPPETEER || '/opt/npm-tools/node_modules/puppeteer-core');
const { spawn } = require('child_process');
const fs = require('fs'), path = require('path');
const ROOT = path.join(__dirname, '..'), PAGE = 'file://' + path.join(ROOT, 'web/phone/index.html');
const SHOTS = process.argv[2] || path.join(ROOT, 'build/phone-page');
fs.mkdirSync(SHOTS, { recursive: true });
process.chdir(ROOT);
let pass = 0, fail = 0;
const ok = (c, m) => { if (c) pass++; else { fail++; console.log('FAIL ' + m); } };
const sleep = ms => new Promise(r => setTimeout(r, ms));

// navigator.bluetooth, its bytes going to and from the test (window.__toRadio, window.__fromRadio)
const MOCK = `(() => {
  const M = window.__ble = { picks: 0, writes: 0, biggest: 0, pairAsks: 0, reach: true };
  class C extends EventTarget { constructor(u) { super(); this.uuid = u; }
    async startNotifications() { if (M.pairAsks) { M.pairAsks--; throw new DOMException('GATT Error: Not permitted. Authentication', 'NetworkError'); } M.tx = this; M.on = true; return this; }
    async _w(v) { if (!dev.gatt.connected) throw new DOMException('GATT Server is disconnected.', 'NetworkError'); const b = Array.from(v); M.writes++; M.biggest = Math.max(M.biggest, b.length); await window.__toRadio(b); }
    writeValueWithResponse(v) { return this._w(v); } writeValueWithoutResponse(v) { return this._w(v); } }
  const cs = {};
  const svc = { async getCharacteristic(u) { return cs[u] = cs[u] || new C(u); } };
  const dev = new EventTarget(); dev.name = 'WaveX N0CALL';
  dev.gatt = { connected: false, async connect() { if (!M.reach) throw new DOMException('Bluetooth Device is no longer in range.', 'NetworkError'); this.connected = true; return this; },
    async getPrimaryService(u) { if (u !== '6e400001-b5a3-f393-e0a9-e50e24dcca9e') throw new Error('service ' + u); return svc; }, disconnect() { if (this.connected) M.drop(); } };
  M.drop = () => { dev.gatt.connected = false; M.on = false; dev.dispatchEvent(new Event('gattserverdisconnected')); };
  window.__fromRadio = b => { for (let i = 0; i < b.length; i += 20) if (M.on) { M.tx.value = new DataView(Uint8Array.from([0, 0, ...b.slice(i, i + 20)]).buffer, 2); M.tx.dispatchEvent(new Event('characteristicvaluechanged')); } };
  Object.defineProperty(navigator, 'bluetooth', { configurable: true, value: { async requestDevice(o) { M.picks++; M.asked = o; if (M.none) throw new DOMException('User cancelled the requestDevice() chooser.', 'NotFoundError'); return dev; } } });
})();`;

async function open(browser, w, h, { inject, ua, query = '' } = {}) {
  const ctx = await browser.createBrowserContext(), page = await ctx.newPage();
  await page.setViewport({ width: w, height: h, deviceScaleFactor: 2, isMobile: w < 600, hasTouch: w < 600 });
  if (ua) await page.setUserAgent(ua);
  const bad = [];
  page.on('pageerror', e => bad.push('pageerror ' + e.message));
  page.on('console', m => { if (['error', 'warning'].includes(m.type())) bad.push(m.type() + ' ' + m.text()); });
  page.on('request', r => { if (!/^(file|data|blob):/.test(r.url())) bad.push('network ' + r.url()); });
  if (inject) await page.evaluateOnNewDocument(inject);
  page.bad = bad;
  page.shot = n => page.screenshot({ path: path.join(SHOTS, n + '.png') });
  page.txt = s => page.$eval(s, e => e.innerText.trim());
  page.see = (s, re, ms = 6000) => page.waitForFunction((q, r) => { const e = document.querySelector(q); return e && !e.closest('[hidden]') && new RegExp(r).test(e.innerText); }, { timeout: ms }, s, re.source).then(() => true, () => false);
  page.tab = async n => { await page.click(`nav [data-tab=${n}]`); await sleep(80); };
  page.fits = () => page.evaluate(() => document.documentElement.scrollWidth <= innerWidth);
  page.put = async (s, t) => { await page.$eval(s, e => { e.value = ''; }); await page.type(s, t); };
  if (inject === MOCK) { const d = await ctx; page.ctx = d; }
  page.go = () => page.goto(PAGE + query);
  return page;
}

async function tour(page, tag, real) {
  ok(await page.see('#pill', real ? /Connected/ : /Pretend/), tag + ': connected');
  ok(await page.see('#freq', /146\.520/) && /SIMPLEX/.test(await page.txt('#chName')) && /84 %/.test(await page.txt('#batt')), tag + ': channel, frequency, battery');
  ok(await page.fits(), tag + ': the radio tab fits'); await page.shot(tag + '-radio');
  await page.click('#up'); ok(await page.see('#freq', /462\.550/), tag + ': channel up');
  await page.click('#up'); ok(await page.see('#split', /Receive only/) && await page.see('#chName', /NOAA 1/), tag + ': receive only');
  await page.tab('Texts'); ok(await page.see('#why', /Receive only/), tag + ': why no text can go out here'); await page.shot(tag + '-texts-refused');
  await page.put('#tIn', 'hi'); await page.click('#tSend'); ok(await page.see('#why', /Receive only/) && await page.$eval('#tIn', e => e.value) === 'hi', tag + ': a refused text stays in the box');
  await page.tab('Radio');
  await page.put('#fIn', '999'); await page.keyboard.press('Enter'); ok(await page.see('#radioMsg', /Empty channel/), tag + ': an empty channel, in the radio\'s words');
  await page.put('#fIn', '446,00625'); await page.keyboard.press('Enter'); ok(await page.see('#freq', /446\.00625/) && await page.see('#cMode', /VFO/), tag + ': a typed frequency');
  await page.put('#fIn', 'abc'); await page.keyboard.press('Enter'); ok(await page.see('#radioMsg', /A frequency like/), tag + ': nonsense is said to be'); await page.put('#fIn', '');
  await page.click('#side'); ok(await page.see('#cSide', /B/), tag + ': the other side'); await page.click('#side'); await page.see('#cSide', /A/);
  await page.put('#fIn', '1'); await page.keyboard.press('Enter'); ok(await page.see('#cMode', /CH 1/), tag + ': channel 1');
  // texts
  await page.tab('Texts');
  ok(await page.see('#chat', /TRAILHEAD/) && await page.see('#chat', /Delivered, heard there at S9/), tag + ': the texts kept, one with its report');
  await page.put('#tIn', 'Where are you – café?'); ok(await page.txt('#count') === '29', tag + ': the letters left');
  await page.click('#tSend'); ok(await page.see('#chat', /WHERE ARE YOU - CAFE\?/) && await page.see('#chat', /Sending/), tag + ': it goes out, in letters the radios have');
  await page.evaluate(() => { const t = document.querySelector('#tIn'); t.value = 'and another'; t.dispatchEvent(new Event('input')); document.querySelector('#tSend').click(); }); ok(await page.see('#why', /one is going out/), tag + ': one at a time');
  await page.shot(tag + '-texts-sending');
  ok(await page.waitForFunction(() => /CAFE\?\s*Delivered/.test(document.querySelector('#chat').innerText), { timeout: 9000 }).then(() => 1, () => 0), tag + ': delivered');
  ok(await page.see('#chat', /73[\s\S]*S9|YOU THERE|GOT IT/, 9000), tag + ': the answer');
  await page.put('#tIn', ''); await page.click('#quick button:nth-child(' + (real ? 2 : 4) + ')'); ok(await page.$eval('#tIn', e => e.value) === 'ON MY WAY', tag + ': a quick text');
  await page.put('#tIn', 'NOBODY'); await page.click('#tSend'); await page.see('#chat', /NOBODY/); await page.waitForFunction(() => [...document.querySelectorAll('.s button')].some(b => b.textContent === 'Stop')); await page.evaluate(() => [...document.querySelectorAll('.s button')].find(b => b.textContent === 'Stop').click());
  ok(await page.see('#chat', /Stopped/), tag + ': stopped'); await sleep(200); await page.shot(tag + '-texts'); ok(await page.fits(), tag + ': the texts fit');
  // setup
  await page.tab('Set'); await page.shot(tag + '-setup'); ok(await page.fits(), tag + ': setup fits');
  ok(/Set from this phone/.test(await page.txt('#clkNow')), tag + ': the clock was set by itself');
  await page.put('#cIn', 'hello'); await page.click('#cForm button'); ok(await page.see('#setMsg', /Not a call sign/), tag + ': a bad call sign: refused');
  await page.put('#cIn', 'n0call'); await page.click('#cForm button'); ok(await page.see('#setMsg', /saved/), tag + ': a good one');
  ok(await page.$eval('#posBox', e => e.hidden), tag + ': no position asked for yet');
  await page.click('#loc'); ok(await page.see('#posGrid', /FN31pr/), tag + ': the phone\'s location is shown first'); await page.shot(tag + '-position');
  await page.click('#posAprs'); await page.click('#posSet'); ok(await page.see('#posMsg', /has it/) && await page.see('#posNow', /and APRS has one too/), tag + ': put on the radio');
  await page.put('#qList input', 'at the café'); await page.click('#qForm button'); await page.see('#setMsg', /Quick texts saved/); await page.tab('Texts'); ok(await page.see('#quick', /AT THE CAFE/), tag + ': a quick text changed');
  // APRS
  await page.tab('Aprs'); await page.shot(tag + '-aprs'); await page.click('#beacon'); ok(await page.see('#aMsg', /Beacon sent/, 9000), tag + ': a beacon');
  await page.put('#aTo', 'me'); await page.click('#aForm button'); ok(await page.see('#aMsg', /To whom/), tag + ': to nobody: no');
  await page.put('#aTo', 'n0call-9'); await page.put('#aTxt', 'At the summit'); await page.click('#aForm button'); ok(await page.see('#aList', /To N0CALL-9[\s\S]*Received there/, 14000), tag + ': an APRS message and its ack');
  await sleep(150); await page.shot(tag + '-aprs-sent'); ok(await page.fits(), tag + ': APRS fits');
}

(async () => {
  const browser = await puppeteer.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', headless: 'new', args: ['--no-sandbox', '--disable-background-networking', '--disable-component-update', '--disable-sync', '--no-first-run', '--disable-gpu', '--hide-scrollbars'] });
  const GEO = `Object.defineProperty(navigator, 'geolocation', { value: { getCurrentPosition(y) { setTimeout(() => y({ coords: { latitude: 41.71463, longitude: -72.72713, accuracy: 12 } }), 50); } } });`;
  try {
    for (const [w, h, tag] of [[390, 844, 'try'], [1200, 800, 'wide']]) {
      const page = await open(browser, w, h, { inject: GEO, query: '?speed=2' });
      await page.go();
      await page.shot(tag + '-start'); ok(await page.fits(), tag + ': the start fits');
      await page.click('#try');
      await tour(page, tag, false);
      await page.click('#bye'); ok(await page.see('#start h2', /Your radio/), tag + ': disconnected, back at the start');
      ok(!page.bad.length, tag + ': no errors, no network ' + page.bad.join(' | '));
      await page.close();
    }
    // the radio's own code
    {
      const page = await open(browser, 390, 844, { inject: GEO + MOCK });
      let host, err = '';
      const boot = env => { host = spawn('build/phone_host', ['build/link_in.bin', 'build/page_out.bin'], { env: { ...process.env, WX_X: '1', WX_TOUR: '1', ...env } }); host.stdout.on('data', d => page.evaluate(b => window.__fromRadio(b), [...d]).catch(() => {})); host.stderr.on('data', d => { err += d; }); };
      boot({});
      await page.exposeFunction('__toRadio', b => { host.stdin.write(Buffer.from(b)); });
      await page.go();
      await page.evaluate(() => { window.__ble.none = true; });
      await page.click('#connect'); ok(await page.see('#startMsg', /No radio chosen/), 'none chosen: what to do'); await page.shot('radio-none');
      await page.evaluate(() => { window.__ble.none = false; window.__ble.pairAsks = 2; });
      await page.click('#connect'); ok(await page.see('#startMsg', /six digits/), 'while pairing: the six digits'); await page.shot('radio-pairing');
      ok(await page.see('#pill', /Connected/, 9000), 'the radio asks for pairing twice, then it is in');
      await tour(page, 'radio', true);
      const m = await page.evaluate(() => ({ b: window.__ble.biggest, f: JSON.stringify(window.__ble.asked) }));
      ok(m.b <= 20, 'never more than 20 bytes a packet'); ok(/6e400001/.test(m.f), 'the list asks for the serial service');
      // the link drops, the radio is away for a while, and it comes back by itself
      await page.evaluate(() => { window.__ble.reach = false; window.__ble.drop(); });
      ok(await page.see('#pill', /Reconnecting/) && await page.see('#lost', /comes back by itself/), 'dropped: it says so'); await sleep(1300); await page.shot('radio-lost');
      await page.evaluate(() => { window.__ble.reach = true; });
      ok(await page.see('#pill', /Connected/, 12000) && await page.$eval('#lost', e => e.hidden), 'and comes back');
      await page.tab('Radio'); await page.click('#mode'); ok(await page.see('#cMode', /VFO/), 'and works');
      await page.click('#bye'); await sleep(200);
      ok(!page.bad.length, 'the radio\'s own code: no errors, no network ' + page.bad.join(' | '));
      // ble.js alone, as the CPS uses it: the programming hello, a stock read, a WaveX read
      const src = fs.readFileSync('web/phone/ble.js', 'utf8').replace(/^export /gm, '');
      const r = await page.evaluate(async code => {
        const { BleLink } = new Function(code + '; return { BleLink };')();
        const l = new BleLink(); await l.connect(); await l.drain();
        await l.write(new TextEncoder().encode('PROGRAMCOLORPROU'));
        const a = await l.readBytes(1, 4000);
        await l.write([0x52, 0, 0, 0x40]); const b = await l.readBytes(68, 4000);
        await l.write([0x58, 0, 0, 0, 0, 0, 0, 0, 0, 0xCE, 0x9B].slice(0, 9).concat((() => { let c = 0; for (const x of [0x58, 0, 0, 0, 0, 0, 0, 0, 0]) { c ^= x << 8; for (let i = 0; i < 8; i++) c = c & 0x8000 ? (c << 1 ^ 0x1021) & 0xFFFF : c << 1; } return [c & 255, c >> 8]; })()));
        const c = await l.readBytes(43, 4000);
        const none = await l.readBytes(1, 200);
        await l.write([0x45]); l.disconnect();
        return [a && a[0], b && b[0], c && String.fromCharCode(...c.slice(9, 13)), none];
      }, src);
      ok(r[0] === 6 && r[1] === 0x52 && r[2] === 'WXM2' && r[3] === null, 'the CPS\'s calls over ble.js: ' + JSON.stringify(r));
      host.stdin.end(); await sleep(200);
      ok(/outside writes: 0/.test(err), 'nothing written where it may not');
      await page.close();
    }
    // browsers that can't
    for (const [tag, ua, re] of [['iphone', 'Mozilla/5.0 (iPhone; CPU iPhone OS 18_1 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.1 Mobile/15E148 Safari/604.1', /Safari can’t do this[\s\S]*Bluefy/],
      ['safari', 'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.1 Safari/605.1.15', /Safari can’t[\s\S]*Chrome/],
      ['firefox', 'Mozilla/5.0 (X11; Linux x86_64; rv:140.0) Gecko/20100101 Firefox/140.0', /Firefox can’t/]]) {
      const page = await open(browser, tag === 'iphone' ? 320 : 1000, tag === 'iphone' ? 640 : 700, { ua, inject: "Object.defineProperty(navigator, 'bluetooth', { value: undefined });" });
      await page.go();
      ok(await page.see('#nope', re) && await page.$eval('#connect', e => e.disabled) && !await page.$eval('#try', e => e.disabled), tag + ': says what to use instead'); await page.shot('no-' + tag);
      ok(await page.fits(), tag + ': fits');
      if (tag === 'iphone') { await page.click('#try'); ok(await page.see('#pill', /Pretend/), 'the pretend radio works there'); await sleep(900); await page.shot('small-radio'); ok(await page.fits(), '320 wide: fits'); await page.tab('Set'); ok(await page.fits(), '320 wide: setup fits'); }
      await page.close();
    }
  } finally { await browser.close(); }
  console.log(`${pass} ok, ${fail} FAILED; pictures in ${SHOTS}`);
  process.exit(fail ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
