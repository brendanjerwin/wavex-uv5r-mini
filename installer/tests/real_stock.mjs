// WaveX UV-5R Mini installer: checks against a real stock file.
// WaveX / wavexradio.com. Our own code.
//
// usage: node tests/real_stock.mjs /path/to/stock-nrfb-v0.05.ufw [WaveX-Mini.wxmini]
// The stock file is Baofeng's: it stays outside this repo and is never copied into it, a package or a zip.
// The expected values come from the pinned hashes and from the measurements in Open UV-5R Mini's NRFB05-RECOVERY.md.

import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import { crc16, areaCrypt, readUfw, make88Safe, sha256, u16, u32, cstr, hex, AREA_LEN } from '../lib/ufw.js';
import { checkPatch } from '../lib/patch.js';
import { KINDS } from '../lib/kinds.js';
import { prepareToStock, checkImage, SYS_AT } from '../lib/checks.js';
import { openPackage } from '../lib/wxpkg.js';
import { putApp } from '../lib/ufw.js';
import { runUpdate, explain } from '../lib/update.js';
import { VClock, Endpoint } from '../lib/pipe.js';
import { SimRadio } from '../lib/sim.js';
import { prng } from '../lib/synth.js';
import { OPT_LEN, TX_LISTEN, HOME_SIMPLE, asBuilt, packageOptions, makeBlock, patchApp, checkSlot } from '../lib/options.js';

const HERE = dirname(fileURLToPath(import.meta.url));
const path = process.argv[2];
if (!path) { console.error('usage: node tests/real_stock.mjs <stock-nrfb-v0.05.ufw>'); process.exit(2); }

let pass = 0, fail = 0;
const ok = (c, what) => { if (c) pass++; else fail++; console.log((c ? 'ok   ' : 'FAIL ') + what); return !!c; };
const eq = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
const KIND = KINDS['nrfb-v0.05'];

// ------------------------------------------------------------------------------------------------ the stock file
const stock = new Uint8Array(readFileSync(path));
ok(stock.length === KIND.stock.size, `stock file is ${KIND.stock.size} bytes (${stock.length})`);
ok(await sha256(stock) === KIND.stock.sha256, 'stock file SHA-256 is the pinned one');
const rs = readUfw(stock);
ok(rs.ok, `stock: file structure and every CRC (${rs.checks.length} checks${rs.ok ? '' : ': ' + rs.checks.filter(c => !c.ok).map(c => c.what).join(', ')})`);
ok(rs.loader && rs.loader.blank, 'stock: ota.bin is blank (no update loader yet)');
ok(rs.files['ota.bin'] && rs.files['ota.bin'].len === 0x200, 'stock: ota.bin is 0x200 bytes');
ok(rs.files['flash.bin'] && rs.files['flash.bin'].off === 0x200 && rs.files['flash.bin'].len === 0x7B000, 'stock: flash.bin at 0x200, 0x7B000 bytes');

// ------------------------------------------------------------------------------------------------ to-stock image
const patchBytes = new Uint8Array(readFileSync(join(HERE, '..', 'vendor', 'mm9pdy', KIND.patch.file)));
ok(await sha256(patchBytes) === KIND.patch.sha256, 'the vendored loader patch is the pinned file');
const patch = checkPatch(JSON.parse(new TextDecoder().decode(patchBytes)));
const img = await prepareToStock(KIND, stock, patch);
ok(img.length === KIND.flashable.size, `to-stock image is ${KIND.flashable.size} bytes (${img.length})`);
ok(await sha256(img) === KIND.flashable.sha256, 'to-stock image SHA-256 is the pinned one (6d5e478d...)');
const r = readUfw(img);
ok(r.ok, `to-stock image: every CRC (${r.checks.length} checks)`);
ok(r.loader && !r.loader.blank && await sha256(r.loader.bytes) === KIND.loader, 'update loader SHA-256 = the pinned 1.1.2 loader');
ok(r.loader && r.loader.len === 15848 && r.loader.fileOff === 0x7B220, 'loader: 15,848 bytes at file 0x7B220');
ok(r.vm === KIND.vm, 'VM entry at ' + hex(r.vm || 0, 5));
ok(r.area.head.len === 0x77E4C, 'app_area_head length 0x77E4C (' + hex(r.area.head.len, 5) + ')');
ok(r.area.app.len === 0x77D4C && r.appLen === 0x77D4C, 'app slot 0x77D4C (' + hex(r.appLen, 5) + ')');
ok(r.area.terminal === 0, 'stock directory: last-area word 0');
console.log('     area entries: ' + r.area.entries.map(e => `${e.name}@${hex(e.addr, 5)}+${hex(e.len, 5)}`).join(', '));

