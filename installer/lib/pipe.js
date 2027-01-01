// WaveX UV-5R Mini installer: clocks and an in-memory serial line, for the practice radio and the tests.
// WaveX / wavexradio.com. Our own code.
//
// An Endpoint is one end of a serial line. It has the same calls as the Web Serial link the page uses (now, pause,
// write, read, readBytes, drain), so the update and backup code runs unchanged against the simulated radio.
// Bytes take 10 bits each on the wire at the line's baud rate (divided by `speed` in the practice mode), and the
// line carries one write after another. If the two ends are at different rates, the bytes arrive garbled.

export class RealClock {
  now() { return (globalThis.performance || Date).now(); }
  at(t, fn) {
    const d = t - this.now();
    if (d > 3 || typeof MessageChannel === 'undefined') { const id = setTimeout(fn, Math.max(0, d)); return () => clearTimeout(id); }
    // short waits: a message, not a timer (nested timers are held to 4 ms each)
    let dead = false;
    const ch = new MessageChannel();
    ch.port1.onmessage = () => {
      if (dead) { ch.port1.close(); return; }
      if (this.now() >= t) { ch.port1.close(); fn(); } else ch.port2.postMessage(0);
    };
    ch.port2.postMessage(0);
    return () => { dead = true; };
  }
  sleep(ms) { return new Promise(r => this.at(this.now() + ms, r)); }
}

/** A virtual clock: time moves only when nothing else can run. drive(promise) runs a test to the end in no time. */
export class VClock {
  constructor() { this.t = 0; this.q = []; this.seq = 0; }
  now() { return this.t; }
  at(t, fn) {
    const e = { t: Math.max(t, this.t), fn, seq: this.seq++, dead: false };
    this.q.push(e);
    return () => { e.dead = true; };
  }
  sleep(ms) { return new Promise(r => this.at(this.t + Math.max(0, ms), r)); }
  async drive(promise, limitMs = 6 * 3600 * 1000) {
    let settled = false, value, error;
    promise.then(v => { settled = true; value = v; }, e => { settled = true; error = e; });
    const tick = () => new Promise(r => setImmediate(r));
    while (true) {
      await tick();
      if (settled) break;
      this.q = this.q.filter(e => !e.dead);
      if (!this.q.length) { await tick(); if (settled) break; throw new Error('virtual clock: nothing left to run (deadlock)'); }
      this.q.sort((a, b) => a.t - b.t || a.seq - b.seq);
      const t = this.q[0].t;
      if (t > limitMs) throw new Error('virtual clock: time limit');
      this.t = t;
      const due = this.q.filter(e => e.t === t);
      this.q = this.q.filter(e => e.t !== t);
      for (const e of due) e.fn();
    }
    if (error) throw error;
    return value;
  }
}

export class Endpoint {
  constructor(clock, name = '') {
    this.clock = clock; this.name = name; this.peer = null; this.baud = 9600; this.speed = 1;
    this.chunks = []; this.waiters = []; this.lineFree = 0; this.mangle = null; this.unplugged = false;
    // what this end's writes suffer on the way (tests): extra delay up to jitter ms (order kept), a chance of being
    // split in two pieces, a fixed lag; rnd is a seeded random source
    this.jitter = 0; this.splitProb = 0; this.lag = 0; this.rnd = Math.random; this.lastDelivery = 0;
  }
  static pair(clock, a = 'host', b = 'radio') {
    const x = new Endpoint(clock, a), y = new Endpoint(clock, b);
    x.peer = y; y.peer = x;
    return [x, y];
  }
  now() { return this.clock.now(); }
  pause(ms) { return this.clock.sleep(ms); }
  setBaud(b) { this.baud = b; }
  wire(n) { return n * 10000 / this.baud / this.speed; }
  async write(bytes) {
    if (this.unplugged || !this.peer) return;
    const peer = this.peer, rate = this.baud, copy = bytes.slice();
    const start = Math.max(this.clock.now(), this.lineFree);
    const end = start + this.wire(copy.length);
    this.lineFree = end;
    const at = t => Math.max(t + this.lag + (this.jitter ? this.rnd() * this.jitter : 0), this.lastDelivery);
    if (this.splitProb && copy.length > 1 && this.rnd() < this.splitProb) {
      const k = 1 + Math.floor(this.rnd() * (copy.length - 1));
      const t1 = at(start + this.wire(k)); this.lastDelivery = t1;
      const t2 = at(end); this.lastDelivery = t2;
      this.clock.at(t1, () => peer.deliver(copy.slice(0, k), rate));
      this.clock.at(t2, () => peer.deliver(copy.slice(k), rate));
    } else {
      const t = at(end); this.lastDelivery = t;
      this.clock.at(t, () => peer.deliver(copy, rate));
    }
  }
  deliver(bytes, rate) {
    if (this.unplugged) return;
    let b = bytes;
    if (rate !== this.baud) b = b.map((v, i) => (v * 7 + i * 13 + 0x5A) & 0xFF);   // wrong rate: garbage
    if (this.mangle) b = this.mangle(b);
    if (!b || !b.length) return;
    this.chunks.push({ bytes: b, at: this.clock.now() });
    const w = this.waiters; this.waiters = [];
    for (const f of w) f();
  }
  avail() { return this.chunks.reduce((s, c) => s + c.bytes.length, 0); }
  takeAll() {
    const n = this.avail(); const out = new Uint8Array(n);
    let o = 0; for (const c of this.chunks) { out.set(c.bytes, o); o += c.bytes.length; }
    this.chunks = [];
    return out;
  }
  takeN(n) {
    const at = this.chunks.length ? this.chunks[this.chunks.length - 1].at : this.clock.now();
    const all = this.takeAll();
    if (all.length > n) this.chunks = [{ bytes: all.slice(n), at }];
    return all.slice(0, n);
  }
  /** The chunks that have arrived, each with its arrival time, waiting up to ms for one (0: what is there now). */
  async readChunks(ms) {
    if (!this.chunks.length && ms > 0) await this.waitData(ms);
    const c = this.chunks; this.chunks = [];
    return c;
  }
  waitData(ms) {
    return new Promise(res => {
      let done = false;
      const cancel = this.clock.at(this.clock.now() + ms, () => { if (!done) { done = true; res(false); } });
      this.waiters.push(() => { if (!done) { done = true; cancel(); res(true); } });
    });
  }
  /** Whatever has arrived, waiting up to ms for something (0: what is there now). */
  async read(ms) {
    if (!this.avail() && ms > 0) await this.waitData(ms);
    return this.avail() ? this.takeAll() : null;
  }
  /** Exactly n bytes, or null after ms. */
  async readBytes(n, ms) {
    const end = this.clock.now() + ms;
    while (this.avail() < n) {
      const left = end - this.clock.now();
      if (left <= 0 || !await this.waitData(left)) break;
    }
    return this.avail() >= n ? this.takeN(n) : null;
  }
  async drain() { this.chunks = []; }
}
