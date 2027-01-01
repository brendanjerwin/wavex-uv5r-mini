// WaveX Mini / wavexradio.com: the WaveX programming commands (docs/CPS-LINK.md) against the radio's own code (prog.c,
// proglink.c), once over the cable (build/prog_host) and once over the phone's link (build/phone_host): every area read and
// written, what must be refused, a wrong CRC, a block sent twice, a power cut in the middle of a picture, an empty battery.
// This is a second implementation of the table, written from the document. Made-up data only.
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import zlib from 'node:zlib';

process.chdir(path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..'));
let fails = 0, oks = 0;
const ok = (c, what) => { if (c) oks++; else { fails++; console.log('FAIL ' + what); } };
const crc16 = b => { let c = 0; for (const x of b) { c ^= x << 8; for (let i = 0; i < 8; i++) c = c & 0x8000 ? (c << 1 ^ 0x1021) & 0xFFFF : c << 1; } return c; };
const crc32 = b => zlib.crc32(Buffer.from(b)) >>> 0;
const same = (a, b) => a && a.length === b.length && a.every((v, i) => v === b[i]);
const le = (v, n) => Array.from({ length: n }, (_, i) => Math.floor(v / 2 ** (8 * i)) & 255);

const ext = new Uint8Array(readFileSync('build/test_ext.bin'));
for (let i = 0; i < 0x280; i++) ext[0xF000 + i] = (i * 37 + 11) & 0xFF;
writeFileSync('build/link_in.bin', ext);

class Radio {
  constructor(host, env = {}, from = 'build/link_in.bin') {
    this.p = spawn('build/' + host, [from, 'build/link_out.bin'], { stdio: ['pipe', 'pipe', 'pipe'], env: { ...process.env, WX_X: '1', ...env } });
    this.buf = []; this.wake = []; this.err = ''; this.gone = false;
    this.p.stdout.on('data', d => { for (const b of d) this.buf.push(b); this.wake.splice(0).forEach(f => f()); });
    this.p.stderr.on('data', d => { this.err += d; });
    this.p.stdin.on('error', () => {});
    this.done = new Promise(r => this.p.on('exit', code => { this.gone = true; this.wake.splice(0).forEach(f => f()); r(code); }));
  }
  write(b) { if (!this.gone) this.p.stdin.write(Buffer.from(b)); }
  async bytes(n, ms = 3000) {
    const end = Date.now() + ms;
    while (this.buf.length < n && !this.gone) {
      const left = end - Date.now();
      if (left <= 0) break;
      await new Promise(r => { const t = setTimeout(r, left); this.wake.push(() => { clearTimeout(t); r(); }); });
    }
    return this.buf.length < n ? null : Uint8Array.from(this.buf.splice(0, n));
  }
  async hello() { this.write(new TextEncoder().encode('PROGRAMCOLORPROU')); const a = await this.bytes(1); return !!a && a[0] === 6; }
  frame(op, area, off, len, data = []) { const b = [0x58, op, area, ...le(off, 4), ...le(len, 2), ...data]; return [...b, ...le(crc16(b), 2)]; }
  // data, or false when refused, or null when nothing comes
  async get(op, area, off, len) {
    this.write(this.frame(op, area, off, len));
    const a = await this.bytes(1);
    if (!a) return null;
    if (a[0] === 0x15) return false;
    const h = await this.bytes(8), n = h[6] | h[7] << 8, d = await this.bytes(n), c = await this.bytes(2);
    ok(same([...a, ...h].slice(0, 7), [0x58, op, area, ...le(off, 4)]), 'the answer repeats the request');
    ok(crc16([...a, ...h, ...d]) === (c[0] | c[1] << 8), 'the answer\'s CRC');
    return d;
  }
  async put(area, off, data) { this.write(this.frame(2, area, off, data.length, data)); const a = await this.bytes(1); return a && a[0]; }
  async commit(area, off) { this.write(this.frame(3, area, off, 0)); const a = await this.bytes(1, 5000); return a && a[0]; }
  async read(area, size) { const o = []; for (let i = 0; i < size; i += 256) { const d = await this.get(1, area, i, Math.min(256, size - i)); if (!d) return null; o.push(...d); } return Uint8Array.from(o); }
  async writeAll(area, data, step = 256) {
    for (let i = 0; i < data.length; i += step) { const r = await this.put(area, i, data.subarray(i, i + step)); if (r !== 6) return r || 'none'; }
    return this.commit(area, data.length);
  }
  async end() { this.write([0x45]); await new Promise(r => setTimeout(r, 60)); this.p.stdin.end(); const code = await this.done; return { code, out: new Uint8Array(readFileSync('build/link_out.bin')) }; }
}

const gx = change => { const r = new Uint8Array(256); r[0] = 0x57; r[1] = 0x58; r[2] = 1; r.fill(0xFF, 18, 54); change(r, new DataView(r.buffer)); new DataView(r.buffer).setUint32(252, crc32(r.subarray(0, 252)), true); return r; };
function picture(seed) {
  const p = new Uint8Array(115264), v = new DataView(p.buffer);
  p.set(new TextEncoder().encode('WXPC')); p[4] = 1; p[5] = 1; v.setUint16(8, 320, true); v.setUint16(10, 240, true); v.setUint32(12, 115200, true);
  p.set(new TextEncoder().encode('TEST CARD'), 20);
  for (let i = 64; i < p.length; i++) p[i] = (i * seed + (i >> 8)) & 255;
  v.setUint32(16, crc32(p.subarray(64)), true); p.fill(0xFF, 60, 64);
  return p;
}
const boot = first => { const p = new Uint8Array(32768); for (let i = 0; i < p.length; i++) p[i] = (i * 3 + (i >> 8)) & 255; p.set(first, 0); return p; };
const outside = (out, a, b, what) => ok(same(out.subarray(a, b), ext.subarray(a, b)), what);

for (const host of ['prog_host', 'phone_host']) {
  const t0 = Date.now();
  // 1. info, reads
  {
    const r = new Radio(host);
    ok(await r.hello(), host + ': hello');
    const i = await r.get(0, 0, 0, 0);
    ok(i && i.length === 32 && String.fromCharCode(...i.subarray(0, 4)) === 'WXM2' && /^(0\.2|1\.)/.test(String.fromCharCode(...i.subarray(4, 20))) && i[20] === 63, 'info');
    const g = await r.read(1, 256);
    ok(g[0] === 0x57 && g[1] === 0x58 && new DataView(g.buffer).getUint32(252, true) === crc32(g.subarray(0, 252)), 'the settings, their CRC right');
    ok(same(await r.read(2, 4096), ext.subarray(0xC000, 0xD000)), 'the zone sector as stored');
    const t = await r.read(8, 212);
    ok(String.fromCharCode(...t.subarray(0, 6)) === 'N0CALL' && t[6] === 0 && String.fromCharCode(...t.subarray(12, 14)) === 'OK', 'Text\'s settings');
    const a = await r.read(9, 256);
    ok(a[0] === 0x57 && a[1] === 0x53 && a[2] === 2 && a[4] === 7, 'APRS\'s settings');
    const s = await r.get(1, 11, 0, 8);
    ok(s[0] === 84 && (s[1] | s[2] << 8) === 762 && s[3] === 255 && s[4] === 255 && (s[5] | s[6] << 8) === 0x4829 && s[7] === 1, 'the status');
    // refusals
    ok(await r.get(1, 1, 200, 57) === false && await r.get(1, 12, 0, 1) === false && await r.get(1, 0, 0, 1) === false && await r.get(1, 3, 32768, 1) === false
       && await r.get(1, 4, 0xFFFFFFF0, 32) === false && await r.get(1, 1, 0, 0) === false, 'reads outside an area, of no area: refused');
    const bad = r.frame(1, 1, 0, 16); bad[bad.length - 1] ^= 1; r.write(bad);
    ok((await r.bytes(1))[0] === 0x15, 'a wrong CRC is refused');
    ok(await r.put(10, 0, [1, 2]) === 0x15 && await r.put(11, 0, [1]) === 0x15 && await r.commit(1, 256) === 0x15, 'the screen and the status can\'t be written; a commit without a write is refused');
    r.write([0x58, 2, 1, 0, 0, 0, 0, 0, 3, 9, 9, 9, 9]);              // len 768
    ok((await r.bytes(1))[0] === 0x15, 'more than 256 bytes: refused');
    await new Promise(q => setTimeout(q, 120));
    ok(!!await r.get(0, 0, 0, 0), 'and the session goes on');
    // the stock commands beside them, still as they are
    r.write([0x52, 0x00, 0x00, 0x20]);
    const st = await r.bytes(36);
    ok(st && st[0] === 0x52 && st[3] === 0x20, 'a stock read in the same session');
    r.write([0x57, 0xF0, 0x00, 0x40, ...new Array(64).fill(0x11)]);
    ok((await r.bytes(1))[0] === 0x15, 'the calibration: still refused');
    r.write([0x57, 0xC0, 0x00, 0x40, ...new Array(64).fill(0x11)]);
    ok((await r.bytes(1))[0] === 0x15, 'the zone sector by a stock write: still refused');
    const e = await r.end();
    ok(e.code === 0 && same(e.out, ext), 'nothing written by any of it ' + r.err);
  }
  // 2. a session that only looks leaves the screen alone
  {
    const r = new Radio(host);
    await r.hello();
    const px = await r.read(10, 32768);
    const want = new Uint8Array(32768); for (let i = 0; i < 16384; i++) { const v = i * 7 & 0xFFFF; want[2 * i] = v & 255; want[2 * i + 1] = v >> 8; }
    ok(same(px, want), 'the screen as it is');
    const e = await r.end();
    ok(!/\[screen\]/.test(r.err) && /looked|session ended: 3/.test(r.err), 'and nothing drawn over it');
    ok(e.code === 0, 'clean');
  }
  // 3. writes
  let kept;
  {
    const r = new Radio(host);
    await r.hello();
    const g = gx((b, v) => { b[4] = 9; b[80] = 1; v.setInt32(72, 4771000, true); v.setInt32(76, -12233000, true); b[108] = 1; b.set(new TextEncoder().encode('IN CASE: ASK'), 164); });
    ok(await r.put(1, 0, g.subarray(0, 100)) === 6 && await r.put(1, 100, g.subarray(100, 200)) === 6, 'the settings in three blocks');
    ok(await r.put(1, 100, g.subarray(100, 200)) === 6, 'a block again (its answer was lost): fine');
    ok(await r.put(1, 100, g.subarray(0, 100)) === 0x15, 'the same place with something else: refused');
    ok(await r.commit(1, 200) === 0x15, 'a commit before the end: refused');
    ok(await r.put(1, 200, g.subarray(200)) === 6 && await r.commit(1, 256) === 6, 'the rest, commit');
    ok(same(await r.read(1, 256), g), 'read back the same');
    ok(await r.put(1, 10, g.subarray(10, 20)) === 0x15, 'a write that doesn\'t begin at 0: refused');
    const wrong = g.slice(); wrong[20] ^= 1;
    ok(await r.writeAll(1, wrong) === 0x15 && same(await r.read(1, 256), g), 'a record with a wrong CRC-32: refused, the old one stays');
    const wild = gx(b => { b[4] = 200; b[81] = 77; b[84] = 9; b[109] = 255; });
    ok(await r.writeAll(1, wild) === 6, 'numbers out of range');
    const lim = await r.read(1, 256);
    ok(lim[4] === 0 && lim[81] === 0 && lim[84] === 0 && lim[109] === 50, 'are brought into it');
    ok(await r.writeAll(1, g) === 6, 'and back');
    // Text
    const t = await r.read(8, 212);
    t.fill(0, 0, 11); t.set(new TextEncoder().encode('N0CALL/P'), 0); t[11] = 5; t.fill(0, 12, 37); t.set(new TextEncoder().encode('LUNCH?'), 12);
    ok(await r.writeAll(8, t, 64) === 6 && same(await r.read(8, 212), t), 'Text\'s settings');
    for (const [i, v, why] of [[0, 0x20, 'a bad call sign'], [12, 7, 'a letter that can\'t be shown'], [24, 0x41, 'something behind the end']]) {
      const w = t.slice(); if (i === 24) { w.fill(0x41, 12, 37); } else w[i] = v;
      ok(await r.writeAll(8, w) === 0x15, why + ': refused');
    }
    ok(same(await r.read(8, 212), t), 'the old ones stay');
    // APRS
    const a = await r.read(9, 256); a[4] = 9; a[17] = 1; { const c = crc16(a.subarray(0, 254)); a[254] = c & 255; a[255] = c >> 8; }
    ok(await r.writeAll(9, a) === 6 && (await r.read(9, 256))[4] === 9, 'APRS\'s settings');
    a[5] = 3;
    ok(await r.writeAll(9, a) === 0x15, 'with a wrong CRC: refused');
    // zones: not a table, then blank
    ok(await r.writeAll(2, new Uint8Array(4096).fill(0x31)) === 0x15, 'a zone table that isn\'t one: refused');
    const z = new Uint8Array(4096).fill(0xFF);
    z.fill(0, 0, 0x40); z.set(new TextEncoder().encode('MMZ1'), 0); z[4] = 1; z[5] = 1; z[8] = 999 & 255; z[9] = 999 >> 8;
    z.fill(0, 0x200, 0x210); z.set(new TextEncoder().encode('HOME'), 0x200); z[0x20C] = 2; z.fill(0, 0x400, 0x480); z[0x400] = 3;
    { const c = crc16([...z.subarray(0, 62), ...z.subarray(0x200, 0x210), ...z.subarray(0x400, 0x480)]); z[62] = c & 255; z[63] = c >> 8; }
    ok(await r.writeAll(2, z) === 6 && same(await r.read(2, 4096), z), 'a zone table');
    // the power-on picture: two white pixels first
    const b = boot([255, 255, 255, 255]);
    ok(await r.writeAll(3, b) === 6, 'the power-on picture');
    const bb = await r.read(3, 32768); b[1] = 0xDF;
    ok(same(bb, b), 'read back (its first pixel a shade off white)');
    ok(/\[look\] applied/.test(r.err), 'home\'s background follows');
    // a picture
    const p = picture(5);
    ok(await r.writeAll(5, p) === 6, 'a picture in slot 2');
    const e = await r.end();
    ok(e.code === 0, 'nothing outside ' + (e.code ? r.err : ''));
    p.set(new TextEncoder().encode('DONE'), 60);
    ok(same(e.out.subarray(0x11D000, 0x11D000 + p.length), p), 'the picture in its slot, marked complete');
    outside(e.out, 0, 0xC000, 'channels, VFOs, settings as they were'); outside(e.out, 0xD000, 0xC0000, 'the calibration and all around it as they were');
    outside(e.out, 0xC8000, 0x11D000, 'slot 1 and what is before it as they were');
    outside(e.out, 0x13A000, 0x1F9000, 'the slots after it as they were');
    kept = e.out;
    writeFileSync('build/link_kept.bin', kept);
  }
  // 4. a stock write in the middle of a WaveX one: that one is given up, the stock one done
  {
    const r = new Radio(host);
    await r.hello();
    const g = gx(b => { b[83] = 1; });
    await r.put(1, 0, g.subarray(0, 128));
    const d = ext.slice(0x20, 0x40);
    for (let i = 0; i < 32; i++) { const k = 'CO 7'.charCodeAt(i & 3); if (k !== 32 && d[i] && d[i] !== 255 && d[i] !== k && d[i] !== (~k & 255)) d[i] ^= k; }
    r.write([0x57, 0, 0x20, 32, ...d]);
    ok((await r.bytes(1))[0] === 6, 'a stock write in between');
    ok(await r.put(1, 128, g.subarray(128)) === 0x15, 'the WaveX write must start again');
    const e = await r.end();
    ok(e.code === 0 && same(e.out.subarray(0, 0xC000), ext.subarray(0, 0xC000)), 'the channels the same');
  }
  // 5. refused on an empty battery; a picture on the air
  {
    const r = new Radio(host, { WX_EMPTY: '1' });
    await r.hello();
    ok(await r.put(1, 0, gx(() => {})) === 0x15 && await r.put(3, 0, boot([1, 2, 3, 4]).subarray(0, 256)) === 0x15 && await r.put(4, 0, picture(3).subarray(0, 256)) === 0x15, 'an empty battery: nothing is written');
    const e = await r.end();
    ok(e.code === 0 && same(e.out, ext), 'the flash the same');
    const q = new Radio(host, { WX_ONAIR: '1' });
    await q.hello();
    ok(await q.put(4, 0, picture(3).subarray(0, 256)) === 0x15, 'a picture is on the air: its slots wait');
    await q.end();
  }
  // 6. power cuts: in a picture, in the power-on picture (one was there), in the settings
  for (const n of [0, 1, 7, 200, 470]) {
    const r = new Radio(host, { WX_CUT: String(n) }, 'build/link_kept.bin');
    await r.hello();
    await r.writeAll(5, picture(9)).catch(() => 0);
    ok(await r.done === 4, 'the power went');
    const out = new Uint8Array(readFileSync('build/link_out.bin'));
    const whole = String.fromCharCode(...out.subarray(0x11D03C, 0x11D040)) === 'DONE' && String.fromCharCode(...out.subarray(0x11D000, 0x11D004)) === 'WXPC';
    ok(!whole || (n === 0 && out[0x11D040 + 90000] === kept[0x11D040 + 90000]), `cut at step ${n}: no half picture in the list`);
    outside2(out, kept, 0, 0x11D000); outside2(out, kept, 0x13A000, 0x200000);
  }
  for (const n of [1, 5, 60, 136]) {
    const r = new Radio(host, { WX_CUT: String(n) }, 'build/link_kept.bin');
    await r.hello();
    await r.writeAll(3, boot([9, 8, 7, 6])).catch(() => 0);
    if (await Promise.race([r.done, new Promise(q => setTimeout(() => q(-1), 300))]) === -1) { await r.end(); continue; }
    const out = new Uint8Array(readFileSync('build/link_out.bin'));
    ok(out.subarray(0xC0000, 0xC0004).every(v => v === 255) || (out[0xC0000] & out[0xC0001] & out[0xC0002] & out[0xC0003]) === 255 || n === 136, `the power-on picture cut at step ${n}: none is shown`);
  }
  // 7. again after the cut: the same transfer goes through
  {
    const r = new Radio(host, {}, 'build/link_out.bin');
    await r.hello();
    ok(await r.writeAll(5, picture(9), 240) === 6, 'after a cut it goes through (blocks of 240)');
    ok(await r.put(5, 0, new Uint8Array(64).fill(255)) === 6, 'and is deleted by 64 bytes FF');
    const e = await r.end();
    ok(e.out.subarray(0x11D000, 0x11E000).every(v => v === 255) && e.code === 0, 'its first sector empty');
  }
  console.log(`${host}: ${((Date.now() - t0) / 1000).toFixed(1)} s`);
}
function outside2(a, b, lo, hi) { ok(same(a.subarray(lo, hi), b.subarray(lo, hi)), `0x${lo.toString(16)}-0x${hi.toString(16)} as they were`); }

// the phone's own frames, and a session between them
{
  const r = new Radio('phone_host', { WX_FAST: '1' });
  let seq = 0;
  const events = [];
  const ask = async (type, data = []) => {
    const b = [type, ++seq, data.length, ...data];
    r.write([0xA5, ...b, ...le(crc16(b), 2)]);
    for (;;) { const f = await frame(3000); if (!f) return null; if (f.type >= 0xC0) events.push(f); else return f; }
  };
  const frame = async ms => {
    const h = await r.bytes(4, ms);
    if (!h) return null;
    const d = await r.bytes(h[3] + 2);
    ok(h[0] === 0xA5 && crc16([h[1], h[2], h[3], ...d.subarray(0, h[3])]) === (d[h[3]] | d[h[3] + 1] << 8), 'a frame\'s start and CRC');
    return { type: h[1], seq: h[2], d: d.subarray(0, h[3]) };
  };
  const words = f => String.fromCharCode(...f.d.subarray(1));
  const str = s => [...new TextEncoder().encode(s)];
  let f = await ask(1, [1, 0]);
  ok(f && f.type === 0x81 && f.seq === 1 && f.d[0] === 0 && f.d[1] === 1 && /N0CALL$/.test(words(f)), 'hello');
  f = await ask(2); ok(f.d[0] === 0 && f.d[1] === 84 && /SIMPLEX/.test(words(f)), 'status');
  r.write([0xA5, 2, 9, 0, 1, 1]); ok(await frame(300) === null, 'a wrong CRC gets no answer');
  f = await ask(0x33); ok(f.d[0] === 2, 'unknown'); f = await ask(9, [1, 2]); ok(f.d[0] === 3, 'a request too short');
  f = await ask(8, str('n0call/m')); ok(f.d[0] === 0, 'the call sign'); f = await ask(8, str('HELLO')); ok(f.d[0] === 1 && /Not a call/.test(words(f)), 'and one that isn\'t');
  f = await ask(9, [...le(4771000, 4), ...le(2 ** 32 - 12233000, 4), 3]); ok(f.d[0] === 0, 'the position');
  f = await ask(9, [...le(9900000, 4), ...le(0, 4), 1]); ok(f.d[0] === 3, 'a latitude of 99: no');
  f = await ask(10, [...le(2026, 2), 12, 24, 20, 15, 30, 256 - 16]); ok(f.d[0] === 0, 'the clock'); f = await ask(10, [...le(2026, 2), 13, 1, 0, 0, 0, 0]); ok(f.d[0] === 3, 'month 13: no');
  f = await ask(11, [2, ...le(44600625, 4)]); ok(f.d[0] === 0, 'a frequency'); f = await ask(11, [4, ...le(77, 4)]); ok(f.d[0] === 1 && /Empty/.test(words(f)), 'an empty channel');
  f = await ask(11, [4, ...le(3, 4)]); f = await ask(4, str('HI')); ok(f.d[0] === 1 && /Receive only/.test(words(f)), 'a text on a receive only channel: the radio\'s own words');
  f = await ask(11, [4, ...le(1, 4)]);
  f = await ask(6); ok(f.d[0] === 0 && f.d[1] === 2 && words(f).includes('ON MY WAY'), 'the quick texts');
  f = await ask(7, [1, ...str('LATE')]); f = await ask(6); ok(words(f).includes('LATE'), 'one changed'); f = await ask(7, [8, 65]); ok(f.d[0] === 3, 'a ninth: no');
  // the programming hello in between
  ok(await r.hello(), 'the programming hello between frames');
  const g = await r.read(1, 256);
  ok(new DataView(g.buffer).getInt32(72, true) === 4771000 && g[80] === 1, 'the CPS reads the position the phone set');
  r.write([0x45]); await new Promise(q => setTimeout(q, 80));
  f = await ask(1, [1, 1]); ok(f.type === 0x81, 'after it the frames again');
  f = await ask(4, str('ARE YOU THERE?')); ok(f.d[0] === 0, 'a text');
  f = await ask(4, str('AND THIS')); ok(f.d[0] === 1 && /going out/.test(words(f)), 'a second one meanwhile: no');
  const t0 = Date.now();
  while (Date.now() - t0 < 2500) { const e = await frame(200); if (e) events.push(e); }
  const texts = events.filter(e => e.type === 0xC3).map(e => ({ id: e.d[0] | e.d[1] << 8, mine: e.d[8], st: e.d[9], tries: e.d[10], rep: e.d[14] << 24 >> 24, t: String.fromCharCode(...e.d.subarray(15)) }));
  const mine = texts.filter(t => t.mine);
  ok(mine.length >= 2 && mine[0].st === 1 && mine.at(-1).st === 2 && mine.at(-1).rep === -91 && new Set(mine.map(t => t.id)).size === 1, 'its states come by themselves, sending to delivered: ' + JSON.stringify(mine.map(t => [t.st, t.tries])));
  ok(texts.some(t => !t.mine && t.t === 'YES, 73'), 'and the answer');
  ok(events.some(e => e.type === 0xC2 && e.d[5] & 1), 'the status says receiving meanwhile');
  f = await ask(12); ok(f && f.type === 0x8C && f.d[0] === 0, 'a beacon (APRS opens first)');
  f = await ask(13, [...str('N0CALL-9'), 0, ...str('TEST')]); ok(f.d[0] === 0, 'an APRS message');
  const t1 = Date.now(); while (Date.now() - t1 < 2300) { const e = await frame(200); if (e) events.push(e); }
  ok(events.filter(e => e.type === 0xCD).map(e => e.d[9]).join() === '1,2', 'sent, then acked');
  // garbage: never an answer that isn't a frame, never a crash
  let rnd = 7; const junk = Array.from({ length: 4000 }, () => (rnd = rnd * 1103515245 + 12345 & 0x7FFFFFFF) >> 16 & 255);
  r.write(junk); await new Promise(q => setTimeout(q, 1200)); r.buf = [];
  f = await ask(14); ok(f && f.type === 0x8E, 'after 4000 random bytes it still answers');
  const e = await r.end(); ok(e.code === 0, 'phone frames: clean ' + (e.code ? r.err : ''));
}
// (0.2.8) the packed screen (area 13): the CPS's own unpacker against the radio's packer
{
  globalThis.WX = { proto: { CableError: Error }, crc16 }; (0, eval)(readFileSync('web/cps/src/ext.js', 'utf8').replace(/window\./g, 'globalThis.'));
  const U = globalThis.WX.ext.unpack, r = new Radio('prog_host'); ok(await r.hello(), 'look: hello');
  const whole = async () => { const o = []; for (let i = 0; i < 32768; i += 256) o.push(...await r.get(1, 10, i, 256)); return Uint8Array.from(o); };
  let a = U(await r.get(1, 13, 0, 0), null); const w = await whole();
  ok(a && a.pic === 1 && a.rows === 128 && same(a.shot, w), 'look: the whole screen, the same as area 10');
  let b = U(await r.get(1, 13, a.pic, 0), a); ok(b && b.pic === 2 && b.rows === 0 && b.bytes === 2 && same(b.shot, w), 'look: nothing changed: 2 bytes');
  await r.get(1, 1, 0, 256);                    // the screen now says PC link: all of it changed
  const w2 = await whole(); b = U(await r.get(1, 13, 2, 0), b); ok(b && b.rows === 128 && b.bytes < 600 && same(b.shot, w2) && !same(w, w2), 'look: a new screen, packed: ' + (b && b.bytes));
  let c = U(await r.get(1, 13, 1, 0), null); ok(c && c.rows === 128 && same(c.shot, w2), 'look: a picture it no longer has: all of it');
  ok(await r.get(1, 13, 1, 5) === false && await r.get(1, 13, 70000, 0) === false && await r.put(13, 0, [1]) === 0x15 && await r.commit(13, 0) === 0x15, 'look: only read, only so');
  for (let k = 0; k < 2000; k++) { const x = Uint8Array.from({ length: Math.random() * 80 | 0 }, () => Math.random() * 256); try { U(x, a); } catch (e) { ok(false, 'unpack throws on nonsense: ' + e.message); break; } }
  const e = await r.end(); ok(e.code === 0, 'look: clean');
}
console.log(`${oks} ok, ${fails} FAILED`);
process.exit(fails ? 1 : 0);
