// WaveX UV-5R Mini installer: a pretend UV-5R Mini on the end of an in-memory cable.
// WaveX / wavexradio.com. Our own code, modelled on what public notes and logs say a real NRFB V0.05 radio does
// (Open UV-5R Mini issue #118 logs, the #85 recovery notes, Codeplug Studio's notes). It is a model, not the real
// loader: it is for practice and for testing this page, and proves nothing about a real radio.
//
// Update mode (PTT-A + = at power-on): the stock app answers a ping, reads the file's header, table, loader entry and
// loader in 512-byte pieces, then restarts into the loader. The loader says hello at 9600, reads 0x0, 0x200 (several
// times) and 0x3200, announces 0x78000 bytes, waits for the echo, erases 0x4000-0x7C000 and asks for 960 blocks of
// 512 bytes from 0x7B000 down to 0x3200, each request sent twice, taking the next answer of the right length without
// checking its address. Then it checks the app area and, unless app_area_head says it is the last area, the
// voice-prompt area that runs past 0x7C000 (an "affected" radio fails that: 0x88). Its progress record survives
// power cuts: switched on with no keys it starts again, dark screen, without the app.
// Normal mode: the CHIRP programming link with a 64 KB external flash (a W at 0xF000-0xFFFF erases the sector).

import { readUfw, crc16, areaCrypt, u16, u32, cstr, AREA_SOC, AREA_END, AREA_LEN, FLASH_SOC } from './ufw.js';
import { sha256sync } from './sha256sync.js';
import { CMD, frame, le32, FrameParser } from './frames.js';
import { scramble, IDENT } from './clone.js';
import { prng } from './synth.js';

const SEND_HEAD = [0x53, 0x45, 0x4E, 0x44, 0x21];

export class SimRadio {
  /**
   * o: { clock, line (the radio's Endpoint), installed (flashable image it runs now), loaders (accepted loader
   *      SHA-256 list), vm, retained (factory voice data at 0x7C000), affected (its voice data doesn't match),
   *      lateEvery, loseEvery, cutAtBlock, log }
   */
  constructor(o) {
    Object.assign(this, { lateEvery: 0, loseEvery: 0, cutAtBlock: null, vm: 0x95000, affected: false, helloEmpty: true,
      resumeFromRecord: false, log: () => {} }, o);
    this.flash = new Uint8Array(0x100000).fill(0xFF);
    const u = readUfw(o.installed);
    const f = u.files['flash.bin'];
    this.flash.set(o.installed.subarray(f.off, f.off + f.len), FLASH_SOC);
    this.setAffected(this.affected);
    this.record = null;           // the loader's progress record: survives power cuts
    this.gen = 0;
    this.state = 'off';
    this.ext = o.ext ? o.ext.slice() : makeExt();
    this.blocksWritten = 0;
    this.results = [];
  }

  /** Make this radio one with (or without) the mismatched factory voice data that some V0.05 radios have. */
  setAffected(on) {
    this.affected = !!on;
    if (!this.retained) return;
    const r = this.retained.slice();
    if (this.affected) for (let i = 0; i < r.length; i += 97) r[i] ^= 0x5A;
    this.flash.set(r, AREA_END);
  }

  /** What its screen would show. */
  screen() {
    if (this.state === 'off') return this.record ? 'off (an update is unfinished)' : 'off';
    if (this.state === 'dead') return 'dark: does not start';
    if (this.state === 'update') return 'UPDATE...';
    if (this.state === 'loader') return this.blocksNow != null ? `dark: loader writing ${this.blocksNow}/960` : 'dark: loader waiting';
    return 'normal screen';
  }

