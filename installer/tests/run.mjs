// WaveX UV-5R Mini installer: tests (node tests/run.mjs). Everything runs against the made-up file and the pretend
// radio on a virtual clock, so a 12-minute update takes a second or two.
import { readFileSync, writeFileSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import { crc16, jlCrypt, areaCrypt, readUfw, make88Safe, putApp, flashDiff, sha256, resealContainer, AREA_LEN, put32 } from '../lib/ufw.js';
import { CMD, frame, FrameParser, le32, RADIO_MAX_DATA } from '../lib/frames.js';
import { runUpdate, explain, TIMING } from '../lib/update.js';
import { scramble, writeAllowed, writeBlock, hello, readBlock, riskyPayload } from '../lib/clone.js';
import { SerialLink } from '../lib/webserial.js';
import { readAll, makeBackupFile, openBackupFile, summarize, restore } from '../lib/backup.js';
import { checkPatch, applyPatch } from '../lib/patch.js';
import { KINDS, kindFor, kindOfStockSha, STOCK_HELP, HARDWARE, FIRMWARES, SUFFIXES, answersToKind } from '../lib/kinds.js';
import { SUFFIX_SOON, isSoon } from '../lib/kinds.js';
import { fastPayload, updaterOk, xFrame, buildOf, FAST_BLOCK } from '../lib/fast.js';
import { identifyStock, stockRecord, checkStored, STOCK_MAX } from '../lib/stockfile.js';
import { versionKey, compareVersions, embeddedList } from '../lib/embedded.js';
import { OPT_FORMAT, OPT_LEN, OPT_MAGIC, MAX_PAIRS, TX_HAM, TX_FULL, TX_LISTEN, HOME_NORMAL, HOME_SIMPLE, crc32, crcOk, seal, asBuilt,
  magicAt, packageOptions, parseDecl, pristine, cleanCall, appsOff, featurePairs, makeBlock, patchApp, onlyBlockDiffers,
  checkSlot } from '../lib/options.js';
import { checkImage, WAVEX_UPDATE_MARK, SYS_AT, coreCheck, coreSystemCheck } from '../lib/checks.js';
import { openPackage, makePackage, b64decode } from '../lib/wxpkg.js';
import { VClock, Endpoint } from '../lib/pipe.js';
import { SimRadio, makeExt } from '../lib/sim.js';
import { buildSynthetic, syntheticKind, prng, practiceCore } from '../lib/synth.js';

const HERE = dirname(fileURLToPath(import.meta.url));
let pass = 0, fail = 0;
const results = [];
function ok(cond, what) {
  if (cond) { pass++; results.push('ok   ' + what); } else { fail++; results.push('FAIL ' + what); console.log('FAIL ' + what); }
}
async function test(name, fn) {
  const t0 = Date.now();
  try { await fn(); } catch (e) { fail++; results.push('FAIL ' + name + ': ' + (e.stack || e)); console.log('FAIL ' + name, e); }
  console.log(`-- ${name} (${Date.now() - t0} ms)`);
}
const eq = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);

// ------------------------------------------------------------------------------------------------ basics
await test('crc and ciphers', async () => {
  ok(crc16(new TextEncoder().encode('123456789')) === 0x31C3, 'CRC-16/XMODEM check value 0x31C3');
  const b = new Uint8Array(100).map((_, i) => i * 7);
  ok(eq(jlCrypt(jlCrypt(b, 0x1234), 0x1234), b), 'JieLi cipher is its own inverse');
  ok(eq(areaCrypt(areaCrypt(b, 64), 64), b), 'area cipher is its own inverse');
  ok(eq(scramble(scramble(b)), b), 'clone scramble is its own inverse');
  ok(scramble(new Uint8Array([0, 0xFF, 0x43, 0xBC]))[0] === 0, 'scramble keeps 00 / FF / key / inverse');
});

const S = buildSynthetic({ seed: 5 });
const KIND = await syntheticKind(S);

await test('made-up file reads like a V0.05 flashable file', async () => {
  const r = readUfw(S.image);
  ok(r.ok, 'every check passes: ' + r.checks.filter(c => !c.ok).map(c => c.what).join(','));
  ok(r.files['flash.bin'].off === 0x200 && r.files['flash.bin'].len === 0x7B000, 'flash.bin at 0x200, 0x7B000 bytes');
  ok(r.files['ota.bin'].off === 0x7B200, 'ota.bin at 0x7B200');
  ok(r.appLen === 0x77D4C, 'app slot 0x77D4C');
  ok(r.area.terminal === 0, 'last-area word 0');
  ok(r.area.next && r.area.next.socAt === 0x7BE4C && r.area.next.name === 'tone', 'voice area header at 0x7BE4C');
  ok(r.vm === 0x95000, 'VM at 0x95000');
  ok(r.loader && r.loader.len === 15848, 'loader 15,848 bytes');
});

await test('0x88-safe copy changes only the word and its CRCs', async () => {
  const s = make88Safe(S.image);
  const changed = []; for (let i = 0; i < s.length; i++) if (s[i] !== S.image[i]) changed.push(i);
  const allowed = new Set([0, 1, 2, 3, 0x44, 0x45, 0x3200, 0x3201, 0x320E, 0x320F]);
  ok(changed.length > 0 && changed.every(i => allowed.has(i)), 'changed bytes: ' + changed.map(x => x.toString(16)).join(' '));
  ok(changed.includes(0x320E), 'the word at SoC 0x400E changed');
  const r = readUfw(s);
  ok(r.ok && r.area.terminal === 1, 'the copy checks out, word = 1');
  let threw = false; try { make88Safe(s); } catch (e) { threw = true; }
  ok(threw, 'an already 0x88-safe image is refused');
});

await test('putApp', async () => {
  const same = putApp(S.image, S.app);
  ok(eq(same, S.image), 'putting the same app back gives the same bytes');
  const other = buildSynthetic({ seed: 5, variant: 3 });
  const built = putApp(S.image, other.app.subarray(0, 300000));
  const r = readUfw(built);
  ok(r.ok, 'a shorter app builds and checks out');
  const d = flashDiff(built, S.image);
  ok(!d.lengthDiffers && d.addrs.every(a => (a >= 0x4100 && a < 0x7BE4C) || (a >= 0x4000 && a < 0x4004) || (a >= 0x4020 && a < 0x4024)),
    'only the app window and the CRC fields differ');
  let threw = false; try { putApp(S.image, new Uint8Array(0x77D4D)); } catch (e) { threw = true; }
  ok(threw, 'an app longer than the slot is refused');
});

await test('frames', async () => {
  const f = frame(CMD.DATA, new Uint8Array([1, 2, 3]));
  ok(f[0] === 0xAA && f[1] === 0x55 && f[2] === 4 && f[4] === 2, 'layout');
  const p = new FrameParser();
  const junk = new Uint8Array([0x00, 0xAA, 0x12, 0xFF]);
  const bad = frame(CMD.PING); bad[bad.length - 1] ^= 1;
  const stream = new Uint8Array([...junk, ...bad, ...f, ...frame(CMD.PING)]);
  const got = [];
  for (let i = 0; i < stream.length; i += 3) got.push(...p.feed(stream.subarray(i, i + 3)));
  ok(got.length === 2 && got[0].cmd === CMD.DATA && eq(got[0].data, [1, 2, 3]) && got[1].cmd === CMD.PING, 'junk, a bad frame and split chunks');
});

await test('patch format', async () => {
  const dir = join(HERE, '..', 'vendor', 'mm9pdy');
  for (const k of Object.values(KINDS)) {
    const raw = readFileSync(join(dir, k.patch.file));
    ok(await sha256(new Uint8Array(raw)) === k.patch.sha256, k.id + ': vendored patch is the pinned, unmodified file');
    const p = checkPatch(JSON.parse(raw.toString('utf8')));
    ok(p.stock['.ufw'].sha256 === k.stock.sha256 && p.stock['.ufw'].size === k.stock.size, k.id + ': patch stock = our table');
    ok(p.result['.ufw'].sha256 === k.flashable.sha256 && p.result['.ufw'].size === k.flashable.size, k.id + ': patch result = our table');
    ok(p.loader.sha256 === k.loader, k.id + ': loader hash = our table');
    const app = Uint8Array.from(Buffer.from(p.append, 'hex'));
    ok(await sha256(app.subarray(0x20, 0x20 + 15848)) === k.loader, k.id + ': appended loader hashes to the pin');
  }
  ok(kindFor('NRFB', 'V0.05', 'V1.7').id === 'nrfb-v0.05' && !kindFor('NRFB', 'V0.06', 'V1.7'), 'kind from the three answers');
  ok(kindOfStockSha(KINDS['nrf-v0.27'].stock.sha256).id === 'nrf-v0.27', 'kind from a stock hash');
  // a made-up patch through applyPatch
  const stock = S.image.slice(0, 0x7B200);
  const result = S.image;
  const patch = { name: 'baofeng-uv5rmini-firmware', format: 1, stock: { '.ufw': { sha256: await sha256(stock), size: stock.length } },
    result: { '.ufw': { sha256: await sha256(result), size: result.length } }, edits: [], truncate: stock.length,
    append: Buffer.from(result.subarray(0x7B200)).toString('hex') };
  ok(eq(await applyPatch(patch, stock), result), 'applyPatch builds the result');
  let threw = false; try { await applyPatch(patch, stock.slice(1)); } catch (e) { threw = true; }
  ok(threw, 'a wrong stock file is refused');
  const p2 = { ...patch, result: { '.ufw': { sha256: '0'.repeat(64), size: result.length } } };
  threw = false; try { await applyPatch(p2, stock); } catch (e) { threw = true; }
  ok(threw, 'a result that differs from the promise is refused');
});

