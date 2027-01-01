// WaveX Mini / wavexradio.com: a pretend radio for "Try it without a radio". It speaks the radio's side of the same frames
// (proto.js) over the same calls as ble.js, so the page can't tell. Nothing is sent anywhere. Our own code.
import { Parser, frame, T, TUNE, F } from './proto.js';

const str = s => [s.length, ...bytes(s)];
const bytes = s => Array.from(s, c => c.charCodeAt(0));
const u16 = v => [v & 255, v >> 8 & 255], u32 = v => [...u16(v & 0xFFFF), ...u16(v >>> 16)];
const word = b => (b[0] | b[1] << 8 | b[2] << 16) + b[3] * 0x1000000;
const CH = [['SIMPLEX', 14652000, 14652000], ['GMRS 15', 46255000, 46255000], ['NOAA 1', 16255000, 0], ['UHF CALL', 44600000, 44600000]];
const ANSWERS = ['YES, 73', 'OK, SEE YOU THERE', 'GOT IT'];

export class PretendRadio {
  constructor({ onState = null, speed = 1 } = {}) {
    this.onState = onState; this.onData = null; this.state = 'off'; this.speed = speed;
    this.name = 'Pretend radio';
    this.parser = new Parser(f => this._ask(f));
  }
  get connected() { return this.state === 'connected'; }
  _set(s) { this.state = s; if (this.onState) this.onState(s); }
  async connect() {
    this._set('connecting');
    await new Promise(r => setTimeout(r, 400 / this.speed));
    const now = Date.now();
    this.t0 = now - 3600000;
    this.r = { side: 0, sides: [{ mode: 1, ch: 0, freq: 14652000 }, { mode: 0, ch: 1, freq: 44600625 }], call: 'N0CALL', pos: null, aprsPos: null, clock: false, unread: 1,
      batt: 84, live: false, quick: ['OK', 'YES', 'NO', 'ON MY WAY', 'CALL ME', 'WHERE ARE YOU?', 'BACK SOON', '73'], texts: [], aprs: [], rx: 0, tx: 0, aprsOpen: false, out: null, n: 0 };
    this._text(false, 'AT THE TRAILHEAD, 10 MIN LATE', 0, now - 900000);
    Object.assign(this._text(true, 'OK, WE WAIT BY THE BRIDGE', 2, now - 840000), { tries: 2, max: 8, report: -91 });
    this.timer = setInterval(() => this._tick(), 250 / this.speed);
    this._set('connected');
  }
  disconnect() { clearInterval(this.timer); this.parser.reset(); this._set('off'); }
  async write(b) { setTimeout(() => this.connected && this.parser.push(b), 15); }

  _tell(f) {                                     // as the radio does: 20 bytes at a time
    for (let i = 0; i < f.length; i += 20) { const p = f.slice(i, i + 20); setTimeout(() => this.connected && this.onData && this.onData(p), 5); }
  }
  _text(mine, text, st, at = Date.now()) {
    const m = { id: (at - this.t0 + this.r.n++) >>> 0, at, mine, text, st, tries: 0, max: mine ? 8 : 0, dbm: mine ? 0 : -78, report: 0 };
    this.r.texts.push(m);
    return m;
  }
  _side() { return this.r.sides[this.r.side]; }
  _now() { const s = this._side(), c = CH[s.ch]; return s.mode ? { name: c[0], rx: c[1], tx: c[2], ch: s.ch + 1 } : { name: '', rx: s.freq, tx: s.freq, ch: 0 }; }
  _why() { const n = this._now(); return !n.tx ? 'Receive only' : n.rx >= 46200000 ? 'GMRS: receive only' : !this.r.call ? 'Set your call sign' : ''; }
  _status() {
    const r = this.r, s = this._side(), n = this._now(), why = this._why();
    const f = (r.rx ? F.RX : 0) | (r.tx ? F.TX : 0) | (s.mode ? F.CH : 0) | (r.side ? F.SIDE_B : 0) | (r.clock ? F.CLOCK : 0) | (r.pos ? F.POS : 0) | (r.aprsPos ? F.APRS_POS : 0)
      | (r.aprsOpen ? F.APRS : 0) | (why ? 0 : F.CAN_SEND);
    return [r.batt, ...u16(762), ...u16(505), ...u16(f), (r.rx ? -78 : -127) & 255, ...u16(n.ch), ...u32(n.rx), ...u32(n.tx), r.unread, n.rx >= 46200000 ? 25 : 50,
      r.out ? 3 : 1, r.out ? r.out.tries : 0, ...str(n.name), ...str(why)];
  }
  _tellText(m) { this._tell(frame(T.EV_TEXT, 0, [...u32(m.id), ...u32(Math.round((Date.now() - m.at) / 1000)), m.mine ? 1 : 0, m.st, m.tries, m.max, 0x5A, m.dbm & 255, m.report & 255, ...bytes(m.text)])); m.told = m.st + '/' + m.tries; }
  _tellAprs(m) { this._tell(frame(T.EV_APRS, 0, [...u32(m.id), ...u32(Math.round((Date.now() - m.at) / 1000)), 1, m.st, ...str(m.who), ...bytes(m.text)])); m.told = m.st; }