  // ---------------------------------------------------------------------------------------------- power
  powerOn(keys = 'none') {
    this.gen++;
    const g = this.gen;
    this.parser = new FrameParser();
    this.frames = [];
    this.line.setBaud(9600);
    this.line.unplugged = false;
    const run = async () => {
      try {
        if (this.record) { this.state = 'loader'; this.log('radio: dark screen, its loader waits (unfinished update)'); return await this.loader(g); }
        const boot = this.bootCheck();
        if (!boot.ok) { this.state = 'dead'; this.log('radio: does not start (' + boot.why + ')'); return; }
        if (keys === 'update') { this.state = 'update'; this.log('radio: UPDATE...'); return await this.appStage(g); }
        this.state = 'normal'; this.log('radio: normal start-up');
        return await this.cloneServer(g);
      } catch (e) {
        if (e && e.message === 'off') return;
        this.log('radio: model error ' + (e && e.stack || e));
      }
    };
    this.task = run();
  }
  powerOff() { this.gen++; this.state = 'off'; this.blocksNow = null; this.line.drain(); }
  alive(g) { if (g !== this.gen) throw new Error('off'); }

  /** What the bootloader checks: app_area_head and app.bin entries and the app's CRC. */
  bootCheck() {
    const plain = areaCrypt(this.flash.subarray(AREA_SOC, AREA_END), 0);
    const head = { crc: u16(plain, 0), len: u32(plain, 8), name: cstr(plain, 16, 16) };
    if (head.name !== 'app_area_head' || crc16(plain, 2, 32) !== head.crc) return { ok: false, why: 'no app area' };
    if (crc16(plain, 0x20, head.len) !== u16(plain, 2)) return { ok: false, why: 'app area CRC' };
    const appLen = u32(plain, 32 + 8);
    if (crc16(plain, 0x100, 0x100 + appLen) !== u16(plain, 32 + 2)) return { ok: false, why: 'app CRC' };
    return { ok: true, terminal: u16(plain, 14), appCrc: u16(plain, 32 + 2) };
  }

  // ---------------------------------------------------------------------------------------------- frames
  async send(g, cmd, data) { this.alive(g); await this.line.write(frame(cmd, data)); }
  async nextFrame(g, ms) {
    const end = this.line.now() + ms;
    while (true) {
      this.alive(g);
      if (this.frames.length) return this.frames.shift();
      const left = end - this.line.now();
      if (left <= 0) return null;
      const b = await this.line.read(left);
      this.alive(g);
      if (b) this.frames.push(...this.parser.feed(b));
    }
  }
  /** Ask the host for image bytes. lax: take the next data frame of the right length, whatever its address. */
  async ask(g, off, n, { twice = false, lax = false, wait = 3000, tries = 3 } = {}) {
    const req = new Uint8Array(8); req.set(le32(off), 0); req.set(le32(n), 4);
    for (let k = 0; k < tries; k++) {
      await this.send(g, CMD.DATA, req);
      if (twice) await this.send(g, CMD.DATA, req);
      const end = this.line.now() + wait;
      while (this.line.now() < end) {
        const f = await this.nextFrame(g, end - this.line.now());
        if (!f) break;
        if (f.cmd !== CMD.DATA || f.data.length !== 8 + n) continue;
        if (!lax && (u32(f.data, 0) !== off || u32(f.data, 4) !== n)) continue;
        return f.data.slice(8);
      }
    }
    return null;
  }

