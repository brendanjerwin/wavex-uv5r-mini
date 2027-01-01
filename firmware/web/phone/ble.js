// WaveX Mini / wavexradio.com: bytes to and from the radio over Bluetooth (Web Bluetooth). Our own code, no libraries.
//
// The radio is a "Nordic UART" device: one characteristic it receives on, one it sends on. Only a paired phone or PC gets
// at them: the first use asks for the six digits the radio shows (radio: Phone > Pair a phone), later ones don't.
//
//     import { BleLink } from './ble.js';
//     const link = new BleLink({ onState: s => ..., onData: bytes => ... });
//     await link.connect();                 // in a click: the browser shows its list of radios
//     await link.write(bytes);              // comes back when the radio's side has them
//     const four = await link.readBytes(4, 1000);     // null: not in time
//
// Bytes that come go to onData if there is one, else they wait for read() / readBytes(): the same calls as the cable's
// links of the WaveX installer and channel manager (now, pause, write, drain, waitData, readBytes, read), so their
// programming code runs over it as it is. Over Bluetooth answers take longer: give each block 4 s.
//
// A link that drops comes back by itself (state 'lost', then 'connected') until disconnect() is called; onData's reader
// starts again from nothing, so throw away a half read frame on 'connected'.
// States: 'off', 'choosing', 'connecting', 'pairing', 'connected', 'lost'.

export const NUS = '6e400001-b5a3-f393-e0a9-e50e24dcca9e';
export const NUS_RX = '6e400002-b5a3-f393-e0a9-e50e24dcca9e';   // we write
export const NUS_TX = '6e400003-b5a3-f393-e0a9-e50e24dcca9e';   // the radio tells
export const CHUNK = 20;

export function bleSupport() {
  const nav = globalThis.navigator || {};
  const ua = nav.userAgent || '';
  const ios = /iPhone|iPad|iPod/.test(ua) || (/Macintosh/.test(ua) && (nav.maxTouchPoints || 0) > 1);
  if (nav.bluetooth) return { ok: true, ios };
  if (globalThis.isSecureContext === false) return { ok: false, ios, why: 'insecure' };
  return { ok: false, ios, why: ios ? 'ios' : /Firefox/.test(ua) ? 'firefox' : /Safari/.test(ua) && !/Chrome/.test(ua) ? 'safari' : 'browser' };
}

const wait = ms => new Promise(r => setTimeout(r, ms));
function inTime(p, ms, what) {
  let t;
  return Promise.race([p, new Promise((_, no) => { t = setTimeout(() => no(new Error(what)), ms); })]).finally(() => clearTimeout(t));
}

export class BleLink {
  constructor({ onData = null, onState = null, bluetooth = null } = {}) {
    this.onData = onData;
    this.onState = onState;
    this.bt = bluetooth || (globalThis.navigator && navigator.bluetooth);
    this.state = 'off';
    this.device = null;
    this.rx = null;
    this.buf = [];
    this.waiters = [];
    this.wanted = false;
    this.queue = Promise.resolve();
    this.round = 0;
    this._gone = () => this._lost();
    this._got = e => this._data(new Uint8Array(e.target.value.buffer, e.target.value.byteOffset, e.target.value.byteLength).slice());
  }

  get name() { return (this.device && this.device.name) || 'WaveX Mini'; }
  get connected() { return this.state === 'connected'; }

  _set(s, detail) {
    if (this.state === s && !detail) return;
    this.state = s;
    if (this.onState) this.onState(s, detail);
  }

  // The browser's list, then the link. Must be called from a click or tap.
  async connect() {
    if (!this.bt) throw new Error('This browser has no Bluetooth for pages');
    this._set('choosing');
    let dev;
    try {
      dev = await this.bt.requestDevice({ filters: [{ services: [NUS] }, { namePrefix: 'WaveX' }], optionalServices: [NUS] });
    } catch (e) {
      this._set(this.wanted && this.device ? 'lost' : 'off');
      throw e;
    }
    await this.use(dev);
  }

  // A radio this browser was allowed before (only where the browser keeps them): true if there was one.
  async known() {
    if (!this.bt || !this.bt.getDevices) return false;
    const list = await this.bt.getDevices();
    if (!list.length) return false;
    await this.use(list[0]);
    return true;
  }

