// WaveX Mini / wavexradio.com: the installer's backup and restore (installer/lib/backup.js, clone.js) against WaveX Mini's
// cable programming server (src/wavex/prog.c, built natively as build/prog_host). Made-up test data only.
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath, pathToFileURL } from 'node:url';
import path from 'node:path';

// the installer's code: beside the repo unless WX_INSTALLER says where
const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const INST = process.env.WX_INSTALLER || path.resolve(repo, '..', 'installer');
const { readAll, restore, summarize } = await import(pathToFileURL(path.join(INST, 'lib', 'backup.js')).href);
const { CloneError } = await import(pathToFileURL(path.join(INST, 'lib', 'clone.js')).href);

let fails = 0;
const ok = (c, what) => { console.log((c ? 'ok   ' : 'FAIL ') + what); if (!c) fails++; };

class ProcessLink {
  constructor(child) { this.buf = []; this.waiters = []; child.stdout.on('data', d => { for (const b of d) this.buf.push(b); this.waiters.splice(0).forEach(f => f()); }); this.child = child; }
  now() { return Date.now(); }
  pause(ms) { return new Promise(r => setTimeout(r, ms)); }
  async write(b) { this.child.stdin.write(Buffer.from(b)); }
  async drain() { this.buf = []; }
  waitData(ms) { return new Promise(res => { const t = setTimeout(() => res(false), ms); this.waiters.push(() => { clearTimeout(t); res(true); }); }); }
  async readBytes(n, ms) {
    const end = Date.now() + ms;
    while (this.buf.length < n) { const left = end - Date.now(); if (left <= 0 || !await this.waitData(left)) break; }
    if (this.buf.length < n) return null;
    return Uint8Array.from(this.buf.splice(0, n));
  }
  async read(ms) { if (!this.buf.length && ms > 0) await this.waitData(ms); return this.buf.length ? Uint8Array.from(this.buf.splice(0)) : null; }
}

// the test radio's external flash: sample channels (tests/mk_test_ext.py) and a made-up calibration block
const ext = new Uint8Array(readFileSync('build/test_ext.bin'));
for (let i = 0; i < 0x280; i++) ext[0xF000 + i] = (i * 37 + 11) & 0xFF;
ext[0xF000] = 0x55;                       // "calibrated"
writeFileSync('build/prog_in.bin', ext);

function start(env) {
  const child = spawn('build/prog_host', ['build/prog_in.bin', 'build/prog_out.bin'],
                      { stdio: ['pipe', 'pipe', 'pipe'], env: { ...process.env, ...(env || {}) } });
  let err = '';
  child.stderr.on('data', d => { err += d; });
  const done = new Promise(r => child.on('exit', code => r({ code, err })));
  return { child, link: new ProcessLink(child), done };
}

// 1. backup: the whole 64 KB twice
{
  const { child, link, done } = start();
  const t0 = Date.now();
  const r = await readAll(link, {});
  console.log(`backup read in ${((Date.now() - t0) / 1000).toFixed(1)} s`);
  ok(r.identical, 'two reads of the 64 KB are identical');
  ok(String.fromCharCode(...r.info.m.subarray(0, 6)) === '5RMINI', 'the radio says 5RMINI (M reply)');
  // the "F" reply exactly as stock's (0.1.1, review N4 checked): 0xF230's bytes 1-4, 6-9, 11-14 and 16-19. A stock
  // V0.05 radio answers so (its 4th "pair" one byte early: on real radios 01 03 50 03, the flag byte and half of
  // 350-355), and the installer's restore refuses a radio whose F reply differs from the backup's, so a stock backup
  // only restores onto WaveX if this stays. radio.c reads the calibration's own 4th pair (17-20) for Full.
  const F = [1, 2, 3, 4, 6, 7, 8, 9, 11, 12, 13, 14, 16, 17, 18, 19].map(i => ext[0xF230 + i]);
  ok(r.info.f && r.info.f.length === 16 && F.every((v, i) => v === r.info.f[i]),
     "F reply: stock's 16 bytes (0xF230 1-4, 6-9, 11-14, 16-19), as the installer's backups record it");
  ok(r.image.subarray(0, 0x8000).every((v, i) => v === ext[i]), 'channels 0x0000-0x7FFF read as stored');
  ok(r.image.subarray(0xF000, 0xF280).every((v, i) => v === ext[0xF000 + i]), 'calibration 0xF000-0xF27F read as stored (plain, read only)');
  ok(r.image.subarray(0xA000, 0xB000).every((v, i) => v === ext[0xA000 + i]), 'DTMF block read as stored');
  const s = summarize(r.image);
  ok(s.channels === 9, `the summary sees the 9 sample channels (${s.channels})`);
  ok(s.calibration && s.calibration.present !== false, 'the summary sees a calibration');
  writeFileSync('build/backup_image.bin', r.image);
  child.stdin.end();
  const d = await done;
  ok(d.code === 0, 'nothing written outside 0x0000-0xAFFF during the backup' + (d.code ? ': ' + d.err : ''));
}