// the voice-prompt ("tone") area that runs past 0x7C000
const plain = areaCrypt(img.subarray(r.area.start, r.area.start + AREA_LEN), 0);
const len = u32(plain, 8);
const th = plain.subarray(len, len + 32);
ok(0x4000 + len === 0x7BE4C, 'tone header at SoC ' + hex(0x4000 + len, 5));
ok(cstr(th, 16, 16) === 'tone', 'its name is "tone" (' + JSON.stringify(cstr(th, 16, 16)) + ')');
ok(crc16(th, 2, 32) === u16(th, 0), 'tone header CRC');
const elen = u32(th, 8);                       // the entry's length counts its own 32-byte header
ok(elen === 97200, 'tone entry length 97,200 (header + payload) (' + elen + ')');
const plen = elen - 32;
ok(plen === 97168, 'tone payload 97,168 bytes (' + plen + ')');
const inFile = plain.subarray(len + 32);
ok(inFile.length === 404, '404 payload bytes in the file (' + inFile.length + ')');
const cIn = crc16(inFile);
ok(cIn === 0x43F0, 'CRC of those 404 bytes 0x43F0 (' + hex(cIn) + ')');
ok(u16(th, 2) === 0xED6B, 'tone header data CRC 0xED6B (' + hex(u16(th, 2)) + ')');
ok(0x4000 + len + elen === 0x939FC, 'the tone data ends at SoC 0x939FC, where cfg_tool.bin starts');
const retainedLen = 0x4000 + len + elen - 0x7C000;
ok(retainedLen === 96764, 'retained factory voice data past 0x7C000: 96,764 bytes (' + retainedLen + ')');
const zeroRun = crc16(new Uint8Array(retainedLen), 0, retainedLen, 0x43F0);
ok((zeroRun ^ 0x9B52) === 0xED6B, 'measured CRCs agree: CRC(0x43F0, 96,764 zeros) ^ 0x9B52 = 0xED6B (' + hex(zeroRun ^ 0x9B52) + ')');

// ------------------------------------------------------------------------------------------------ checks and the 0x88-safe copy
const c1 = await checkImage(img, KIND, img);
ok(c1.ok && c1.toStock && !c1.safe88, 'checkImage: the to-stock image passes (stock, not 0x88-safe)');
const safe = make88Safe(img);
const changed = [];
for (let i = 0; i < safe.length; i++) if (safe[i] !== img[i]) changed.push(i);
const want = [0, 1, 2, 3, 0x44, 0x45, 0x3200, 0x3201, 0x320E];
ok(eq(changed, want), '0x88-safe copy changes exactly file bytes ' + want.map(x => hex(x, 2)).join(' ') + ' (' + changed.map(x => hex(x, 2)).join(' ') + ')');
const rsafe = readUfw(safe);
ok(rsafe.ok && rsafe.area.terminal === 1, '0x88-safe copy: every CRC, last-area word 1');
const c2 = await checkImage(safe, KIND, img);
ok(c2.ok && c2.safe88 && c2.toStock, 'checkImage: the 0x88-safe copy passes (stock, 0x88-safe)');