  async use(dev) {
    if (this.device && this.device !== dev) this.device.removeEventListener('gattserverdisconnected', this._gone);
    this.device = dev;
    dev.removeEventListener('gattserverdisconnected', this._gone);
    dev.addEventListener('gattserverdisconnected', this._gone);
    this.wanted = true;
    const round = ++this.round;
    try {
      await this._open(round);
    } catch (e) {
      if (round === this.round) {
        this.wanted = false;
        try { dev.gatt.disconnect(); } catch { /* it wasn't */ }
        this._set('off');
      }
      throw e;
    }
  }

  async _open(round) {
    this._set('connecting');
    this.rx = null;
    this.buf = [];
    const gatt = await inTime(this.device.gatt.connect(), 20000, 'The radio did not answer');
    const svc = await inTime(gatt.getPrimaryService(NUS), 15000, 'The radio did not answer');
    const rx = await svc.getCharacteristic(NUS_RX), tx = await svc.getCharacteristic(NUS_TX);
    this._set('pairing');                  // the first encrypted step: the phone may ask for the six digits here
    tx.removeEventListener('characteristicvaluechanged', this._got);
    tx.addEventListener('characteristicvaluechanged', this._got);
    // some systems refuse the first try and pair only then: asked again while the radio's window (2 minutes) is open
    const end = Date.now() + 110000;
    for (;;) {
      try {
        await inTime(tx.startNotifications(), 60000, 'Pairing took too long');
        break;
      } catch (e) {
        if (round !== this.round || !gatt.connected || Date.now() > end || !/authenti|encrypt|not permitted|GATT operation|NotSupported|Security/i.test(String(e))) throw e;
        await wait(1500);
      }
    }
    if (round !== this.round) throw new Error('Stopped');
    this.rx = rx;
    this._set('connected');
  }

  async _lost() {
    this.rx = null;
    this._wake();
    if (!this.wanted || this.state === 'connecting' || this.state === 'pairing') return;
    this._set('lost');
    const round = ++this.round;
    for (let n = 0; this.wanted && round === this.round; n++) {
      await wait(Math.min(500 * 2 ** n, 10000));
      if (!this.wanted || round !== this.round) return;
      try {
        await this._open(round);
        return;
      } catch { /* out of reach, or off: again a little later */
        if (this.wanted && round === this.round) this._set('lost');
      }
    }
  }

  disconnect() {
    this.wanted = false;
    this.round++;
    this.rx = null;
    if (this.device && this.device.gatt.connected) this.device.gatt.disconnect();
    this._wake();
    this._set('off');
  }

  // 20 bytes a packet; the last one of each call is answered by the radio's side, so calls never run ahead of it.
  write(bytes) {
    const b = Uint8Array.from(bytes);
    const job = this.queue.then(async () => {
      for (let i = 0; i < b.length; i += CHUNK) {
        const rx = this.rx, part = b.subarray(i, i + CHUNK), last = i + CHUNK >= b.length;
        if (!rx) throw new Error('Not connected');
        if (!last && rx.writeValueWithoutResponse) await rx.writeValueWithoutResponse(part);
        else if (rx.writeValueWithResponse) await rx.writeValueWithResponse(part);
        else await rx.writeValue(part);
      }
    });
    this.queue = job.catch(() => {});
    return job;
  }

  _data(b) {
    if (this.onData) { this.onData(b); return; }
    for (const x of b) this.buf.push(x);
    this._wake();
  }
  _wake() { this.waiters.splice(0).forEach(f => f()); }

  // the same calls as the cable's links
  now() { return Date.now(); }
  pause(ms) { return wait(ms); }
  async drain() { this.buf = []; }
  waitData(ms) {
    return new Promise(res => {
      const t = setTimeout(() => res(false), ms);
      this.waiters.push(() => { clearTimeout(t); res(true); });
    });
  }
  async readBytes(n, ms) {
    const end = Date.now() + ms;
    while (this.buf.length < n) {
      const left = end - Date.now();
      if (left <= 0 || !this.rx || !await this.waitData(left)) break;
    }
    return this.buf.length < n ? null : Uint8Array.from(this.buf.splice(0, n));
  }
  async read(ms) {
    if (!this.buf.length && ms > 0 && this.rx) await this.waitData(ms);
    return this.buf.length ? Uint8Array.from(this.buf.splice(0)) : null;
  }
}
