// WaveX Mini / wavexradio.com: the installer's update session (installer/lib/update.js) against the update mode every
// WaveX image starts with (Open UV-5R Mini's core, src/open/update/update.c, built natively as build/update_host).
// The image is made the way the installer makes it: the owner's stock file (pinned), MM9PDY's loader patch, our app,
// the 0x88-safe directory; and every installer check runs on it. The loader stage after the hand-over is the stock
// loader's (MM9PDY's uart_user.bin), the same as for stock firmware, and not part of this test.
import { spawn } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { fileURLToPath, pathToFileURL } from 'node:url';
import path from 'node:path';

// the installer's code and the owner's stock file: beside the repo unless WX_INSTALLER / WX_STOCK say where
const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const INST = process.env.WX_INSTALLER || path.resolve(repo, '..', 'installer');
const STOCK = process.env.WX_STOCK || path.resolve(repo, '..', 'stock', 'stock-nrfb-v0.05.ufw');
const lib = f => import(pathToFileURL(path.join(INST, 'lib', f)).href);
const { KINDS } = await lib('kinds.js');
const { prepareToStock, checkImage } = await lib('checks.js');
const { putApp, make88Safe, readUfw } = await lib('ufw.js');
const { checkPatch } = await lib('patch.js');
const { runUpdate } = await lib('update.js');

let fails = 0;
const ok = (c, what) => { console.log((c ? 'ok   ' : 'FAIL ') + what); if (!c) fails++; };
const kind = KINDS['nrfb-v0.05'];
const stock = new Uint8Array(readFileSync(STOCK));
const patch = checkPatch(JSON.parse(readFileSync(path.join(INST, 'vendor', 'mm9pdy', kind.patch.file), 'utf8')));
const ref = await prepareToStock(kind, stock, patch);
const app = new Uint8Array(readFileSync('build/app.bin'));
const img = make88Safe(putApp(ref, app));
const c = await checkImage(img, kind, ref);
for (const x of c.checks) console.log('     check: ' + (x.ok ? 'ok ' : 'NO ') + x.what + (x.detail ? ' (' + x.detail + ')' : ''));
ok(c.ok, 'the installer accepts the WaveX image (every check)');
ok(c.safe88 && !c.toStock, 'it is the 0x88-safe directory with our app, not stock');
const u = readUfw(img);
ok(u.app.subarray(0, app.length).every((v, i) => v === app[i]) && u.app.subarray(app.length).every(v => v === 0xFF),
   'the app slot holds app.bin, then 0xFF');

class ProcessLink {
  constructor(child) { this.chunks = []; this.waiters = []; child.stdout.on('data', d => { this.chunks.push({ bytes: Uint8Array.from(d), at: Date.now() }); this.waiters.splice(0).forEach(f => f()); }); this.child = child; }
  now() { return Date.now(); }
  pause(ms) { return new Promise(r => setTimeout(r, ms)); }
  async write(b) { if (!this.child.stdin.destroyed) this.child.stdin.write(Buffer.from(b)); }
  async drain() { this.chunks = []; }
  waitData(ms) { return new Promise(res => { const t = setTimeout(() => res(false), ms); this.waiters.push(() => { clearTimeout(t); res(true); }); }); }
  avail() { return this.chunks.reduce((n, c) => n + c.bytes.length, 0); }
  take(n) { const all = new Uint8Array(this.avail()); let o = 0; for (const c of this.chunks) { all.set(c.bytes, o); o += c.bytes.length; } const at = this.chunks.length ? this.chunks[this.chunks.length - 1].at : Date.now(); this.chunks = all.length > n ? [{ bytes: all.slice(n), at }] : []; return all.slice(0, n); }
  async readChunks(ms) { if (!this.chunks.length && ms > 0) await this.waitData(ms); const c = this.chunks; this.chunks = []; return c; }
  async read(ms) { if (!this.avail() && ms > 0) await this.waitData(ms); return this.avail() ? this.take(this.avail()) : null; }
  async readBytes(n, ms) { const end = Date.now() + ms; while (this.avail() < n) { const left = end - Date.now(); if (left <= 0 || !await this.waitData(left)) break; } return this.avail() >= n ? this.take(n) : null; }
}

const child = spawn('build/update_host', ['build/upd_flash.bin', 'build/upd_record.bin'], { stdio: ['pipe', 'pipe', 'pipe'] });
let err = '';
child.stderr.on('data', d => { err += d; });
const exited = new Promise(r => child.on('exit', code => r(code)));
const link = new ProcessLink(child);
const logs = [];
const t0 = Date.now();
const res = await runUpdate({ link, image: img, mode: 'normal', log: s => logs.push(s), timing: { waitLoader: 2500, idle: 4000 } });
const code = await exited;
console.log(`     installer: outcome ${res.outcome}, phase ${res.phase}, loaderStarted ${res.loaderStarted}, ${((Date.now() - t0) / 1000).toFixed(1)} s`);
console.log('     update mode: ' + err.trim().split('\n').filter(l => !l.startsWith('erase')).slice(-3).join(' | '));
ok(code === 0 && /HANDOVER/.test(err), 'Open\'s update mode fetched everything and handed over to the loader (exit ' + code + ')');
// the loader it stored: the pinned 1.1.2 loader, byte for byte, at the top of the VM area
const flash = new Uint8Array(readFileSync('build/upd_flash.bin'));
const loader = u.loader.bytes;
const sha = b => createHash('sha256').update(b).digest('hex');
let found = -1;
for (let a = 0x95000; a + loader.length <= 0xFD000; a += 4) if (flash[a] === loader[0] && flash.subarray(a, a + loader.length).every((v, i) => v === loader[i])) { found = a; break; }
ok(sha(loader) === kind.loader, 'the image carries the pinned loader (' + sha(loader).slice(0, 12) + '...)');
ok(found >= 0, 'the update mode stored that loader in the flash' + (found >= 0 ? ' at 0x' + found.toString(16).toUpperCase() : ''));
const outside = [];
for (let a = 0; a < flash.length; a++) if (flash[a] !== 0xFF && !(a >= 0xF9000 && a < 0xFD000)) { outside.push(a); break; }
ok(!outside.length, 'nothing written outside the loader store 0xF9000-0xFCFFF' + (outside.length ? ' (0x' + outside[0].toString(16) + ')' : ''));
console.log(fails ? `${fails} FAILED` : 'all passed');
process.exit(fails ? 1 : 0);
