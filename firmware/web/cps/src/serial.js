// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// serial: the programming cable through Chrome's or Edge's Web Serial (from the WaveX installer's webserial.js, our own
// code). 115200 8N1 with DTR and RTS high, as the installer's backup uses. Connect always shows the browser's list of
// ports (a cable can come back as another port: COM4 instead of COM3). The cable leaving the computer ends the link at
// once (the browser's "disconnect" event, or the read side failing); that is told to onLost. The radio end of the cable
// can't be seen without talking to the radio, and talking to it blocks its transmitter (WaveX's cable rule), so this
// tool never polls it: each Read and Write checks that the radio answers first.
(function (WX) {
"use strict";
const RECOVERABLE = new Set(["BreakError", "FramingError", "ParityError", "BufferOverrunError"]);
const CHIPS = { 0x1A86: "CH340", 0x067B: "Prolific", 0x10C4: "CP210x", 0x0403: "FTDI" };

class SerialLink {
  constructor(port) { this.port = port; this.chunks = []; this.waiters = []; this.error = null; this.open_ = false; this.gone = false; this.onLost = null; }
  static supported() { return typeof navigator !== "undefined" && "serial" in navigator; }
  static async pick() { return new SerialLink(await navigator.serial.requestPort()); }
  info() {
    let i = {}; try { i = this.port.getInfo ? this.port.getInfo() : {}; } catch (e) {}
    const hx = v => v == null ? "" : v.toString(16).toUpperCase().padStart(4, "0");
    return { chip: CHIPS[i.usbVendorId] || (i.usbVendorId != null ? "USB serial" : "serial port"), ids: i.usbVendorId != null ? hx(i.usbVendorId) + ":" + hx(i.usbProductId) : "" };
  }
  async open() {
    try { await this.port.open({ baudRate: 115200, dataBits: 8, stopBits: 1, parity: "none", flowControl: "none", bufferSize: 8192 }); }
    catch (e) { throw new Error(SerialLink.openHelp(e)); }
    this.open_ = true; this.error = null; this.gone = false; this.chunks = [];
    try { await this.port.setSignals({ dataTerminalReady: true, requestToSend: true }); } catch (e) { /* some drivers refuse */ }
    this.writer = this.port.writable.getWriter();
    this.onDisc = e => { const p = e.port || e.target; if (p === this.port) this.lost(new Error("the cable was unplugged from the computer")); };
    try { navigator.serial.addEventListener("disconnect", this.onDisc); } catch (e) {}
    try { this.port.addEventListener && this.port.addEventListener("disconnect", this.onDisc); } catch (e) {}
    this.loopDone = this.loop();
  }
  static openHelp(e) {
    const n = e && e.name;
    if (n === "NetworkError") return "The computer wouldn't open that port: another program has it. Close CHIRP, the Baofeng software, other pages using the cable and programs that hold serial ports (RGB lighting such as SignalRGB, 3D printer software), unplug the cable from the computer, plug it back in and Connect again.";
    if (n === "InvalidStateError") return "That port is already open in this page. Reload the page and Connect again.";
    return String(e && e.message || e);
  }
  lost(e) {
    if (!this.open_ || this.gone) return;
    this.gone = true; this.error = e; this.wake();
    if (this.onLost) { const f = this.onLost; setTimeout(() => f(e), 0); }
  }
  async loop() {
    while (this.open_ && this.port.readable) {
      try { this.reader = this.port.readable.getReader(); } catch (e) { this.lost(e); return; }
      try {
        for (;;) {
          const { value, done } = await this.reader.read();
          if (done) break;
          if (value && value.length) { this.chunks.push(value); this.wake(); }
        }
      } catch (e) {
        if (!this.open_) return;
        if (!RECOVERABLE.has(e && e.name)) { this.lost(new Error("the cable was unplugged from the computer")); return; }
      } finally { try { this.reader.releaseLock(); } catch (e) { /* closed */ } }
      if (!this.open_) return;
    }
    if (this.open_) this.lost(new Error("the cable was unplugged from the computer"));
  }
  wake() { const w = this.waiters; this.waiters = []; for (const f of w) f(); }
  async close() {
    const was = this.open_; this.open_ = false;
    try { navigator.serial.removeEventListener("disconnect", this.onDisc); } catch (e) {}
    try { this.port.removeEventListener && this.port.removeEventListener("disconnect", this.onDisc); } catch (e) {}
    if (!was) return;
    try { await this.reader.cancel(); } catch (e) { /* gone */ }
    try { await Promise.race([this.loopDone, new Promise(r => setTimeout(r, 1500))]); } catch (e) { /* gone */ }
    try { this.writer.releaseLock(); } catch (e) { /* gone */ }
    for (let i = 0; i < 3; i++) { try { await this.port.close(); break; } catch (e) { await new Promise(r => setTimeout(r, 150)); } }
  }
  now() { return performance.now(); }
  pause(ms) {
    return new Promise(res => {
      if (ms > 20) return setTimeout(res, ms);
      const end = performance.now() + ms, ch = new MessageChannel();
      ch.port1.onmessage = () => { if (performance.now() >= end) { ch.port1.close(); res(); } else ch.port2.postMessage(0); };
      ch.port2.postMessage(0);
    });
  }
  async write(bytes) {
    if (this.error) throw this.error;
    let t; const late = new Promise(r => { t = setTimeout(() => r("late"), 5000); });
    const w = this.writer.write(bytes); w.catch(() => {});
    try { if (await Promise.race([w, late]) === "late") { this.lost(new Error("the cable took no data for 5 s")); throw this.error; } }
    catch (e) { if (!this.error) this.lost(new Error("the cable was unplugged from the computer")); throw this.error || e; }
    finally { clearTimeout(t); }
  }
  avail() { return this.chunks.reduce((s, c) => s + c.length, 0); }
  takeN(n) {
    const all = new Uint8Array(this.avail()); let o = 0;
    for (const c of this.chunks) { all.set(c, o); o += c.length; }
    this.chunks = all.length > n ? [all.slice(n)] : [];
    return all.slice(0, n);
  }
  waitData(ms) {
    return new Promise(res => {
      let done = false;
      const id = setTimeout(() => { if (!done) { done = true; res(false); } }, ms);
      this.waiters.push(() => { if (!done) { done = true; clearTimeout(id); res(true); } });
    });
  }
  async readBytes(n, ms) {
    const end = performance.now() + ms;
    while (this.avail() < n) {
      if (this.error) throw this.error;
      const left = end - performance.now();
      if (left <= 0 || !await this.waitData(left)) break;
    }
    if (this.error && this.avail() < n) throw this.error;
    return this.avail() >= n ? this.takeN(n) : null;
  }
  async drain() { this.chunks = []; }
}
WX.SerialLink = SerialLink;
})(typeof window !== "undefined" ? (window.WX = window.WX || {}) : (globalThis.WX = globalThis.WX || {}));