await test('image checks', async () => {
  const c1 = await checkImage(S.image, KIND, S.image);
  ok(c1.ok && c1.toStock && !c1.safe88, 'the stock image passes');
  const c2 = await checkImage(make88Safe(S.image), KIND, S.image);
  ok(c2.ok && c2.toStock && c2.safe88, 'its 0x88-safe copy passes');
  const other = putApp(S.image, buildSynthetic({ seed: 5, variant: 9 }).app);
  const c3 = await checkImage(other, KIND, S.image);
  ok(!c3.ok, 'an unknown app is refused (no update mode marker)');
  const bad = S.image.slice(); bad[0x7B220 + 100] ^= 1;
  const c4 = await checkImage(bad, KIND, S.image);
  ok(!c4.ok, 'a damaged loader is refused');
  const nrf = { ...KIND, vm: 0x94000 };
  ok(!(await checkImage(S.image, nrf, S.image)).ok, 'the other flash layout is refused');
});

// ------------------------------------------------------------------------------------------------ update sessions
function rig(opts = {}) {
  const clock = new VClock();
  const [host, line] = Endpoint.pair(clock);
  const logs = [];
  const radio = new SimRadio({ clock, line, installed: opts.installed || S.image, loaders: [KIND.loader], retained: S.retained,
    log: s => logs.push(s), ...opts.radio });
  return { clock, host, radio, logs };
}
async function flash(R, image, mode = 'normal', extra = {}) {
  const trace = [];
  const p = runUpdate({ link: R.host, image, mode, log: () => {}, trace: (d, w) => trace.push([d, w]), ...extra });
  const res = await R.clock.drive(p);
  res.trace = trace;
  return res;
}
const areaOf = img => img.subarray(0x3200, 0x3200 + AREA_LEN);
const radioArea = R => R.radio.flash.subarray(0x4000, 0x7C000);

// ------------------------------------------------------------------------------------------------ WaveX packages
const MARK = new TextEncoder().encode(WAVEX_UPDATE_MARK);
const SLOT = 0x77D4C;
const PINNED_CORE = '85b3a5ec175b635cb7d9a125804b4c1a69b80a42f50c735f6cd64c7234552ba9';
function wxApp(size = 200000, seed = 41) {
  const app = new Uint8Array(size);
  const rnd = prng(seed);
  for (let i = 0; i < size; i++) app[i] = rnd() & 0xFF;
  app.set(MARK, 0x500);
  return app;
}
// an app shaped like WaveX Mini: an update core (here the practice kind's pinned one), then a system with its header;
// the WaveX marker sits in the system part
function coreSystemApp({ kind = 2, magic = 0x3153554F, layout = 4, entry = 0x01E06040, end = null, size = 200000, core = practiceCore() } = {}) {
  const app = wxApp(size);
  app.set(core, 0);
  app.fill(0, SYS_AT, SYS_AT + 64);
  const w = (o, v) => { app[o] = v & 0xFF; app[o + 1] = (v >>> 8) & 0xFF; app[o + 2] = (v >>> 16) & 0xFF; app[o + 3] = v >>> 24; };
  w(SYS_AT, magic); w(SYS_AT + 4, layout); w(SYS_AT + 8, kind); w(SYS_AT + 12, entry);
  w(SYS_AT + 16, end == null ? 0x01E00100 + size : end);
  app.set(new TextEncoder().encode('wavex-mini 0.1'), SYS_AT + 24);
  app.set(MARK, SYS_AT + 0x200);
  return app;
}
const refuseWith = async (text, kind, re, what) => {
  let msg = '';
  try { await openPackage(text, kind, SLOT); } catch (e) { msg = e.message; }
  ok(re.test(msg), what + ': ' + (msg || 'not refused').slice(0, 90));
};

await test('WaveX packages: opened and checked', async () => {
  const app = coreSystemApp();
  const good = await makePackage(app, { version: '0.1 (test)', kinds: [KIND.id], credits: 'line 1\nline 2' });
  const p = await openPackage(good, KIND, SLOT);
  ok(p.size === app.length && eq(p.app, app) && p.use88Safe === true && p.version === '0.1 (test)' && p.name === 'WaveX Mini',
    'a good package opens');
  ok(p.credits === 'line 1\nline 2', 'its credits keep their line breaks');
  ok(p.coreSystem && p.coreSha === KIND.cores[0] && p.build === 'wavex-mini 0.1', 'it carries the pinned core and a system header');
  const refuse = (text, re, what) => refuseWith(text, KIND, re, what);
  await refuse(await makePackage(app, { version: 'x', kinds: ['nrf-v0.27'] }), /not for your radio/, 'a package for another kind is refused');
  await refuse(await makePackage(app, { version: 'x', kinds: [] }), /not for your radio/, 'a package listing no radio is refused');
  const big = new Uint8Array(SLOT + 1); big.set(MARK, 0);
  await refuse(await makePackage(big, { version: 'x', kinds: [KIND.id] }), /slot holds/, 'an app bigger than the slot is refused');
  const fit = coreSystemApp({ size: SLOT, end: 0x01E52000 });      // the system still ends inside its window
  ok((await openPackage(await makePackage(fit, { version: 'x', kinds: [KIND.id] }), KIND, SLOT)).size === SLOT, 'an app filling the slot exactly opens');
  const j = JSON.parse(good); j.app.sha256 = 'ab'.repeat(32);
  await refuse(JSON.stringify(j), /SHA-256 differs/, 'a SHA-256 mismatch is refused');
  const flip = JSON.parse(good); const raw = b64decode(flip.app.base64); raw[0x6000] ^= 1;
  flip.app.base64 = Buffer.from(raw).toString('base64');
  await refuse(JSON.stringify(flip), /SHA-256 differs/, 'one changed byte in the app is refused');
  const nm = app.slice(); nm.fill(0, SYS_AT + 0x200, SYS_AT + 0x200 + MARK.length); nm.fill(0, 0x500, 0x500 + MARK.length);
  await refuse(await makePackage(nm, { version: 'x', kinds: [KIND.id] }), /cable update mode/, 'an app without the update-mode marker is refused');
  const t = JSON.parse(good); t.app.base64 = t.app.base64.slice(0, -8);
  await refuse(JSON.stringify(t), /damaged/, 'truncated base64 is refused');
  const t2 = JSON.parse(good); t2.app.base64 = t2.app.base64.slice(0, -1);
  await refuse(JSON.stringify(t2), /damaged/, 'base64 cut mid-group is refused');
  const t3 = JSON.parse(good); t3.app.base64 = t3.app.base64.replace(/^..../, '!!!!');
  await refuse(JSON.stringify(t3), /damaged/, 'base64 with foreign characters is refused');
  await refuse('{"format":"wavex-uv5rmini-backup"}', /not a WaveX Mini package/, 'another WaveX file is refused');
  await refuse('PK\u0003\u0004 not json', /not readable/, 'a non-JSON file is refused');
  const f2 = JSON.parse(good); f2.formatVersion = 2;
  await refuse(JSON.stringify(f2), /newer installer/, 'a newer package format asks for a newer installer');
  const s0 = JSON.parse(good); s0.app.size = 0;
  await refuse(JSON.stringify(s0), /no firmware size/, 'size 0 is refused');
  const u = JSON.parse(good); delete u.use88Safe;
  ok((await openPackage(JSON.stringify(u), KIND, SLOT)).use88Safe === false, 'use88Safe is off unless the package says true');
  const nasty = JSON.parse(good); nasty.name = 'Wave<script>\u0007X'; nasty.version = 'v'.repeat(200);
  const pn = await openPackage(JSON.stringify(nasty), KIND, SLOT);
  ok(!/[\u0000-\u001F]/.test(pn.name) && pn.version.length <= 40, 'package text is cleaned (no control characters, length limits)');
});

await test('WaveX packages: only a pinned update core passes', async () => {
  const CORE_MSG = /doesn't carry the known update core, so it could leave the radio without a cable update mode/;
  ok(KINDS['nrfb-v0.05'].cores.length === 1 && KINDS['nrfb-v0.05'].cores[0] === PINNED_CORE, 'NRFB V0.05 pins Open\'s NRFB core (85b3a5ec...)');
  ok(KINDS['nrfb-v0.04'].cores.length === 0 && KINDS['nrf-v0.27'].cores.length === 0, 'no core is pinned for V0.04 or V0.27 yet');
  ok(!KINDS['nrfb-v0.05'].cores.includes(KIND.cores[0]), 'the practice core is not pinned for any real kind');
  await refuseWith(await makePackage(wxApp(), { version: 'x', kinds: [KIND.id] }), KIND, CORE_MSG, 'an app without an update core is refused');
  const one = coreSystemApp(); one[0x100] ^= 1;
  await refuseWith(await makePackage(one, { version: 'x', kinds: [KIND.id] }), KIND, CORE_MSG, 'a core with one changed byte is refused');
  const pad = coreSystemApp(); pad[0x5EFF] = 0x00;
  await refuseWith(await makePackage(pad, { version: 'x', kinds: [KIND.id] }), KIND, CORE_MSG, 'a change in the core\'s padding is refused');
  const short = practiceCore().slice(0, 0x3000); short.set(MARK, 0x2800);
  await refuseWith(await makePackage(short, { version: 'x', kinds: [KIND.id] }), KIND, CORE_MSG, 'an app shorter than a core is refused');
  // the practice package can never be installed on a real radio, even when it names the real kind
  const real = KINDS['nrfb-v0.05'];
  await refuseWith(await makePackage(coreSystemApp(), { version: 'x', kinds: [real.id] }), real, CORE_MSG, 'the practice core is refused for NRFB V0.05');
  await refuseWith(await makePackage(coreSystemApp(), { version: 'x', kinds: ['nrfb-v0.04'] }), KINDS['nrfb-v0.04'], CORE_MSG, 'V0.04 (no pinned core) refuses every package');
  ok((await coreCheck(coreSystemApp(), KINDS['nrfb-v0.04'])).why === 'no update core is known for this kind of radio yet', 'and says why');
  // right before sending: checkImage repeats the core test on the image's slot
  const goodImg = make88Safe(putApp(S.image, coreSystemApp()));
  const cg = await checkImage(goodImg, KIND, S.image);
  ok(cg.ok && cg.checks.some(x => /known update core/.test(x.what) && x.ok), 'checkImage passes the pinned core and lists it');
  const badImg = make88Safe(putApp(S.image, one));
  const cb = await checkImage(badImg, KIND, S.image);
  ok(!cb.ok && cb.checks.some(x => /known update core/.test(x.what) && !x.ok), 'checkImage refuses an unknown core before sending');
  const plainImg = make88Safe(putApp(S.image, wxApp()));
  ok(!(await checkImage(plainImg, KIND, S.image)).ok, 'checkImage refuses an app with the marker but no core');
  const coreOnly = make88Safe(putApp(S.image, practiceCore().slice(0, 0x3000)));
  const co = await checkImage(coreOnly, KIND, S.image);
  ok(!co.ok && co.checks.some(x => /system header/.test(x.what) && !x.ok), 'a core with no system (padded slot) is refused by the system-header test');
  ok((await checkImage(S.image, KIND, S.image)).checks.every(x => !/update core|system header/.test(x.what)), 'stock images get no core or system-header test');
});

