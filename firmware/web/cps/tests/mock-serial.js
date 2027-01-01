// WaveX Mini CPS, wavexradio.com: tests only. navigator.serial with one pretend cable and a pretend radio on
// it (minisim.js, loaded before this). window.__mock: { radio, pickCount, opens, unplug(), plugIn(), cutAfterReads,
// cutAfterWrites, latency, failPick }. The radio is made when the port first opens (window.__mockInit can give it
// flash / vfo / set).
(function () {
  const M = window.__mock = { radio: null, pickCount: 0, opens: 0, unplugged: false, latency: 1, failPick: false, cutAfterReads: 0, cutAfterWrites: 0, reads: 0 };
  let out = null;
  M.make = () => { const I = window.__mockInit || {}; const u = s => s ? Uint8Array.from(atob(s), c => c.charCodeAt(0)) : undefined; const x = I.x === false ? false : I.x ? { gx: u(I.x.gx), zones: u(I.x.zones), text: u(I.x.text), aprs: u(I.x.aprs), boot: u(I.x.boot), pics: I.x.pics && I.x.pics.map(u) } : undefined; return new window.MiniRadio({ flash: u(I.flash), vfo: u(I.vfo), set: u(I.set), x, version: I.version }); };
  const port = {
    readable: null, writable: null,
    async open(o) {
      if (M.unplugged) throw new DOMException("Failed to open serial port.", "NetworkError");
      if (this.readable) throw new DOMException("The port is already open.", "InvalidStateError");
      if (o.baudRate !== 115200) throw new Error("baud " + o.baudRate);
      if (!M.radio) M.radio = M.make();
      M.radio.decodeVfo();
      this.readable = new ReadableStream({ start(c) { out = c; } });
      this.writable = new WritableStream({ write(chunk) {
        if (M.unplugged) throw new DOMException("The device has been lost.", "NetworkError");
        const resp = M.radio.feed(chunk);
        if (chunk[0] === 0x52 && chunk.length === 4) M.reads++;
        if (M.cutAfterReads && M.reads >= M.cutAfterReads) { M.cutAfterReads = 0; setTimeout(M.unplug, 0); return; }
        if (M.cutAfterWrites && M.radio.writes.length >= M.cutAfterWrites) { M.cutAfterWrites = 0; setTimeout(M.unplug, 0); return; }
        if (resp.length) setTimeout(() => { try { out && out.enqueue(resp); } catch (e) {} }, M.latency);
      } });
      M.opens++;
    },
    async close() { try { out && out.close(); } catch (e) {} out = null; this.readable = null; this.writable = null; },
    async setSignals() {},
    getInfo() { return { usbVendorId: 0x1a86, usbProductId: 0x7523 }; },
    addEventListener() {}, removeEventListener() {},
  };
  const serial = new EventTarget();
  serial.requestPort = async () => { M.pickCount++; if (M.failPick) throw new DOMException("No port selected by the user.", "NotFoundError"); return port; };
  serial.getPorts = async () => [port];
  M.unplug = () => { M.unplugged = true; try { out && out.error(new DOMException("The device has been lost.", "NetworkError")); } catch (e) {} const e = new Event("disconnect"); e.port = port; serial.dispatchEvent(e); };
  M.plugIn = () => { M.unplugged = false; port.readable = null; port.writable = null; };
  Object.defineProperty(navigator, "serial", { configurable: true, value: serial });
  setInterval(() => { if (M.radio) M.radio.tick(); }, 100);
})();
// the same radio over Bluetooth: the Nordic UART service, 20 bytes a packet, the answers in packets of 20 too
(function () {
  const M = window.__mock, chr = new EventTarget(), dev = new EventTarget(); M.btPicks = 0;
  const feed = b => { if (M.unplugged) throw new Error("GATT Server is disconnected."); if (!M.radio) M.radio = M.make(); const out = M.radio.feed(new Uint8Array(b.buffer || b, b.byteOffset || 0, b.byteLength)); let t = 1; for (let i = 0; i < out.length; i += 20) { const p = out.slice(i, i + 20); setTimeout(() => { chr.value = new DataView(p.buffer); chr.dispatchEvent(new Event("characteristicvaluechanged")); }, t); } };
  const rx = { async writeValueWithoutResponse(b) { feed(b); }, async writeValueWithResponse(b) { feed(b); } };
  chr.startNotifications = async () => chr;
  dev.name = "WaveX Mini"; dev.gatt = { connected: false, async connect() { this.connected = true; return this; }, disconnect() { this.connected = false; }, async getPrimaryService() { return { async getCharacteristic(u) { return /0003/.test(u.slice(0, 8)) ? chr : rx; } }; } };
  M.btLose = () => { M.unplugged = true; dev.gatt.connected = false; dev.dispatchEvent(new Event("gattserverdisconnected")); };
  Object.defineProperty(navigator, "bluetooth", { configurable: true, value: { async requestDevice() { M.btPicks++; return dev; } } });
})();
