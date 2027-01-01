// WaveX UV-5R Mini installer: our update session against Open UV-5R Mini's cable update mode.
// WaveX / wavexradio.com. Our own code.
//
// usage: node tests/open_core.mjs <open-src-copy> [stock-nrfb-v0.05.ufw]
//
// Once WaveX Mini is installed, the next cable update talks to Open UV-5R Mini's core (their src/update/update.c),
// not to stock's app. <open-src-copy> is a folder with a copy of their src/update/update.[ch], src/app/scratch.[ch],
// src/variant.h, src/variant/nrfb.c and src/module/map.h. It is compiled natively with our shim
// (tests/open_core/update_shim.c) and run under `unshare -rn` (no network); runUpdate drives it through a pipe:
// pings, pong, rate, the reads of the header, records, ota entry and loader, up to the hand-over. With a stock file
// the images are the real to-stock image and a WaveX image built on it; without, the made-up ones.

import { spawn, execFileSync } from 'node:child_process';
import { readFileSync, mkdtempSync, existsSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import { tmpdir } from 'node:os';
import { crc16, readUfw, make88Safe, putApp, sha256, u16, u32, hex } from '../lib/ufw.js';
import { checkPatch } from '../lib/patch.js';
import { KINDS } from '../lib/kinds.js';
import { prepareToStock, WAVEX_UPDATE_MARK } from '../lib/checks.js';
import { runUpdate, explain } from '../lib/update.js';
import { VClock, Endpoint } from '../lib/pipe.js';
import { SimRadio } from '../lib/sim.js';
import { buildSynthetic, prng } from '../lib/synth.js';

const HERE = dirname(fileURLToPath(import.meta.url));
const SRC = process.argv[2];
const STOCK = process.argv[3];
if (!SRC || !existsSync(join(SRC, 'update', 'update.c'))) {
  console.error('usage: node tests/open_core.mjs <open-src-copy> [stock-nrfb-v0.05.ufw]');
  process.exit(2);
}
let pass = 0, fail = 0;
const ok = (c, what) => { if (c) pass++; else fail++; console.log((c ? 'ok   ' : 'FAIL ') + what); return !!c; };
const eq = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
const KIND = KINDS['nrfb-v0.05'];

// ------------------------------------------------------------------------------------------------ build the shim
const work = mkdtempSync(join(tmpdir(), 'wx-opencore-'));
const bin = join(work, 'update_shim');
execFileSync('gcc', ['-std=c11', '-O1', '-Wall', '-Wextra', '-I', SRC,
  join(SRC, 'update', 'update.c'), join(SRC, 'app', 'scratch.c'), join(SRC, 'variant', 'nrfb.c'),
  join(HERE, 'open_core', 'update_shim.c'), '-o', bin], { stdio: 'inherit' });
ok(existsSync(bin), 'Open\'s update.c built natively with our shim');

// ------------------------------------------------------------------------------------------------ images
let base, real = false;
if (STOCK) {
  const stock = new Uint8Array(readFileSync(STOCK));
  const patch = checkPatch(JSON.parse(readFileSync(join(HERE, '..', 'vendor', 'mm9pdy', KIND.patch.file), 'utf8')));
  base = await prepareToStock(KIND, stock, patch);
  real = true;
} else {
  base = buildSynthetic({ seed: 5 }).image;
}
const app = new Uint8Array(150000);
{ const rnd = prng(7); for (let i = 0; i < app.length; i++) app[i] = rnd() & 0xFF; app.set(new TextEncoder().encode(WAVEX_UPDATE_MARK), 0x600); }
const wavex = make88Safe(putApp(base, app));
const R0 = readUfw(base);
const LOADER = R0.loader.bytes;
console.log(`     images: ${real ? 'real to-stock image (pinned) and a WaveX image on it' : 'made-up images'}; loader ${LOADER.length} bytes`);

// ------------------------------------------------------------------------------------------------ a pipe link
class ProcessLink {
  constructor(child, { dropAnswer = -1 } = {}) {
    this.chunks = []; this.waiters = []; this.dropAnswer = dropAnswer; this.answers = 0; this.dropped = 0;
    child.stdout.on('data', d => {
      this.chunks.push({ bytes: new Uint8Array(d), at: this.now() });
      const w = this.waiters; this.waiters = [];
      for (const f of w) f();
    });
    child.stdin.on('error', () => {});
    this.child = child;
  }
  now() { return performance.now(); }
  pause(ms) { return new Promise(r => setTimeout(r, ms)); }
  async write(bytes) {
    // a data answer (cmd 2 with more than 8 bytes) can be lost on purpose: the radio must ask again
    if (bytes[0] === 0xAA && bytes[1] === 0x55 && bytes[4] === 2 && bytes.length > 7 + 8 && this.answers++ === this.dropAnswer) {
      this.dropped++;
      return;
    }
    if (this.child.exitCode === null && !this.child.stdin.destroyed) this.child.stdin.write(Buffer.from(bytes));
  }
  async readChunks(ms) {
    if (!this.chunks.length && ms > 0) {
      await new Promise(res => {
        const t = setTimeout(res, ms);
        this.waiters.push(() => { clearTimeout(t); res(); });
      });
    }
    const c = this.chunks; this.chunks = [];
    return c;
  }
}

async function againstOpen(image, label, { dropAnswer = -1, queuedPings = 0 } = {}) {
  const out = join(work, label.replace(/\W+/g, '_') + '.bin');
  const child = spawn('unshare', ['-rn', bin, out], { stdio: ['pipe', 'pipe', 'pipe'] });
  // pings that were waiting in the line when update mode started (a radio switched on after the host began)
  for (let i = 0; i < queuedPings; i++) child.stdin.write(Buffer.from([0xAA, 0x55, 0x01, 0x00, 0x06, ...le16(crc16(new Uint8Array([0xAA, 0x55, 0x01, 0x00, 0x06])))]));
  let err = '';
  child.stderr.on('data', d => { err += d; });
  const exited = new Promise(r => child.on('exit', code => r(code)));
  const stop = { requested: false };
  let code = null;
  exited.then(c => { code = c; setTimeout(() => { stop.requested = true; }, 300); });
  const frames = [];
  const link = new ProcessLink(child, { dropAnswer });
  const res = await runUpdate({ link, image, mode: 'normal', log: () => {}, stop,
    trace: (dir, what) => frames.push([dir, String(what)]), timing: { waitLoader: 4000, idle: 8000 } });
  if (child.exitCode === null) child.kill();
  await exited;
  return { res, code, err, out, frames, link };
}
const le16 = v => [v & 0xFF, v >> 8];

async function againstStockModel(image) {
  const clock = new VClock();
  const [host, line] = Endpoint.pair(clock);
  const reads = [];
  const radio = new SimRadio({ clock, line, installed: image, loaders: [KIND.loader, await sha256(LOADER)], retained: new Uint8Array(0), log: () => {} });
  const ask = radio.ask.bind(radio);
  radio.ask = (g, off, n) => { reads.push([off, n]); return ask(g, off, n); };
  radio.powerOn('update');
  const res = await clock.drive(runUpdate({ link: host, image, mode: 'normal', log: () => {}, trace: () => {} }));
  return { res, reads };
}

// ------------------------------------------------------------------------------------------------ the sessions
const NRFB05_HDR = '0000fffff4900f00083e000000ffffff4c4f414445522e42494e000000000000';   // stock V0.05's LOADER.BIN header (Open's RE)
for (const [label, image] of [['to-stock image', base], ['WaveX image', wavex]]) {
  console.log(`-- ${label} against Open's update mode`);
  const s = await againstOpen(image, label);
  const lines = s.err.trim().split('\n');
  ok(s.code === 0 && /SHIM handover/.test(s.err), `Open's update mode reached the hand-over (exit ${s.code})`);
  ok(!/REFUSED/.test(s.err), 'it wrote only inside the loader store 0xF9000-0xFD000');
  ok(/SHIM baud 9600/.test(s.err) && !/SHIM baud (?!9600)/.test(s.err), 'it stayed at 9600 baud');
  ok(lines.filter(l => /^SHIM erase/.test(l)).length === 4, 'it erased the 4 store sectors first');
  if (!existsSync(s.out)) { ok(false, 'no hand-over file'); continue; }
  const dump = new Uint8Array(readFileSync(s.out));
  const store = dump.subarray(0, 0x4000), rec = dump.subarray(0x4000);
  const at = 0xF90F4 - 0xF9000;
  ok(Buffer.from(store.subarray(at, at + 32)).toString('hex') === NRFB05_HDR, 'LOADER.BIN header at 0xF90F4, as stock V0.05 writes it');
  ok(eq(store.subarray(at + 32, at + 32 + LOADER.length), LOADER), `the stored loader is the image's loader, byte for byte (${LOADER.length} bytes)`);
  const recAt = 0xFCF00 - 0xF9000;
  let clean = true;
  for (let i = 0; i < store.length; i++) {
    const inHdr = i >= at && i < at + 32 + LOADER.length, inRec = i >= recAt && i < recAt + 80;
    if (!inHdr && !inRec && store[i] !== 0xFF) { clean = false; break; }
  }
  ok(clean, 'the rest of the store is erased (the old loader is gone)');
  ok(rec.length === 112 && u16(rec, 2) === 0x5A04 && u16(rec, 4) === 0x5A01 && u16(rec, 6) === 0x5441,
    'hand-over record: UART update, ready, magic');
  ok(u32(rec, 40) === 61 && u32(rec, 44) === 62 && u32(rec, 48) === 9600 && u32(rec, 72) === 0xF90F4,
    'hand-over record: pins 61/62, 9600 baud, loader at 0xF90F4');
  ok(u16(rec, 0) === crc16(rec, 2, 80), 'hand-over record CRC');
  ok(eq(store.subarray(recAt, recAt + 80), rec.subarray(0, 80)), 'the record\'s flash copy at 0xFCF00 (survives a power cut)');
  // what our host did
  const r = s.res;
  ok(r.outcome === 'stopped' && !r.erased && !r.loaderStarted, `host side: stopped after the hand-over, nothing erased (${r.outcome})`);
  ok(!['outside', 'guard', 'badlength', 'linklost'].includes(r.outcome), 'no guard or outside-the-file stop');
  const outs = s.frames.filter(([d]) => d === 'out').map(([, w]) => w);
  const served = outs.filter(w => w.startsWith('data ')).map(w => w.slice(5));
  console.log(`     host sent: ${outs.filter(w => !w.startsWith('data ')).join(', ')}; served ${served.length} reads: ` +
    served.slice(0, 5).join(' ') + ' ... ' + served.slice(-2).join(' '));
  const want = ['0x00000+64', '0x00040+80', '0x00090+80', '0x7B200+32'];
  for (let i = 0; i < 31; i++) want.push(`${hex(0x7B220 + i * 0x200, 5)}+${i === 30 ? LOADER.length - 30 * 0x200 : 512}`);
  ok(served.join(' ') === want.join(' '), 'Open read: header 0x40, each record 0x50, ota entry 0x20, the loader in 31 pieces; each served once');
  s.served = served;
  const ex = explain(r, { known88: true });
  ok(ex.kind === 'untouched', 'explained as untouched (the loader had not erased anything): ' + ex.title);
}

// harder cases: pings queued while the radio started, and a lost answer (Open asks again after 1 s)
{
  console.log('-- three pings already waiting when update mode starts');
  const s = await againstOpen(base, 'queued pings', { queuedPings: 3 });
  ok(s.code === 0 && /SHIM handover/.test(s.err), 'Open answers each and still reaches the hand-over');
  const served = s.frames.filter(([d, w]) => d === 'out' && w.startsWith('data ')).length;
  ok(served === 35 && s.res.outcome === 'stopped' && !s.res.erased, `our host is not confused by the extra pongs (${served} reads served)`);
}
{
  console.log('-- one answer lost on the line');
  const t0 = performance.now();
  const s = await againstOpen(base, 'lost answer', { dropAnswer: 12 });
  ok(s.link.dropped === 1, 'one data answer was dropped');
  ok(s.code === 0 && /SHIM handover/.test(s.err), 'Open asked again and reached the hand-over');
  const dump = new Uint8Array(readFileSync(s.out));
  ok(eq(dump.subarray(0xF4 + 32, 0xF4 + 32 + LOADER.length), LOADER), 'the stored loader is still byte for byte right');
  const served = s.frames.filter(([d, w]) => d === 'out' && w.startsWith('data ')).map(([, w]) => w);
  ok(served.length === 36 && new Set(served).size === 35, `the lost block was served again, once (${served.length} answers)`);
  console.log(`     took ${Math.round((performance.now() - t0) / 100) / 10} s`);
}

// the stock app stage (the pretend radio, modelled on recorded sessions) for comparison
{
  console.log('-- the same image against the stock app stage model');
  const m = await againstStockModel(base);
  ok(m.res.loaderStarted && m.res.blocks === 960, 'stock model: the app stage hands over and the loader writes all 960 blocks');
  console.log('     stock model app-stage reads: ' + m.reads.slice(0, 5).map(([o, n]) => hex(o, 5) + '+' + hex(n, 2)).join(' ') + ' ... (' + m.reads.length + ' reads)');
}

// a file without a loader: Open must refuse (0x83) and hand nothing over; our host must report it as untouched
{
  console.log('-- a file without a loader (ota.bin blank)');
  const noLoader = STOCK ? new Uint8Array(readFileSync(STOCK)) : null;
  if (noLoader) {
    const s = await againstOpen(noLoader, 'no loader');
    ok(s.code === 3 && /returned 0x83/.test(s.err) && !/SHIM handover/.test(s.err), 'Open refuses it with 0x83 and hands nothing over');
    ok(s.res.outcome === 'result' && s.res.code === 0x83 && !s.res.erased, 'our host gets result 0x83, nothing erased');
    const ex = explain(s.res, { known88: true });
    ok(ex.title === 'Nothing was installed', 'explained: nothing was installed');
  } else console.log('     (needs the stock file)');
}

console.log(`\n${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