  // ---------------------------------------------------------------------------------------------- update mode
  async appStage(g) {
    let f;
    do { f = await this.nextFrame(g, 60000); if (!f) { this.log('radio: no ping, update mode idle'); return; } } while (f.cmd !== CMD.PING);
    await this.send(g, CMD.BAUD, new Uint8Array(0));                  // pong
    let rate = null;
    while (rate === null) {
      f = await this.nextFrame(g, 5000);
      if (!f) return;
      if (f.cmd === CMD.PING) { await this.send(g, CMD.BAUD, new Uint8Array(0)); continue; }
      if (f.cmd === CMD.BAUD && f.data.length >= 4) rate = u32(f.data, 0);
    }
    if (rate !== 9600) { await this.send(g, CMD.BAUD, le32(rate)); this.line.setBaud(rate); return this.appStage2(g); }
    return this.appStage2(g);
  }
  async appStage2(g) {
    const hdr = await this.ask(g, 0, 0x40);
    if (!hdr) return this.log('radio: host stopped answering (app stage)');
    const head = this.dec(hdr);
    if (crc16(head, 2, 0x40) !== u16(head, 0) || cstr(head, 0x10, 8) !== 'AC695N') return this.result(g, 0x83, false);
    const n = u16(head, 8);
    const recs = await this.ask(g, 0x40, 0x50 * n);
    if (!recs) return;
    let ota = null;
    for (let i = 0; i < n; i++) {
      const r = this.dec(recs.subarray(0x50 * i, 0x50 * i + 0x50));
      if (cstr(r, 0x40, 16) === 'ota.bin') ota = { off: u32(r, 8), len: u32(r, 12) };
    }
    if (!ota) return this.result(g, 0x83, false);
    const ent = await this.ask(g, ota.off, 0x20);
    if (!ent || cstr(ent, 16, 16) !== 'uart_user.bin') return this.result(g, 0x83, false);
    const lo = u32(ent, 4), ll = u32(ent, 8);
    const parts = [];
    for (let i = 0; i < ll; i += 0x200) {
      const p = await this.ask(g, ota.off + lo + i, Math.min(0x200, ll - i));
      if (!p) return this.log('radio: host stopped answering (loader download)');
      parts.push(p);
    }
    const loader = new Uint8Array(ll); let o = 0; for (const p of parts) { loader.set(p, o); o += p.length; }
    if (crc16(loader) !== u16(ent, 2)) return this.result(g, 0x83, false);
    if (!this.loaders.includes(sha256sync(loader))) return this.result(g, 0x8F, false);
    this.log('radio: loader stored, restarting into it');
    await this.line.pause(800);
    this.state = 'loader';
    return this.loader(g);
  }
  dec(b) { const o = new Uint8Array(b.length); let k = 0xFFFF; for (let i = 0; i < b.length; i++) { o[i] = b[i] ^ (k & 0xFF); k = (k & 0x8000 ? (k << 1) ^ 0x1021 : k << 1) & 0xFFFF; } return o; }

  async result(g, code, inLoader) {
    this.results.push(code);
    this.log('radio: result ' + code.toString(16));
    await this.send(g, CMD.RESULT, new Uint8Array([code]));
    if (inLoader) await this.nextFrame(g, 2000);
    return code;
  }