await test('WaveX packages on Open\'s core: the system header must fit the radio', async () => {
  const good = coreSystemApp();
  const c = coreSystemCheck(good, KIND);
  ok(c.coreSystem && c.ok && c.head.kind === 2, 'a core + system app for NRFB passes');
  const refuse = async (app, re, what) => {
    let msg = '';
    try { await openPackage(await makePackage(app, { version: 'x', kinds: [KIND.id] }), KIND, SLOT); } catch (e) { msg = e.message; }
    ok(re.test(msg) && /NO SYSTEM/.test(msg), what + ': ' + (msg || 'not refused').slice(0, 90));
  };
  await refuse(coreSystemApp({ kind: 1 }), /for kind 1, your radio needs kind 2/, 'a system built for NRF is refused on NRFB');
  await refuse(coreSystemApp({ magic: 0x12345678 }), /no system header/, 'a missing system header is refused');
  await refuse(coreSystemApp({ layout: 3 }), /layout 3/, 'another system layout is refused');
  await refuse(coreSystemApp({ entry: 0x01E00200 }), /entry .* outside/, 'an entry inside the core is refused');
  await refuse(coreSystemApp({ end: 0x01E52004 }), /end .* outside/, 'an end past the system window is refused');
  await refuse(coreSystemApp({ end: 0x01E00100 + 200000 + 4 }), /claims more bytes/, 'a system longer than the firmware is refused');
  const short = coreSystemApp().slice(0, SYS_AT + 40); short.set(MARK, SYS_AT + 8);   // core, marker, no full header
  await refuse(short, /system part is missing/, 'a core without its system is refused');
  let msg = '';
  try { await openPackage(await makePackage(good, { version: 'x', kinds: [KIND.id] }), { ...KIND, sysKind: undefined }, SLOT); } catch (e) { msg = e.message; }
  ok(/does not know which system kind/.test(msg), 'a kind without a known system kind refuses core + system apps');
  const img = make88Safe(putApp(S.image, good));
  const ci = await checkImage(img, KIND, S.image);
  ok(ci.ok && ci.checks.some(x => /system header/.test(x.what) && x.ok), 'checkImage passes the good one and says so');
  const bad = make88Safe(putApp(S.image, coreSystemApp({ kind: 1 })));
  const cb = await checkImage(bad, KIND, S.image);
  ok(!cb.ok && cb.checks.some(x => /system header/.test(x.what) && !x.ok), 'checkImage refuses a wrong-kind system before sending');
});

await test('WaveX image: putApp, 0x88-safe directory, checks, install on an affected radio', async () => {
  const app = coreSystemApp();
  const img = make88Safe(putApp(S.image, app));
  const c = await checkImage(img, KIND, S.image);
  ok(c.ok && c.safe88 && !c.toStock, 'the WaveX image passes every check (0x88-safe, not stock)');
  ok(c.checks.some(x => /update mode/.test(x.what) && /WaveX/.test(x.detail)), 'the update-mode check names WaveX');
  const d = flashDiff(img, S.image);
  const win = [[0x4100, 0x7BE4C], [0x4000, 0x4004], [0x400E, 0x4010], [0x4020, 0x4024]];
  ok(!d.lengthDiffers && d.addrs.every(a => win.some(([x, y]) => a >= x && a < y)), 'only the app window and its CRC fields differ from stock');
  const plain = putApp(S.image, app);
  ok((await checkImage(plain, KIND, S.image)).ok, 'the same image with the stock directory passes too');
  const nm = app.slice(); nm.fill(0, SYS_AT + 0x200, SYS_AT + 0x200 + MARK.length); nm.fill(0, 0x500, 0x500 + MARK.length);
  ok(!(await checkImage(make88Safe(putApp(S.image, nm)), KIND, S.image)).ok, 'without the marker checkImage refuses it as well');
  const R = rig({ radio: { affected: true } });
  R.radio.powerOn('update');
  const res = await flash(R, img);
  ok(res.outcome === 'result' && res.code === 0 && res.clean, 'an affected V0.05 radio takes it in one go: ' + res.outcome + ' ' + res.code);
  const ex = explain(res, { known88: true, safe88: true, target: 'wavex', name: 'WaveX Mini 0.1 (test)' });
  ok(ex.kind === 'done' && /WaveX Mini 0\.1 \(test\)/.test(ex.text), 'Done names WaveX Mini');
  ok(/stock firmware/.test(explain(res, { target: 'stock' }).text), 'Done for stock names stock firmware');
  ok(eq(radioArea(R), areaOf(img)), 'the radio holds exactly the WaveX image');
  const b = R.radio.bootCheck();
  ok(b.ok && b.terminal === 1, 'it starts; the directory is 0x88-safe');
  const again = explain({ ...res, code: 0x88, allServed: true, clean: true }, { known88: true, safe88: true, prior88: 3, target: 'wavex' });
  ok(again.kind === 'resume', 'a 0x88 with the safe directory never offers the fix');
});

await test('clean update', async () => {
  const R = rig();
  const target = putApp(S.image, buildSynthetic({ seed: 5, variant: 1 }).app);    // pretend firmware (not "checked")
  R.radio.powerOn('update');
  const res = await flash(R, target);
  ok(res.outcome === 'result' && res.code === 0, 'result 0: ' + JSON.stringify({ o: res.outcome, c: res.code }));
  ok(res.allServed && res.blocks === 960, 'all 960 blocks served');
  ok(eq(radioArea(R), areaOf(target)), 'the radio holds exactly the new app area');
  await R.clock.drive(R.clock.sleep(5000));
  ok(R.radio.bootCheck().ok && R.radio.state === 'normal', 'the radio starts the new firmware');
  ok(explain(res, { known88: true }).kind === 'done', 'explained as done');
  ok(res.seconds > 500 && res.seconds < 1000, 'takes about ' + Math.round(res.seconds / 60) + ' minutes at 9600');
  const answers = res.trace.filter(([d, w]) => d === 'out' && String(w).startsWith('data')).length;
  ok(answers <= 960 + 50, 'no answer sent twice needlessly (' + answers + ' data answers)');
});

await test('affected V0.05 radio: 0x88 twice, then the 0x88 fix', async () => {
  const R = rig({ radio: { affected: true } });
  R.radio.powerOn('update');
  const r1 = await flash(R, S.image);
  ok(r1.outcome === 'result' && r1.code === 0x88 && r1.allServed && r1.clean, 'a clean transfer ends in 0x88');
  ok(explain(r1, { known88: true, prior88: 0 }).kind === 'retry88', 'first time: send it again, no fix yet');
  ok(explain(r1, { known88: true, prior88: 1 }).kind === 'fix88', 'a second clean 0x88: the fix is offered');
  ok(explain(r1, { known88: false, prior88: 1 }).kind === 'resume', 'never on other kinds');
  ok(explain({ ...r1, clean: false }, { known88: true, prior88: 3 }).kind === 'resume', 'never after a transfer that re-sent blocks');
  ok(explain(r1, { known88: true, prior88: 1, safe88: true }).kind === 'resume', 'never when the safe copy itself failed');
  ok(R.radio.record, 'the radio stays in its loader');
  R.radio.powerOff(); R.radio.powerOn('none');
  const r2 = await flash(R, S.image, 'resume');
  ok(r2.outcome === 'result' && r2.code === 0x88 && r2.clean && r2.resumed, 'Continue: the same 0x88 again');
  ok(explain(r2, { known88: true, prior88: 1 }).kind === 'fix88', 'now the fix is offered');
  R.radio.powerOff(); R.radio.powerOn('none');
  const safe = make88Safe(S.image);
  const r3 = await flash(R, safe, 'resume');
  ok(r3.outcome === 'result' && r3.code === 0 && r3.resumed, 'the 0x88-safe copy goes through: ' + r3.outcome + ' ' + r3.code);
  ok(R.radio.bootCheck().ok && R.radio.bootCheck().terminal === 1, 'the radio starts; its directory is 0x88-safe');
  ok(eq(radioArea(R), areaOf(safe)), 'the radio holds the 0x88-safe image');
});

