// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// link: the two ways to the radio behind one interface, so everything else doesn't care which it is:
//   static supported(), static pick() (in a click)       info() -> { chip, ids }      open(), close(), onLost(e), gone
//   write(bytes), readBytes(n, ms) -> bytes | null, drain(), pause(ms), now()
// serial.js SerialLink is the programming cable. BtLink is Bluetooth, on web/phone/ble.js (build.py puts it in as WX.Ble).
// Bluetooth's answers take longer: BtLink's clock runs at a quarter of the speed, so every waiting time in proto.js and
// ext.js is four times as long there and their code stays the cable's own.
(function (WX) {
"use strict";
const SLOWER = 4;
class BtLink {
  constructor() { this.b = new WX.Ble.BleLink({ onState: (s, d) => this.state(s, d) }); this.gone = false; this.onLost = null; this.on = false; this.bt = true; this.onStep = null; }
  static supported() { return typeof navigator !== "undefined" && !!navigator.bluetooth && !!WX.Ble; }
  static async pick() { return new BtLink(); }                    // (the browser's list comes with open(), still in the click)
  info() { return { chip: "Bluetooth", ids: "" }; }
  state(s) {
    if (this.onStep) this.onStep(s);
    if (s === "lost" && this.on) { this.gone = true; this.on = false; this.b.disconnect(); if (this.onLost) { const f = this.onLost; setTimeout(() => f(new Error("Bluetooth lost the radio")), 0); } }
  }
  async open() {
    try { await this.b.connect(); this.on = true; }
    catch (e) {
      if (e && e.name === "NotFoundError") throw e;
      throw new Error((e && e.message || "Bluetooth didn't connect") + ". On the radio open Phone and turn Bluetooth on; the first time choose Pair a phone and type the six digits it shows. Keep the radio close.");
    }
  }
  async close() { this.on = false; this.b.disconnect(); }
  now() { return performance.now() / SLOWER; }
  pause(ms) { return new Promise(r => setTimeout(r, ms)); }
  async write(bytes) { if (this.gone || !this.on) throw new Error("Bluetooth lost the radio"); await this.b.write(bytes); }
  async readBytes(n, ms) { const r = await this.b.readBytes(n, ms * SLOWER); if (!r && this.gone) throw new Error("Bluetooth lost the radio"); return r; }
  drain() { return this.b.drain(); }
}
WX.links = { cable: WX.SerialLink, bt: BtLink };
WX.BtLink = BtLink;
})(window.WX);
