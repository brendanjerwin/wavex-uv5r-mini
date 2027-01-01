// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// studio: the radio's look (colours, home screen, app grid, power-on picture, sharing) beside the firmware's own screen,
// and Pictures: the four photos the radio sends with SSTV.
(function (WX) {
"use strict";
const U = WX.ui, S = U.S, $ = U.$, esc = WX.esc, X = WX.ext, T = WX.themes, PX = WX.pics, PL = WX.plan, icon = U.icon;
const X0 = PL.newX(), xv = () => S.ed ? S.ed.x : X0, g = k => X.gx.get(xv().gx, k);
const put = (label, o) => U.editX(label, x => { for (const k in o) X.gx.set(x.gx, k, o[k]); });
const sideOf = () => { if (!S.ed || S.ed.partial) return null; for (let s = 0; s < 999; s++) { const ch = U.chAt(s); if (ch) return { ch, n: s }; } return null; };
let shown = "", side0 = "";
/** what is being edited, on the page's radio */
function show() {
  const e = WX.emu.main; if (!e) return;
  const x = xv(), k = WX.store.b64(x.gx) + "|" + (x.boot ? X.crc32(x.boot) : 0); if (k !== shown) { shown = k; e.setPicture(x.boot); e.setGx(x.gx); }
  const s = sideOf(), sk = s ? JSON.stringify(s) : ""; if (s && sk !== side0) { side0 = sk; e.side(s.ch, s.n); }
}
const still = (cv, o) => WX.emu.shot(cv, Object.assign({ gx: xv().gx, picture: xv().boot, side: sideOf() }, o));
const withGx = o => { const r = xv().gx.slice(); for (const k in o) X.gx.set(r, k, o[k]); return X.gxLimits(r); };

// ==== a picture made to fit: drag, zoom, turn; words on it ====
class Crop {
  constructor(cv, w, h, changed) {
    Object.assign(this, { cv, w, h, changed, img: null, name: "", z: 1, x: 0, y: 0, rot: 0, fill: "#000000", text: "", tpos: "bottom", tcol: "#ffffff", tband: true, tsize: 1 });
    cv.width = w; cv.height = h; let p = null;
    cv.onpointerdown = e => { if (!this.img) return; p = [e.clientX, e.clientY, this.x, this.y]; cv.setPointerCapture(e.pointerId); };
    cv.onpointermove = e => { if (!p) return; const k = w / cv.getBoundingClientRect().width; this.x = p[2] + (e.clientX - p[0]) * k; this.y = p[3] + (e.clientY - p[1]) * k; this.draw(true); };
    cv.onpointerup = cv.onpointercancel = () => { if (p) { p = null; this.draw(); } };
    cv.onwheel = e => { if (!this.img) return; e.preventDefault(); this.zoom(this.z * (e.deltaY < 0 ? 1.08 : 1 / 1.08)); };
  }
  async load(file) { const im = await createImageBitmap(file, { imageOrientation: "from-image" }); this.img = im; this.name = file.name || ""; this.z = 1; this.x = this.y = 0; this.rot = 0; this.draw(); }
  size() { const t = this.rot % 2; return t ? [this.img.height, this.img.width] : [this.img.width, this.img.height]; }
  base() { const [a, b] = this.size(); return Math.max(this.w / a, this.h / b); }       // zoom 1: the picture fills the frame
  minZ() { const [a, b] = this.size(); return Math.min(this.w / a, this.h / b) / this.base(); }
  zoom(z) { const n = Math.min(8, Math.max(this.minZ(), z)), k = n / this.z; this.x *= k; this.y *= k; this.z = n; this.draw(); }
  turn() { this.rot = (this.rot + 1) % 4; this.z = Math.max(this.z, this.minZ()); this.x = this.y = 0; this.draw(); }
  paint(c) {
    c.fillStyle = this.fill; c.fillRect(0, 0, this.w, this.h);
    if (this.img) {
      const k = this.base() * this.z, [a, b] = this.size(), mx = Math.abs(a * k - this.w) / 2, my = Math.abs(b * k - this.h) / 2;
      this.x = Math.max(-mx, Math.min(mx, this.x)); this.y = Math.max(-my, Math.min(my, this.y));
      c.save(); c.translate(this.w / 2 + this.x, this.h / 2 + this.y); c.rotate(this.rot * Math.PI / 2); c.scale(k, k); c.imageSmoothingQuality = "high"; c.drawImage(this.img, -this.img.width / 2, -this.img.height / 2); c.restore();
    }
    if (this.text) {
      const s = Math.round(this.h / 9 * this.tsize), H = Math.round(s * 1.5), y = this.tpos === "top" ? 0 : this.tpos === "middle" ? (this.h - H) / 2 : this.h - H;
      if (this.tband) { c.fillStyle = "rgba(0,0,0,.62)"; c.fillRect(0, y, this.w, H); }
      c.font = `800 ${s}px system-ui, "Segoe UI", sans-serif`; c.textAlign = "center"; c.textBaseline = "middle";
      if (!this.tband) { c.lineWidth = s / 5; c.strokeStyle = "#000"; c.lineJoin = "round"; c.strokeText(this.text, this.w / 2, y + H / 2, this.w - 12); }
      c.fillStyle = this.tcol; c.fillText(this.text, this.w / 2, y + H / 2, this.w - 12);
    }
  }
  pixels() { const o = document.createElement("canvas"); o.width = this.w; o.height = this.h; const c = o.getContext("2d", { willReadFrequently: true }); this.paint(c); return c.getImageData(0, 0, this.w, this.h).data; }
  draw(quick) { this.paint(this.cv.getContext("2d")); if (this.changed) this.changed(quick); }
}
let askImg = null;
function askPicture(f) { askImg = f; const i = $("imgIn"); i.value = ""; i.click(); }
$("imgIn").onchange = async () => { const f = $("imgIn").files[0]; if (f && askImg) try { await askImg(f); } catch (e) { U.toast("That file isn't a picture this browser can open (try JPG or PNG).", "bad"); } };
function dropTo(el, f) { el.ondragover = e => { if ([...e.dataTransfer.types].includes("Files")) { e.preventDefault(); el.classList.add("dropon"); } }; el.ondragleave = () => el.classList.remove("dropon"); el.ondrop = async e => { el.classList.remove("dropon"); const x = e.dataTransfer.files[0]; if (!x) return; e.preventDefault(); try { await f(x); } catch (er) { U.toast("That file isn't a picture this browser can open (try JPG or PNG).", "bad"); } }; }

// ==== Studio ====
const TB = [["colours", "Colours", "brush"], ["home", "Home screen", "screen"], ["apps", "App grid", "grip"], ["picture", "Power-on picture", "image"], ["share", "Share a look", "copy"]];
let tab = "colours", view = "home", boot = null, bootOn = false;
const CN = { th_accent: ["Accent", "the selected row, blue things"], th_bg: ["Background", "behind everything"], th_card: ["Cards", "boxes and lists"], th_text: ["Text", "names and numbers"], th_dim: ["Second text", "small notes"] };
const STY = [["As built", "Frequency, pills, tone, meter"], ["Tall digits", "The frequency from edge to edge"], ["Channel name big", "The name first, the frequency under it"], ["Minimal", "Only what you need"]];
const ITEMS = [[0, "Signal meter"], [1, "Tone line"], [2, "Step (VFO)"], [3, "The other side, at the top"]];
const PAGE = {
  colours() {
    const v = T.of(xv().gx), real = T.real(v), chk = T.check(v), bad = chk.some(c => !c.ok);
    return `<div class="card"><h2>Ready-made</h2><p class="dim">Real pictures of your home screen in each. Click one to try it.</p><div class="ths">${T.list().map((t, i) => `<button class="th${v.every((x, k) => x === t[k + 1]) ? " on" : ""}" data-th="${i}"><canvas width="192" height="192"></canvas><span>${esc(t[0])}</span></button>`).join("")}</div></div>
      <div class="card"><h2>Your own colours</h2><div class="cols">${T.KEYS.map((k, i) => `<label class="col"><input type="color" data-col="${i}" value="${PX.hex(real[i])}"><span><b>${CN[k][0]}</b><small>${CN[k][1]}</small></span>${v[i] ? `<button class="ibtn sm" data-colx="${i}" title="As built">${icon("undo")}</button>` : `<em>as built</em>`}</label>`).join("")}</div>
        <h3>Can it be read?</h3><ul class="cklist">${chk.map(c => `<li class="${c.ok ? "g" : "b"}"><span>${c.what}</span><b>${c.ratio.toFixed(1)} : 1${c.ok ? "" : " (at least " + c.need + ")"}</b></li>`).join("")}</ul>
        <div class="btns">${bad ? `<button class="btn primary" id="thFix">Fix it for me</button>` : ""}<button class="btn ghost" id="thReset"${v.some(x => x) ? "" : " disabled"}>Back to WaveX's colours</button></div><p class="dim small">The radio's screen shows dark greys darker than a computer does: keep cards clearly lighter than the background.</p></div>`;
  },
  home() {
    const st = g("home_style"), it = g("home_items");
    return `<div class="card"><h2>Home screen</h2><div class="stys">${STY.map(([t, d], i) => `<button class="sty${i === st ? " on" : ""}" data-sty="${i}"><canvas width="256" height="256"></canvas><b>${t}</b><small>${d}</small></button>`).join("")}</div></div>
      <div class="card"><h2>What it shows</h2><div class="srs">${ITEMS.map(([b, t]) => `<div class="sr"><div><b>${t}</b></div><div class="ct"><label class="sw"><input type="checkbox" data-item="${b}"${it >> b & 1 ? "" : " checked"}><i></i></label></div></div>`).join("")}<div class="sr"><div><b>Battery</b><small>At the top right.</small></div><div class="ct"><div class="seg"><button data-bat="0" class="${it & 16 ? "" : "on"}">Icon</button><button data-bat="1" class="${it & 16 ? "on" : ""}">Number</button></div></div></div></div></div>`;
  },
  apps() {
    const { on, off } = grid(), A = WX.FW.apps, tile = (id, hid) => `<div class="app3" draggable="true" data-app="${id}"${hid ? " data-hid" : ""} tabindex="0" role="button" aria-label="${esc(A[id][0])}"><canvas width="30" height="30" data-ic="${id}"></canvas><span>${esc(A[id][0])}</span>${id === WX.FW.tools ? `<em title="Tools stays: it is the way to everything">${icon("check")}</em>` : `<button class="ibtn" data-hide="${id}" title="${hid ? "Put it on the grid" : "Hide it"}">${icon(hid ? "plus" : "x")}</button>`}</div>`;
    const pages = []; for (let i = 0; i < on.length; i += 6) pages.push(on.slice(i, i + 6));
    return `<div class="card"><div class="cardhead"><h2>App grid</h2><button class="tbtn" id="apReset"${g("apps_order").some(x => x) || off.length ? "" : " disabled"}>As built</button></div><p class="dim">Drag to order them, six to a page as on the radio. The dock at the bottom (Channels, FM, Radio, Settings) stays.</p>
      <div class="gpages">${pages.map((p, i) => `<div class="gpage"><small>Page ${i + 1}</small><div class="gapps">${p.map(id => tile(id)).join("")}</div></div>`).join("")}</div></div>
      <div class="card tray${off.length ? "" : " none"}" data-tray><h2>Hidden</h2>${off.length ? `<div class="gapps">${off.map(id => tile(id, true)).join("")}</div>` : `<p class="dim">Nothing is hidden. Drag an app here, or press its x. Hidden apps only leave the grid; nothing is deleted.</p>`}</div>`;
  },
  picture() {
    const w = g("wallpaper"), have = !!xv().boot;
    return `<div class="card"><h2>Power-on picture</h2><p class="dim">Any photo or logo, 128 x 128 points on the radio. It can also colour the home screen softly.</p>
      <div class="bootg"><div class="cropb" id="bDrop"><canvas id="bCrop"></canvas>${boot && boot.img ? "" : `<div class="lvempty">${icon("image")}<b>${have ? "Your picture is set" : "Drop a picture here"}</b><span>${have ? "It shows on the radio beside. Choose another to change it." : "or press Choose a picture"}</span></div>`}</div>
        <div class="bside"><div class="btns" style="margin:0"><button class="btn primary" id="bPick">${icon("image")}Choose a picture</button></div>
          ${boot && boot.img ? `<label class="fld"><span>Zoom</span><input type="range" id="bZoom" min="0" max="100"></label><div class="btns"><button class="btn ghost sm" id="bTurn">Turn it</button><button class="btn ghost sm" id="bFit">Show all of it</button></div><p class="dim small">Drag the picture to move it.</p>` : ""}
          <h3>Or start with one of these</h3><div class="starts">${STARTS.map((s, i) => `<button data-start="${i}" title="${s[0]}"><canvas width="128" height="128"></canvas></button>`).join("")}</div></div></div></div>
      <div class="card"><h2>How it shows</h2><div class="srs">
        <div class="sr"><div><b>Show my picture</b></div><div class="ct"><select id="bWall"${have ? "" : " disabled"}>${["Off: the WaveX logo", "At power-on", "At power-on, and its colours behind home"].map((t, i) => `<option value="${i}"${i === w ? " selected" : ""}>${t}</option>`).join("")}</select></div></div>
        <div class="sr"><div><b>A line of text on it</b><small>Up to 14 letters: your call sign, your name.</small></div><div class="ct"><input id="bText" class="w12" maxlength="14" value="${esc(g("boot_text"))}" placeholder="N0CALL" spellcheck="false"></div></div>
        <div class="sr"><div><b>How long it stays</b><small>The radio already listens after it.</small></div><div class="ct"><input type="range" id="bMs" min="5" max="50" value="${g("boot_ms10") || 9}"><output id="bMsO">${((g("boot_ms10") || 9) / 10).toFixed(1)} s</output></div></div></div>
        ${have ? `<div class="btns"><button class="btn ghost sm" id="bPlay">${icon("eye")}Show it on the radio beside</button></div>` : ""}</div>`;
  },
  share() {
    return `<div class="card"><h2>Give your look away</h2><p class="dim">The code holds the colours and the home screen. Send it to a friend; they paste it here.</p><div class="code"><code id="shCode">${T.toCode(xv().gx)}</code><button class="btn primary sm" id="shCopy">${icon("copy")}Copy</button></div>
        <p class="dim" style="margin-top:14px">A file holds all of it: the app grid, the power-on picture and its text too.</p><div class="btns"><button class="btn ghost" id="shSave">${icon("save")}Save the look as a file</button></div></div>
      <div class="card"><h2>Use somebody's look</h2><div class="code"><input id="shIn" placeholder="WX-..." spellcheck="false" aria-label="A look code"><button class="btn primary sm" id="shUse">Use it</button></div><div class="btns"><button class="btn ghost" data-act="open">Open a look file</button></div><p class="dim small">Only the look changes: channels and settings stay.</p></div>`;
  },
};
const STARTS = [
  ["Night wave", c => { bg(c, "#041426", "#0a5b8f"); wave(c, "#2bb8ff", 84, 12); wave(c, "#9c8cff", 94, 9); }],
  ["Sunset", c => { bg(c, "#3a0f4a", "#ff7a3c"); c.fillStyle = "#ffd25a"; c.beginPath(); c.arc(64, 78, 24, 0, 7); c.fill(); hills(c, "#2a0b32", 92); }],
  ["Mountains", c => { bg(c, "#0b3b5c", "#8fd3e8"); hills(c, "#1f5a5a", 74, 1.6); hills(c, "#0f3030", 94); }],
  ["Aurora", c => { bg(c, "#02060f", "#062a2a"); c.globalAlpha = .55; wave(c, "#3cff9a", 46, 16, 18); wave(c, "#28c8ff", 60, 14, 14); c.globalAlpha = 1; hills(c, "#010409", 102); }],
  ["Candy", c => { bg(c, "#5b2a9d", "#ff5fa8"); wave(c, "#ffd6f0", 70, 14); }],
  ["Carbon", c => { bg(c, "#2b3138", "#0d1013"); c.strokeStyle = "#ffffff14"; for (let i = -128; i < 128; i += 8) { c.beginPath(); c.moveTo(i, 128); c.lineTo(i + 128, 0); c.stroke(); } wave(c, "#ff6a1f", 66, 10); }],
];
function bg(c, a, b) { const l = c.createLinearGradient(0, 0, 0, 128); l.addColorStop(0, a); l.addColorStop(1, b); c.fillStyle = l; c.fillRect(0, 0, 128, 128); }
function wave(c, col, y, amp, w = 5) { c.strokeStyle = col; c.lineWidth = w; c.lineCap = "round"; c.beginPath(); for (let x = -6; x <= 134; x += 2) { const v = y + Math.sin(x / 15) * amp * Math.exp(-(((x - 64) / 48) ** 2)); if (x < -4) c.moveTo(x, v); else c.lineTo(x, v); } c.stroke(); }
function hills(c, col, y, s = 1) { c.fillStyle = col; c.beginPath(); c.moveTo(0, 128); for (let x = 0; x <= 128; x += 2) c.lineTo(x, y - s * (Math.abs((x * 1.7 % 58) - 29) * .5 + Math.sin(x / 9) * 4)); c.lineTo(128, 128); c.fill(); }

/** the grid as the radio builds it (look.c LOOK_Grid): shown ids in order, and the hidden ones */
function grid() {
  const F = WX.FW, order = g("apps_order"), hid = g("apps_off"), n = F.apps.length, had = new Set(), all = [];
  if (order.some(x => x)) for (const id of order) { if (id === 0xFF) break; if (id < n && !had.has(id)) { had.add(id); all.push(id); } }
  for (const id of F.built) if (!had.has(id)) { had.add(id); all.push(id); }
  const isOff = id => id !== F.tools && hid[id >> 3] >> (id & 7) & 1;
  return { all, on: all.filter(id => !isOff(id)), off: all.filter(isOff) };
}
function putGrid(label, on, off) {
  const order = on.concat(off), same = order.every((id, i) => id === WX.FW.built[i]), hid = new Array(8).fill(0); off.forEach(id => { hid[id >> 3] |= 1 << (id & 7); });
  put(label, { apps_order: same ? new Array(32).fill(0) : Array.from({ length: 32 }, (x, i) => i < order.length ? order[i] : 0xFF), apps_off: hid });
}
const setBoot = (b, label) => U.editX(label || "the power-on picture", x => { x.boot = PX.bootSeal(b); if (!X.gx.get(x.gx, "wallpaper")) X.gx.set(x.gx, "wallpaper", 1); });
let bootT = null;
S.pages.studio = function () {
  const host = $("pgStudio"), sc = host.parentElement.scrollTop, e = WX.emu.main;
  if (!host.querySelector(".stu")) {
    host.innerHTML = `<div class="phead"><h1>Studio</h1><p class="dim">Make the radio look the way you like. What you see beside is the radio's own screen code, not a drawing of it.</p></div><div id="stNote"></div>
      <div class="stu"><div><div class="subnav" role="tablist" id="stTabs"></div><div class="setpage" id="stBody"></div></div>
      <aside class="card stuR"><div id="stRadio"></div><div class="seg" id="stView"><button data-v="home">Home</button><button data-v="apps">Apps</button><button data-v="settings">Settings</button><button data-v="boot">Power on</button></div><label class="chk2"><input type="checkbox" id="stSig"> Pretend a signal</label><p class="dim small">Press its keys: it works like the radio.</p></aside></div>`;
    WX.emu.mount($("stRadio"), { big: true });
    $("stView").onclick = ev => { const b = ev.target.closest("[data-v]"); if (b) go(b.dataset.v); };
    $("stSig").onchange = ev => { if (WX.emu.main) WX.emu.main.ex.signal(ev.target.checked ? -80 : -130, 0); };
  }
  if (e && !$("stRadio").dataset.on) { $("stRadio").dataset.on = "1"; WX.emu.mount($("stRadio"), { big: true }); }
  $("stNote").innerHTML = WX.html.oldNote();
  $("stTabs").innerHTML = TB.map(([id, t, i]) => `<button role="tab" data-t="${id}" class="${id === tab ? "on" : ""}">${icon(i)}${t}</button>`).join("");
  $("stBody").innerHTML = PAGE[tab](); host.parentElement.scrollTop = sc;
  show(); draws(); wire();
};
function go(v) { view = v; const e = WX.emu.main; if (!e) return; if (v === "boot") { const ms = Math.max(1500, (g("boot_ms10") || 9) * 100); e.ex.x_boot(ms); clearTimeout(bootT); bootT = setTimeout(() => { view = "home"; }, ms); } else e.ex.open(v === "home" ? -1 : WX.emu.SCR[v]); }
function draws() {
  const B = $("stBody"), q = (s, f) => B.querySelectorAll(s).forEach(f);
  if (!WX.emu.still) return;
  q("[data-th] canvas", (c, i) => { const t = T.list()[i], o = {}; T.KEYS.forEach((k, n) => { o[k] = t[n + 1]; }); still(c, { gx: withGx(o) }); });
  q("[data-sty] canvas", (c, i) => still(c, { gx: withGx({ home_style: i }), signal: -85 }));
  q("canvas[data-ic]", c => { const a = WX.FW.apps[+c.dataset.ic]; c.getContext("2d").putImageData(WX.emu.still.tile(a[1], a[2], 30, PX.unhex("#0d151e")), 0, 0); });
  q("[data-start] canvas", (c, i) => STARTS[i][1](c.getContext("2d")));
}
function wire() {
  const B = $("stBody"), on = (s, ev, f) => B.querySelectorAll(s).forEach(e => { e[ev] = f; });
  $("stTabs").onclick = e => { const b = e.target.closest("[data-t]"); if (!b) return; tab = b.dataset.t; $("pgStudio").parentElement.scrollTop = 0; S.pages.studio(); const v = { apps: "apps", home: "home", colours: view === "boot" ? "home" : view, picture: "home", share: "home" }[tab]; go(v); };
  if (tab === "colours") {
    on("[data-th]", "onclick", e => { const t = T.list()[+e.currentTarget.dataset.th], o = {}; T.KEYS.forEach((k, i) => { o[k] = t[i + 1]; }); put("the colours of " + t[0], o); });
    on("[data-col]", "oninput", e => { const r = withGx({ [T.KEYS[+e.target.dataset.col]]: PX.unhex(e.target.value) || 0x0020 }); shown = ""; if (WX.emu.main) WX.emu.main.setGx(r); });
    on("[data-col]", "onchange", e => put("a colour", { [T.KEYS[+e.target.dataset.col]]: PX.unhex(e.target.value) || 0x0020 }));
    on("[data-colx]", "onclick", e => { e.preventDefault(); put("a colour as built", { [T.KEYS[+e.currentTarget.dataset.colx]]: 0 }); });
    const all = (label, v) => { const o = {}; T.KEYS.forEach((k, i) => { o[k] = v[i]; }); put(label, o); };
    if ($("thFix")) $("thFix").onclick = () => all("colours that can be read", T.fix(T.of(xv().gx)));
    $("thReset").onclick = () => all("WaveX's colours", [0, 0, 0, 0, 0]);
  }
  if (tab === "home") {
    on("[data-sty]", "onclick", e => { put("the home screen", { home_style: +e.currentTarget.dataset.sty }); go("home"); });
    on("[data-item]", "onchange", e => { const b = 1 << +e.target.dataset.item; put("what home shows", { home_items: e.target.checked ? g("home_items") & ~b : g("home_items") | b }); });
    on("[data-bat]", "onclick", e => put("the battery at the top", { home_items: +e.currentTarget.dataset.bat ? g("home_items") | 16 : g("home_items") & ~16 }));
  }
  if (tab === "apps") {
    let from = -1; const move = (id, to, hide) => { const { on: a, off: b } = grid(), i = to == null ? -1 : a.indexOf(to), was = a.indexOf(id); if (hide && id === WX.FW.tools) return U.toast("Tools stays on the grid: it is the way to everything.", "bad"); const A2 = a.filter(x => x !== id), O2 = b.filter(x => x !== id); if (hide) O2.push(id); else { let k = to == null ? A2.length : A2.indexOf(to); if (was >= 0 && was < i) k++; A2.splice(k, 0, id); } putGrid(hide ? "hide an app" : "the app grid", A2, O2); go("apps"); };
    on("[data-hide]", "onclick", e => { const id = +e.currentTarget.dataset.hide; move(id, null, !e.currentTarget.closest("[data-hid]")); });
    on("[data-app]", "ondragstart", e => { from = +e.currentTarget.dataset.app; e.dataTransfer.effectAllowed = "move"; e.dataTransfer.setData("text/plain", "app"); });
    B.ondragover = e => { if (from < 0) return; B.querySelectorAll(".dropon").forEach(x => x.classList.remove("dropon")); const a = e.target.closest("[data-app]:not([data-hid])"), t = e.target.closest("[data-tray]"); const o = a && +a.dataset.app !== from ? a : t; if (o) { e.preventDefault(); o.classList.add("dropon"); } };
    B.ondrop = e => { const a = e.target.closest("[data-app]:not([data-hid])"), t = e.target.closest("[data-tray]"), id = from; from = -1; if (id < 0) return; e.preventDefault(); if (a && +a.dataset.app !== id) move(id, +a.dataset.app); else if (t) move(id, null, true); };
    B.ondragend = () => { from = -1; B.querySelectorAll(".dropon").forEach(x => x.classList.remove("dropon")); };
    on("[data-app]", "onkeydown", e => { const id = +e.currentTarget.dataset.app, { on: a } = grid(), i = a.indexOf(id), d = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -3, ArrowDown: 3 }[e.key]; if (d && i >= 0 && a[i + d] != null) { e.preventDefault(); move(id, a[i + d]); const n = B.querySelector(`[data-app="${id}"]`); if (n) n.focus(); } });
    $("apReset").onclick = () => { put("the app grid as built", { apps_order: new Array(32).fill(0), apps_off: new Array(8).fill(0) }); go("apps"); };
  }
  if (tab === "picture") {
    const cv = $("bCrop"), old = boot; let wait = null;
    boot = new Crop(cv, 128, 128, quick => { if (!boot.img) return; if (!quick) { clearTimeout(wait); wait = setTimeout(() => { bootOn = true; setBoot(PX.dither(boot.pixels(), 128, 128)); }, 250); } });
    if (old && old.img && bootOn) { for (const k of ["img", "name", "z", "x", "y", "rot"]) boot[k] = old[k]; boot.paint(cv.getContext("2d")); }
    else if (xv().boot) cv.getContext("2d").putImageData(new ImageData(PX.rgba565(xv().boot), 128, 128), 0, 0);
    else { cv.getContext("2d").fillStyle = "#0a1017"; cv.getContext("2d").fillRect(0, 0, 128, 128); }
    const load = async f => { await boot.load(f); };
    $("bPick").onclick = () => askPicture(load); dropTo($("bDrop"), load);
    if ($("bZoom")) { const r = $("bZoom"), a = boot.minZ(), b = 4; r.value = Math.round(100 * Math.log(boot.z / a) / Math.log(b / a)); r.oninput = () => { boot.zoom(a * (b / a) ** (r.value / 100)); }; $("bTurn").onclick = () => boot.turn(); $("bFit").onclick = () => boot.zoom(0); }
    on("[data-start]", "onclick", e => { const c = document.createElement("canvas"); c.width = c.height = 128; const x = c.getContext("2d", { willReadFrequently: true }); STARTS[+e.currentTarget.dataset.start][1](x); boot = null; bootOn = false; setBoot(PX.dither(x.getImageData(0, 0, 128, 128).data, 128, 128)); go("boot"); });
    $("bWall").onchange = e => { put("where the picture shows", { wallpaper: +e.target.value }); go(+e.target.value === 2 ? "home" : "boot"); };
    $("bText").onchange = e => { const v = e.target.value.trim(); if (/[^\x20-\x7E]/.test(v)) return U.toast("Plain letters, digits and signs only.", "bad"); put("the text on it", { boot_text: v }); if (xv().boot) go("boot"); };
    $("bMs").oninput = e => { $("bMsO").textContent = (e.target.value / 10).toFixed(1) + " s"; }; $("bMs").onchange = e => put("how long it stays", { boot_ms10: +e.target.value === 9 ? 0 : +e.target.value });
    if ($("bPlay")) $("bPlay").onclick = () => go("boot");
  }
  if (tab === "share") {
    $("shCopy").onclick = () => navigator.clipboard.writeText($("shCode").textContent).then(() => U.toast("Copied.", "ok"), () => { const r = document.createRange(); r.selectNodeContents($("shCode")); getSelection().removeAllRanges(); getSelection().addRange(r); U.toast("Press Ctrl+C to copy it."); });
    const use = () => { let c; try { c = T.fromCode($("shIn").value); } catch (e) { return U.toast(e.message, "bad"); } const o = { home_style: c.home_style, home_items: c.home_items }; T.KEYS.forEach((k, i) => { o[k] = c.colours[i]; }); put("a look from a code", o); U.toast("That's the look now.", "ok", { label: "Undo", run: U.undo }); };
    $("shUse").onclick = use; $("shIn").onkeydown = e => { if (e.key === "Enter") use(); };
    $("shSave").onclick = () => { const x = xv(), o = { format: "wavex-mini-look", version: 1, code: T.toCode(x.gx), wallpaper: g("wallpaper"), boot_ms10: g("boot_ms10"), boot_text: g("boot_text"), apps_off: g("apps_off"), apps_order: g("apps_order"), picture: x.boot ? WX.store.b64(x.boot) : "" }; U.download("wavex-mini-look-" + U.stamp() + ".json", JSON.stringify(o), "application/json"); };
  }
}
function openLook(o, name) {
  let c, pic; const nums = (a, n) => Array.isArray(a) && a.length === n && a.every(v => Number.isInteger(v) && v >= 0 && v <= 255);
  try { if (o.version !== 1) throw new Error("This look is from a newer page."); c = T.fromCode(o.code); pic = o.picture ? WX.store.unb64(o.picture) : null; if ((pic && pic.length !== 32768) || !nums(o.apps_off, 8) || !nums(o.apps_order, 32)) throw new Error("The look file is damaged."); }
  catch (e) { return U.dialog("Can't open that look", `<p>${esc(e.message)}</p>`, [{ label: "Close", cls: "primary" }]); }
  U.editX("the look from " + name, x => { const s = (k, v) => X.gx.set(x.gx, k, v); T.KEYS.forEach((k, i) => s(k, c.colours[i])); s("home_style", c.home_style); s("home_items", c.home_items); s("wallpaper", pic ? Math.min(2, o.wallpaper | 0) : 0); s("boot_ms10", Math.min(50, o.boot_ms10 | 0)); s("boot_text", String(o.boot_text || "").slice(0, 14)); s("apps_off", o.apps_off); s("apps_order", o.apps_order); if (pic) x.boot = PX.bootSeal(pic); });
  U.showTab("studio"); U.toast("Opened the look from " + name + ".", "ok", { label: "Undo", run: U.undo });
}
WX.studio = { show, openLook, Crop, grid };

// ==== Pictures ====
let pc = null, slot = -1, air = true; const got = new Map();       // crc -> its bytes, seen in this session
S.pages.pictures = function () {
  const host = $("pgPictures"), P = xv().pics, base = S.base && S.base.x ? S.base.x.pics : [], call = X.tx.get(xv().text, "call");
  P.forEach(q => { if (q && q.data) got.set(q.crc, q.data); });
  if (!host.querySelector(".pgrid")) {
    host.innerHTML = `<div class="phead"><h1>Pictures</h1><p class="dim">Four photos the radio can send with SSTV (Robot 36): in the radio's Pictures app pick one, then send it. It takes 36 seconds on the air and needs a ham licence. Phones and computers near a radio receive it with any SSTV app.</p></div><div id="pcNote"></div>
      <div class="pgrid"><div class="slots" id="slots"></div>
      <div class="card" id="pcEd"><h2 id="pcT">Make a picture</h2><div class="cropb wide" id="pcDrop"><canvas id="pcC"></canvas><div class="lvempty" id="pcEmpty">${icon("image")}<b>Drop a photo here</b><span>or choose one</span></div></div>
        <div class="row pcr"><button class="btn primary" id="pcPick">${icon("image")}Choose a photo</button><label class="zoomw">Zoom<input type="range" id="pcZoom" min="0" max="100" value="0"></label><button class="btn ghost sm" id="pcTurn">Turn</button><button class="btn ghost sm" id="pcFit">Show all of it</button></div>
        <div class="srs"><div class="sr stack"><div><b>Words on it</b><small>Your call sign belongs on every picture you send.</small></div><div class="ct"><input id="pcTxt" class="w12" maxlength="28" placeholder="N0CALL" spellcheck="false"><select id="pcPos"><option value="top">at the top</option><option value="bottom" selected>at the bottom</option><option value="middle">in the middle</option></select><input type="color" id="pcCol" value="#ffffff" title="Their colour"><label class="chk2"><input type="checkbox" id="pcBand" checked>dark band</label></div></div>
          <div class="sr"><div><b>As others will see it</b><small>With Robot 36's half-size colours.</small></div><div class="ct"><label class="sw"><input type="checkbox" id="pcAir" checked><i></i></label></div></div>
          <div class="sr"><div><b>Its name in the radio's list</b></div><div class="ct"><input id="pcName" class="w12" maxlength="23" placeholder="PICTURE" spellcheck="false"></div></div></div>
        <div class="btns"><button class="btn primary" id="pcPut" disabled></button><span class="dim small">It goes to the radio when you Write.</span></div></div></div>`;
    pc = new Crop(document.createElement("canvas"), 320, 240, () => paint());
    const cv = $("pcC"); cv.width = 320; cv.height = 240; let d = null;
    cv.onpointerdown = e => { if (pc.img) { d = [e.clientX, e.clientY, pc.x, pc.y]; cv.setPointerCapture(e.pointerId); } };
    cv.onpointermove = e => { if (d) { const k = 320 / cv.getBoundingClientRect().width; pc.x = d[2] + (e.clientX - d[0]) * k; pc.y = d[3] + (e.clientY - d[1]) * k; pc.draw(); } }; cv.onpointerup = cv.onpointercancel = () => { d = null; };
    cv.onwheel = e => { if (pc.img) { e.preventDefault(); pc.zoom(pc.z * (e.deltaY < 0 ? 1.08 : 1 / 1.08)); zr(); } };
    const zr = () => { const a = pc.minZ(); $("pcZoom").value = Math.round(100 * Math.log(pc.z / a) / Math.log(4 / a)); };
    const load = async f => { await pc.load(f); $("pcEmpty").hidden = true; zr(); if (!$("pcName").value) $("pcName").value = f.name.replace(/\.\w+$/, "").replace(/[^\x20-\x7E]/g, "").slice(0, 23); if (slot < 0) { const i = xv().pics.findIndex(q => !q); slot = i < 0 ? 0 : i; } S.pages.pictures(); };
    $("pcPick").onclick = () => askPicture(load); dropTo($("pcDrop"), load);
    $("pcZoom").oninput = e => { if (pc.img) { const a = pc.minZ(); pc.zoom(a * (4 / a) ** (e.target.value / 100)); } }; $("pcTurn").onclick = () => { if (pc.img) { pc.turn(); zr(); } }; $("pcFit").onclick = () => { if (pc.img) { pc.zoom(0); zr(); } };
    $("pcTxt").oninput = e => { pc.text = e.target.value.trim(); pc.draw(); }; $("pcPos").onchange = e => { pc.tpos = e.target.value; pc.draw(); }; $("pcCol").oninput = e => { pc.tcol = e.target.value; pc.draw(); }; $("pcBand").onchange = e => { pc.tband = e.target.checked; pc.draw(); };
    $("pcAir").onchange = e => { air = e.target.checked; paint(); };
    $("pcPut").onclick = () => { if (!pc.img || slot < 0) return; const s = PX.makeSlot(pc.pixels(), $("pcName").value.trim() || "PICTURE"), h = { name: $("pcName").value.trim() || "PICTURE", crc: X.crc32(s.subarray(PX.DATA)), data: s }, i = slot; U.editX("a picture in place " + (i + 1), x => { x.pics[i] = h; }); U.toast("In place " + (i + 1) + ". Write to radio when you are ready.", "ok"); };
    $("slots").onclick = e => { const b = e.target.closest("[data-pa]"), c = e.target.closest("[data-slot]"); if (!c) return; const i = +c.dataset.slot;
      if (!b) { slot = i; return S.pages.pictures(); }
      const q = xv().pics[i];
      if (b.dataset.pa === "del") { U.editX("delete picture " + (i + 1), x => { x.pics[i] = null; }); U.toast("Place " + (i + 1) + " is empty.", "", { label: "Undo", run: U.undo }); }
      else if (b.dataset.pa === "get") fetchPic(i, q);
      else if (b.dataset.pa === "png") { const cv2 = document.createElement("canvas"); cv2.width = 320; cv2.height = 240; cv2.getContext("2d").putImageData(new ImageData(PX.decode((q.data || got.get(q.crc)).subarray(PX.DATA)), 320, 240), 0, 0); cv2.toBlob(x => U.download((q.name || "picture") + ".png", x, "image/png")); } };
  }
  if (!$("pcTxt").value && !$("pcTxt").dataset.t && X.callOk(call)) { $("pcTxt").value = call; $("pcTxt").dataset.t = "1"; pc.text = call; }
  $("pcNote").innerHTML = WX.html.oldNote();
  if (slot < 0) { const i = P.findIndex(q => !q); slot = i < 0 ? 0 : i; }
  const free = P.filter(q => !q).length;
  $("slots").innerHTML = `<p class="dim small slotsum"><b>${free}</b> of 4 places free</p>` + P.map((q, i) => { const d = q && (q.data || got.get(q.crc)), b = base[i], isNew = q && (!b || b.crc !== q.crc), gone = !q && b;
    return `<div class="slot card${i === slot ? " on" : ""}" data-slot="${i}" tabindex="0"><div class="sp">${d ? `<canvas width="320" height="240"></canvas>` : q ? `<div class="lvempty">${icon("image")}<span>In the radio</span></div>` : `<div class="lvempty">${icon("plus")}<span>Free</span></div>`}</div><div class="sl"><b>${i + 1}. ${q ? esc(q.name) : gone ? "Will be emptied" : "Empty"}</b><small>${isNew ? "goes to the radio when you Write" : gone ? "had: " + esc(b.name) : q ? "on the radio" : i === slot ? "the next picture goes here" : "click to use this place"}</small><div class="sb">${q && !d ? `<button class="tbtn" data-pa="get"${U.ready() && !S.busy ? "" : " disabled title=\"Connect the radio to see it\""}>${icon("eye")}Show it</button>` : ""}${d ? `<button class="tbtn" data-pa="png">${icon("save")}PNG</button>` : ""}${q ? `<button class="tbtn danger2" data-pa="del">${icon("trash")}Delete</button>` : ""}</div></div></div>`; }).join("");
  P.forEach((q, i) => { const d = q && (q.data || got.get(q.crc)), c = $("slots").querySelector(`[data-slot="${i}"] canvas`); if (d && c) c.getContext("2d").putImageData(new ImageData(PX.decode(d.subarray(PX.DATA)), 320, 240), 0, 0); });
  $("pcPut").disabled = !pc.img || slot < 0; $("pcPut").textContent = slot < 0 ? "Pick a place first" : (P[slot] ? "Replace picture " : "Put it in place ") + (slot + 1);
  for (const id of ["pcZoom", "pcTurn", "pcFit"]) $(id).disabled = !pc.img;
  paint();
};
function paint() {
  const cv = $("pcC"); if (!cv) return; const c = cv.getContext("2d", { willReadFrequently: true });
  if (!pc.img) { c.fillStyle = "#0a1017"; c.fillRect(0, 0, 320, 240); return; }
  pc.paint(c); if (air) c.putImageData(new ImageData(PX.decode(PX.encode(c.getImageData(0, 0, 320, 240).data)), 320, 240), 0, 0);
}
async function fetchPic(i, q) {
  if (!U.ready() || S.busy) return; const P = WX.proto; S.busy = true; U.refresh();
  const J = U.jobDialog("Getting picture " + (i + 1), ["Read it from the radio"]); J.set(0, "run"); let d = null, why = null;
  try { await P.hello(S.link, U.log); try { d = await X.xRead(S.link, X.AREA.PIC + i, 0, PX.SIZE, f => { J.bar(f); U.pill("busy", "Picture " + Math.round(f * 100) + "%"); }); } finally { await P.bye(S.link); } if (!PX.slotGood(d) || X.crc32(d.subarray(PX.DATA)) !== q.crc) throw new Error("The picture came through damaged. Try again."); }
  catch (e) { why = e; }
  U.closeDialog(true); S.busy = false; if (!why) got.set(q.crc, d); U.refresh(); S.pages.pictures();
  if (why) U.dialog("No picture", `<p>${esc(U.cap(why.message))}</p>`, [{ label: "Close", cls: "primary" }]);
}
})(window.WX);