await test('0x88 fix without a power cycle (loader still waiting)', async () => {
  const R = rig({ radio: { affected: true } });
  R.radio.powerOn('update');
  await flash(R, S.image);
  const r2 = await flash(R, make88Safe(S.image), 'resume');
  ok(r2.outcome === 'result' && r2.code === 0, 'done: ' + r2.outcome + ' ' + r2.code);
});

await test('power cut half-way, then Continue', async () => {
  const R = rig({ radio: { cutAtBlock: 480 } });
  R.radio.powerOn('update');
  const r1 = await flash(R, S.image);
  ok(r1.outcome === 'quiet' && r1.erased, 'the session ends when the radio goes quiet: ' + r1.outcome);
  ok(explain(r1).kind === 'resume', 'explained: switch on with no keys, Continue');
  ok(!R.radio.bootCheck().ok, 'a half-written radio does not start');
  R.radio.powerOn('none');
  const r2 = await flash(R, S.image, 'resume');
  ok(r2.outcome === 'result' && r2.code === 0, 'Continue finishes it');
  ok(R.radio.bootCheck().ok, 'the radio starts');
});

await test('Install on a radio whose loader is waiting finds the loader', async () => {
  const R = rig({ radio: { cutAtBlock: 100 } });
  R.radio.powerOn('update');
  await flash(R, S.image);
  R.radio.powerOn('none');
  const r2 = await flash(R, S.image, 'normal');
  ok(r2.outcome === 'result' && r2.code === 0 && r2.resumed, 'normal Install also continues a waiting loader');
});

await test('a loader that starts while we ping (radio switched on late, no keys)', async () => {
  for (const helloEmpty of [true, false]) {
    const R = rig({ radio: { cutAtBlock: 300, helloEmpty } });
    R.radio.powerOn('update');
    await flash(R, S.image);
    R.clock.at(R.clock.now() + 4500, () => R.radio.powerOn('none'));   // after our 2 s listen, during the pings
    const r2 = await flash(R, S.image, 'normal');
    ok(r2.outcome === 'result' && r2.code === 0 && r2.resumed, `hello ${helloEmpty ? 'empty' : 'with 9600'}: ` + r2.outcome + ' ' + r2.code);
    ok(eq(radioArea(R), areaOf(S.image)), 'right bytes');
  }
});

await test('late request copies, split chunks, a laggy line', async () => {
  for (const [jitter, split, lag] of [[150, 0, 0], [250, 0.5, 0], [350, 0.5, 0], [60, 0.3, 120], [0, 0, 400], [120, 0.4, 900]]) {
    const R = rig();
    R.radio.line.jitter = jitter; R.radio.line.splitProb = split; R.radio.line.lag = lag; R.radio.line.rnd = prng(jitter + lag + 7);
    R.radio.powerOn('update');
    const res = await flash(R, S.image);
    const good = res.outcome === 'result' && res.code === 0 && eq(radioArea(R), areaOf(S.image));
    const safeEnd = good || (res.code !== 0 && !(res.code === 0x88 && res.clean));
    ok(safeEnd, `jitter ${jitter} split ${split} lag ${lag}: ${res.outcome} ${res.code} clean=${res.clean} dropped=${res.dropped}`);
    ok(!R.radio.stray, `jitter ${jitter} split ${split} lag ${lag}: no stray answer while the loader waited for the length echo`);
    if (lag < 500) ok(good && res.clean, `jitter ${jitter} split ${split} lag ${lag}: right bytes, clean (dropped ${res.dropped} late copies)`);
  }
});

await test('continue from where the loader stopped', async () => {
  const R = rig({ radio: { cutAtBlock: 480, resumeFromRecord: true } });
  R.radio.powerOn('update');
  const r1 = await flash(R, S.image);
  ok(r1.outcome === 'quiet' && r1.erased, 'cut');
  R.radio.powerOn('none');
  const r2 = await flash(R, S.image, 'resume');
  ok(r2.outcome === 'result' && r2.code === 0 && r2.blocks === 480 && !r2.allServed, 'Continue sends only the rest: ' + r2.blocks);
  ok(eq(radioArea(R), areaOf(S.image)) && R.radio.bootCheck().ok, 'right bytes, the radio starts');
});

await test('a loader that refuses on Continue: the radio stays in its loader', async () => {
  const R = rig({ radio: { cutAtBlock: 100 } });
  R.radio.powerOn('update');
  await flash(R, S.image);
  R.radio.vm = 0x94000;                 // now the loader's layout check fails
  R.radio.powerOn('none');
  const r2 = await flash(R, S.image, 'resume');
  const ex = explain(r2, { known88: true });
  ok(r2.outcome === 'result' && r2.code === 0x8F && r2.resumed, 'the loader refused');
  ok(ex.kind === 'refused' && ex.next === 'resume' && /stays in its loader/.test(ex.text), 'not told it starts as before: ' + ex.text.slice(0, 60));
  const ex2 = explain({ outcome: 'stopped', erased: false, resumed: true, loaderStarted: true }, {});
  ok(ex2.kind === 'resume', 'a stopped Continue session is not told "nothing erased"');
});

await test('frame parser stays in step after a bad length', async () => {
  const p = new FrameParser(RADIO_MAX_DATA);
  const bad = new Uint8Array([0xAA, 0x55, 0xF0, 0x0F, 0x02, 1, 2, 3]);       // claims 0x0FF0 bytes
  const req = frame(CMD.DATA, new Uint8Array([0, 0x32, 0, 0, 0, 2, 0, 0]));
  const got = [...p.feed(bad), ...p.feed(req), ...p.feed(req)];
  ok(got.length === 2 && got.every(f => f.cmd === CMD.DATA), 'the next requests are read at once');
});

await test('Web Serial: line errors do not end the link', async () => {
  const enc = b => new Uint8Array(b);
  let n = 0;
  // each stream gives its bytes, then fails on the next read (as a line error after data does)
  const mk = (bytes, name) => { let k = 0; return new ReadableStream({ pull(c) {
    if (k++ === 0) c.enqueue(enc(bytes)); else c.error(Object.assign(new Error(name), { name })); } }); };
  const streams = [mk([1, 2], 'BreakError'), mk([3, 4], 'FramingError'), mk([5], 'NetworkError')];
  const port = {
    get readable() { return n < streams.length ? streams[n] : null; },
    writable: new WritableStream({ write() {} }),
    async open() {}, async close() {}, async setSignals() {},
  };
  const L = new SerialLink(port);
  const orig = L.loop.bind(L);
  // count stream changes: each recoverable error moves on to the next stream
  L.onLineError = () => { n++; };
  await L.open(9600, {});
  await new Promise(r => setTimeout(r, 50));
  const got = [];
  try { for (let k = 0; k < 5; k++) { const c = await L.readChunks(50); for (const x of c) got.push(...x.bytes); } } catch (e) { got.push('error:' + e.name); }
  ok(got.slice(0, 5).join(',') === '1,2,3,4,5', 'bytes after a break and a framing error still arrive: ' + got.join(','));
  ok(got.includes('error:NetworkError'), 'a real failure still ends the link');
});