  _tick() {
    const r = this.r;
    r.n2 = (r.n2 || 0) + 1;
    if (r.tx) r.tx--;
    if (r.rx) r.rx--;
    if (r.out && r.n2 % 5 === 0) {
      const m = r.out;
      if (m.tries < (/NOBODY/.test(m.text) ? m.max : 1)) { m.tries++; r.tx = 3; }
      else {
        m.st = /NOBODY/.test(m.text) ? 6 : 2;
        m.report = m.st === 2 ? -88 : 0;
        r.out = null;
        if (m.st === 2 && /\?|WHERE|HELLO/.test(m.text)) { r.answer = 14; }
      }
    }
    if (r.answer) {
      r.answer--;
      if (r.answer < 5) r.rx = 2;
      if (!r.answer) { this._text(false, ANSWERS[r.n % ANSWERS.length], 0); r.unread++; }
    }
    for (const a of r.aprs) if (a.st === 1 && Date.now() - a.at > 4000 / this.speed) a.st = 2;
    if (!r.live) return;
    for (const m of r.texts) if (m.told !== m.st + '/' + m.tries) this._tellText(m);
    if (r.aprsOpen) for (const m of r.aprs) if (m.told !== m.st) this._tellAprs(m);
    const s = this._status(), k = s.join();
    if (k !== r.told || r.n2 % 20 === 0) { r.told = k; this._tell(frame(T.EV_STATUS, 0, s)); }
  }

  _ask({ type, seq, d }) {
    const r = this.r, say = (res, more = []) => this._tell(frame(type | 0x80, seq, [res, ...more])), no = why => say(1, bytes(why)), text = String.fromCharCode(...d);
    const s = this._side();
    switch (type) {
      case T.HELLO: say(0, [1, 0, ...str('0.2.0'), ...str(r.call)]); r.live = (d[1] & 1) === 1; r.told = null; r.texts.forEach(m => { m.told = null; }); r.aprs.forEach(m => { m.told = null; }); return;
      case T.STATUS: return say(0, this._status());
      case T.TEXTS: r.texts.forEach(m => { m.told = null; }); return say(0);
      case T.SEND:
        if (r.out) return no('Wait: one is going out');
        if (this._why()) return no(this._why());
        r.out = this._text(true, text, 1);
        return say(0);
      case T.STOP: if (!r.out) return no('Nothing is going out'); r.out.st = 4; r.out = null; return say(0);
      case T.QUICK: return say(0, r.quick.flatMap(str));
      case T.QUICKSET: r.quick[d[0]] = text.slice(1); return say(0);
      case T.CALL: { const c = text.toUpperCase(); if (c && !/^(?=.*[A-Z])(?=.*[0-9])[A-Z0-9/]{3,10}$/.test(c)) return no('Not a call sign'); r.call = c; return say(0); }
      case T.POS: { const p = d[8] & 1 ? [word(d) | 0, word(d.subarray(4)) | 0] : null; r.pos = p; if (d[8] & 2) r.aprsPos = p; return say(0); }
      case T.CLOCK: r.clock = true; return say(0);
      case T.TUNE: {
        const v = word(d.subarray(1));
        if (d[0] === TUNE.UP || d[0] === TUNE.DOWN) { const k = d[0] === TUNE.UP ? 1 : -1; if (s.mode) s.ch = (s.ch + k + CH.length) % CH.length; else s.freq += k * 1250; }
        else if (d[0] === TUNE.FREQ) { if (v < 1800000 || v > 99999999) return no('Out of range'); s.mode = 0; s.freq = v; }
        else if (d[0] === TUNE.SIDE) r.side ^= 1;
        else if (d[0] === TUNE.CHANNEL) { if (!v || v > CH.length) return no('Empty channel'); s.mode = 1; s.ch = v - 1; }
        else s.mode ^= 1;
        return say(0);
      }
      case T.BEACON: if (!r.call) return no('Set your call sign'); if (!r.aprsPos) return no('Set APRS\'s position first'); r.aprsOpen = true; r.tx = 4; setTimeout(() => say(0), 1200 / this.speed); return;
      case T.APRSMSG: { const k = text.indexOf('\0'); r.aprsOpen = true; r.tx = 4; r.aprs.push({ id: r.n++ + 1, at: Date.now(), who: text.slice(0, k), text: text.slice(k + 1), st: 1 }); setTimeout(() => say(0), 1200 / this.speed); return; }
      case T.SEEN: r.unread = 0; return say(0);
      case T.BYE: r.live = false; return say(0);
      default: return say(2, bytes('Not in this version'));
    }
  }
}