// 2. restore: rename channel 1 and change a VFO, write only what differs, read back
{
  const img = new Uint8Array(readFileSync('build/backup_image.bin'));
  const name = 'WAVEX TEST';
  for (let i = 0; i < 12; i++) img[20 + i] = i < name.length ? name.charCodeAt(i) : 0;
  const { child, link, done } = start();
  const r = await restore(link, img, {});
  ok(r.written >= 1 && r.verified, `restore wrote ${r.written} block(s) and read them back the same`);
  child.stdin.end();
  const d = await done;
  ok(d.code === 0, 'nothing written outside 0x0000-0xAFFF during the restore' + (d.code ? ': ' + d.err : ''));
  const out = new Uint8Array(readFileSync('build/prog_out.bin'));
  ok(String.fromCharCode(...out.subarray(20, 30)) === name, 'channel 1 has its new name in the flash');
  ok(out.subarray(0xF000, 0xF280).every((v, i) => v === ext[0xF000 + i]), 'the calibration is untouched');
  ok(out.subarray(32, 0x8000).every((v, i) => v === ext[32 + i]), 'the other channels are untouched');
}

// 3. a write into the calibration, sent by hand (the installer never sends one): refused, nothing changes
{
  const { child, link, done } = start();
  await link.write(new TextEncoder().encode('PROGRAMCOLORPROU'));
  const a = await link.readBytes(1, 1000);
  ok(a && a[0] === 0x06, 'hello answered');
  const w = new Uint8Array(4 + 64); w.set([0x57, 0xF0, 0x00, 64]); w.fill(0x11, 4);
  await link.write(w);
  const n = await link.readBytes(1, 1000);
  ok(n && n[0] === 0x15, 'a write at 0xF000 is refused (0x15)');
  const w2 = new Uint8Array(4 + 64); w2.set([0x57, 0xE0, 0x00, 64]); w2.fill(0x22, 4);
  await link.write(w2);
  const n2 = await link.readBytes(1, 1000);
  ok(n2 && n2[0] === 0x15, 'a write at 0xE000 is refused (0x15)');
  await link.write(new Uint8Array([0x45]));
  child.stdin.end();
  const d = await done;
  const out = new Uint8Array(readFileSync('build/prog_out.bin'));
  ok(d.code === 0 && out.subarray(0xE000, 0x10000).every((v, i) => v === ext[0xE000 + i]), '0xE000-0xFFFF untouched');
}
// 4. the battery reads empty: a restore is refused at its first write, and the flash stays as it was
{
  const img = new Uint8Array(readFileSync('build/backup_image.bin'));
  for (let i = 0; i < 12; i++) img[20 + i] = 'EMPTY BATT'.charCodeAt(i) || 0;
  const { child, link, done } = start({ WX_EMPTY: '1' });
  let failed = false;
  try {
    const r = await restore(link, img, {});
    failed = !r.verified;
  } catch (e) {
    failed = true;
  }
  child.stdin.end();
  const d = await done;
  const out = new Uint8Array(readFileSync('build/prog_out.bin'));
  ok(failed, 'empty battery: the restore does not go through');
  ok(d.code === 0 && out.every((v, i) => v === ext[i]), 'empty battery: nothing in the flash changed');
}
console.log(fails ? `${fails} FAILED` : 'all passed');
process.exit(fails ? 1 : 0);