  async loader(g) {
    this.line.setBaud(9600);
    // hello until the host answers with a rate
    let rate = null;
    while (rate === null) {
      await this.send(g, CMD.BAUD, this.helloEmpty ? new Uint8Array(0) : le32(9600));   // recorded sessions: empty
      const f = await this.nextFrame(g, 300);
      if (f && f.cmd === CMD.BAUD && f.data.length >= 4) rate = u32(f.data, 0);
    }
    if (rate !== 9600) {
      this.line.setBaud(rate);
      const end = this.line.now() + 700;
      let heard = false;
      while (this.line.now() < end && !heard) {
        await this.send(g, CMD.BAUD, le32(rate));
        const f = await this.nextFrame(g, 200);
        if (f && f.cmd === CMD.BAUD) heard = true;
      }
      if (!heard) { this.log('radio: no answer at ' + rate + ', loader back to 9600'); return this.loader(g); }
    }
    // the reads seen on a radio before it erases
    const first = await this.ask(g, 0, 512, { twice: true });
    if (!first) return this.log('radio: host stopped answering (loader)');
    const head = this.dec(first.subarray(0, 0x40));
    const n = u16(head, 8);
    let fl = null;
    for (let i = 0; i < n; i++) {
      const r = this.dec(first.subarray(0x40 + 0x50 * i, 0x90 + 0x50 * i));
      if (cstr(r, 0x40, 16) === 'flash.bin') fl = { off: u32(r, 8), len: u32(r, 12) };
    }
    if (!fl) return this.result(g, 0x8F, true);
    for (const [o, len] of [[fl.off, 512], [fl.off, 512], [fl.off, 32], [fl.off, 512]]) {
      if (!await this.ask(g, o, len, { twice: true })) return;
    }
    const dir = await this.ask(g, fl.off + 0x3000, 512, { twice: true });
    if (!dir) return;
    const plain = areaCrypt(dir, 0);
    let vm = null;
    for (let o = 0; o < 0x200; o += 32) if (cstr(plain, o + 16, 16) === 'VM') vm = u32(plain, o + 4);
    if (vm !== this.vm) return this.result(g, 0x8F, true);
    if (FLASH_SOC + fl.len > AREA_END) return this.result(g, 0x90, true);
    // announce, wait for the echo, erase. Anything else that arrives meanwhile is kept, as a real receive buffer
    // would: a stray data answer here is taken as the first block's data by the lax reads below (worst case).
    let echoed = false;
    const stray = [];
    for (let k = 0; k < 3 && !echoed; k++) {
      await this.send(g, CMD.LENGTH, le32(AREA_LEN));
      const end = this.line.now() + 3000;
      while (this.line.now() < end) {
        const f = await this.nextFrame(g, end - this.line.now());
        if (!f) break;
        if (f.cmd === CMD.LENGTH && f.data.length >= 4 && u32(f.data, 0) === AREA_LEN) { echoed = true; break; }
        if (f.cmd === CMD.DATA) stray.push(f);
      }
    }
    this.frames.unshift(...stray);
    if (stray.length) this.stray = (this.stray || 0) + stray.length;
    if (!echoed) { this.log('radio: no length echo, nothing erased'); return; }
    const from = this.resumeFromRecord && this.record && this.record.next ? this.record.next : 0;
    this.record = { started: true, next: from };
    this.blocksNow = from;
    if (!from) this.flash.fill(0xFF, AREA_SOC, AREA_END);
    else this.log('radio: continuing from block ' + from);
    await this.line.pause(1500);                                   // the erase
    // 960 blocks, top down
    let count = from, answers = 0;
    for (let a = AREA_END - 512 - from * 512; a >= AREA_SOC; a -= 512) {
      const off = fl.off + (a - FLASH_SOC);
      if (this.cutAtBlock !== null && count === this.cutAtBlock) {
        this.cutAtBlock = null;
        this.log('radio: POWER CUT at block ' + count);
        this.powerOff();
        return;
      }
      if (this.loseEvery && ++answers % this.loseEvery === 0) this.line.mangle = b => { this.line.mangle = null; return b.length > 100 ? b.map((v, i) => i === 40 ? v ^ 1 : v) : b; };
      const data = await this.ask(g, off, 512, { twice: true, lax: true, wait: 1000, tries: 8 });
      if (!data) return this.result(g, 0x88, true);                 // gave up part-way; the record stays
      this.flash.set(data, a);
      this.blocksWritten++;
      count++;
      this.blocksNow = count;
      this.record.next = count;
      if (this.lateEvery && count % this.lateEvery === 0) {
        // a late re-ask of the same block, sent at once (its time-out ran out just as the answer came)
        const req = new Uint8Array(8); req.set(le32(off), 0); req.set(le32(512), 4);
        await this.send(g, CMD.DATA, req);
      }
    }
    // the check after writing
    this.blocksNow = null;
    await this.line.pause(1500);
    const code = this.verify();
    if (code === 0) this.record = null;
    else this.record = { started: true, next: 0 };                 // after a failed check: everything again
    await this.result(g, code, true);
    if (code === 0) {
      this.log('radio: update done, restarting');
      this.state = 'normal';
      this.parser = new FrameParser(); this.frames = [];
      return this.cloneServer(g);
    }
    this.log('radio: check failed, staying in the loader (dark screen)');
    return this.loader(g);
  }

  verify() {
    const plain = areaCrypt(this.flash.subarray(AREA_SOC, AREA_END), 0);
    const len = u32(plain, 8);
    if (crc16(plain, 2, 32) !== u16(plain, 0) || crc16(plain, 0x20, len) !== u16(plain, 2)) return 0x88;
    const appLen = u32(plain, 40);
    if (crc16(plain, 0x100, 0x100 + appLen) !== u16(plain, 34)) return 0x88;
    if (u16(plain, 14) !== 0) return 0;                            // the last area: stop here
    const at = AREA_SOC + len;                                     // the next area's header
    const th = plain.subarray(len, len + 32);
    if (crc16(th, 2, 32) !== u16(th, 0)) return 0x88;
    const elen = u32(th, 8);                                       // the entry's length counts its own 32-byte header
    const inFile = plain.subarray(len + 32);
    let c = crc16(inFile);
    c = crc16(this.flash, AREA_END, at + elen, c);
    return c === u16(th, 2) ? 0 : 0x88;
  }