// ------------------------------------------------------------------------------------------------ full sessions, pretend radio
// made-up retained voice data whose CRC is the measured 0x9B52 (the last two bytes are forged)
const retained = new Uint8Array(retainedLen);
const rnd = prng(17);
for (let i = 0; i < retained.length - 2; i++) retained[i] = rnd() & 0xFF;
const c0 = crc16(retained, 0, retained.length - 2);
let forged = -1;
for (let v = 0; v < 0x10000; v++) {
  if (crc16(new Uint8Array([v >> 8, v & 0xFF]), 0, 2, c0) === 0x9B52) { forged = v; break; }
}
retained[retained.length - 2] = forged >> 8; retained[retained.length - 1] = forged & 0xFF;
ok(forged >= 0 && crc16(retained) === 0x9B52, 'made-up retained data with CRC 0x9B52');
ok(crc16(retained, 0, retained.length, 0x43F0) === 0xED6B, 'chained after the 404 in-file bytes: 0xED6B');

function rig(radio = {}) {
  const clock = new VClock();
  const [host, line] = Endpoint.pair(clock);
  const sim = new SimRadio({ clock, line, installed: img, loaders: [KIND.loader], retained, vm: KIND.vm, log: () => {}, ...radio });
  return { clock, host, radio: sim };
}
async function flash(R, image, mode = 'normal') {
  return R.clock.drive(runUpdate({ link: R.host, image, mode, log: () => {}, trace: () => {} }));
}
const areaOf = x => x.subarray(0x3200, 0x3200 + AREA_LEN);
const radioArea = R => R.radio.flash.subarray(0x4000, 0x7C000);

{
  const R = rig();
  ok(R.radio.verify() === 0, 'pretend radio with matching voice data: its own check passes before the update');
  R.radio.powerOn('update');
  const res = await flash(R, img);
  ok(res.outcome === 'result' && res.code === 0 && res.allServed && res.clean && res.blocks === 960,
    `unaffected radio: the real to-stock image ends done (${res.outcome} ${res.code}, ${res.blocks} blocks, ${Math.round(res.seconds)} s)`);
  ok(explain(res, { known88: true, toStock: true }).kind === 'done', 'explained as done');
  ok(eq(radioArea(R), areaOf(img)), 'the radio holds exactly the real image\'s app area');
  ok(R.radio.bootCheck().ok && R.radio.bootCheck().terminal === 0, 'it starts (stock directory)');
}
{
  const R = rig({ affected: true });
  R.radio.powerOn('update');
  const r1 = await flash(R, img);
  ok(r1.outcome === 'result' && r1.code === 0x88 && r1.clean, 'affected radio: a clean transfer of the real image ends in 0x88');
  ok(explain(r1, { known88: true, toStock: true, prior88: 0 }).kind === 'retry88', 'first time: send it again');
  R.radio.powerOff(); R.radio.powerOn('none');
  const r2 = await flash(R, img, 'resume');
  ok(r2.outcome === 'result' && r2.code === 0x88 && r2.clean && r2.resumed, 'Continue: 0x88 again');
  const ex = explain(r2, { known88: true, toStock: true, prior88: 1 });
  ok(ex.kind === 'fix88' && /nobody has tried it with stock/.test(ex.text), 'second clean 0x88: the fix is offered, with the stock caution');
  R.radio.powerOff(); R.radio.powerOn('none');
  const r3 = await flash(R, safe, 'resume');
  ok(r3.outcome === 'result' && r3.code === 0 && r3.resumed, `the real 0x88-safe copy ends done (${r3.outcome} ${r3.code})`);
  ok(eq(radioArea(R), areaOf(safe)), 'the radio holds the 0x88-safe image');
  const b = R.radio.bootCheck();
  ok(b.ok && b.terminal === 1, 'it starts; the directory is 0x88-safe');
}

