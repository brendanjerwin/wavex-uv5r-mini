// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com: tests only.
// A pretend UV-5R Mini running WaveX Mini on the end of the cable: the normal-mode programming link as src/wavex/prog.c
// has it (the greeting, F, M, SEND!, R, W, E and the 3 s idle end; reads served from the external flash, the VFO pair
// and settings from "RAM", the calibration plain; writes only where prog.c takes them, through a 4 KB sector buffer that
// goes to flash when the session ends or another sector is touched). A model for testing this tool, not the radio.
(function (G) {
"use strict";
const HELLO = [0x50, 0x52, 0x4F, 0x47, 0x52, 0x41, 0x4D, 0x43, 0x4F, 0x4C, 0x4F, 0x52, 0x50, 0x52, 0x4F, 0x55];
const KEY = [0x43, 0x4F, 0x20, 0x37];
const CAL_LO = 0xF000, CAL_HI = 0xF280, WRITE_TOP = 0xE000, SECTOR = 0x1000, IDLE_MS = 3000;
function scramble(p) { for (let i = 0; i < p.length; i++) { const k = KEY[i & 3], b = p[i]; if (k !== 0x20 && b !== 0 && b !== 0xFF && b !== k && b !== (k ^ 0xFF)) p[i] = b ^ k; } return p; }

class MiniRadio {
  /** o: { now(), flash (Uint8Array 0x10000), vfo (64), set (64), model (15 bytes) } */
  constructor(o = {}) {
    this.now = o.now || (() => Date.now());
    this.flash = o.flash ? o.flash.slice() : MiniRadio.blankFlash();
    this.vfoRaw = o.vfo ? o.vfo.slice() : new Uint8Array(64).fill(0xFF);
    this.setRaw = o.set ? o.set.slice() : MiniRadio.defaultSettings();
    this.battEmpty = false; this.silent = false; this.transmitting = false;
    this.win = []; this.inS = false; this.inb = []; this.last = 0;
    this.sec = null; this.secAddr = -1; this.dirty = false; this.failed = false; this.written = false;
    this.log = []; this.writes = []; this.sessions = 0; this.refused = [];
    // 0.2.0 (docs/CPS-LINK.md): o.x === false is a radio without the extension (0.1.x). X: area -> its bytes
    this.x = o.x === false ? null : MiniRadio.freshX(o.x || {}); this.xw = null; this.xwrites = []; this.xcommits = [];
    this.version = o.version || "1.0";
    this.decodeVfo();
  }
  static blankFlash() {
    const f = new Uint8Array(0x10000).fill(0xFF);
    // a calibration block (made up: PA rows, levels) and the band limits as a NRFB radio has them
    for (let i = 0; i < 0x220; i++) f[0xF000 + i] = (i * 37 + 11) & 0x7F;
    f.set([0x01, 0x01, 0x36, 0x01, 0x74, 0x01, 0x04, 0x00, 0x05, 0x20, 0x01, 0x02, 0x20, 0x02, 0x60, 0x00, 0x01, 0x03, 0x50, 0x03, 0x55], 0xF230);
    f.set([0x30, 0x30, 0x30, 0x30, 0x30], 0xF251);
    return f;
  }
  static defaultSettings() { const s = new Uint8Array(64); s[0x00] = 3; s[0x01] = 1; s[0x03] = 3; s[0x04] = 1; s[0x05] = 8; s[0x06] = 1; s[0x0A] = 1; s[0x18] = 1; s[0x1A] = 0x11; s[0x21] = 1; return s; }
  static freshX(o) {
    const W = G.WX, ff = n => new Uint8Array(n).fill(0xFF), a = {};
    a[1] = o.gx ? o.gx.slice() : W.ext.gxDefaults(); a[2] = o.zones ? o.zones.slice() : ff(4096); a[3] = o.boot ? o.boot.slice() : ff(32768);
    for (let i = 0; i < 4; i++) { a[4 + i] = ff(0x1D000); const p = o.pics && o.pics[i]; if (p) { a[4 + i].set(p); a[4 + i].set([0x44, 0x4F, 0x4E, 0x45], 60); } }
    a[8] = o.text ? o.text.slice() : W.ext.textDefaults(); a[9] = o.aprs ? o.aprs.slice() : W.ext.aprsDefaults();
    a[10] = new Uint8Array(32768); for (let i = 0; i < 16384; i++) { const v = (i >> 7) << 9 & 0xF800 | (i & 127) >> 1 << 5 | 9; a[10][2 * i] = v >> 8; a[10][2 * i + 1] = v & 255; }
    a[11] = Uint8Array.from([84, 792 & 255, 792 >> 8, 372 & 255, 372 >> 8, 0x29, 0x48, 1]);
    return a;
  }
  xCommand(c, out) {
    const W = G.WX, op = c[1], area = c[2], off = c[3] | c[4] << 8 | c[5] << 16 | c[6] * 2 ** 24, n = c[7] | c[8] << 8, body = 9 + (op === 2 ? n : 0);
    const no = () => { this.refused.push("X" + area); out.push(0x15); }, reply = d => { const f = [0x58, op, area, c[3], c[4], c[5], c[6], d.length & 255, d.length >> 8, ...d], k = W.crc16(f); out.push(...f, k & 255, k >> 8); };
    if (W.crc16(c.slice(0, body)) !== (c[body] | c[body + 1] << 8) || area > 13) return no();
    if (op === 0) { if (area || off || n) return no(); const d = new Uint8Array(32); d.set([87, 88, 77, 50]); for (let i = 0; i < this.version.length; i++) d[4 + i] = this.version.charCodeAt(i); d[20] = 47; return reply([...d]); }
    if (area === 13) {
      if (op !== 1 || n) return no();
      const px = this.x[10], old = off && this.look && this.look.pic === off ? this.look.px : null, d = [], pic = (this.look ? this.look.pic : 0) + 1; d.push(pic & 255, pic >> 8);
      for (let y = 0; y < 128; y++) { const r = px.slice(y * 256, y * 256 + 256); if (old && r.every((v, i) => v === old[y * 256 + i])) continue; d.push(y);
        for (let i = 0; i < 128;) { let k = 1; while (i + k < 128 && r[2 * (i + k)] === r[2 * i] && r[2 * (i + k) + 1] === r[2 * i + 1]) k++; if (k > 1) { d.push(k - 1, r[2 * i], r[2 * i + 1]); i += k; } else { d.push(128, r[2 * i], r[2 * i + 1]); i++; } } }
      this.look = { pic, px: px.slice() }; (this.looks = this.looks || []).push([off, d.length]); return reply(d);
    }
    const mem = this.x[area]; if (!area || off + n > mem.length) return no();
    if (op === 1) return n ? reply([...mem.subarray(off, off + n)]) : no();
    if (area >= 10 || this.battEmpty) return no();
    const small = area === 1 || area === 2 || area >= 8;
    if (op === 2) {
      if (!off) this.xw = { area, next: 0, buf: new Uint8Array(mem.length) };
      const w = this.xw; this.xwrites.push([area, off, n]);
      if (!w || w.area !== area || !n) return no();
      if (off + n === w.next) return out.push(0x06);
      if (off !== w.next) return no();
      w.buf.set(c.slice(9, 9 + n), off); w.next += n;
      if (!small) { for (let a = off; a < off + n; a++) { if (!(a & 4095)) mem.fill(0xFF, a, a + 4096); mem[a] = area === 3 && a < 4 ? 0xFF : w.buf[a]; } this.written = true; }
      return out.push(0x06);
    }
    const w = this.xw; this.xw = null;
    if (n || !w || w.area !== area || off !== w.next || (small || area === 3 ? off !== mem.length : off < 115264)) return no();
    let ok = true; const X = W.ext, z = (a, m) => { let i = a; while (i < a + m && w.buf[i] >= 32 && w.buf[i] < 127) i++; return i < a + m && w.buf.subarray(i, a + m).every(v => !v); };
    if (area === 1) { ok = X.gxGood(w.buf); if (ok) this.x[1] = X.gxLimits(w.buf); }
    else if (area === 2) { ok = w.buf.every(v => v === 0xFF) || W.zones.parse(w.buf).state === "table"; if (ok) this.x[2] = w.buf; }
    else if (area === 8) { const call = X.tx.get(w.buf, "call"); ok = z(0, 11) && (!call || X.callOk(call)) && [0, 1, 2, 3, 4, 5, 6, 7].every(i => z(12 + 25 * i, 25)); if (ok) { w.buf[11] &= 15; this.x[8] = w.buf; } }
    else if (area === 9) { ok = X.aprsGood(w.buf); if (ok) this.x[9] = X.aprsSeal(w.buf); }
    else if (area === 3) { mem.set(W.pics.bootSeal(w.buf.slice(0, 4))); }
    else { ok = W.pics.slotGood(mem) && mem[0] === 0x57; if (ok) mem.set([0x44, 0x4F, 0x4E, 0x45], 60); }
    if (ok) { this.written = true; this.xcommits.push(area); }
    out.push(ok ? 0x06 : 0x15);
  }
  decodeVfo() { const W = G.WX; this.haveVfo = !!(W && W.vfoDecode(this.vfoRaw.subarray(0, 32)) && W.vfoDecode(this.vfoRaw.subarray(32, 64))); }

  /** bytes from the PC; returns what the radio sends back */
  feed(bytes) {
    const out = [];
    this.tick();
    if (this.silent || this.transmitting) return new Uint8Array(0);
    for (const b of bytes) {
      this.last = this.now();
      if (!this.inS) {
        this.win.push(b); if (this.win.length > 16) this.win.shift();
        if (this.win.length === 16 && this.win.every((v, i) => v === HELLO[i])) { this.win = []; this.start(out); }
        continue;
      }
      this.inb.push(b);
      const need = this.needed();
      if (!need || (this.inb[0] === 0x57 && this.inb.length >= 4 && this.inb[3] > 0x80)) { this.inb = []; continue; }
      if (this.inb.length >= need) { const c = this.inb; this.inb = []; if (!this.command(c, out)) { this.end(); } }
    }
    return Uint8Array.from(out);
  }
  /** the 3 s idle end */
  tick() { if (this.inS && this.now() - this.last >= IDLE_MS) this.end(); }
  start(out) { this.inS = true; if (this.own10) { this.x[10] = this.own10; this.own10 = null; } this.xw = null; this.sessions++; this.failed = this.written = this.dirty = false; this.secAddr = -1; this.inb = []; this.log.push("hello"); out.push(0x06); }
  end() { this.flush(); this.inS = false; this.log.push("end"); if (this.onEnd) this.onEnd(this.written); }
  needed() {
    const c = this.inb[0];
    switch (c) {
      case 0x46: case 0x4D: case 0x45: return 1;
      case 0x53: return 25;
      case 0x52: return 4;
      case 0x57: return this.inb.length >= 4 ? 4 + this.inb[3] : 4;
      case 0x50: return 16;
      case 0x58: { const b = this.inb; if (!this.x) return 0; if (b.length >= 2 && b[1] > 3) return 0; if (b.length < 9) return 9; const n = b[7] | b[8] << 8; return n > 256 ? 0 : 9 + (b[1] === 2 ? n : 0) + 2; }
      default: return 0;
    }
  }
  flush() {
    if (this.secAddr >= 0 && this.dirty && this.battEmpty) { this.dirty = false; this.failed = true; return -1; }
    if (this.secAddr >= 0 && this.dirty) { this.flash.set(this.sec, this.secAddr); this.written = true; }
    this.dirty = false; return 0;
  }
  loadSector(a) { a &= ~(SECTOR - 1); if (this.secAddr === a) return 0; if (this.flush()) return -1; this.sec = this.flash.slice(a, a + SECTOR); this.secAddr = a; return 0; }
  inPlace(a, n) { return a + n <= 0x8000 || (a >= 0xA000 && a + n <= 0xB000); }
  readBlock(a, n) {
    if (this.inPlace(a, n)) {
      const s = a & ~(SECTOR - 1);
      if (this.secAddr === s && ((a + n - 1) & ~(SECTOR - 1)) === s) return this.sec.slice(a - s, a - s + n);
      return this.flash.slice(a, a + n);
    }
    const d = new Uint8Array(n).fill(0xFF);
    if (a >= CAL_LO && a + n <= CAL_HI) d.set(this.flash.subarray(a, a + n));
    else if (a === 0x8000 && n <= 64) {
      let rec = this.vfoRaw.slice();
      if (this.haveVfo) { const W = G.WX; rec.set(W.vfoEncode(W.vfoDecode(rec.subarray(0, 32)), rec.subarray(0, 32)), 0); rec.set(W.vfoEncode(W.vfoDecode(rec.subarray(32, 64)), rec.subarray(32, 64)), 32); }
      d.set(rec.subarray(0, n));
    } else if (a === 0x9000 && n <= 64) d.set(this.setRaw.subarray(0, n));
    return d;
  }
  writeBlock(a, d) {
    const n = d.length;
    if (a >= WRITE_TOP || a + n > WRITE_TOP) { this.refused.push(a); return false; }
    if (this.inPlace(a, n)) {
      for (let i = 0; i < n; i++) { if (this.loadSector(a + i)) return false; const k = (a + i) & (SECTOR - 1); if (this.sec[k] !== d[i]) { this.sec[k] = d[i]; this.dirty = true; } }
      return true;
    }
    if (a === 0x8000 && n === 64) { this.vfoRaw = d.slice(); this.decodeVfo(); this.written = true; return true; }
    if (a === 0x9000 && n === 64) { this.setRaw = d.slice(); this.written = true; return true; }
    this.refused.push(a); return false;
  }
  command(c, out) {
    const a = c[1] << 8 | c[2];
    let n = c[3];
    // prog.c command(): all but a look (INFO, reads of areas 10 and 11) puts "PC link" on the screen for the session
    if (c[0] !== 0x45 && !(c[0] === 0x58 && (c[1] === 0 || (c[1] === 1 && (c[2] === 10 || c[2] === 11 || c[2] === 13)))) && this.x && !this.own10) { this.own10 = this.x[10]; this.x[10] = new Uint8Array(32768).fill(0xAA); }
    switch (c[0]) {
      case 0x46: { const inb = this.flash.subarray(0xF230, 0xF245); let r = 1; const o = []; while (o.length < 16 && r < inb.length) { if (r === 5 || r === 10 || r === 15) { r++; continue; } o.push(inb[r++]); } while (o.length < 16) o.push(0xFF); out.push(...o); break; }
      case 0x4D: out.push(0x35, 0x52, 0x4D, 0x49, 0x4E, 0x49, 0x20, 0x20, 0x2B, 0x4C, ...this.flash.subarray(0xF251, 0xF256)); break;
      case 0x53: out.push(0x06); break;
      case 0x50: if (c.every((v, i) => v === HELLO[i])) out.push(0x06); break;
      case 0x52: {
        if (n > 0x80) n = 0x80;
        const d = this.readBlock(a, n); if (a < CAL_LO) scramble(d);
        out.push(0x52, c[1], c[2], n, ...d); this.log.push("R " + a.toString(16)); break;
      }
      case 0x57: {
        const d = Uint8Array.from(c.slice(4)); if (a < CAL_LO) scramble(d);
        const ok = !this.failed && !this.battEmpty && this.writeBlock(a, d);
        this.writes.push(a); this.log.push("W " + a.toString(16) + (ok ? "" : " refused"));
        out.push(ok ? 0x06 : 0x15); break;
      }
      case 0x58: this.xCommand(c, out); break;
      case 0x45: return false;
    }
    return true;
  }
  // test helpers
  channel(n) { return G.WX.chDecode(this.flash.subarray(n * 32, n * 32 + 32)); }
  putChannel(n, rec) { this.flash.set(rec, n * 32); }
}
G.MiniRadio = MiniRadio;
if (typeof module !== "undefined") module.exports = MiniRadio;
})(typeof window !== "undefined" ? window : globalThis);
