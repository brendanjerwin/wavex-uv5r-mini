// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// emu: the radio on the page: a drawing of the UV-5R Mini with the firmware's own screens in it (src/wavex built for
// WebAssembly, tests/web/web.c). No radio here: what it "hears" and "sends" is pretended.
(function (WX) {
"use strict";
const CODE = { fm: 0, vm: 2, ab: 3, lamp: 4, menu: 5, up: 6, down: 7, exit: 8, "1": 9, "2": 10, "3": 11, "*": 12, "4": 13, "5": 14, "6": 15, "0": 16, "7": 17, "8": 18, "9": 19, "#": 20 };
const SCR = { home: 0, apps: 1, settings: 7 };                          // wx.h Screen_t
let mod = null;
function wasi(mem) {
  const dv = () => new DataView(mem().buffer);
  return { environ_sizes_get: (a, b) => { dv().setUint32(a, 0, true); dv().setUint32(b, 0, true); return 0; }, environ_get: () => 0, fd_close: () => 0, fd_seek: () => 70,
    fd_fdstat_get: (fd, p) => { dv().setUint8(p, 2); return 0; },
    fd_write: (fd, iov, n, nw) => { const d = dv(); let t = 0; for (let i = 0; i < n; i++) t += d.getUint32(iov + i * 8 + 4, true); d.setUint32(nw, t, true); return 0; },
    proc_exit: c => { throw new Error("exit " + c); } };
}
async function boot(b64) {
  mod = await WebAssembly.compile(WX.store.unb64(b64));
  WX.emu.main = await make(); WX.emu.still = await make();
  requestAnimationFrame(loop);
}
async function make() {
  let ex = null; const imp = {}, w = wasi(() => ex.memory);
  for (const i of WebAssembly.Module.imports(mod)) (imp[i.module] = imp[i.module] || {})[i.name] = w[i.name] || (() => 0);
  ex = (await WebAssembly.instantiate(mod, imp)).exports;
  if (ex._initialize) ex._initialize();
  ex.start();
  return new Emu(ex);
}
class Emu {
  constructor(ex) { this.ex = ex; this.fb = ex.fb(); this.buf = ex.x_buf(); this.img = new ImageData(128, 128); this.px = new Uint32Array(this.img.data.buffer); this.off = document.createElement("canvas"); this.off.width = this.off.height = 128; this.octx = this.off.getContext("2d"); this.views = new Set(); this.sum = -1; }
  bytes(n) { return new Uint8Array(this.ex.memory.buffer, this.buf, n); }
  setGx(gx) { this.bytes(256).set(gx); this.ex.x_set(); }
  setPicture(b) { if (b) this.bytes(32768).set(b); this.ex.x_picture(b ? 1 : 0); }
  // side A on one of the page's own channels
  side(ch, n) { const b = this.bytes(13); b.fill(0); for (let i = 0; i < ch.name.length && i < 12; i++) b[i] = ch.name.charCodeAt(i); this.ex.x_side(Math.round(ch.rx / 10), Math.round(ch.tx / 10), n, ch.rxTone, ch.txTone, ch.low ? 1 : 0, ch.narrow ? 1 : 0); }
  tile(icon, col, size = 60, under = 0) { this.ex.x_tile(icon, col, size, under); const v = new Uint16Array(this.ex.memory.buffer, this.buf, size * size), im = new ImageData(size, size), p = new Uint32Array(im.data.buffer); for (let i = 0; i < v.length; i++) p[i] = v[i] === under ? 0 : rgb(v[i]); return im; }
  frame() { const v = new Uint16Array(this.ex.memory.buffer, this.fb, 16384); for (let i = 0; i < 16384; i++) this.px[i] = rgb(v[i]); this.octx.putImageData(this.img, 0, 0); return this.off; }
  sumNow() { const v = new Uint16Array(this.ex.memory.buffer, this.fb, 16384); let s = 0; for (let i = 0; i < v.length; i++) s = (Math.imul(s, 31) + v[i]) | 0; return s; }
}
const rgb = c => (0xFF000000 | ((c & 31) << 19 | (c & 28) << 14) | ((c >> 5 & 63) << 10 | (c >> 9 & 3) << 8) | ((c >> 11) << 3 | c >> 13)) >>> 0;
let last = 0;
function loop(t) {
  requestAnimationFrame(loop);
  const e = WX.emu.main; if (!e || document.hidden) { last = 0; return; }
  const live = [...e.views].filter(c => c.isConnected && c.offsetParent !== null); for (const c of live) fit(c);
  for (const c of e.views) if (!c.isConnected) e.views.delete(c);
  if (!live.length) { last = 0; return; }
  e.ex.tick(last ? Math.min(100, Math.max(10, Math.round((t - last) / 10) * 10)) : 10); last = t;
  const s = e.sumNow(), key = s + ":" + live.length;
  if (key === e.sum && live.every(c => c._sum === s)) return;
  e.sum = key; const f = e.frame();
  for (const c of live) { fit(c); c._sum = s; paint(c, f); }
}
// sharp at any size: first four times as large in whole points, then down to the canvas's own size
const up4 = document.createElement("canvas"); up4.width = up4.height = 512;
function paint(c, f) {
  const x = c.getContext("2d");
  if (c.width % 128 === 0) { x.imageSmoothingEnabled = false; x.drawImage(f, 0, 0, c.width, c.height); return; }
  const u = up4.getContext("2d"); u.imageSmoothingEnabled = false; u.drawImage(f, 0, 0, 512, 512);
  x.imageSmoothingEnabled = true; x.imageSmoothingQuality = "high"; x.drawImage(up4, 0, 0, c.width, c.height);
}
function fit(c) { const n = Math.max(1, Math.round(c.clientWidth * (window.devicePixelRatio || 1))); if (c.width !== n) { c.width = c.height = n; c._sum = null; } }
/** a still of a screen with a look on it (the second instance): draws into a canvas */
function shot(canvas, { gx, picture = null, screen = "home", boot = false, side = null, signal = 0 }) {
  const e = WX.emu.still; if (!e) return;
  e.setPicture(picture); e.setGx(gx); if (side) e.side(side.ch, side.n);
  e.ex.signal(signal || -130, 0);
  if (boot) e.ex.x_boot(900); else { e.ex.open(screen === "home" ? -1 : SCR[screen]); e.ex.tick(300); e.ex.tick(300); }
  if (canvas.clientWidth) fit(canvas); paint(canvas, e.frame());
  if (boot) e.ex.tick(500), e.ex.tick(500);
}

// ---- the drawing ----
const K = [["vm", 75, 578, 52, 35, "V/M"], ["lamp", 137, 578, 92, 35, "lamp"], ["ab", 239, 578, 52, 35, "A/B"],
  ["menu", 75, 691, 48, 32, "MENU"], ["up", 131, 691, 50, 32, "\u25B2"], ["down", 187, 691, 50, 32, "\u25BC"], ["exit", 243, 691, 48, 32, "EXIT"],
  ["1", 75, 733, 48, 30, "1", ""], ["2", 131, 733, 50, 30, "2", "ABC"], ["3", 187, 733, 50, 30, "3", "DEF"], ["*", 243, 733, 48, 30, "*", ""],
  ["4", 75, 773, 48, 30, "4", "GHI"], ["5", 131, 773, 50, 30, "5", "JKL"], ["6", 187, 773, 50, 30, "6", "MNO"], ["0", 243, 773, 48, 30, "0", ""],
  ["7", 75, 813, 48, 30, "7", "PQRS"], ["8", 131, 813, 50, 30, "8", "TUV"], ["9", 187, 813, 50, 30, "9", "WXYZ"], ["#", 243, 813, 48, 30, "#", ""]];
const SIDE = [["ptta", 355, 104, "PTT A"], ["pttb", 470, 104, "PTT B"], ["fm", 596, 58, "\u2261"]];
const TIP = { vm: "V/M: channel or frequency (hold: channel menu)", ab: "A/B: the other side (hold: dual watch)", lamp: "Flashlight", menu: "MENU: the apps, OK", up: "Up", down: "Down", exit: "EXIT: back", ptta: "PTT A (hold)", pttb: "PTT B (hold)", fm: "The \u2261 side key" };
// pick: { keys: [ids that can be chosen], on: id, set: id -> true when it was changed }
let uid = 0;
function svg(pick, big) {
  const cls = k => pick ? (pick.keys.includes(k) ? "k pk" + (pick.on === k ? " on" : "") + (pick.set(k) ? " set" : "") : "k off") : "k";
  const at = k => `class="${cls(k)}" data-k="${k === "\"" ? "" : k}"` + (!pick || pick.keys.includes(k) ? ` tabindex="0" role="button" aria-label="${WX.esc(TIP[k] || "Key " + k)}"` : "");
  const keys = K.map(([k, x, y, w, h, t, s]) => `<g ${at(k)}><title>${WX.esc(TIP[k] || "Key " + k)}</title><rect x="${x}" y="${y}" width="${w}" height="${h}" rx="9"/>${t === "lamp" ? `<g class="ln"><path d="M${x + 38} ${y + 11}v-3h16v3M${x + 38} ${y + 24}v3h16v-3M${x + 32} ${y + 17.500}h28"/></g>` : `<text x="${x + (s ? 14 : w / 2)}" y="${y + h / 2 + (t === "*" ? 9 : 5.500)}" class="${t.length > 2 ? "t2" : t === "*" ? "t3" : "t1"}">${t}</text>${s ? `<text x="${x + 34}" y="${y + h / 2 + 4.500}" class="ts">${s}</text>` : ""}`}</g>`).join("");
  const side = SIDE.map(([k, y, h, t]) => `<g ${at(k)}><title>${WX.esc(TIP[k])}</title><rect x="6" y="${y}" width="19" height="${h}" rx="7" class="${k !== "fm" ? "ptt" : ""}"/><text x="-4" y="${y + h / 2 + 5}" class="tl">${t}</text></g>`).join("");
  // big (Studio): the screen twice its size over the keys alone, the side keys in a row above them
  if (big) return `<svg viewBox="67 520 232 268" role="group" aria-label="The radio's keys"><defs><linearGradient id="rk" x1="0" x2="0" y1="0" y2="1"><stop offset="0" stop-color="#2d3742"/><stop offset="1" stop-color="#171d23"/></linearGradient></defs>
    ${[["ptta", 75, "PTT A"], ["pttb", 151, "PTT B"], ["fm", 227, "\u2261"]].map(([k, x, t]) => `<g ${at(k)}><title>${TIP[k]}</title><rect x="${x}" y="526" width="64" height="35" rx="9"/><text x="${x + 32}" y="${k === "fm" ? 551 : 548.500}" class="${k === "fm" ? "t3" : "t2"}">${t}</text></g>`).join("")}${keys.replace(/y="(6[89]\d|7\d\d|8\d\d)([.\d]*)"/g, (m, a, b) => `y="${+(a + b) - 60}"`).replace(/__/g, "")}</svg>`;
  return `<svg viewBox="${pick ? "-62 170 442 722" : "-4 170 372 722"}" role="group" aria-label="The UV-5R Mini">
    <defs><linearGradient id="rb" x1="0" x2="1"><stop offset="0" stop-color="#3a4552"/><stop offset=".08" stop-color="#262e38"/><stop offset=".92" stop-color="#20272f"/><stop offset="1" stop-color="#11161b"/></linearGradient><linearGradient id="rk" x1="0" x2="0" y1="0" y2="1"><stop offset="0" stop-color="#2d3742"/><stop offset="1" stop-color="#171d23"/></linearGradient><linearGradient id="ra" x1="0" x2="1"><stop offset="0" stop-color="#2b343e"/><stop offset=".4" stop-color="#4a5663"/><stop offset="1" stop-color="#161b20"/></linearGradient></defs>
    <path d="M58 165h66l9 95H47z" fill="url(#ra)"/><path d="M47 236h86v10H47z" fill="#66747f" opacity=".55"/>
    <rect x="234" y="184" width="78" height="80" rx="9" fill="url(#ra)"/><path d="M246 190v66M258 190v66M270 190v66M282 190v66M296 190v66" stroke="#0e1216" stroke-width="3" opacity=".5"/>
    <rect x="258" y="258" width="34" height="9" rx="4" class="led"/><circle cx="185" cy="258" r="13" fill="#11161b"/><circle cx="185" cy="256" r="6" class="lampdot"/>
    <path d="M52 256h260q34 0 36 40l6 60v330l-10 40v120q-2 38-40 38H60q-38 0-40-38V726L10 686V356l6-60q2-40 36-40z" transform="translate(1 0)" fill="url(#rb)" stroke="#0a0d11" stroke-width="3"/>
    <rect x="44" y="288" width="276" height="590" rx="26" fill="#1b222a" stroke="#333f4b" stroke-width="2"/>
    <rect x="62" y="302" width="240" height="244" rx="16" fill="#05070a" stroke="#4a5866" stroke-width="3"/>
    <text x="182" y="653" class="lg">WaveX</text><path d="M96 666h172" stroke="url(#rl)" stroke-width="3" stroke-linecap="round" class="ll"/>
    ${side}${keys}</svg>`;
}
/** the radio in host. o.pick: choose keys (Settings); else it runs the emulator */
function mount(host, o = {}) {
  const id = "g" + ++uid + "-";                            // (a gradient in a section that isn't shown can't be used from another drawing)
  host.className = "rad3" + (o.pick ? " picks" : "") + (o.big ? " bigr" : "");
  host.innerHTML = (o.big ? `<div class="bigs"><canvas aria-label="The radio's screen"></canvas></div>` : "") + svg(o.pick, o.big).replace(/id="(r\w)"/g, `id="${id}$1"`).replace(/url\(#(r\w)\)/g, `url(#${id}$1)`) + (o.big ? "" : `<canvas aria-label="The radio's screen"></canvas>`);
  host.style.setProperty("--rk", `url(#${id}rk)`);
  const cv = host.querySelector("canvas"), e = WX.emu.main;
  if (e) e.views.add(cv);
  if (o.pick) {
    const go = ev => { const g = ev.target.closest("g[data-k]"); if (g && g.classList.contains("pk") && (ev.type === "click" || ev.key === "Enter" || ev.key === " ")) { ev.preventDefault(); o.pick.go(g.dataset.k); } };
    host.onclick = go; host.onkeydown = go; return cv;
  }
  let held = null;
  const down = ev => { const g = ev.target.closest("g[data-k]"), m = WX.emu.main; if (!g || !m) return; ev.preventDefault(); up(); held = { g, k: g.dataset.k, t: performance.now() }; g.classList.add("on"); if (held.k === "ptta" || held.k === "pttb") m.ex.ptt(1, held.k === "pttb" ? 1 : 0); };
  const up = () => { const h = held, m = WX.emu.main; held = null; if (!h || !m) return; h.g.classList.remove("on"); if (h.k === "ptta" || h.k === "pttb") m.ex.ptt(0, 0); else m.ex.key(CODE[h.k], performance.now() - h.t >= 600 ? 1 : 0); };
  host.onpointerdown = down; host.onpointerup = up; host.onpointerleave = up; host.onpointercancel = up;
  host.onkeydown = ev => { const g = ev.target.closest && ev.target.closest("g[data-k]"); if (g && (ev.key === "Enter" || ev.key === " ") && WX.emu.main) { ev.preventDefault(); if (g.dataset.k in CODE) WX.emu.main.ex.key(CODE[g.dataset.k], 0); } };
  return cv;
}
WX.emu = { boot, main: null, still: null, shot, mount, SCR, CODE };
})(window.WX);