// ------------------------------------------------------------------------------------------------ a real WaveX package
const PKG = process.argv[3];
if (PKG) {
  console.log('-- the real WaveX package ' + PKG.split('/').pop());
  let pkg = null;
  try { pkg = await openPackage(readFileSync(PKG, 'utf8'), KIND, r.appLen); } catch (e) { ok(false, 'the package opens: ' + e.message); }
  if (pkg) {
    ok(pkg.coreSha === KIND.cores[0], `it opens: ${pkg.name} ${pkg.version}, ${pkg.size} bytes, the pinned core, system "${pkg.build}"`);
    ok(await sha256(pkg.app.subarray(0, SYS_AT)) === '85b3a5ec175b635cb7d9a125804b4c1a69b80a42f50c735f6cd64c7234552ba9', 'its first 0x5F00 bytes are the pinned core');
    const wx = make88Safe(putApp(img, pkg.app));
    const cw = await checkImage(wx, KIND, img);
    ok(cw.ok && cw.safe88 && !cw.toStock, 'the WaveX image on the real stock image passes every check (' + cw.checks.length + ')');
    const R = rig({ affected: true });
    R.radio.powerOn('update');
    const res = await flash(R, wx);
    ok(res.outcome === 'result' && res.code === 0 && res.clean, 'an affected radio takes it in one go (' + res.outcome + ' ' + res.code + ')');
    ok(eq(radioArea(R), areaOf(wx)) && R.radio.bootCheck().ok && R.radio.bootCheck().terminal === 1, 'the pretend radio holds it and its directory is 0x88-safe');

    // build options on the real app: a made-up options block in its system part's 0xFF filler (this version has none)
    console.log('-- build options on the real WaveX app (a made-up block in its filler)');
    const end = (pkg.app[SYS_AT + 16] | (pkg.app[SYS_AT + 17] << 8) | (pkg.app[SYS_AT + 18] << 16) | (pkg.app[SYS_AT + 19] << 24)) - 0x01E00100;
    let at = -1;
    for (let i = SYS_AT + 64; i + OPT_LEN <= end && at < 0; i += 4) if (pkg.app.subarray(i, i + OPT_LEN).every(x => x === 0xFF)) at = i;
    if (at < 0) at = SYS_AT + 0x1000;	// (1.0.5's image has no such run: any place will do, the copy is only patched here, never started)
    ok(at > 0, 'a 4-byte aligned run of 128 filler bytes in the system part at 0x' + at.toString(16));
    const app = pkg.app.slice(); app.set(asBuilt(), at);
    const decl = { format: 'WAVEX-OPTIONS/1', txRangeDefault: 0, apps: [{ id: 3, name: 'CW beacon', group: 'Radio', usual: false }],
      features: [{ id: 8, name: 'Text receipts', group: 'Text', values: [['Off', 0], ['On', 1]], default: 0, sends: true, note: 'a receipt' }] };
    const o = packageOptions(app, decl);
    ok(o.state === 'ok' && o.off === at, 'the options are found and usable');
    const block = makeBlock({ tx: TX_LISTEN, home: HOME_SIMPLE, call: 'N0CALL', off: [3], feat: { 8: 1 } }, o);
    const pa = patchApp(app, o.off, block);
    ok(pa.ok, 'patched in a copy: only the 128 block bytes differ, CRC-32 right');
    const wo = make88Safe(putApp(img, pa.app));
    const co = await checkImage(wo, KIND, img);
    const so = checkSlot(readUfw(wo).app, app, o.off);
    ok(co.ok && so.ok && so.patched, 'built on the real to-stock image: every check passes, and the slot check (only the block differs)');
    const R2 = rig({ affected: true });
    R2.radio.powerOn('update');
    const r2 = await flash(R2, wo);
    ok(r2.outcome === 'result' && r2.code === 0 && eq(radioArea(R2), areaOf(wo)), 'an affected pretend radio takes it in one go and holds it');
  }
}

console.log(`\n${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
