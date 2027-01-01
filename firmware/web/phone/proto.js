// WaveX Mini / wavexradio.com: what the phone and the radio say to each other (docs/PHONE-LINK.md). Our own code.
export const T = { HELLO: 1, STATUS: 2, TEXTS: 3, SEND: 4, STOP: 5, QUICK: 6, QUICKSET: 7, CALL: 8, POS: 9, CLOCK: 10, TUNE: 11,
  BEACON: 12, APRSMSG: 13, SEEN: 14, BYE: 15, EV_STATUS: 0xC2, EV_TEXT: 0xC3, EV_APRS: 0xCD };
export const TUNE = { UP: 0, DOWN: 1, FREQ: 2, SIDE: 3, CHANNEL: 4, MODE: 5 };
export const F = { RX: 1, TX: 2, SCAN: 4, CH: 8, SIDE_B: 16, CLOCK: 64, POS: 128, APRS_POS: 256, SIMPLE: 512, APRS: 1024, CAN_SEND: 2048 };

export function crc16(b) {
  let c = 0;
  for (const x of b) { c ^= x << 8; for (let i = 0; i < 8; i++) c = c & 0x8000 ? (c << 1 ^ 0x1021) & 0xFFFF : c << 1 & 0xFFFF; }
  return c;
}
export function frame(type, seq, payload = []) {
  const b = [type, seq, payload.length, ...payload], c = crc16(b);
  return Uint8Array.from([0xA5, ...b, c & 255, c >> 8]);
}

// Bytes in, whole frames with a right CRC out.
export class Parser {
  constructor(onFrame) { this.onFrame = onFrame; this.b = []; this.t = 0; }
  reset() { this.b = []; }
  push(bytes) {
    const now = Date.now();
    if (this.b.length && now - this.t > 3000) this.b = [];
    this.t = now;
    for (const x of bytes) this.b.push(x);
    for (;;) {
      const i = this.b.indexOf(0xA5);
      if (i < 0) { this.b = []; return; }
      if (i) this.b.splice(0, i);
      if (this.b.length < 4 || this.b.length < this.b[3] + 6) return;
      const n = this.b[3], c = this.b[n + 4] | this.b[n + 5] << 8;
      if (crc16(this.b.slice(1, n + 4)) !== c) { this.b.shift(); continue; }     // not a frame: look on behind it
      const f = this.b.splice(0, n + 6);
      this.onFrame({ type: f[1], seq: f[2], d: Uint8Array.from(f.slice(4, n + 4)) });
    }
  }
}

const enc = s => Array.from(s, c => c.charCodeAt(0));
const i32 = v => [v & 255, v >> 8 & 255, v >> 16 & 255, v >> 24 & 255];
class Read {
  constructor(d, at = 0) { this.d = d; this.v = new DataView(d.buffer, d.byteOffset, d.byteLength); this.i = at; }
  u8() { return this.v.getUint8(this.i++); }
  i8() { return this.v.getInt8(this.i++); }
  u16() { this.i += 2; return this.v.getUint16(this.i - 2, true); }
  u32() { this.i += 4; return this.v.getUint32(this.i - 4, true); }
  rest() { const s = String.fromCharCode(...this.d.subarray(this.i)); this.i = this.d.length; return s; }
  str() { const n = this.u8(); this.i += n; return String.fromCharCode(...this.d.subarray(this.i - n, this.i)); }
}

// What the radio refuses, in its own words.
export class Refused extends Error {}

export function readStatus(r) {
  const s = { batt: r.u8(), cv: r.u16(), min: r.u16(), flags: r.u16(), dbm: r.i8(), ch: r.u16(), rx: r.u32() * 10, tx: r.u32() * 10,
    unread: r.u8(), maxChars: r.u8(), textState: r.u8(), tryNo: r.u8(), name: r.str(), why: r.str() };
  if (s.batt === 255) s.batt = null;
  if (s.min === 0xFFFF) s.min = null;
  return s;
}

// transport: { write(bytes) -> Promise, onData } (ble.js BleLink, or the pretend radio of sim.js)
export class PhoneLink {
  constructor(transport, { onStatus = () => {}, onText = () => {}, onAprs = () => {} } = {}) {
    Object.assign(this, { transport, onStatus, onText, onAprs, seq: 0, waiting: null, line: Promise.resolve() });
    this.parser = new Parser(f => this._frame(f));
    transport.onData = b => this.parser.push(b);
  }

