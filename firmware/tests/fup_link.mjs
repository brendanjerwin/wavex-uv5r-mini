// WaveX Mini / wavexradio.com: FAST UPDATE over the link: the installer's own code (../installer/lib/fast.js) against the
// radio's (prog.c, proglink.c, fup.c in build/prog_host). Needs a finished build (build/app.bin, build/fup.bin).
//   node tests/fup_link.mjs [path to the installer's lib]
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
process.chdir(path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..'));
const lib = path.resolve(process.argv[2] || '../installer/lib');
const F = await import(pathToFileURL(path.join(lib, 'fast.js'))), K = (await import(pathToFileURL(path.join(lib, 'kinds.js')))).KINDS['nrfb-v0.05'];
let fails = 0, oks = 0;
const ok = (c, what) => { if (c) oks++; else { fails++; console.log('FAIL ' + what); } };
const app = new Uint8Array(readFileSync('build/app.bin')), fup = new Uint8Array(readFileSync('build/fup.bin'));
const start = new Uint8Array(readFileSync('build/test_ext.bin'));
for (let i = 0; i < start.length; i++) if (i >= 0xD000 && i < 0xC0000) start[i] = (i * 37 + 11) & 0xFF;     // the calibration and more: must stay
for (let i = 0x100000; i < 0x174000; i++) start[i] = (i * 5) & 0xFF;
for (let i = 0x180000; i < 0x1C0000; i++) start[i] = (i * 3) & 0xFF;
writeFileSync('build/fup_in.bin', start);

class Link {                             // the installer's link, over a pipe
  constructor(env = {}, mangle = null) {
    this.p = spawn('build/prog_host', ['build/fup_in.bin', 'build/fup_out.bin'], { stdio: ['pipe', 'pipe', 'pipe'], env: { ...process.env, WX_X: '1', ...env } });
    this.buf = []; this.wake = []; this.err = ''; this.mangle = mangle; this.n = 0;
    this.p.stdout.on('data', d => { for (const b of d) this.buf.push(b); this.wake.splice(0).forEach(f => f()); });
    this.p.stderr.on('data', d => { this.err += d; });
    this.p.stdin.on('error', () => {});
    this.done = new Promise(r => this.p.on('exit', c => { this.gone = true; this.wake.splice(0).forEach(f => f()); r(c); }));
  }
  now() { return performance.now(); }
  pause(ms) { return new Promise(r => setTimeout(r, ms)); }
  async drain() { this.buf.length = 0; }
  async write(b) { const x = this.mangle ? this.mangle(b, this.n++) : b; if (x && !this.gone) this.p.stdin.write(Buffer.from(x)); }
  async readBytes(n, ms) {
    const end = performance.now() + ms;
    while (this.buf.length < n && !this.gone) {
      const left = end - performance.now();
      if (left <= 0) break;
      await new Promise(r => { const t = setTimeout(r, left); this.wake.push(() => { clearTimeout(t); r(); }); });
    }
    return this.buf.length < n ? null : Uint8Array.from(this.buf.splice(0, n));
  }
}
const at = o => o < 0x37000 ? 0xC9000 + o : o < 0x43000 ? 0x174000 + o - 0x37000 : 0x1C0000 + o - 0x43000;
const inside = a => (a >= 0xC9000 && a < 0x100000) || (a >= 0x174000 && a < 0x180000) || (a >= 0x1C0000 && a < 0x1F9000);
const untouched = o => { for (let i = 0; i < start.length; i++) if (o[i] !== start[i] && !inside(i) && !(i >= 0x8000 && i < 0xA000) && i < 0x1F9000) return i; return -1; };
const data = F.fastPayload(app, fup, K);

async function run(what, { env = {}, mangle = null, d = data, takes }) {
  const L = new Link(env, mangle);
  let r = null, why = '';
  try {
    const info = await F.askRadio(L);
    ok(info && info.fast && /^0\.2\.[7-9]/.test(info.version), what + ': the radio says it can');
    r = await F.sendFast(L, d, { log: () => {} });
  } catch (e) { why = e.message; }
  if (!r) L.p.stdin.end();
  const code = await L.done, out = new Uint8Array(readFileSync('build/fup_out.bin'));
  ok(code === 0 && untouched(out) < 0, `${what}: nothing outside its places (${code}, ${untouched(out).toString(16)}) ${L.err.slice(-200)}`);
  const go = (L.err.match(/\[fup\] go/g) || []).length;
  if (takes) {
    ok(!!r && r.ok, `${what}: taken (${why})`);
    ok(go === 1 && L.err.indexOf('[fup] go') < L.err.indexOf('second power-on'), `${what}: tried once, not again at the power-on after it (${go})`);
    ok(d.every((v, i) => out[at(i)] === v), what + ': all of it is there');
  } else ok(!(r && r.ok) && go === 0, `${what}: not taken (${why.slice(0, 60)})`);
  return { r, L };
}
const flip = (i, d = data) => { const x = d.slice(); x[i] ^= 1; return x; };
const t0 = performance.now();
await run('a good one', { takes: true });
console.log(`one send against the radio's code: ${Math.round(performance.now() - t0)} ms here`);
let r = await run('bytes lost and changed on the way', { takes: true, mangle: (b, n) => b.length < 300 ? b : n % 97 === 5 ? b.subarray(1) : n % 131 === 7 ? b.subarray(0, 300)
  : n % 151 === 9 ? null : n % 173 === 3 ? (() => { const x = b.slice(); x[200] ^= 0x55; return x; })() : b });
ok(r.r && r.r.again > 10, 'blocks were sent again: ' + (r.r && r.r.again));
await run('a wrong byte in the system', { d: flip(100000) });
await run('a wrong byte in the updater', { d: flip(data.length - 2000) });
await run('a wrong checksum', { d: flip(data.length - 6) });
for (const [o, w] of [[0, 'magic'], [4, 'layout'], [8, 'kind'], [15, 'entry'], [19, 'end'], [0x44, 'update-mode marker'], [0x4C000, 'second part']]) {
  const a = app.slice(); a[0x5F00 + o] ^= 2;
  await run('a system with a wrong ' + w, { d: F.fastPayload(a, fup, K) });
}
{ // an updater for the other kind, its checksum right
  const { crc32 } = await import(pathToFileURL(path.join(lib, 'options.js')));
  const x = data.slice(), n = x.length - 16 - 4096; x[n + 8] = 1; const c = crc32(x, n, n + 4096); for (let i = 0; i < 4; i++) x[x.length - 4 + i] = c >>> 8 * i & 255;
  await run('an updater for the other kind', { d: x });
}
await run('a battery under 20 %', { env: { WX_LOW: '1' } });
{ // stopped half way: the session ends, nothing happens
  const L = new Link(); await F.askRadio(L); const stop = { requested: false };
  const q = await F.sendFast(L, data, { stop, progress: f => { if (f > 0.4) stop.requested = true; } });
  await L.pause(200); L.p.stdin.end(); const c = await L.done;
  ok(q.stopped && c === 0 && !/fup/.test(L.err), 'stopped half way: nothing happens');
}
{ // half a block, then quiet, then what reads as stock's write command: ignored
  const L = new Link(); await F.askRadio(L);
  const f = F.xFrame(2, 12, 0, 512, data.subarray(0, 512));
  await L.write(f); const a = await L.readBytes(1, 1000);
  const g = F.xFrame(2, 12, 512, 512, data.subarray(512, 1024)); await L.write(g.subarray(0, 200)); await L.pause(160);
  await L.write(Uint8Array.from([0x57, 0, 0, 0x40, ...new Array(64).fill(0x41)])); await L.pause(160);
  const b = await L.readBytes(1, 300); await L.write(g); const c = await L.readBytes(1, 1000);
  L.p.stdin.end(); await L.done; const out = new Uint8Array(readFileSync('build/fup_out.bin'));
  ok(a && a[0] === 6 && !b && c && c[0] === 6 && untouched(out) < 0, 'half a block and then a W: ignored, the block sent again is taken');
}
console.log(`${oks} passed, ${fails} failed`);
process.exit(fails ? 1 : 0);