await test('restore guards: risky bytes, another radio, another model', async () => {
  const blk = new Uint8Array(64).fill(0xFF);
  blk.set([0x50, 0x64, 0x25, 0x46], 0); blk.set([...'NOW'].map(c => c.charCodeAt(0)), 20);   // W at index 22, then FF
  ok(riskyPayload(scramble(blk)) >= 0, 'a name ending in W before FF padding is caught');
  const R = cloneRig();
  const read = await R.clock.drive(readAll(R.host, { passes: 1 }));
  const want = read.image.slice(); want.set(blk, 64);
  await R.clock.drive(R.clock.sleep(3000));
  let msg = '';
  try { await R.clock.drive(restore(R.host, want)); } catch (e) { msg = e.message; }
  ok(/can't be written safely/.test(msg) && eq(R.radio.ext.subarray(64, 128), read.image.subarray(64, 128)), 'that block is refused and nothing is written');
  const other = read.image.slice(); other[0xF010] ^= 0xFF; other[20] = 0x41;
  await R.clock.drive(R.clock.sleep(3000));
  msg = ''; try { await R.clock.drive(restore(R.host, other)); } catch (e) { msg = e.message; }
  ok(/another radio/.test(msg) && R.radio.ext[20] !== 0x41, "another radio's backup needs the tick");
  await R.clock.drive(R.clock.sleep(3000));
  const r2 = await R.clock.drive(restore(R.host, other, { otherRadioOk: true }));
  ok(r2.written === 1 && R.radio.ext[20] === 0x41 && R.radio.ext[0xF010] === read.image[0xF010], 'with the tick: channels only, calibration untouched');
  await R.clock.drive(R.clock.sleep(3000));
  msg = ''; try { await R.clock.drive(restore(R.host, read.image, { expect: { f: '00', m: '00' } })); } catch (e) { msg = e.message; }
  ok(/greets differently/.test(msg), 'a backup from another model or region is refused');
});

await test('lost answers and late re-asks', async () => {
  const R = rig({ radio: { loseEvery: 37, lateEvery: 23 } });
  R.radio.powerOn('update');
  const res = await flash(R, S.image);
  ok(res.outcome === 'result' && res.code === 0, 'done despite lost answers and re-asks: ' + res.outcome + ' ' + res.code);
  ok(res.reasks > 0, 're-asked blocks: ' + res.reasks);
  ok(eq(radioArea(R), areaOf(S.image)), 'no stale answer was taken for another block');
  const crossed = res.trace.filter(([d, w]) => d === 'note' && String(w).includes('crossed')).length;
  ok(crossed > 0, 're-asks that crossed our answer were not answered (' + crossed + ')');
});

await test('a slow page (late answers)', async () => {
  const R = rig();
  let n = 0;
  const w = R.host.write.bind(R.host);
  R.host.write = async b => { if (b.length > 500 && ++n % 97 === 0) await R.clock.sleep(1300); return w(b); };
  R.radio.powerOn('update');
  const res = await flash(R, S.image);
  ok(res.outcome === 'result' && res.code === 0, 'done: ' + res.outcome + ' ' + res.code);
  ok(eq(radioArea(R), areaOf(S.image)), 'right bytes everywhere');
});

await test('refusals leave the radio as it was', async () => {
  const R = rig({ radio: { vm: 0x94000 } });                  // an NRF radio given an NRFB file
  R.radio.powerOn('update');
  const before = radioArea(R).slice();
  const res = await flash(R, S.image);
  ok(res.outcome === 'result' && res.code === 0x8F && !res.erased, 'the loader refuses with 0x8F before erasing');
  ok(explain(res).kind === 'refused', 'explained: nothing installed');
  ok(eq(radioArea(R), before) && R.radio.bootCheck().ok, 'the radio is untouched');
  const R2 = rig({ radio: { loaders: ['0'.repeat(64)] } });   // a loader the radio does not take
  R2.radio.powerOn('update');
  const r2 = await flash(R2, S.image);
  ok(r2.outcome === 'result' && r2.code === 0x8F && !r2.loaderStarted, 'the radio refuses the loader itself');
});

await test('no radio, no loader, normal mode, stop', async () => {
  const R = rig();
  const r1 = await flash(R, S.image);                         // radio off
  ok(r1.outcome === 'noradio' && !r1.loaderStarted, 'no radio: nothing happens');
  const r2 = await flash(R, S.image, 'resume');
  ok(r2.outcome === 'noloader', 'resume with no waiting loader');
  R.radio.powerOn('none');                                     // radio at its normal screen
  R.host.setBaud(9600);
  const r3 = await flash(R, S.image);
  ok(r3.outcome === 'noradio' && R.radio.bootCheck().ok, 'a radio at its normal screen ignores the pings');
  const R4 = rig();
  R4.radio.powerOn('update');
  const stop = { requested: false };
  setTimeout(() => {}, 0);
  const p = runUpdate({ link: R4.host, image: S.image, stop, progress: i => { if (i.stage === 'write' && i.blocks === 200) stop.requested = true; } });
  const r4 = await R4.clock.drive(p);
  ok(r4.outcome === 'stopped' && r4.erased && explain(r4).kind === 'resume', 'Stop part-way says how to continue');
});

await test('the length must be 0x78000', async () => {
  const R = rig();
  R.radio.powerOn('update');
  const res = await flash(R, S.image, 'normal', { expectLength: 0x79000 });
  ok(res.outcome === 'badlength' && !res.erased && R.radio.bootCheck().ok, 'an unexpected length is not echoed; nothing erased');
});

// ------------------------------------------------------------------------------------------------ the stock file, kept
await test('stock file: known by its pin, kept, checked again when used', async () => {
  const other = buildSynthetic({ seed: 6 }).image;
  const A = { id: 'kind-a', label: 'A', stock: { file: 'a.ufw', size: S.image.length, sha256: await sha256(S.image) } };
  const B = { id: 'kind-b', label: 'B', stock: { file: 'b.ufw', size: other.length, sha256: await sha256(other) } };
  const kinds = { [A.id]: A, [B.id]: B };
  ok((await identifyStock(S.image, kinds)).kind === A, 'a file is known by its SHA-256 (kind A)');
  ok((await identifyStock(other, kinds)).kind === B, 'another file: kind B (the name plays no part)');
  const one = S.image.slice(); one[0x5000] ^= 1;
  const r1 = await identifyStock(one, kinds);
  ok(r1.kind === null && r1.sha.length === 64, 'one changed byte: no kind');
  ok((await identifyStock(S.image.slice(0, -1), kinds)).kind === null, 'one byte short: no kind');
  ok((await identifyStock(new Uint8Array(0), kinds)).kind === null && (await identifyStock(new Uint8Array(STOCK_MAX + 1), kinds)).kind === null,
    'empty or too big: no kind');
  ok((await identifyStock('not bytes', kinds)).kind === null, 'not bytes: no kind');
  ok((await identifyStock(S.image)).kind === null, 'the made-up file is no real kind\'s stock file');
  const rnd = new Uint8Array(KINDS['nrfb-v0.05'].stock.size); const rg = prng(3); for (let i = 0; i < rnd.length; i++) rnd[i] = rg() & 0xFF;
  ok((await identifyStock(rnd)).kind === null, 'random bytes of a real stock file\'s size: no kind');
  const rec = stockRecord(S.image, 'my copy.ufw', A, await sha256(S.image), 1234);
  ok(rec.kind === 'kind-a' && rec.name === 'my copy.ufw' && rec.at === 1234 && rec.size === S.image.length && rec.v === 2,
    'the record keeps kind, name, time, size');
  ok(rec.bytes !== S.image && eq(rec.bytes, S.image), 'the record holds its own copy of the bytes');
  const back = structuredClone(rec);                           // what IndexedDB gives back
  const c = await checkStored(back, A);
  ok(c.ok && eq(c.bytes, S.image) && c.name === 'my copy.ufw' && c.at === 1234, 'a kept record checks out against its pin');
  ok((await checkStored({ bytes: S.image.buffer.slice(0) }, A)).ok, 'bytes kept as an ArrayBuffer check out too');
  ok((await checkStored({ bytes: S.image, name: 'old' }, A)).ok, 'a record from installer 0.2 ({ bytes, name, at }) checks out');
  const flip = structuredClone(rec); flip.bytes[0x6000] ^= 0x40;
  const cf = await checkStored(flip, A);
  ok(!cf.ok && cf.why === 'its SHA-256 changed', 'one changed byte in the kept file: refused (' + cf.why + ')');
  const cut = structuredClone(rec); cut.bytes = cut.bytes.slice(0, 1000);
  ok((await checkStored(cut, A)).why === 'its size changed', 'a cut kept file: refused (its size changed)');
  const wrong = stockRecord(other, 'b.ufw', B, await sha256(other));
  ok(!(await checkStored(wrong, A)).ok, 'another kind\'s stock file kept under this kind: refused');
  for (const [what, bad] of [['null', null], ['a number', 7], ['a string', 'x'], ['no bytes', { name: 'x' }],
    ['bytes as text', { bytes: 'AAAA' }], ['bytes as an array', { bytes: Array.from(S.image) }]]) {
    const cb = await checkStored(bad, A);
    ok(!cb.ok && cb.why === 'it could not be read', 'a damaged record (' + what + '): refused');
  }
  ok((await checkStored({ bytes: S.image, name: 5, at: 'x' }, A)).name === 'a.ufw', 'a record without a usable name gets the kind\'s file name');
});

// ------------------------------------------------------------------------------------------------ built-in packages
await test('built-in packages: version order, the list, "(latest)"', async () => {
  ok(JSON.stringify(versionKey('0.1.1b (test)')) === '[[0,""],[1,""],[1,"b"]]', 'versionKey("0.1.1b (test)")');
  const order = ['0.1 (test)', '0.1.1 (test)', '0.1.1b (test)', '0.1.2', '0.2 (test)', '0.10', '1.0'];
  let sorted = true;
  for (let i = 1; i < order.length; i++) sorted = sorted && compareVersions(order[i], order[i - 1]) > 0 && compareVersions(order[i - 1], order[i]) < 0;
  ok(sorted, 'versions in order: ' + order.join(' < '));
  ok(compareVersions('0.1.1b (test)', '0.1.1b') === 0 && compareVersions('x', '') === 0, 'the same number compares equal');
  const H = c => c.repeat(64);
  const list = embeddedList([
    { id: 'wxpkg-1', sha256: H('a'), name: 'WaveX Mini', version: '0.1 (test)', kinds: ['nrfb-v0.05'] },
    { id: 'wxpkg-2', sha256: H('b'), name: 'WaveX Mini', version: '0.1.1b (test)', kinds: ['nrfb-v0.05'] },
    { id: 'wxpkg-3', sha256: H('c'), name: 'Wave\u0007X Mini', version: '0.1.1 (test)', kinds: ['nrfb-v0.05'] },
    { id: 'other', sha256: H('d'), name: 'x', version: '9' },                 // not a package element
    { id: 'wxpkg-4', sha256: 'zz', name: 'x', version: '9' },                 // no SHA-256
    { id: 'wxpkg-2', sha256: H('e'), name: 'x', version: '8' },               // the same element twice
    null, 'x',
  ]);
  ok(list.length === 3, 'malformed entries are left out (' + list.length + ' kept)');
  ok(list.map(e => e.version).join(' | ') === '0.1.1b (test) | 0.1.1 (test) | 0.1 (test)', 'newest first');
  ok(list[0].latest && !list[1].latest && list[0].label === 'WaveX Mini 0.1.1b (test) (latest)', 'the newest says "(latest)": ' + list[0].label);
  ok(list[1].label === 'WaveX Mini 0.1.1 (test)', 'text is cleaned (no control characters): ' + list[1].label);
  ok(embeddedList(undefined).length === 0 && embeddedList({}).length === 0, 'no list: nothing built in');
});

// ------------------------------------------------------------------------------------------------ where to get the stock file
await test('"Where do I get it?": one link, to Open UV-5R Mini\'s project page; no file host', async () => {
  const u = new URL(STOCK_HELP.url);
  ok(u.protocol === 'https:' && u.hostname === 'github.com' && u.pathname === '/MegaTheLEGEND/Open-UV5R-Mini' &&
    u.hash === '#which-radio' && !u.search && !u.username, 'the help link is the project page, section "Which radio": ' + STOCK_HELP.url);
  ok(!/https?:\/\//.test(JSON.stringify(KINDS)), 'the kinds table holds no links at all (no mirror or download link)');
  ok(Object.values(KINDS).every(k => Number.isInteger(k.stock.size) && /^[0-9a-f]{64}$/.test(k.stock.sha256)),
    'every kind has its exact size and SHA-256 for the box');
  ok(KINDS['nrf-v0.27'].stock.size === 504832 && KINDS['nrfb-v0.04'].stock.size === 520192 && KINDS['nrfb-v0.05'].stock.size === 504832,
    'sizes: NRF V0.27 504,832 B, NRFB V0.04 520,192 B, NRFB V0.05 504,832 B');
});

// ------------------------------------------------------------------------------------------------ step 1: the three answers
await test('step 1: every combination of the three answers', async () => {
  const seen = [];
  for (const hw of ['V1.7', 'V1.0']) {
    for (const fw of ['V0.27', 'V0.04', 'V0.05', 'V0.26']) {
      for (const sx of ['NRF', 'NRFB']) {
        const r = answersToKind(hw, fw, sx);
        const offered = FIRMWARES[hw].some(f => f.id === fw);
        const fam = offered ? FIRMWARES[hw].find(f => f.id === fw).suffix : '';
        const want = !offered ? 'not offered' : fam !== sx ? 'contradiction' : (kindFor(sx, fw, hw) ? kindFor(sx, fw, hw).id : 'no pin');
        const got = !r.done && !r.problem ? 'not offered' : r.problem ? 'contradiction' : r.kind ? r.kind.id : 'no pin';
        seen.push(`${hw} ${fw} ${sx}: ${got}`);
        ok(got === want && r.keys === (hw === 'V1.0' ? 'PTT-B' : 'PTT-A'), `${hw} ${fw} ${sx} -> ${got}, update keys ${r.keys} + the side key`);
        if (r.problem) ok(r.problem.includes(`Firmware ${fw} is on ${fam} radios`) && r.problem.includes(`5RMINI ${sx}`), `  the contradiction is said in plain words`);
      }
    }
  }
  ok(seen.filter(x => / nrf/.test(x)).join(' | ') === 'V1.7 V0.27 NRF: nrf-v0.27 | V1.7 V0.04 NRFB: nrfb-v0.04 | V1.7 V0.05 NRFB: nrfb-v0.05',
    'exactly three combinations name a pinned kind: ' + seen.filter(x => / nrf/.test(x)).join(', '));
  ok(answersToKind('V1.0', 'V0.26', 'NRF').done && !answersToKind('V1.0', 'V0.26', 'NRF').kind, 'V1.0 with V0.26: answered, but no stock pin: nothing is sent');
  ok(answersToKind('', 'V0.05', 'NRFB').done === false && answersToKind('V1.7', '', 'NRFB').done === false &&
    answersToKind('V1.7', 'V0.05', '').done === false, 'a missing answer: not done, no kind');
  ok(Object.values(KINDS).every(k => k.keys === 'PTT-A'), 'every pinned kind (all hardware V1.7) updates with PTT-A + the side key');
  ok(HARDWARE.map(h => h.id + ' ' + h.note).join(', ') === 'V1.7 tested, V1.0 ' && SUFFIXES.join() === 'NRF,NRFB',
    'the questions: V1.7 tested / V1.0; NRF / NRFB');
  ok(FIRMWARES['V1.7'].map(f => f.id).join() === 'V0.27,V0.04,V0.05' && FIRMWARES['V1.0'].map(f => f.id).join() === 'V0.27,V0.26',
    'the versions follow the hardware: V1.7 V0.27/V0.04/V0.05, V1.0 V0.27/V0.26');
});

// ------------------------------------------------------------------------------------------------ build options (WAVEX-OPTIONS/1)
const OPT_AT = SYS_AT + 0x2000;                    // a 4-byte aligned place in the made-up system part
const FEATS = [
  { id: 1, name: 'Dual watch', group: 'Receive', values: [['Off', 0], ['On', 1]], default: 1, note: 'both sides' },
  { id: 3, name: 'Key beep', group: 'Display', values: [['Off', 0], ['Quiet', 1], ['Loud', 2]], default: 1 },
  { id: 8, name: 'Text receipts', group: 'Text', values: [['Off', 0], ['On', 1]], default: 0, sends: true, note: 'a receipt' },
  { id: 200, name: 'Fast scan', group: 'Receive', values: [['Off', 0], ['On', 1]], default: 0, experimental: true },
];
const DECL = { format: OPT_FORMAT, txRangeDefault: TX_HAM, apps: [
  { id: 0, name: 'Text', group: 'Radio', usual: true }, { id: 3, name: 'CW beacon', group: 'Radio', usual: false },
  { id: 9, name: 'Direction finder', group: 'Tools', usual: false }, { id: 100, name: 'Games', group: 'Fun', usual: false }],
  features: FEATS };
function optApp(at = OPT_AT, block = asBuilt()) { const a = coreSystemApp(); if (block) a.set(block, at); return a; }
const u32le = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;

await test('build options: the 128-byte block, finding it, what a package offers', async () => {
  ok(crc32(new TextEncoder().encode('123456789')) === 0xCBF43926, 'CRC-32 is zlib\'s (check value 0xCBF43926)');
  ok(OPT_LEN === 128 && MAX_PAIRS === 38, 'the block is 128 bytes, with room for 38 feature pairs');
  ok(OPT_MAGIC.length === 16 && OPT_MAGIC[15] === 0 && new TextDecoder().decode(OPT_MAGIC.subarray(0, 15)) === 'WAVEX-OPTIONS/1', 'the magic: WAVEX-OPTIONS/1 and a zero byte');
  const ab = asBuilt();
  ok(ab[16] === 0 && ab[17] === 0xFF && ab[18] === 0xFF && ab.subarray(19, 124).every(x => x === 0) && crc32(ab, 0, 124) === u32le(ab, 124),
    'as built: set 0, 0xFF tx_range and home, zeros to 123, the CRC-32 of 0-123 at 124');
  ok(pristine(ab) && crcOk(ab), 'it is as built, its CRC right');
  const app = optApp();
  ok(magicAt(app).length === 1 && magicAt(app)[0] === OPT_AT, 'the magic is found once, where it was put');
  const o = packageOptions(app, DECL);
  ok(o.state === 'ok' && o.off === OPT_AT && o.txRangeDefault === TX_HAM && o.apps.length === 4 && o.features.length === 4, 'a block and a list: options offered');
  ok(o.features[0].toggle && !o.features[1].toggle && o.features[2].sends && o.features[3].experimental, 'Off/On is a switch, three values a dropdown; sends and experimental kept');
  ok(packageOptions(coreSystemApp(), undefined).state === 'none', 'no block and no list: no options in this version');
  const why = (a, d) => { const r = packageOptions(a, d); return r.state === 'unusable' ? r.why : r.state; };
  ok(/carries no options block/.test(why(coreSystemApp(), DECL)), 'a list but no block (missing block): unusable');
  ok(/does not list its options/.test(why(app, undefined)), 'a block but no list: unusable (the installer never guesses ids)');
  const twice = optApp(); twice.set(asBuilt(), OPT_AT + 0x400);
  ok(/there 2 times/.test(why(twice, DECL)), 'the magic twice (duplicate magic): unusable');
  ok(/4-byte aligned/.test(why(optApp(OPT_AT + 2), DECL)), 'a block off its 4-byte alignment: unusable');
  const inCore = coreSystemApp(); inCore.set(asBuilt(), 0x1000);
  ok(/system part/.test(why(inCore, DECL)), 'a block in the core part: unusable');
  const inHead = coreSystemApp(); inHead.set(asBuilt(), SYS_AT + 32);
  ok(/system part/.test(why(inHead, DECL)), 'a block over the system header: unusable');
  const tail = coreSystemApp({ end: 0x01E00100 + 190000 }); tail.set(asBuilt(), 190000 - 64);   // the system ends before the app
  ok(/system part/.test(why(tail, DECL)), 'a block running past the system\'s end: unusable');
  const badCrc = asBuilt(); badCrc[125] ^= 1;
  ok(/CRC-32 is wrong/.test(why(optApp(OPT_AT, badCrc), DECL)), 'a wrong CRC as built: unusable');
  const set1 = asBuilt(); set1[16] = 1; seal(set1);
  ok(/not as the build leaves it/.test(why(optApp(OPT_AT, set1), DECL)), 'a block not as built (set 1, valid CRC): unusable');
  const pair = asBuilt(); pair[30] = 1; pair[48] = 1; pair[49] = 0; seal(pair);
  ok(/not as the build leaves it/.test(why(optApp(OPT_AT, pair), DECL)), 'a block that already holds a feature pair: unusable');
  ok(/newer kind/.test(why(app, { ...DECL, format: 'WAVEX-OPTIONS/2' })), 'a newer options format: unusable, get the latest installer');
  ok(/TX range default/.test(why(app, { ...DECL, txRangeDefault: 2 })), 'a TX range default other than 0 or 1: unusable');
  for (const [what, apps] of [['an id twice', [{ id: 1, name: 'A', usual: true }, { id: 1, name: 'B', usual: true }]],
    ['an id past 127', [{ id: 128, name: 'A', usual: true }]], ['a negative id', [{ id: -1, name: 'A', usual: true }]],
    ['no name', [{ id: 1, name: '', usual: true }]], ['usual not true or false', [{ id: 1, name: 'A', usual: 1 }]],
    ['not a list', 'x']]) {
    ok(/app list is not readable/.test(why(app, { ...DECL, apps })), 'an app list with ' + what + ': unusable');
  }
  const F = (x) => ({ ...DECL, features: [{ id: 1, name: 'A', values: [['Off', 0], ['On', 1]], default: 0, ...x }] });
  for (const [what, d] of [['an id twice', { ...DECL, features: [FEATS[0], { ...FEATS[1], id: 1 }] }],
    ['an id past 255', F({ id: 256 })], ['no name', F({ name: '' })], ['one value', F({ values: [['Off', 0]] })],
    ['a value past 255', F({ values: [['Off', 0], ['On', 256]] })], ['a value twice', F({ values: [['Off', 0], ['On', 0]] })],
    ['a label twice', F({ values: [['Off', 0], ['Off', 1]] })], ['a default not among the values', F({ default: 5 })],
    ['experimental not true or false', F({ experimental: 'yes' })], ['not a list', { ...DECL, features: {} }]]) {
    ok(/feature list is not readable/.test(why(app, d)), 'a feature list with ' + what + ': unusable');
  }
  ok(/transmits by itself but doesn't start Off/.test(why(app, F({ sends: true, default: 1 }))), 'a feature that transmits by itself starting On: unusable');
  ok(/transmits by itself/.test(why(app, F({ sends: true, values: [['Quiet', 0], ['Loud', 1]], default: 0 }))), 'one with no Off value: unusable');
  ok(packageOptions(app, { ...DECL, features: undefined }).features.length === 0, 'no feature list: no features, the rest offered');
  const p = parseDecl({ ...DECL, apps: [{ id: 2, name: 'Te\u0007xt', usual: true }] });
  ok(p.ok && p.apps[0].name === 'Text' && p.apps[0].group === 'Apps', 'names are cleaned; a missing group is "Apps"');
});

await test('build options: the block for a choice, feature pairs', async () => {
  const o = packageOptions(optApp(), DECL);
  const base = { tx: TX_HAM, home: HOME_NORMAL, call: '', off: [], feat: {} };
  ok(makeBlock(base, o) === null, 'the version\'s defaults: nothing to patch (the block stays as built)');
  ok(makeBlock({ ...base, feat: { 1: 1, 3: 1, 8: 0, 200: 0 } }, o) === null, 'every feature at its default: still nothing to patch');
  const b = makeBlock({ tx: TX_LISTEN, home: HOME_SIMPLE, call: 'kk7abc/p', off: appsOff(o.apps, 'usual'), feat: { 1: 0, 3: 2, 8: 1, 200: 0 } }, o);
  ok(eq(b.subarray(0, 16), OPT_MAGIC) && b[16] === 1, 'magic, set 1');
  ok(b[17] === TX_LISTEN && b[18] === HOME_SIMPLE && b[19] === 0, 'tx_range 2 (Listen only), home 1 (simple), reserved 0');
  ok(new TextDecoder().decode(b.subarray(20, 28)) === 'KK7ABC/P' && b[28] === 0 && b[29] === 0, 'the call sign upper-cased and zero-padded');
  ok(b[30] === 3 && b[31] === 0, 'count 3 (the features that differ from their defaults), reserved 0');
  ok(b[32] === 0x08 && b[33] === 0x02 && b[32 + 12] === 0x10 && b.subarray(34, 44).every(x => x === 0) && b.subarray(45, 48).every(x => x === 0),
    'apps_off: ids 3, 9 and 100 (byte n / 8, bit n % 8), nothing else');
  ok(eq(b.subarray(48, 54), new Uint8Array([1, 0, 3, 2, 8, 1])) && b.subarray(54, 124).every(x => x === 0),
    'the pairs (1,0) (3,2) (8,1) in list order, the rest zero; Fast scan at its default is left out');
  ok(crc32(b, 0, 124) === u32le(b, 124), 'crc32 of bytes 0-123 at 124, little-endian');
  const tx = makeBlock({ ...base, tx: TX_FULL }, o);
  ok(tx[17] === TX_FULL && tx[18] === 0xFF && tx[30] === 0 && tx.subarray(20, 124).every(x => x === 0), 'only the TX range chosen: tx_range 1 (Full), home 0xFF');
  const full = packageOptions(optApp(), { ...DECL, txRangeDefault: TX_FULL });
  ok(makeBlock({ ...base, tx: TX_FULL }, full) === null && makeBlock(base, full)[17] === TX_HAM, 'a build whose default is Full: Full is the default, Ham + GMRS a choice');
  ok(JSON.stringify(featurePairs(o.features, { 200: 1 })) === '[[200,1]]', 'an experimental switch turned on: one pair');
  let threw = ''; try { featurePairs(o.features, { 3: 7 }); } catch (e) { threw = e.message; }
  ok(/has no value 7/.test(threw), 'a value the feature doesn\'t offer never makes a pair');
  threw = ''; try { featurePairs(o.features, { 42: 1 }); } catch (e) { threw = e.message; }
  ok(/feature id the package does not list/.test(threw), 'an id the package doesn\'t list never makes a pair');
  const many = Array.from({ length: 40 }, (_, i) => ({ id: i, name: 'F' + i, values: [['Off', 0], ['On', 1]], default: 0 }));
  const om = packageOptions(optApp(), { ...DECL, features: many });
  threw = ''; try { makeBlock({ ...base, feat: Object.fromEntries(many.map(f => [f.id, 1])) }, om); } catch (e) { threw = e.message; }
  ok(/At most 38 feature changes/.test(threw), '40 feature changes: refused (38 fit)');
  const b38 = makeBlock({ ...base, feat: Object.fromEntries(many.slice(0, 38).map(f => [f.id, 1])) }, om);
  ok(b38[30] === 38 && b38[48 + 2 * 37] === 37 && b38[48 + 2 * 37 + 1] === 1 && crcOk(b38), '38 feature changes fill the pairs exactly');
  ok(eq(appsOff(o.apps, 'all'), []) && eq(appsOff(o.apps, 'usual'), [3, 9, 100]) && eq(appsOff(o.apps, 'pick', new Set([0, 9])), [3, 100]),
    'All hides none, the usual ones hide the rest, Pick hides what is not ticked');
  for (const [c, good] of [['', true], ['k7abc', true], ['VE7/K7ABC', true], ['K7 ABC', false], ['K7ABC-1', false], ['ABCDEFGHIJK', false], ['Ä1', false]]) {
    ok(cleanCall(c).ok === good, `call sign "${c}": ${good ? 'taken' : 'refused'}`);
  }
  threw = ''; try { makeBlock({ ...base, call: 'bad call' }, o); } catch (e) { threw = e.message; }
  ok(/call sign can't be used/.test(threw), 'a bad call sign never makes a block');
  threw = ''; try { makeBlock({ ...base, off: [55] }, o); } catch (e) { threw = e.message; }
  ok(/app id the package does not list/.test(threw), 'an app id the package does not list never makes a block');
});

await test('build options: patching, only the block may change, checked again before sending', async () => {
  const app = optApp();
  const o = packageOptions(app, DECL);
  const block = makeBlock({ tx: TX_FULL, home: HOME_SIMPLE, call: 'N0CALL', off: [3], feat: { 8: 1 } }, o);
  const p = patchApp(app, o.off, block);
  ok(p.ok && p.app !== app && eq(p.app.subarray(o.off, o.off + 128), block), 'the block is patched into a copy');
  ok(eq(app.subarray(o.off, o.off + 128), asBuilt()), 'the verified app itself is unchanged');
  ok(onlyBlockDiffers(app, p.app, o.off), 'only the 128 block bytes differ');
  ok(await sha256(p.app.subarray(0, SYS_AT)) === await sha256(app.subarray(0, SYS_AT)), 'the pinned core is the same');
  const wrong = block.slice(); wrong[127] ^= 1;
  ok(!patchApp(app, o.off, wrong).ok && /CRC-32 is wrong/.test(patchApp(app, o.off, wrong).why), 'a block with a wrong CRC is not patched');
  ok(!patchApp(app, o.off + 2, block).ok, 'a block at an unaligned place is not patched');
  ok(!patchApp(app, 0x100, block).ok, 'a block in the core part is not patched');
  const moved = block.slice(); moved.set(new TextEncoder().encode('X'), 0);
  ok(!patchApp(app, o.off, moved).ok, 'a block without its magic is not patched');
  // the only-block-changed rule
  const other = p.app.slice(); other[o.off + 128] ^= 1;
  ok(!onlyBlockDiffers(app, other, o.off), 'a changed byte just past the block breaks the rule');
  const before = p.app.slice(); before[o.off - 1] ^= 1;
  ok(!onlyBlockDiffers(app, before, o.off), 'a changed byte just before the block breaks the rule');
  ok(!onlyBlockDiffers(app, p.app.slice(0, -4), o.off), 'another length breaks the rule');
  // the slot as it will be sent: putApp pads with 0xFF
  const slotOf = a => { const s = new Uint8Array(SLOT).fill(0xFF); s.set(a); return s; };
  ok(checkSlot(slotOf(app), app).ok && !checkSlot(slotOf(app), app).patched, 'unpatched: the slot is the package byte for byte');
  ok(checkSlot(slotOf(p.app), app, o.off).ok && checkSlot(slotOf(p.app), app, o.off).patched, 'patched: only the options block differs, its CRC right');
  ok(!checkSlot(slotOf(p.app), app).ok, 'a patched slot is refused when the package has no options block');
  ok(/outside the options block/.test(checkSlot(slotOf(other), app, o.off).why), 'a byte outside the block: refused before sending');
  const badSlot = slotOf(p.app); badSlot[o.off + 125] ^= 1;
  ok(/CRC-32 is wrong/.test(checkSlot(badSlot, app, o.off).why), 'a block whose CRC went wrong: refused before sending');
  const tailSlot = slotOf(app); tailSlot[SLOT - 1] = 0;
  ok(/past the package/.test(checkSlot(tailSlot, app).why), 'bytes in the padding past the package: refused');
  // all the way: package, patch, image, every check, an affected pretend radio
  const pkg = await openPackage(await makePackage(app, { version: '0.2', kinds: [KIND.id], options: DECL }), KIND, SLOT);
  ok(pkg.options.state === 'ok' && pkg.options.off === OPT_AT && pkg.options.features.length === 4, 'openPackage reports the options the package offers');
  ok((await openPackage(await makePackage(coreSystemApp(), { version: '0.2', kinds: [KIND.id] }), KIND, SLOT)).options.state === 'none',
    'a package without options: "none", and it opens as before');
  const twice = optApp(); twice.set(asBuilt(), OPT_AT + 0x400);
  const pt = await openPackage(await makePackage(twice, { version: '0.2', kinds: [KIND.id], options: DECL }), KIND, SLOT);
  ok(pt.options.state === 'unusable', 'a package with its block twice still opens (it installs as it is), without options');
  const img = make88Safe(putApp(S.image, p.app));
  const c = await checkImage(img, KIND, S.image);
  ok(c.ok && checkSlot(readUfw(img).app, app, o.off).ok, 'the patched image passes every check, and the slot check');
  const R = rig({ radio: { affected: true } });
  R.radio.powerOn('update');
  const res = await flash(R, img);
  ok(res.outcome === 'result' && res.code === 0 && eq(radioArea(R), areaOf(img)), 'an affected pretend radio takes the patched image in one go');
  ok(eq(readUfw(img).app.subarray(o.off, o.off + 128), block), 'and the radio\'s app holds the options block as chosen');
});

// ------------------------------------------------------------------------------------------------ the build's package check
await test('build: tools/check_packages.mjs refuses what the page would refuse', async () => {
  const dir = mkdtempSync(join(tmpdir(), 'wx-pkgcheck-'));
  const tool = join(HERE, '..', 'tools', 'check_packages.mjs');
  const run = (...files) => {
    try { return { code: 0, out: execFileSync('node', [tool, ...files], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }) }; }
    catch (e) { return { code: e.status, out: String(e.stderr || '') }; }
  };
  try {
    const write = (name, text) => { const f = join(dir, name); writeFileSync(f, text); return f; };
    const practice = write('practice.wxmini', await makePackage(coreSystemApp(), { version: '0.1 (test)', kinds: ['nrfb-v0.05'] }));
    let r = run(practice);
    ok(r.code === 1 && /refused for nrfb-v0\.05: This firmware doesn't carry the known update core/.test(r.out), 'a package on the practice core is refused for NRFB V0.05');
    r = run(write('unknown.wxmini', await makePackage(coreSystemApp(), { version: 'x', kinds: ['nrfb-v9.99'] })));
    ok(r.code === 1 && /names a kind this installer doesn't know/.test(r.out), 'a package for an unknown kind is refused');
    r = run(write('nokind.wxmini', await makePackage(coreSystemApp(), { version: 'x', kinds: [] })));
    ok(r.code === 1 && /doesn't know \(null\)/.test(r.out), 'a package naming no kind is refused');
    r = run(write('text.wxmini', 'not json'));
    ok(r.code === 1, 'a file that is not a package is refused');
    ok(run().code === 2, 'no file: usage');
  } finally { rmSync(dir, { recursive: true, force: true }); }
});

// ------------------------------------------------------------------------------------------------ backup / restore
function cloneRig() {
  const clock = new VClock();
  const [host, line] = Endpoint.pair(clock);
  host.setBaud(115200);
  const radio = new SimRadio({ clock, line, installed: S.image, loaders: [KIND.loader], retained: S.retained });
  radio.powerOn('none');
  return { clock, host, radio };
}

await test('backup reads 64 KB twice', async () => {
  const R = cloneRig();
  const read = await R.clock.drive(readAll(R.host));
  ok(read.identical && eq(read.image, R.radio.ext), 'the backup equals the radio, both reads agree');
  ok(read.info.model.startsWith('5RMINI'), 'model check');
  const file = await makeBackupFile(read, { suffix: 'NRFB', firmware: 'V0.05', hardware: 'V1.7', kind: 'nrfb-v0.05' }, 'test');
  const back = await openBackupFile(JSON.parse(JSON.stringify(file)));
  ok(eq(back.image, read.image), 'the file opens to the same bytes');
  const sum = summarize(read.image);
  ok(sum.channels === 6 && sum.first[0].name === 'FRS 1' && Math.abs(sum.first[0].mhz - 462.5625) < 1e-6, 'summary lists the channels');
  ok(sum.calibration.present && sum.calibration.trimIndex === 9, 'summary sees the calibration');
  const damaged = { ...file, image: file.image.slice(0, -8) + 'AAAAAAA=' };
  let threw = false; try { await openBackupFile(damaged); } catch (e) { threw = true; }
  ok(threw, 'a damaged backup file is refused');
  ok(R.clock.now() < 120000, 'backup takes ' + Math.round(R.clock.now() / 1000) + ' s');
});

await test('restore writes only CHIRP areas, never calibration', async () => {
  const R = cloneRig();
  const read = await R.clock.drive(readAll(R.host, { passes: 1 }));
  const want = read.image.slice();
  const nm = 'RESTORED';
  for (let k = 0; k < nm.length; k++) want[20 + k] = nm.charCodeAt(k);       // channel 1's name
  want[0xA010] = 0x42;                                                       // DTMF area
  want[0xF000] = 0x00; want[0xB000] = 0x11;                                  // calibration and a log: never written
  await R.clock.drive(R.clock.sleep(3000));
  const res = await R.clock.drive(restore(R.host, want, { otherRadioOk: true }));
  ok(res.written === 2 && res.verified, 'two blocks written and read back: ' + JSON.stringify(res));
  ok(R.radio.ext[20] === 0x52 && R.radio.ext[0xA010] === 0x42, 'the radio holds the restored bytes');
  ok(R.radio.ext[0xF000] === read.image[0xF000] && R.radio.ext[0xB000] === read.image[0xB000], 'calibration and logs untouched');
  ok(!writeAllowed(0xF000) && !writeAllowed(0xE000) && !writeAllowed(0x8040) && !writeAllowed(0x9040) && !writeAllowed(0xA1C0) &&
    writeAllowed(0x0000) && writeAllowed(0x8000) && writeAllowed(0x9000) && writeAllowed(0xA180) && !writeAllowed(0x0010), 'the write fence');
  await R.clock.drive(R.clock.sleep(3000));
  let threw = false, sent = 0;
  const w = R.host.write.bind(R.host); R.host.write = async b => { sent++; return w(b); };
  try { await R.clock.drive(writeBlock(R.host, 0xF000, new Uint8Array(64))); } catch (e) { threw = true; }
  ok(threw && sent === 0, 'a write at 0xF000 is refused before a byte is sent');
});

await test('only the tested radio can be picked; the fast update\'s package part', async () => {
  const pick = [];
  for (const h of HARDWARE) for (const f of FIRMWARES[h.id]) for (const x of SUFFIXES) if (!h.soon && !f.soon && !SUFFIX_SOON.includes(x)) pick.push(`${h.id} ${f.id} ${x}`);
  ok(pick.join() === 'V1.7 V0.05 NRFB', 'one radio can be picked: ' + pick.join());
  ok(Object.values(KINDS).filter(k => !isSoon(k)).map(k => k.id).join() === 'nrfb-v0.05', 'isSoon: every other kind');
  const k = KINDS['nrfb-v0.05'], fup = new Uint8Array(4096), app = new Uint8Array(0x5F00 + 0x50001);
  put32(fup, 0, 0x3153554F); put32(fup, 4, 4); put32(fup, 8, 2); put32(fup, 12, 0x01E06080); put32(fup, 16, 0x01E07000);
  fup.set(new TextEncoder().encode('WaveX update'), 24); fup.fill(0xFF, 0x40, 0x50);
  ok(updaterOk(fup, k) && !updaterOk(fup, { sysKind: 1 }) && !updaterOk(fup.subarray(1), k) && !updaterOk(null, k), 'updaterOk');
  const d = fastPayload(app, fup, k), n = 0x50020;
  ok(d.length === n + 4096 + 16 && d[0x50000] === 0 && d[0x50001] === 0xFF && d[n] === 0x4F && String.fromCharCode(...d.subarray(n + 4096, n + 4100)) === 'WXUP', 'the payload: system, FF, updater, tail');
  let threw = 0; for (const [a, f] of [[app, null], [new Uint8Array(0x5F00 + 0x71001), fup], [app.subarray(0, 0x6000), fup]]) try { fastPayload(a, f, k); } catch (e) { threw++; }
  ok(threw === 3, 'no updater, too long, too short: refused');
  const f = xFrame(2, 12, 0x12345, 3, Uint8Array.of(1, 2, 3)), c = crc16(f.subarray(0, 12));
  ok(f.length === 14 && f[3] === 0x45 && f[4] === 0x23 && f[5] === 1 && f[12] === (c & 255) && f[13] === c >> 8 && 11 + FAST_BLOCK < 0x220, 'a frame, and it fits the radio\'s buffer');
  ok(buildOf(app) === 0, 'buildOf');
});

console.log('\n' + results.filter(r => r.startsWith('FAIL')).join('\n'));
console.log(`\n${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