  reset() {                                      // the link is new: nothing half read, nobody waiting
    this.parser.reset();
    if (this.waiting) { this.waiting.no(new Error('The link was lost')); this.waiting = null; }
  }

  _frame(f) {
    if (f.type === T.EV_STATUS) this.onStatus(readStatus(new Read(f.d)));
    else if (f.type === T.EV_TEXT) {
      const r = new Read(f.d);
      const m = { id: r.u32(), at: Date.now() - r.u32() * 1000, mine: r.u8() === 1, st: r.u8(), tries: r.u8(), max: r.u8(), from: r.u8(), dbm: r.i8(), report: r.i8() };
      m.text = r.rest();
      this.onText(m);
    } else if (f.type === T.EV_APRS) {
      const r = new Read(f.d);
      const m = { id: r.u32(), at: Date.now() - r.u32() * 1000, mine: r.u8() === 1, st: r.u8(), who: r.str() };
      m.text = r.rest();
      this.onAprs(m);
    } else if (this.waiting && f.type === (this.waiting.type | 0x80) && f.seq === this.waiting.seq) {
      const w = this.waiting;
      this.waiting = null;
      w.yes(f.d);
    }
  }

  // one at a time, in order
  ask(type, payload = [], ms = 5000) {
    const job = this.line.then(() => new Promise((yes, no) => {
      const seq = this.seq = this.seq % 255 + 1;
      const t = setTimeout(() => { this.waiting = null; no(new Error('The radio did not answer')); }, ms);
      this.waiting = { type, seq, yes: d => { clearTimeout(t); yes(d); }, no: e => { clearTimeout(t); no(e); } };
      this.transport.write(frame(type, seq, payload)).catch(e => { if (this.waiting && this.waiting.seq === seq) { this.waiting = null; clearTimeout(t); no(e); } });
    })).then(d => {
      if (d[0] === 1) throw new Refused(String.fromCharCode(...d.subarray(1)));
      if (d[0]) throw new Error(d[0] === 2 ? 'This radio\'s version doesn\'t know that: update it' : 'The radio did not understand');
      return d;
    });
    this.line = job.catch(() => {});
    return job;
  }

  async hello(live = true) {
    const r = new Read(await this.ask(T.HELLO, [1, live ? 1 : 0]), 1);
    return { proto: r.u8(), pub: (r.u8() & 1) === 1, version: r.str(), call: r.str() };
  }
  async status() { return readStatus(new Read(await this.ask(T.STATUS), 1)); }
  texts() { return this.ask(T.TEXTS); }
  send(text) { return this.ask(T.SEND, enc(text)); }
  stop() { return this.ask(T.STOP); }
  seen() { return this.ask(T.SEEN); }
  async quick() { const r = new Read(await this.ask(T.QUICK), 1), q = []; while (r.i < r.d.length) q.push(r.str()); return q; }
  setQuick(i, text) { return this.ask(T.QUICKSET, [i, ...enc(text)]); }
  setCall(call) { return this.ask(T.CALL, enc(call)); }
  setPosition(lat, lon, aprs) { return this.ask(T.POS, [...i32(Math.round(lat * 1e5)), ...i32(Math.round(lon * 1e5)), aprs ? 3 : 1]); }
  clearPosition(aprs) { return this.ask(T.POS, [...i32(0), ...i32(0), aprs ? 2 : 0]); }
  setClock(d = new Date()) {                     // the offset goes in half hours; a quarter hour's rest goes into the time
    const off = -d.getTimezoneOffset(), half = Math.floor(off / 30), u = new Date(d.getTime() + (off - half * 30) * 60000);
    return this.ask(T.CLOCK, [u.getUTCFullYear() & 255, u.getUTCFullYear() >> 8, u.getUTCMonth() + 1, u.getUTCDate(), u.getUTCHours(), u.getUTCMinutes(), u.getUTCSeconds(), half & 255]);
  }
  tune(what, value = 0) { return this.ask(T.TUNE, [what, ...i32(value)]); }
  setFrequency(hz) { return this.tune(TUNE.FREQ, Math.round(hz / 10)); }
  beacon() { return this.ask(T.BEACON, [], 12000); }
  aprsMessage(to, text) { return this.ask(T.APRSMSG, [...enc(to), 0, ...enc(text)], 12000); }
}