  // ---------------------------------------------------------------------------------------------- normal mode
  async cloneServer(g) {
    this.line.setBaud(115200);
    const L = this.line;
    while (true) {
      this.alive(g);
      // wait for the greeting
      const id = await L.readBytes(16, 3600 * 1000);
      this.alive(g);
      if (!id) continue;
      if (!id.every((v, i) => v === IDENT[i])) { await L.drain(); continue; }
      await L.write(new Uint8Array([0x06]));
      let lastW = false;
      while (true) {
        const c = await L.readBytes(1, 2000);
        this.alive(g);
        if (!c) { if (lastW) this.log('radio: restarts after the write session'); break; }
        const op = c[0];
        if (op === 0x46) { await L.write(this.ext.slice(0xF230, 0xF240)); continue; }
        if (op === 0x4D) {
          const m = new Uint8Array(15); m.set([...'5RMINI  +L'].map(x => x.charCodeAt(0))); m.set(this.ext.subarray(0xF250, 0xF255), 10);
          await L.write(m); continue;
        }
        if (op === SEND_HEAD[0]) {
          const rest = await L.readBytes(24, 500);
          if (rest && rest[0] === SEND_HEAD[1]) await L.write(new Uint8Array([0x06]));
          continue;
        }
        if (op === 0x52) {
          const a = await L.readBytes(3, 500); if (!a) break;
          const addr = (a[0] << 8) | a[1], n = a[2];
          const d = this.ext.slice(addr, addr + n);
          const out = new Uint8Array(4 + n); out.set([0x52, a[0], a[1], n]); out.set(addr < 0xF000 ? scramble(d) : d, 4);
          await L.write(out); lastW = false; continue;
        }
        if (op === 0x57) {
          const a = await L.readBytes(3, 500); if (!a) break;
          const addr = (a[0] << 8) | a[1], n = a[2];
          const d = await L.readBytes(n, 1000); if (!d) break;
          if (addr >= 0xF000) { this.ext.fill(0xFF, 0xF000, 0x10000); this.log('radio: W at F000+ erased the calibration sector'); }
          this.ext.set(scramble(d), addr);
          await L.write(new Uint8Array([0x06])); lastW = true; continue;
        }
        if (op === 0x45) break;
      }
    }
  }
}

/** A made-up external flash: a few channels, settings, and a calibration table (no real radio's values). */
export function makeExt(seed = 11) {
  const e = new Uint8Array(0x10000).fill(0xFF);
  const chans = [[462.5625, 'FRS 1'], [462.5875, 'FRS 2'], [467.5625, 'FRS 8'], [162.55, 'NOAA 1'], [146.52, 'CALL 2M'], [446.0, 'CALL 70CM']];
  chans.forEach(([mhz, nm], i) => {
    const o = i * 32; e.fill(0, o, o + 32);
    const v = String(Math.round(mhz * 1e5)).padStart(8, '0');
    for (let k = 0; k < 4; k++) e[o + k] = parseInt(v.substr(6 - 2 * k, 2), 16);
    for (let k = 0; k < 4; k++) e[o + 4 + k] = e[o + k];
    e.fill(0xFF, o + 20, o + 32);
    for (let k = 0; k < nm.length; k++) e[o + 20 + k] = nm.charCodeAt(k);
  });
  const r = prng(seed);
  for (let i = 0x9000; i < 0x9040; i++) e[i] = (r() * 16) | 0;
  for (let i = 0xF000; i < 0xF0C0; i++) e[i] = 0x80 + ((r() * 0x50) | 0);
  for (let i = 0xF0C0; i < 0xF0DA; i++) e[i] = 0x60 + (i & 15);
  e[0xF216] = 9;
  [0x13, 0x60, 0x17, 0x40, 0x22, 0x00].forEach((v, i) => { e[0xF230 + 1 + i] = v; });
  e.set([0x30, 0x30, 0x30, 0x30, 0x31, 0x30], 0xF250);
  return e;
}
