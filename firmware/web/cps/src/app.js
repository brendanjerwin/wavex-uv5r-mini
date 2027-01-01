// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// app: the page's frame: the radio on the cable or over Bluetooth (Connect, Read, Write), what is being edited, the channel
// table, the kept copies and the files. pages.js has the other sections, studio.js the look and the pictures.
(function (WX) {
"use strict";
const $ = id => document.getElementById(id);
const esc = WX.esc, E = WX.edit, P = WX.proto, X = WX.ext, PL = WX.plan;
const S = {
  link: null, radio: null, busy: false, lost: false,   // radio: { model, bands, cal, chip, ids }
  base: null, baseAt: 0, baseCal: "",                  // the radio as last read (regions; x: 0.2.0's part, null without it)
  via: "cable", status: null, tab: "radio", pages: {},   // pages: name -> draw()
  ed: null, hist: [], fut: [], unsaved: false,         // the editor (regions + source)
  clip: null, cache: new Map(), probs: [], probBySlot: new Map(),
};
WX.app = S;

// ---- small helpers ----
function toast(msg, cls, action) {
  const t = document.createElement("div"); t.className = "toast " + (cls || "");
  t.innerHTML = `<span>${esc(msg)}</span>`;
  if (action) { const b = document.createElement("button"); b.textContent = action.label; b.onclick = () => { action.run(); t.remove(); }; t.appendChild(b); }
  $("toasts").appendChild(t); while ($("toasts").children.length > 3) $("toasts").firstChild.remove();
  setTimeout(() => t.remove(), cls === "bad" ? 8000 : 4500);
}
function log(s) { const l = new Date().toTimeString().slice(0, 8) + "  " + s; const el = $("log"); el.textContent += l + "\n"; el.scrollTop = 1e9; }
function download(name, data, type) {
  const a = document.createElement("a"); a.href = URL.createObjectURL(new Blob([data], { type: type || "application/octet-stream" })); a.download = name;
  document.body.appendChild(a); a.click(); setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
}
const stamp = () => { const d = new Date(), p = n => String(n).padStart(2, "0"); return d.getFullYear() + "-" + p(d.getMonth() + 1) + "-" + p(d.getDate()) + "-" + p(d.getHours()) + p(d.getMinutes()); };
const plural = (n, w, ws) => n.toLocaleString() + " " + (n === 1 ? w : ws || w + "s");
function whenText(iso) {
  const d = new Date(iso), now = new Date(), t = d.toLocaleTimeString([], { hour: "numeric", minute: "2-digit" });
  if (d.toDateString() === now.toDateString()) return "Today " + t;
  const y = new Date(now); y.setDate(now.getDate() - 1);
  if (d.toDateString() === y.toDateString()) return "Yesterday " + t;
  return d.toLocaleDateString([], { month: "short", day: "numeric", year: d.getFullYear() === now.getFullYear() ? undefined : "numeric" }) + " " + t;
}
const icon = n => `<svg class="ic"><use href="#i-${n}"/></svg>`;

// ---- dialogs ----
let dlgClose = null, dlgLocked = false;
function dialog(title, body, buttons, opts = {}) {
  $("dlgT").textContent = title; $("dlgB").innerHTML = body;
  const f = $("dlgF"); f.innerHTML = opts.left ? `<span class="left">${opts.left}</span>` : "";
  (buttons || []).forEach(b => { const el = document.createElement("button"); el.className = "btn sm " + (b.cls || "ghost"); el.textContent = b.label; if (b.id) el.id = b.id; el.onclick = () => { if (b.run && b.run() === false) return; closeDialog(true); }; f.appendChild(el); });
  $("modal").querySelector(".dlg").className = "dlg" + (opts.wide ? " wide" : "");
  $("modal").hidden = false; dlgClose = opts.onClose || null; dlgLocked = !!opts.locked; $("dlgX").hidden = dlgLocked;
  setTimeout(() => { const p = f.querySelector(".primary:not(:disabled)") || f.querySelector("button"); if (p) p.focus(); }, 0);
}
function closeDialog(force) { if (dlgLocked && !force) return; dlgLocked = false; $("modal").hidden = true; if (dlgClose) { const c = dlgClose; dlgClose = null; c(); } }
$("dlgX").onclick = () => closeDialog();
$("modal").addEventListener("keydown", e => { if (e.key === "Escape") { e.preventDefault(); closeDialog(); } });
$("modal").addEventListener("mousedown", e => { if (e.target === $("modal")) closeDialog(); });
// a job on the radio: a dialog that can't be closed, with steps and a bar
function jobDialog(title, steps) {
  dialog(title, `<div class="steps">${steps.map((s, i) => `<div class="step" data-s="${i}"><i></i><span>${esc(s)}</span><small></small></div>`).join("")}</div><div class="prog"><i id="jobBar"></i></div><p class="dim small" id="jobNote">Keep the cable in and don't transmit until this is done.</p>`, [], { locked: true });
  const set = (i, st, note) => { const el = $("dlgB").querySelector(`[data-s="${i}"]`); if (!el) return; el.className = "step " + st; if (note != null) el.querySelector("small").textContent = note; };
  return { set, bar: f => { const b = $("jobBar"); if (b) b.style.width = Math.round(f * 100) + "%"; } };
}
function confirmDiscard(what, then) {
  if (!S.ed || !S.unsaved || (S.ed.partial && !/^(Opening|Put back)/.test(what))) return then();
  dialog("Replace what you have here?", `<p>${esc(what)} replaces everything on this page. Your changes haven't been written to the radio or saved as a file.</p>`,
    [{ label: "Cancel" }, { label: "Save them first", run: () => { saveCodeplug(); setTimeout(then, 300); } }, { label: "Replace", cls: "primary", run: () => { setTimeout(then, 0); } }]);
}

// ---- the radio's state: the pill and the buttons ----
function pill(cls, text) { const p = $("radioPill"); p.className = "pill " + cls; p.querySelector("span").textContent = text; const h = $("heroPill"); if (h) { h.className = "pill " + cls; h.querySelector("span").textContent = text; } }
function ready() { return !!(S.link && !S.link.gone); }
const hasX = () => !!(S.radio && S.radio.ext && S.radio.ext.ext);
const verText = () => S.radio ? (S.radio.ext ? "WaveX Mini " + S.radio.ext.version : "Without the WaveX parts") : "";
function changes() {
  if (!S.ed) return { n: 0, waits: 0 };
  const own = S.base && S.ed.source && (S.ed.source.cal === S.baseCal || S.ed.partial);
  if (!S.base || !own) return { n: null, waits: 0, any: S.unsaved || !!(S.ed.source && S.ed.source.kind !== "empty") };
  const xp = S.base.x ? PL.sizeX(PL.diffX(S.base.x, S.ed)) : 0;
  return { n: E.planSize(E.diffPlan(S.base, S.ed)) + xp, waits: S.base.x ? 0 : xTouched() };
}
// changes made in 0.2.0's sections since this editor began (for a radio that doesn't have them)
function xTouched() { const ed = S.ed; if (!ed || !ed.xo) return 0; let n = PL.sizeX({ gx: PL.fieldsDiff("gx", ed.xo.gx, ed.x.gx), text: PL.fieldsDiff("text", ed.xo.text, ed.x.text), aprs: PL.fieldsDiff("aprs", ed.xo.aprs, ed.x.aprs), zones: null, boot: null, pics: [] }); if (!E.sameBytes(ed.xo.zones, ed.x.zones)) n++; if (ed.x.boot !== ed.xo.boot) n++; ed.x.pics.forEach((q, i) => { if (q !== ed.xo.pics[i]) n++; }); return n; }
function refresh() {
  const on = ready(), busy = S.busy, c = changes();
  if (!busy) { if (on) pill("on", "Connected"); else if (S.lost) pill("lost", S.radio && S.radio.bt ? "Bluetooth lost it" : "Cable unplugged"); else pill("", "No radio"); }
  $("stSub").textContent = on ? verText() + (S.radio.bt ? ", Bluetooth" : ", cable") : S.lost ? "Connect again to go on." : "Works without a radio too.";
  $("bConnect").textContent = on ? "Disconnect" : "Connect"; $("bConnect").disabled = busy;
  $("bRead").disabled = !on || busy;
  $("bWrite").disabled = busy || !S.ed || c.n === 0; $("bWrite").querySelector("span").textContent = c.n ? "Write " + plural(c.n, "change") : "Write to radio";
  $("bWrite").title = !S.ed ? "Read the radio or open something first" : c.n === 0 ? "The radio already has all of this" : !on ? "Connect the radio first" : "";
  $("eConnect").textContent = on ? "Read the radio" : "Connect and read"; $("eConnect").disabled = busy;
  $("gUndo").disabled = !S.hist.length; $("gRedo").disabled = !S.fut.length;
  const cnt = { channels: S.ed && !S.ed.partial ? countUsed(S.ed) : 0, zones: S.ed ? WX.zones.parse(S.ed.x.zones).zones.length : 0, pictures: S.ed ? S.ed.x.pics.filter(Boolean).length : 0 };
  for (const k in cnt) { const e = document.querySelector(`#nav [data-tab="${k}"] em`); e.hidden = !cnt[k]; e.textContent = cnt[k]; }
  drawUndo();
  if (S.tab === "radio" || S.tab === "live") redraw();
}
function redraw() { const f = S.pages[S.tab]; if (f) f(); }
const countUsed = rg => { if (!rg) return 0; let n = 0; for (let s = 0; s < 999; s++) if (WX.chDecode(rg.ch.subarray(s * 32, s * 32 + 32))) n++; return n; };

// ---- connect, disconnect, the cable leaving ----
async function connect(thenRead) {
  if (S.busy) return;
  if (ready()) return disconnect();
  const bt = S.via === "bt", L = WX.links[S.via];
  if (!L.supported()) return dialog("Use Chrome or Edge on a computer", bt ? "<p>This browser has no Bluetooth for pages. Open this file in Google Chrome or Microsoft Edge, with the computer's Bluetooth on, or use the programming cable.</p>" : "<p>This browser can't talk to the programming cable. Open this file in Google Chrome or Microsoft Edge on a Windows, Mac, Linux or ChromeOS computer.</p>", [{ label: "Close", cls: "primary" }]);
  let link;
  try { link = await L.pick(); } catch (e) { if (e && e.name === "NotFoundError") return toast("Nothing picked."); return dialog("Couldn't use that port", `<p>${esc(e.message || e)}</p>`, [{ label: "Close", cls: "primary" }]); }
  S.busy = true; refresh(); pill("busy", bt ? "Looking for the radio..." : "Opening the port...");
  if (bt) link.onStep = s => { const t = { connecting: "Connecting...", pairing: "Type the radio's six digits" }[s]; if (t && S.busy) pill("busy", t); };
  try { await link.open(); }
  catch (e) { S.busy = false; refresh(); if (e && e.name === "NotFoundError") return toast("No radio picked."); log("Link: " + e.message); return dialog(bt ? "Bluetooth didn't connect" : "Couldn't open the port", `<p>${esc(e.message)}</p>`, [{ label: "Close", cls: "primary" }]); }
  const inf = link.info();
  log(bt ? "Bluetooth is connected" : "Port open: " + inf.chip + (inf.ids ? " (USB " + inf.ids + ")" : "") + ", 115200 baud");
  pill("busy", "Asking the radio...");
  let good = false;
  try {
    const info = await P.hello(link, log);
    const cal = new Uint8Array(WX.MAP.CAL_END - WX.MAP.CAL); let ext = null, status = null;
    try {
      for (let a = WX.MAP.CAL; a < WX.MAP.CAL_END; a += 64) cal.set(await P.readBlock(link, a), a - WX.MAP.CAL);
      ext = await X.info(link);
      if (ext) status = X.statusOf(await X.xRead(link, X.AREA.STATUS));
    } finally { await P.bye(link); }
    S.link = link; S.lost = false; S.status = status;
    S.radio = { model: info.model, bands: info.bands, cal: WX.calId(cal), chip: inf.chip, ids: inf.ids, ext, bt };
    link.onLost = e => onLost(e);
    if (S.base && (S.baseCal !== S.radio.cal || !!S.base.x !== !!ext)) { S.base = null; S.baseAt = 0; S.baseCal = ""; log("Another radio than the one last read (or other firmware): it is read before writing."); }
    log("Connected: " + info.model + ", " + verText() + ", calibration ID " + S.radio.cal);
    good = true;
  } catch (e) {
    await link.close();
    log("No radio: " + e.message);
    dialog("The radio didn't answer", `<p>${esc(e.message)}</p><ul class="plain"><li>Turn the radio on to its normal screen (not update mode), and don't transmit.</li>${bt ? "<li>Keep it close, with Bluetooth on (on the radio: Phone).</li>" : "<li>Push the cable's plug all the way into the radio.</li><li>Pick the right port: unplug the cable from the computer and see which one leaves the list.</li><li>Close CHIRP and anything else that uses the cable.</li>"}</ul>`, [{ label: "Close", cls: "primary" }]);
  } finally { S.busy = false; refresh(); }
  if (!good) return;
  if (thenRead === "write" && S.ed && !S.ed.partial) return write();
  if (thenRead === true || !S.ed || S.ed.partial) return read({ ok: !S.ed || S.ed.partial }).then(r => { if (r && thenRead === "write") write(); });
  toast("Connected. Read brings in what the radio has; Write sends what's here.", "ok");
}
async function disconnect() {
  const l = S.link; S.link = null; S.lost = false;
  if (l) { l.onLost = null; await l.close(); log("Disconnected: the port is closed."); }
  refresh();
}
function onLost(e) {
  if (!S.link) return;
  const l = S.link; S.link = null; S.lost = true;
  log("The link ended (" + (e && e.message || "") + ").");
  l.close().catch(() => {});
  if (!S.busy) toast(S.radio && S.radio.bt ? "Bluetooth lost the radio. Bring it close and press Connect." : "The cable was unplugged. Plug it back in and press Connect.", "bad");
  refresh();
  setTimeout(() => { if (!S.link && S.lost) { S.lost = false; refresh(); } }, 6000);
}

// ---- reading ----
async function read(opts = {}) {
  if (!ready() || S.busy) return false;
  if (!opts.baseOnly && S.ed && S.unsaved && !S.ed.partial && !opts.ok) { confirmDiscard("Reading the radio", () => read(Object.assign({}, opts, { ok: true }))); return false; }
  S.busy = true; refresh();
  const J = jobDialog(opts.baseOnly ? "Reading the radio first" : "Reading the radio", ["Greet the radio", "Read the channels, VFOs and settings"].concat(hasX() ? ["Read zones, look, pictures, Text and APRS"] : []));
  J.set(0, "run");
  try {
    let first = true;
    const r = await P.readRadio(S.link, { log, progress: f => { if (first) { J.set(0, "done"); J.set(1, "run"); first = false; } f *= hasX() ? 0.7 : 1; J.bar(f); pill("busy", "Reading " + Math.round(f * 100) + "%"); } });
    J.set(1, "done"); r.regions.x = null;
    if (hasX()) {
      J.set(2, "run"); await S.link.pause(200); await P.hello(S.link, log);
      try { const a = await X.readAll(S.link, { progress: f => { J.bar(0.7 + 0.3 * f); pill("busy", "Reading " + Math.round(70 + 30 * f) + "%"); } }); r.regions.x = a.x; S.status = a.status; } finally { await P.bye(S.link); }
      J.set(2, "done");
    }
    S.base = r.regions; S.baseAt = Date.now(); S.radio.bands = r.info.bands; S.radio.model = r.info.model; S.radio.cal = WX.calId(r.regions.cal); S.baseCal = S.radio.cal;
    const n = countUsed(r.regions);
    log("Read: " + plural(n, "channel") + ", the VFO pair, the settings" + (r.regions.x ? ", zones, look, pictures' names, Text, APRS" : ""));
    const src = { kind: "radio", cal: S.radio.cal, model: S.radio.model, bands: S.radio.bands, at: new Date(S.baseAt).toISOString() };
    try { await WX.store.put({ kind: "read", label: "Read from the radio", radio: { model: S.radio.model, cal: S.radio.cal, bands: S.radio.bands }, n, regions: copyRegions(r.regions) }); } catch (e) { log("Couldn't keep a copy: " + e.message); }
    if (!opts.baseOnly) { loadEditor(E.fromRegions(r.regions, src)); }
    closeDialog(true);
    if (!opts.baseOnly) { toast("Read " + plural(n, "channel") + (r.regions.x ? " and everything else" : "") + " from the radio.", "ok"); if (!r.regions.x) oldRadio(); }
    drawBackups();
    return true;
  } catch (e) {
    closeDialog(true);
    log("Read stopped: " + e.message);
    dialog("The read stopped", `<p>${esc(cap(e.message))}</p><p class="dim small">Reading changes nothing on the radio: try again.</p>`, [{ label: "Close", cls: "primary" }]);
    return false;
  } finally { S.busy = false; refresh(); }
}
const copyRegions = r => { const o = P.cloneRegions({ ch: r.ch, vfo: r.vfo, set: r.set, dtmf: r.dtmf, cal: r.cal }); o.x = r.x ? PL.cloneX(r.x) : null; return o; };
function oldRadio() {
  try { if (localStorage.getItem("wavex-mini-cps-old") === "1") return; localStorage.setItem("wavex-mini-cps-old", "1"); } catch (e) { /* off */ }
  dialog("This radio can do less here", `<p>It runs the Baofeng firmware or an old test version of WaveX Mini. <b>Channels, VFOs, the basic settings and CHIRP files work as always.</b></p><p>Zones, Studio, Pictures, Live screen and the newer settings need WaveX Mini 1.0: put it on with the WaveX installer, then connect again. You can already try them here: they show the real screens without a radio.</p>`, [{ label: "OK", cls: "primary" }]);
}
const cap = s => { s = String(s || ""); return s.charAt(0).toUpperCase() + s.slice(1) + (/[.!?]$/.test(s) ? "" : "."); };

// ---- the editor ----
function loadEditor(ed) {
  const was = S.ed;
  S.ed = ed; S.hist = []; S.fut = []; S.cache.clear(); S.unsaved = false;
  if (was && was.partial && was !== ed && !ed.partial && ed.source.kind !== "copy" && ed.source.kind !== "file") {      // a look made before there was anything to put it on
    for (const k of ["gx", "text", "aprs"]) { const f = PL.fieldsDiff(k, was.xo[k], was.x[k]); if (f.length) { ed.x[k] = PL.lay(k, ed.x[k], was.x[k], f); S.unsaved = true; } }
    if (!E.sameBytes(was.x.zones, was.xo.zones)) { ed.x.zones = was.x.zones; S.unsaved = true; }
    if (was.x.boot !== was.xo.boot) { ed.x.boot = was.x.boot; S.unsaved = true; }
    was.x.pics.forEach((q, i) => { if (q !== was.xo.pics[i]) { ed.x.pics[i] = q; S.unsaved = true; } });
    if (S.unsaved) toast("What you made here before is laid over it.", "ok");
  }
  drawAll();
}
// the sections of 0.2.0 change their records through here: f(x) works on a copy; the record is sealed (its limits, its CRC)
function editX(label, f) {
  if (!S.ed) { S.ed = E.emptyEditor({ kind: "look" }); S.ed.partial = true; }
  change(label, () => { const x = PL.cloneX(S.ed.x); f(x); x.gx = X.gxLimits(x.gx); x.aprs = X.aprsSeal(x.aprs); S.ed.x = x; });
}
const sameX = (a, b) => ["gx", "text", "aprs", "zones"].every(k => E.sameBytes(a[k], b[k])) && a.boot === b.boot && a.pics.every((q, i) => q === b.pics[i]);
function change(label, fn) {
  if (!S.ed) return;
  const snap = E.snapshot(S.ed);
  try { fn(); } catch (e) { E.restoreSnap(S.ed, snap); S.cache.clear(); throw e; }
  if (E.sameBytes(snap.ch, S.ed.ch) && E.sameBytes(snap.vfo, S.ed.vfo) && E.sameBytes(snap.set, S.ed.set) && sameX(snap.x, S.ed.x)) return;
  S.hist.push({ snap, label }); if (S.hist.length > 200) S.hist.shift(); S.fut = [];
  S.unsaved = true; S.cache.clear(); drawAll(); autosave();
}
function undo() { const h = S.hist.pop(); if (!h) return toast("Nothing to undo"); S.fut.push({ snap: E.snapshot(S.ed), label: h.label }); E.restoreSnap(S.ed, h.snap); S.cache.clear(); S.unsaved = true; drawAll(); autosave(); toast("Undone: " + h.label); }
function redo() { const h = S.fut.pop(); if (!h) return toast("Nothing to redo"); S.hist.push({ snap: E.snapshot(S.ed), label: h.label }); E.restoreSnap(S.ed, h.snap); S.cache.clear(); S.unsaved = true; drawAll(); autosave(); toast("Redone: " + h.label); }
function chAt(slot) { if (!S.cache.has(slot)) S.cache.set(slot, E.getCh(S.ed, slot)); return S.cache.get(slot); }
const baseRec = slot => S.base && S.ed && S.ed.source && S.ed.source.cal === S.baseCal ? S.base.ch.subarray(slot * 32, slot * 32 + 32) : null;
function slotChanged(slot) { const b = baseRec(slot); return b ? !E.sameBytes(b, S.ed.ch.subarray(slot * 32, slot * 32 + 32)) : false; }
const LAST_KEY = "wavex-mini-cps-last";
let saveT = null;
function autosave() {
  clearTimeout(saveT);
  saveT = setTimeout(() => { try { const r = {}; for (const k of ["ch", "vfo", "set", "dtmf", "cal"]) r[k] = WX.store.b64(S.ed[k]); const x = {}; for (const k of ["gx", "text", "aprs", "zones"]) x[k] = WX.store.b64(S.ed.x[k]); if (S.ed.x.boot) x.boot = WX.store.b64(S.ed.x.boot); localStorage.setItem(LAST_KEY, JSON.stringify({ at: new Date().toISOString(), source: S.ed.source, partial: !!S.ed.partial, regions: r, x })); } catch (e) { /* full or off */ } }, 700);
}
function lastEdits() { try { const j = JSON.parse(localStorage.getItem(LAST_KEY) || "null"); return j && j.regions ? j : null; } catch (e) { return null; } }
function openLast() {
  const j = lastEdits(); if (!j) return;
  const r = {}; for (const k of ["ch", "vfo", "set", "dtmf", "cal"]) r[k] = WX.store.unb64(j.regions[k]);
  if (j.x) { r.x = PL.newX(); for (const k of ["gx", "text", "aprs", "zones", "boot"]) if (j.x[k]) r.x[k] = WX.store.unb64(j.x[k]); }
  const ed = E.fromRegions(r, Object.assign({}, j.source, { kind: "last", was: j.source && j.source.kind }));
  ed.xo = PL.newX(); ed.partial = !!j.partial; loadEditor(ed); S.unsaved = true; drawAll();
  toast("Your last edits are back.");
}
function bands() { return (S.radio && S.radio.bands && S.radio.bands.length ? S.radio.bands : S.ed && S.ed.source && S.ed.source.bands) || []; }

// ---- the channel table ----
const DUP = [["", "Simplex"], ["+", "+ (up)"], ["-", "- (down)"], ["split", "Split (its own TX)"], ["off", "RX only"]];
const DUP_SHORT = { "": "Simplex", "+": "+", "-": "\u2212", split: "Split", off: "RX only" };
function duplexOf(ch) { if (!ch.tx) return "off"; if (ch.tx === ch.rx) return ""; const d = ch.tx - ch.rx; return Math.abs(d) <= 70e6 ? (d > 0 ? "+" : "-") : "split"; }
function usualOffset(hz) { if (hz >= 462e6 && hz < 468e6) return 5e6; if (hz >= 420e6 && hz < 470e6) return 5e6; if (hz >= 220e6 && hz < 230e6) return 1.6e6; return 0.6e6; }
const COLS = [
  { key: "num", title: "#", w: 6, type: "ro", align: "r", tip: "The channel number on the radio" },
  { key: "name", title: "Name", w: 14, type: "text", tip: "Up to 12 letters" },
  { key: "rx", title: "RX MHz", w: 11, type: "text", align: "r", tip: "Receive frequency" },
  { key: "duplex", title: "Duplex", w: 9, type: "select", tip: "Simplex, a repeater shift (+ or -), a split transmit frequency, or receive only" },
  { key: "offset", title: "Offset", w: 9, type: "text", align: "r", tip: "The shift in MHz (0.6, 5), or the transmit frequency when split" },
  { key: "txTone", title: "TX tone", w: 9, type: "text", tip: "Sent while transmitting (a repeater's access tone): 88.5, D023N, Off" },
  { key: "rxTone", title: "RX tone", w: 9, type: "text", tip: "The squelch opens only for this tone or code" },
  { key: "power", title: "Power", w: 7, type: "select" },
  { key: "width", title: "Width", w: 8, type: "select", tip: "Wide (25 kHz) or Narrow (12.5 kHz)" },
  { key: "scan", title: "Scan", w: 6.5, type: "check", align: "cn", tip: "In the scan list" },
  { key: "tx", title: "TX?", w: 13, type: "ro", tip: "What WaveX's Ham + GMRS range does with this channel (a guide: the radio decides)" },
];
function rowsNow() {
  const q = $("q").value.trim().toLowerCase(), show = $("fShow").value, out = [];
  for (let s = 0; s < 999; s++) {
    const ch = chAt(s);
    if (show !== "all" && !ch) continue;
    if (show === "scan" && !ch.scan) continue;
    if (show === "prob" && !S.probBySlot.has(s)) continue;
    if (q) {
      if (!ch) continue;
      const hay = [s + 1, ch.name, WX.mhzText(ch.rx), ch.tx ? WX.mhzText(ch.tx) : "", WX.toneText(ch.txTone), WX.toneText(ch.rxTone)].join(" ").toLowerCase();
      if (!hay.includes(q)) continue;
    }
    out.push(s);
  }
  return out;
}
function pcls(slot, col) { const p = S.probBySlot.get(slot); if (!p) return ""; const m = p.filter(x => x.col === col); return m.some(x => x.lvl === "err") ? "perr" : m.some(x => x.lvl === "warn") ? "pwarn" : ""; }
const grid = new WX.Grid($("grid"), {
  columns: COLS, rowH: 30,
  rows: () => S.ed ? rowsNow() : [],
  rowCls: slot => (chAt(slot) ? "" : "empty") + (slotChanged(slot) ? " edited" : ""),
  cell: (slot, c) => {
    const ch = chAt(slot);
    if (c.key === "num") { const p = S.probBySlot.get(slot), mk = p ? (p.some(x => x.lvl === "err") ? "err" : p.some(x => x.lvl === "warn") ? "warn" : "none") : "none"; return { html: `<span class="mk ${mk}"></span>${slot + 1}`, tip: p ? p.map(x => x.msg).join("\n") : slotChanged(slot) ? "Changed since the read" : "" }; }
    if (!ch) return c.key === "rx" ? { html: '<span class="em">empty</span>' } : { t: "" };
    switch (c.key) {
      case "name": return { t: ch.name, cls: pcls(slot, "name") };
      case "rx": return { t: WX.mhzText(ch.rx), cls: pcls(slot, "rx") };
      case "duplex": return { t: DUP_SHORT[duplexOf(ch)] };
      case "offset": { const d = duplexOf(ch); if (d === "+" || d === "-") return { t: WX.mhzText(Math.abs(ch.tx - ch.rx)), cls: pcls(slot, "tx") }; if (d === "split") return { t: WX.mhzText(ch.tx), cls: pcls(slot, "tx") }; return { na: true }; }
      case "txTone": return ch.tx ? { t: WX.toneText(ch.txTone), cls: (ch.txTone ? "" : "soft ") + pcls(slot, "txTone") } : { na: true };
      case "rxTone": return { t: WX.toneText(ch.rxTone), cls: (ch.rxTone ? "" : "soft ") + pcls(slot, "rxTone") };
      case "power": return ch.tx ? { t: ch.low ? "Low" : "High" } : { na: true };
      case "width": return { t: ch.narrow ? "Narrow" : "Wide" };
      case "scan": return { html: `<span class="chk ${ch.scan ? "on" : ""}">${ch.scan ? icon("check") : ""}</span>` };
      case "tx": { const h = WX.txHint(ch); return { html: `<span class="txb ${h.k}">${esc(h.t)}</span>`, tip: h.tip }; }
    }
    return { t: "" };
  },
  editor: (slot, c) => {
    const ch = chAt(slot);
    if (!ch && c.key !== "rx") return null;
    switch (c.key) {
      case "name": return { value: ch.name, max: 12 };
      case "rx": return { value: ch ? WX.mhzText(ch.rx) : "", hint: "146.520" };
      case "duplex": return { value: duplexOf(ch), options: DUP.map(([v, label]) => ({ v, label })) };
      case "offset": { const d = duplexOf(ch); if (d === "+" || d === "-") return { value: WX.mhzText(Math.abs(ch.tx - ch.rx)), hint: "0.600" }; if (d === "split") return { value: WX.mhzText(ch.tx), hint: "TX MHz" }; return null; }
      case "txTone": return ch.tx ? { value: WX.toneText(ch.txTone), list: "toneList" } : null;
      case "rxTone": return { value: WX.toneText(ch.rxTone), list: "toneList" };
      case "power": return ch.tx ? { value: ch.low ? "low" : "high", options: [{ v: "high", label: "High" }, { v: "low", label: "Low" }] } : null;
      case "width": return { value: ch.narrow ? "narrow" : "wide", options: [{ v: "wide", label: "Wide (25 kHz)" }, { v: "narrow", label: "Narrow (12.5 kHz)" }] };
      case "scan": return { value: ch.scan };
    }
    return null;
  },
  why: (slot, c) => {
    const ch = chAt(slot);
    if (c.key === "tx") { const h = ch && WX.txHint(ch); return toast(h ? h.tip + "." : "An empty slot."); }
    if (c.key === "num") return;
    if (!ch) return toast("An empty slot: type its receive frequency first (RX MHz).");
    if (c.key === "offset") return toast(duplexOf(ch) === "off" ? "A receive-only channel has no transmit frequency." : "Simplex: no offset. Pick + or \u2212 in Duplex for a repeater, or Split for its own TX frequency.");
    if (!ch.tx) toast("A receive-only channel doesn't transmit: change Duplex first.");
  },
  commit: (rows, c, value) => {
    const slots = rows.map(r => grid.rows[r]).filter(s => s != null);
    change(c.title + (slots.length > 1 ? " (" + slots.length + " rows)" : ""), () => { for (const s of slots) applyCell(s, c.key, value); });
  },
  error: m => toast(m, "bad"),
  onSel: () => drawStatus(),
  onSort: c => { if (c.key === "rx" || c.key === "name") sortBy(c.key); },
  onKey: e => gridKey(e),
  empty: () => $("q").value || $("fShow").value !== "all" ? "<b>Nothing to show</b>No channel matches." : "<b>No channels</b>",
});
function applyCell(slot, key, value) {
  let ch = chAt(slot);
  const put = c => { E.setCh(S.ed, slot, c); S.cache.delete(slot); };
  if (key === "rx") {
    const v = String(value).trim();
    if (!v) { if (ch) throw new Error("Use Delete to empty a slot."); return; }
    const hz = WX.mhzParse(v);
    if (!WX.tunable(hz)) throw new Error(WX.mhzText(hz) + " MHz: the radio tunes 18-660 and 840-1000 MHz");
    if (!ch) return put({ rx: hz, tx: hz, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, pttId: 0, ext: { has: false }, name: "" });
    const d = duplexOf(ch), off = Math.abs(ch.tx - ch.rx);
    ch = Object.assign({}, ch, { rx: hz });
    if (d === "") ch.tx = hz; else if (d === "+") ch.tx = hz + off; else if (d === "-") ch.tx = hz - off;
    return put(ch);
  }
  if (!ch) throw new Error("Slot " + (slot + 1) + " is empty: type its receive frequency first.");
  ch = Object.assign({}, ch);
  switch (key) {
    case "name": { const nm = String(value).trim(); if (/[^\x20-\x7E]/.test(nm)) throw new Error("Names take the plain letters, digits and signs of a keyboard (no accents or emoji)."); if (nm.length > 12) throw new Error("A name has 12 characters at most (" + nm.length + " typed)."); ch.name = WX.asciiName(nm); break; }
    case "duplex": {
      const was = duplexOf(ch), off = was === "+" || was === "-" ? Math.abs(ch.tx - ch.rx) : usualOffset(ch.rx);
      if (value === "") ch.tx = ch.rx; else if (value === "+") ch.tx = ch.rx + off; else if (value === "-") ch.tx = ch.rx - off;
      else if (value === "split") ch.tx = was === "" || was === "off" ? ch.rx : ch.tx; else if (value === "off") ch.tx = 0;
      if (ch.tx && !WX.tunable(ch.tx)) throw new Error("That puts the transmit frequency at " + WX.mhzText(ch.tx) + " MHz, outside what the radio tunes.");
      break;
    }
    case "offset": {
      const d = duplexOf(ch), v = String(value).trim().toLowerCase();
      if (d === "split") { const hz = WX.mhzParse(v); if (!WX.tunable(hz)) throw new Error(WX.mhzText(hz) + " MHz: outside what the radio tunes."); ch.tx = hz; break; }
      if (d !== "+" && d !== "-") throw new Error("Pick + or \u2212 in Duplex first.");
      const m = v.match(/^([0-9]*\.?[0-9]+)\s*(k|khz|m|mhz)?$/); if (!m) throw new Error("Type the shift in MHz: 0.6 or 5 (600k also works).");
      let n = parseFloat(m[1]); if (m[2] && m[2][0] === "k" || (!m[2] && n >= 100)) n = n / 1000;
      const hz = Math.round(n * 1e6 / 10) * 10; if (!hz) throw new Error("A shift of 0 is simplex: pick Simplex in Duplex.");
      ch.tx = d === "+" ? ch.rx + hz : ch.rx - hz;
      if (!WX.tunable(ch.tx)) throw new Error("That puts the transmit frequency at " + WX.mhzText(ch.tx) + " MHz, outside what the radio tunes.");
      break;
    }
    case "txTone": ch.txTone = WX.toneParse(value); break;
    case "rxTone": ch.rxTone = WX.toneParse(value); break;
    case "power": ch.low = value === "low"; break;
    case "width": ch.narrow = value === "narrow"; break;
    case "scan": ch.scan = !!value; break;
  }
  put(ch);
}
function selSlots() { return grid.selected().map(r => grid.rows[r]).filter(s => s != null); }
function gridKey(e) {
  const k = e.key, ctrl = e.ctrlKey || e.metaKey;
  if (k === "Delete") { delRows(e.shiftKey); return true; }
  if (k === "Insert") { insertSlot(); return true; }
  if (ctrl && (k === "d" || k === "D")) { dupRows(); return true; }
  if (e.altKey && (k === "ArrowUp" || k === "ArrowDown")) { moveRows(k === "ArrowUp" ? -1 : 1); return true; }
  return false;
}
function delRows(close) {
  const slots = selSlots().filter(s => close || chAt(s)); if (!slots.length) return;
  change(close ? "delete and close up" : "delete", () => { if (close) E.removeAndClose(S.ed, slots); else E.clearSlots(S.ed, slots); });
  toast((close ? "Deleted and closed up: " : "Deleted: ") + plural(slots.length, "slot"), "", { label: "Undo", run: undo });
}
function insertSlot() {
  const s = grid.rows[grid.cur.r]; if (s == null) return;
  try { change("insert a slot", () => E.insertAt(S.ed, s)); } catch (e) { return toast(e.message, "bad"); }
  toast("An empty slot at " + (s + 1) + "; the channels below moved down one.");
}
function dupRows() {
  const slots = selSlots().filter(s => chAt(s)); if (!slots.length) return;
  let at = Math.max(...slots) + 1, made = [];
  try {
    change("duplicate", () => { for (const s of slots) { const f = E.firstFree(S.ed, at); if (f < 0) throw new Error("No free slot left."); E.putRec(S.ed, f, E.takeRec(S.ed, s)); made.push(f); at = f + 1; } });
  } catch (e) { return toast(e.message, "bad"); }
  if (made.length) jumpTo(made[0]);
  toast("Copied to " + made.map(s => s + 1).join(", "));
}
function moveRows(dir) {
  const slots = selSlots(); if (!slots.length) return;
  try { let moved = false; change("move", () => { moved = E.moveRun(S.ed, slots, dir); }); if (moved) { const nr = slots.map(s => s + dir); grid.refresh(); const idx = nr.map(s => grid.rows.indexOf(s)).filter(i => i >= 0); if (idx.length) { grid.cur.r = idx[0]; grid.select(idx, idx[0]); } } }
  catch (e) { toast(e.message, "bad"); }
}
function sortBy(by) {
  if (!S.ed) return;
  const slots = selSlots(), part = slots.length > 1;
  change("sort by " + (by === "rx" ? "frequency" : "name"), () => E.sortSlots(S.ed, by, part ? slots : null, false));
  toast("Sorted " + (part ? "the selected rows" : "the channels") + " by " + (by === "rx" ? "frequency" : "name") + ", in the slots they had.", "", { label: "Undo", run: undo });
}
function closeGaps() { if (!S.ed) return; change("close the gaps", () => E.closeGaps(S.ed)); toast("The channels now run from 1 with no gaps.", "", { label: "Undo", run: undo }); }
function fillDown() {
  const slots = selSlots(), c = grid.cols[grid.cur.c];
  if (slots.length < 2) return toast("Select two rows or more (Shift+click), then Fill down copies the first one's " + c.title + ".");
  if (["num", "tx"].includes(c.key)) return toast("Pick a column to fill first.");
  const src = chAt(slots[0]); if (!src) return toast("The first selected row is empty.");
  const val = { name: src.name, rx: WX.mhzText(src.rx), duplex: duplexOf(src), offset: null, txTone: WX.toneText(src.txTone), rxTone: WX.toneText(src.rxTone), power: src.low ? "low" : "high", width: src.narrow ? "narrow" : "wide", scan: src.scan }[c.key];
  try {
    change("fill down " + c.title, () => {
      for (const s of slots.slice(1)) {
        if (!chAt(s)) continue;
        if (c.key === "offset") { const ch = Object.assign({}, chAt(s)); ch.tx = src.tx ? ch.rx + (src.tx - src.rx) : 0; E.setCh(S.ed, s, ch); S.cache.delete(s); }
        else applyCell(s, c.key, val);
      }
    });
  } catch (e) { toast(e.message, "bad"); }
}
function addChannel() {
  if (!S.ed) return;
  const from = grid.rows[grid.cur.r] != null ? grid.rows[grid.cur.r] : 0, f = E.firstFree(S.ed, from);
  if (f < 0) return toast("All 999 slots are in use.", "bad");
  if ($("fShow").value !== "all" || $("q").value) { $("fShow").value = "all"; $("q").value = ""; }
  grid.refresh(); const r = grid.rows.indexOf(f); grid.moveTo(r, 2); grid.edit("");
}
function jumpTo(slot) { grid.refresh(); let r = grid.rows.indexOf(slot); if (r < 0) { $("fShow").value = "all"; $("q").value = ""; grid.refresh(); r = grid.rows.indexOf(slot); } if (r >= 0) { grid.moveTo(r, grid.cur.c || 1); grid.wrap.focus({ preventScroll: true }); } }
// copy and paste: the records as they are (inside this page), and CHIRP CSV text (to and from spreadsheets, CHIRP)
document.addEventListener("copy", e => {
  if (!S.ed || !grid.focused() || grid.editing) return;
  const slots = selSlots().filter(s => chAt(s)); if (!slots.length) return;
  const text = WX.csv.writeChirp(slots.map(s => ({ slot: s, ch: chAt(s) })));
  S.clip = { text, recs: slots.map(s => E.takeRec(S.ed, s)) };
  e.clipboardData.setData("text/plain", text); e.preventDefault();
  toast("Copied " + plural(slots.length, "channel") + ".");
});
document.addEventListener("paste", e => {
  if (!S.ed || !grid.focused() || grid.editing) return;
  const text = e.clipboardData.getData("text/plain"); e.preventDefault();
  let recs;
  if (S.clip && text === S.clip.text) recs = S.clip.recs;
  else { let r; try { r = WX.csv.readChirp(text); } catch (x) { return toast("The clipboard doesn't hold channels (CHIRP CSV rows with a Frequency column).", "bad"); } if (!r.items.length) return toast("No channels in the clipboard.", "bad"); recs = r.items.map(it => WX.chEncode(it.ch, null)); }
  const at = grid.rows[grid.cur.r]; if (at == null) return;
  if (at + recs.length > 999) return toast("Not enough slots after " + (at + 1) + ".", "bad");
  change("paste", () => recs.forEach((r, i) => E.putRec(S.ed, at + i, r)));
  toast("Pasted " + plural(recs.length, "channel") + " at " + (at + 1) + (recs.length > 1 ? "-" + (at + recs.length) : "") + ".", "", { label: "Undo", run: undo });
});

// ---- problems and the status line ----
function checkAll() {
  S.probs = []; S.probBySlot = new Map();
  if (!S.ed) return;
  const b = bands();
  for (let s = 0; s < 999; s++) { const ch = chAt(s); if (!ch) continue; const p = WX.chProblems(ch, b).filter(x => x.lvl !== "info"); if (p.length) { S.probBySlot.set(s, p); p.forEach(x => S.probs.push(Object.assign({ slot: s }, x))); } }
  const names = new Map(); for (let s = 0; s < 999; s++) { const ch = chAt(s); if (ch && ch.name) { const k = ch.name.toLowerCase(); if (!names.has(k)) names.set(k, []); names.get(k).push(s); } }
  for (const l of names.values()) if (l.length > 1) for (const s of l) { const x = { lvl: "warn", col: "name", msg: "The same name as channel " + l.filter(o => o !== s).map(o => o + 1).slice(0, 5).join(", ") }; if (!S.probBySlot.has(s)) S.probBySlot.set(s, []); S.probBySlot.get(s).push(x); S.probs.push(Object.assign({ slot: s }, x)); }
  const errs = S.probs.filter(p => p.lvl === "err").length, warns = S.probs.length - errs, btn = $("probBtn");
  btn.className = "tbtn prob " + (errs ? "err" : warns ? "warn" : "ok");
  btn.querySelector("span").textContent = errs ? plural(errs, "problem") + (warns ? ", " + plural(warns, "warning") : "") : warns ? plural(warns, "warning") : "No problems";
}
$("probBtn").onclick = e => {
  const pop = $("probPop");
  if (!pop.hidden) { pop.hidden = true; return; }
  pop.innerHTML = S.probs.length ? S.probs.slice(0, 80).map((p, i) => `<button data-i="${i}" class="${p.lvl === "err" ? "e" : "w"}"><i></i><span>Channel ${p.slot + 1}${chAt(p.slot).name ? " " + esc(chAt(p.slot).name) : ""}<small>${esc(p.msg)}</small></span></button>`).join("") : `<div class="ph">Nothing to fix. Problems show here: a frequency the radio can't tune (blocks a write), a transmit frequency outside the radio's factory range, an odd tone or a name used twice (warnings).</div>`;
  const r = e.currentTarget.getBoundingClientRect(); pop.style.top = (r.bottom + 6) + "px"; pop.style.left = Math.max(8, r.right - 460) + "px"; pop.hidden = false;
};
$("probPop").onclick = e => { const b = e.target.closest("button[data-i]"); if (!b) return; $("probPop").hidden = true; jumpTo(S.probs[+b.dataset.i].slot); };
document.addEventListener("mousedown", e => { if (!e.target.closest("#probPop") && !e.target.closest("#probBtn")) $("probPop").hidden = true; });
function drawStatus() {
  if (!S.ed) return;
  let used = 0, chg = 0; for (let s = 0; s < 999; s++) { if (chAt(s)) used++; if (slotChanged(s)) chg++; }
  const sel = selSlots().length, src = S.ed.source || {};
  const from = { radio: "Read from the radio " + (src.at ? whenText(src.at) : ""), file: "From the file " + (src.name || ""), demo: "The example (not from a radio)", empty: "A new, empty list", last: "Your last edits", copy: "A kept copy" }[src.kind] || "";
  $("edSub").textContent = from;
  $("chStatus").innerHTML = [`<span><b>${used}</b> of 999 slots in use</span>`, chg ? `<span class="chgd"><b>${chg}</b> changed since the read</span>` : "", sel > 1 ? `<span><b>${sel}</b> selected</span>` : "",
    S.base && S.ed.source.cal && S.ed.source.cal !== S.baseCal ? `<span>The connected radio is another one than these channels came from (Write writes them to it)</span>` : ""].filter(Boolean).join("");
}

// ---- VFOs, settings, DTMF ----
const STEP_OPTS = WX.STEPS.map((s, i) => [i, (s / 1000) + " kHz"]);
function vfoSide(side) {
  const el = side ? $("vfoB") : $("vfoA"), raw = S.ed.vfo.subarray(32 * side, 32 * side + 32), v = WX.vfoDecode(raw);
  const was = S.base && S.ed.source.cal === S.baseCal ? WX.vfoDecode(S.base.vfo.subarray(32 * side, 32 * side + 32)) : null;
  const ch = (k, now) => was && v && JSON.stringify(was[k]) !== JSON.stringify(now) ? " chgd" : "";
  (side ? $("vbNote") : $("vaNote")).textContent = v ? "" : "Not set on the radio: type a frequency";
  const sel = (id, opts, val) => `<select id="${id}">${opts.map(([x, l]) => `<option value="${x}"${String(x) === String(val) ? " selected" : ""}>${esc(l)}</option>`).join("")}</select>`;
  const V = v || { freq: 0, offset: 600000, shift: 0, rxTone: 0, txTone: 0, low: true, narrow: false, step: 4, squelch: null };
  el.innerHTML = `<label class="${ch("freq", V.freq)}">Frequency (MHz)<input id="v${side}f" value="${V.freq ? WX.mhzText(V.freq) : ""}" spellcheck="false"></label>
    <label class="${ch("shift", V.shift)}">Duplex${sel("v" + side + "d", [[0, "Simplex"], [1, "+ (up)"], [-1, "- (down)"]], V.shift)}</label>
    <label class="${ch("offset", V.offset)}">Offset (MHz)<input id="v${side}o" value="${WX.mhzText(V.offset)}" spellcheck="false"></label>
    <label class="${ch("step", V.step)}">Step${sel("v" + side + "s", STEP_OPTS, V.step)}</label>
    <label class="${ch("txTone", V.txTone)}">TX tone<input id="v${side}t" list="toneList" value="${WX.toneText(V.txTone)}" spellcheck="false"></label>
    <label class="${ch("rxTone", V.rxTone)}">RX tone<input id="v${side}r" list="toneList" value="${WX.toneText(V.rxTone)}" spellcheck="false"></label>
    <label class="${ch("low", V.low)}">Power${sel("v" + side + "p", [[0, "High"], [1, "Low"]], V.low ? 1 : 0)}</label>
    <label class="${ch("narrow", V.narrow)}">Width${sel("v" + side + "w", [[0, "Wide (25 kHz)"], [1, "Narrow (12.5 kHz)"]], V.narrow ? 1 : 0)}</label>`;
  el.querySelectorAll("input,select").forEach(x => x.addEventListener("change", () => {
    try {
      const n = Object.assign({}, V);
      n.freq = WX.mhzParse($("v" + side + "f").value);
      if (!WX.tunable(n.freq)) throw new Error(WX.mhzText(n.freq) + " MHz: the radio tunes 18-660 and 840-1000 MHz");
      n.shift = +$("v" + side + "d").value; n.step = +$("v" + side + "s").value;
      const ov = ($("v" + side + "o").value || "0").trim().toLowerCase(), om = ov.match(/^([0-9]*\.?[0-9]+)\s*(k|khz|m|mhz)?$/);
      if (!om) throw new Error("Type the offset in MHz: 0.6 or 5 (600k also works)");
      let on = parseFloat(om[1]); if ((om[2] && om[2][0] === "k") || (!om[2] && on >= 100)) on /= 1000;
      n.offset = Math.round(on * 1e6 / 100) * 100;
      n.txTone = WX.toneParse($("v" + side + "t").value); n.rxTone = WX.toneParse($("v" + side + "r").value);
      n.low = $("v" + side + "p").value === "1"; n.narrow = $("v" + side + "w").value === "1";
      if (n.offset > 99.9999e6) throw new Error("The offset is 99.9999 MHz at most");
      change("VFO " + (side ? "B" : "A"), () => S.ed.vfo.set(WX.vfoEncode(n, raw), 32 * side));
    } catch (e) { toast(e.message, "bad"); x.classList.add("bad"); setTimeout(() => x.classList.remove("bad"), 2500); }
  }));
}
function drawVfo() {
  if (!S.ed || S.ed.partial) return;
  vfoSide(0); vfoSide(1);
  const t = WX.dtmfDecode(S.ed.dtmf);
  $("dtmfKv").innerHTML = [["ID code", t.id || "none"], ["Sent with PTT", t.pttId], ["Up code", t.up || "none"], ["Down code", t.down || "none"]].map(([k, v]) => `<b>${esc(k)}</b><span>${esc(v)}</span>`).join("");
}

// ---- kept copies ----
async function drawBackups() {
  let list = []; try { list = await WX.store.list(); } catch (e) {}
  $("bkWhere").textContent = "Kept on " + await WX.store.where();
  $("bkKeep").textContent = WX.store.KEEP;
  const K = { read: ["read", "Read"], before: ["before", "Before a write"], file: ["file", "File"] };
  $("bkList").innerHTML = list.length ? list.map(r => { const k = K[r.kind] || ["file", r.kind]; const rad = r.radio ? (r.radio.model ? r.radio.model.replace(/^5RMINI\s*/, "UV-5R Mini ") : "") + (r.radio.cal ? " \u00b7 radio " + r.radio.cal : "") : "";
    return `<div class="bkrow"><div><b><span class="kind ${k[0]}">${esc(k[1])}</span>${esc(whenText(r.at))}</b><span>${esc((r.kind === "before" ? "Wrote " + (r.label || "") + " \u00b7 the radio had " + plural(r.n || 0, "channel") + " before" : (r.label || "") + (r.n != null ? " \u00b7 " + plural(r.n, "channel") : "")) + (rad ? " \u00b7 " + rad : ""))}</span></div>
      <div class="bkbtns"><button class="btn ghost xs" data-bk="open" data-id="${r.id}" title="Into the table (nothing goes to the radio)">Open</button><button class="btn ghost xs" data-bk="save" data-id="${r.id}" title="As a file">Save</button><button class="btn ghost xs" data-bk="put" data-id="${r.id}" title="Write it to the radio (you see what changes first)">Put back</button><button class="ibtn sm" data-bk="del" data-id="${r.id}" title="Delete this copy">${icon("trash")}</button></div></div>`; }).join("")
    : `<p class="dim small">Nothing yet: each read and each write keeps a copy here.</p>`;
  drawUndo(list);
}
async function drawUndo(list) {
  if (!list) { try { list = await WX.store.list(); } catch (e) { list = []; } }
  const last = list.find(r => r.kind === "before");
  $("bkUndo").disabled = !last || !ready() || S.busy;
  $("undoNote").textContent = last ? "The last write: " + whenText(last.at) + " (" + (last.label || "") + "). Puts back what the radio had before it; you see what changes first." : "Puts back what the radio had before the last write from this tool. Nothing written yet.";
}
$("bkList").onclick = async e => {
  const b = e.target.closest("button[data-bk]"); if (!b) return;
  const r = await WX.store.get(+b.dataset.id); if (!r) return toast("That copy isn't kept any more.", "bad");
  const label = (r.kind === "before" ? "the copy from before the write of " : "the read of ") + whenText(r.at);
  if (b.dataset.bk === "open") confirmDiscard("Opening " + label, () => { loadEditor(E.fromRegions(r.regions, Object.assign({ kind: "copy" }, r.radio || {}, { at: r.at }))); S.ed.xo = r.regions.x ? null : S.ed.xo; S.unsaved = true; drawAll(); showTab("channels"); toast("Opened " + label + ". Nothing went to the radio."); });
  else if (b.dataset.bk === "save") { const f = await WX.store.makeFile(r.regions, { kind: r.kind === "before" ? "before-write" : "read", radio: r.radio, note: r.label }); download("wavex-mini-" + (r.kind === "before" ? "before-write" : "read") + "-" + r.at.slice(0, 16).replace(/[-:]/g, "").replace("T", "-") + ".json", JSON.stringify(f), "application/json"); }
  else if (b.dataset.bk === "put") putBack(r.regions, "Put back " + label, r.radio);
  else if (b.dataset.bk === "del") dialog("Delete this copy?", `<p>${esc(cap(label))} is deleted from this computer. Save it as a file first to keep it.</p>`, [{ label: "Cancel" }, { label: "Delete", cls: "danger", run: () => { WX.store.del(r.id).then(drawBackups); } }]);
};
$("bkUndo").onclick = async () => { const list = await WX.store.list(), last = list.find(r => r.kind === "before"); if (last) putBack(last.regions, "Undo the last write", last.radio, true); };
// a copy back to the radio: into the table (channels, VFOs, settings), then the usual write
async function putBack(regions, title, radio, isUndo) {
  if (!ready()) return toast("Connect the radio first.", "bad");
  const go = async () => {
    if (!S.base || S.baseCal !== S.radio.cal) { if (!await read({ baseOnly: true })) return; }
    const ed = E.fromRegions(S.base, Object.assign({ kind: "copy" }, radio || {}, { cal: S.radio.cal }));
    ed.ch.set(regions.ch); ed.vfo.set(regions.vfo); ed.set.set(regions.set);
    if (regions.x && S.base.x) { ed.x = PL.cloneX(regions.x); ed.xo = null; ed.x.pics = ed.x.pics.map(q => q && !q.data ? undefined : q); }
    loadEditor(ed); S.unsaved = true; showTab("channels");
    write({ title, note: isUndo ? "This page now shows the radio as it was before that write." : radio && radio.cal && radio.cal !== S.radio.cal ? "This copy came from another radio: its channels, VFOs and settings go to this one; this radio keeps its own calibration." : "" });
  };
  confirmDiscard(title, go);
}

// ---- writing ----
async function write(o = {}) {
  if (!S.ed) return toast("Nothing to write: read the radio or open a file first.");
  grid.flush();
  if (S.busy) return;
  if (!ready()) return dialog("Connect the radio first", `<p>Radio on, at its home screen${S.via === "bt" ? ", with Bluetooth on (Phone)" : ", and the cable pushed all the way in"}. Nothing is written before you have seen what changes.</p>`, [{ label: "Not now" }, { label: "Connect", cls: "primary", run: () => { connect("write"); } }]);
  if (!S.ed.partial) checkAll();
  const errs = S.probs.filter(p => p.lvl === "err");
  if (errs.length) return dialog("Fix these first", `<p>These channels can't go to the radio:</p><ul class="plain">${errs.slice(0, 12).map(p => `<li>Channel ${p.slot + 1}: ${esc(p.msg)}</li>`).join("")}</ul>`, [{ label: "Show them", cls: "primary", run: () => { $("fShow").value = "prob"; drawAll(); showTab("channels"); } }]);
  if (!S.base || S.baseCal !== S.radio.cal) {
    log("Reading the radio first, to see what changes.");
    if (!await read({ baseOnly: true })) return;
  }
  const plan = E.diffPlan(S.base, S.ed), xp = PL.diffX(S.base.x, S.ed), n = E.planSize(plan) + PL.sizeX(xp), waits = S.base.x ? 0 : xTouched();
  const call = X.tx.get(xp.from.text, "call"); if (xp.text.includes("call") && call && !X.callOk(call)) return dialog("Fix the call sign first", `<p>"${esc(call)}" isn't a call sign the radio takes: 3 to 10 letters, digits or /, with at least one letter and one digit.</p>`, [{ label: "Show it", cls: "primary", run: () => { S.setTab = "text"; showTab("settings"); } }]);
  const wait = waits ? `<div class="note"><strong>${plural(waits, "change")} can't go to this radio.</strong> Zones, Studio, Pictures and the newer settings need WaveX Mini 1.0 on it. They stay here on the page (File: save them).</div>` : "";
  if (!n) return dialog(o.title || "Nothing to write", wait + `<div class="note ok"><strong>Nothing to write.</strong> The radio already has all ${waits ? "the rest " : ""}of this.</div>`, [{ label: "Close", cls: "primary" }]);
  const words = E.describe(plan, S.base).concat(S.base.x ? PL.describeX(xp, S.base.x) : []);
  const air = airing(xp);
  const warns = S.probs.filter(p => p.lvl === "warn" && plan.ch.has(p.slot));
  const other = S.ed.source && S.ed.source.cal && S.ed.source.cal !== S.radio.cal && S.ed.source.kind !== "copy";
  const secs = Math.round(4 + PL.sizeX(xp) * 0.3 + (xp.boot ? 7 : 0) + xp.pics.reduce((t, q, i) => t + (q ? 16 : 0) + (q !== undefined && S.base.x.pics[i] ? 14 : 0), 0)) * (S.radio.bt ? 5 : 1);
  const body = wait + (o.note ? `<div class="note"><strong>Note.</strong> ${esc(o.note)}</div>` : "") +
    (other ? `<div class="note"><strong>Another radio.</strong> These channels came from another UV-5R Mini (or a file from one). Channels, VFOs and settings go to this radio; its own calibration stays as it is (it is never written).</div>` : "") +
    `<p class="dim small" style="margin-top:0">What the radio has now is kept on this computer first: <b>Kept copies &gt; Undo the last write</b> puts it back. Only what changes is written, then read back and compared.${secs > 20 ? " It takes about " + (secs > 90 ? Math.round(secs / 60) + " minutes" : secs + " seconds") + (S.radio.bt ? " over Bluetooth (the cable is much quicker)" : "") + "." : ""}</p>` +
    `<div class="chgs">${words.map(w => `<div class="chg"><b>${esc(w.title)}</b><ul>${w.lines.map(l => `<li>${esc(l)}</li>`).join("")}</ul></div>`).join("")}</div>` +
    (air.length ? `<div class="note"><strong>These send by themselves.</strong> You turned on: ${esc(air.join("; "))}. Only on the ham bands and with your call sign; keep to the rules where you are.</div>` : "") +
    (xp.gx.some(k => /^th_/.test(k)) && WX.themes.check(WX.themes.of(xp.from.gx)).some(c => !c.ok) ? `<div class="note"><strong>These colours are hard to read.</strong> Studio, Colours: Fix it for me.</div>` : "") +
    (warns.length ? `<div class="note"><strong>${plural(warns.length, "warning")}.</strong><ul class="plain">${warns.slice(0, 6).map(p => `<li>Channel ${p.slot + 1}: ${esc(p.msg)}</li>`).join("")}</ul></div>` : "");
  dialog(o.title || "What changes on the radio", body, [{ label: "Cancel" }, { label: "Write " + (n === 1 ? "this change" : "these " + n + " changes"), cls: "primary", id: "chGo", run: () => { setTimeout(() => runWrite(plan, xp, words, false), 0); } }], { wide: true });
}
function airing(xp) {
  const o = [], g = X.gx, was = S.base.x; if (!was) return o;
  if (xp.gx.includes("tag_on") && g.get(xp.from.gx, "tag_on")) o.push("Send my name after talking");
  if (xp.aprs.includes("every") && X.ap.get(xp.from.aprs, "every")) o.push("APRS beacon while APRS is open");
  if (xp.aprs.includes("ack") && X.ap.get(xp.from.aprs, "ack")) o.push("APRS answers messages");
  const f = X.tx.get(xp.from.text, "flags"), f0 = X.tx.get(was.text, "flags"); if (xp.text.includes("flags") && f & 1 && !(f0 & 1)) o.push("Text receipts");
  return o;
}
async function runWrite(plan, xp, words, force) {
  if (!ready()) return toast("Connect the radio first.", "bad");
  S.busy = true; refresh();
  const J = jobDialog("Writing to the radio", ["Check what the radio has now", "Keep a copy on this computer", "Write what changed", "Read it back and compare"]);
  const STG = n => { for (let i = 0; i < 4; i++) J.set(i, i < n ? "done" : i === n ? "run" : ""); };
  const label = words.map(w => w.title).join(", ");
  try {
    const res = await PL.writeAll(S.link, plan, xp, { expect: S.base, expectX: S.base.x, force, log, stage: STG,
      onBefore: async (before, todo, xnow) => {
        const reg = P.cloneRegions(S.base); for (const [a, b] of before) { const [k, off] = P.where(a); reg[k].set(b, off); }
        if (S.base.x) { reg.x = PL.cloneX(S.base.x); if (xnow) { for (const k of ["gx", "text", "aprs", "zones"]) if (xnow[k]) reg.x[k] = xnow[k]; if (xnow.boot) reg.x.boot = xnow.boot; xnow.pics.forEach((q, i) => { if (q !== undefined) reg.x.pics[i] = q; }); } }
        await WX.store.put({ kind: "before", label, radio: { model: S.radio.model, cal: S.radio.cal, bands: S.radio.bands }, n: countUsed(reg), touched: todo, regions: reg });
      },
      progress: f => { J.bar(f); pill("busy", "Writing " + Math.round(f * 100) + "%"); } });
    // the radio as it is now: the written blocks, and in them what changed on the radio itself
    for (const [a, blk] of res.after) {
      const [k, off] = P.where(a);
      if (k === "ch") for (let i = 0; i < 64; i += 32) { const s = (a + i) / 32; if (!plan.ch.has(s)) S.ed.ch.set(blk.subarray(i, i + 32), s * 32); }
      if (k === "vfo") for (const s of [0, 1]) if (!plan.vfo[s]) S.ed.vfo.set(blk.subarray(32 * s, 32 * s + 32), 32 * s);
      if (k === "set") for (let i = 0; i < 64; i++) if (!plan.set.has(i)) S.ed.set[i] = blk[i];
      S.base[k].set(blk, off);
    }
    if (S.base.x && res.xwrote.length) {
      const b = S.base.x;
      for (const k of ["gx", "text", "aprs"]) if (res[k + "Now"]) { b[k] = res[k + "Now"]; }
      if (xp.zones) b.zones = xp.zones.slice(); if (xp.boot) b.boot = xp.boot;
      xp.pics.forEach((q, i) => { if (q !== undefined) b.pics[i] = q; });
      if (b.gx[108] && S.ed.x.boot && !b.boot) b.boot = S.ed.x.boot;
    }
    if (S.base.x) { S.ed.x = PL.cloneX(S.base.x); S.ed.xo = PL.cloneX(S.base.x); }
    S.hist = []; S.fut = [];
    S.ed.source = Object.assign({}, S.ed.source, { kind: "radio", cal: S.radio.cal, model: S.radio.model, bands: S.radio.bands, at: new Date().toISOString() });
    S.baseAt = Date.now(); S.cache.clear(); S.unsaved = false; autosave();
    for (let i = 0; i < 4; i++) J.set(i, "done");
    closeDialog(true);
    log("Write: " + (res.written.length + res.xwrote.length) + " places" + (res.verified ? ", all read back the same" : ", " + res.bad.length + " read back different"));
    if (res.verified) dialog("Written and checked", `<div class="note ok"><strong>Done.</strong> Written to the radio and read back the same.</div><div class="chgs">${words.map(w => `<div class="chg"><b>${esc(w.title)}</b><ul>${w.lines.map(l => `<li>${esc(l)}</li>`).join("")}</ul></div>`).join("")}</div><p class="dim small">The radio uses it now. Kept copies &gt; Undo the last write puts back what it had.</p>`, [{ label: "Close", cls: "primary" }], { wide: true });
    else dialog("Written, but not all the same", `<div class="note bad"><strong>${plural(res.bad.length, "block")} read back different.</strong> Read the radio to see what it has, and write again. Kept copies &gt; Undo the last write can put back what it had.</div>`, [{ label: "Close", cls: "primary" }]);
  } catch (e) {
    closeDialog(true);
    log("Write stopped: " + e.message);
    if (e.conflicts) {
      const what = e.conflicts.map(c => c.unit === "x" ? c.what : c.unit === "ch" ? "channel " + (c.n + 1) : c.unit === "vfo" ? "VFO " + (c.n ? "B" : "A") : (Object.values(WX.SET).find(d => d.at === c.n) || { label: "a setting" }).label);
      dialog("The radio changed since you read it", `<p>Something on the radio changed ${esc(what.slice(0, 8).join(", "))}${what.length > 8 ? " and more" : ""} since the read, and you changed ${what.length === 1 ? "it" : "them"} here too. Nothing was written.</p><p class="dim small">Write yours anyway (yours replace the radio's), or cancel and Read again (that replaces what is here: save a file first if you want it).</p>`,
        [{ label: "Cancel" }, { label: "Write mine anyway", cls: "primary", run: () => { setTimeout(() => runWrite(plan, xp, words, true), 0); } }]);
    } else if (e.written) {
      dialog("The write stopped part-way", `<div class="note bad"><strong>${esc(cap(e.message))}</strong></div><p>The radio confirmed ${e.written.length} of ${e.todo.length} parts before it stopped (the one it was sent next may have gone in too). Connect again and Read to see what the radio has. <b>Kept copies &gt; Undo the last write</b> can put back what it had: that copy was kept before anything was written.</p>`, [{ label: "Close", cls: "primary" }]);
    } else dialog("Nothing was written", `<p>${esc(cap(e.message))}</p>`, [{ label: "Close", cls: "primary" }]);
  } finally { S.busy = false; refresh(); drawAll(); drawBackups(); }
}

// ---- files ----
function saveCodeplug() {
  if (!S.ed) return toast("Nothing to save yet.");
  grid.flush();
  WX.store.makeFile(Object.assign(copyRegions(S.ed), { partial: S.ed.partial }), { kind: "codeplug", radio: S.ed.source && S.ed.source.cal ? { model: S.ed.source.model || "", cal: S.ed.source.cal, bands: S.ed.source.bands || [] } : null })
    .then(f => { download("wavex-mini-" + stamp() + ".json", JSON.stringify(f), "application/json"); S.unsaved = false; toast("Saved the file.", "ok"); refresh(); });
}
function exportCsv() {
  if (!S.ed || S.ed.partial) return toast("No channels to export yet.");
  grid.flush();
  const list = []; for (let s = 0; s < 999; s++) { const ch = chAt(s); if (ch) list.push({ slot: s, ch }); }
  download("wavex-mini-channels-" + stamp() + ".csv", WX.csv.writeChirp(list), "text/csv");
  toast("Exported " + plural(list.length, "channel") + " as a CHIRP CSV.");
}
let fileMode = "open";
function pickFile(mode) { fileMode = mode; const f = $("fileIn"); f.value = ""; f.accept = mode === "import" ? ".csv,.txt,text/csv,text/plain" : ".json,.csv,.txt,application/json,text/csv,text/plain"; f.click(); }
$("fileIn").onchange = async () => {
  const file = $("fileIn").files[0]; if (!file) return;
  const text = await file.text();
  if (/\.(csv|txt)$/i.test(file.name) || fileMode === "import") return importCsv(text, file.name);
  let obj; try { obj = JSON.parse(text); } catch (e) { return dialog("Can't open that file", "<p>It isn't a file from this page or an installer backup (not JSON), and not a CSV file.</p>", [{ label: "Close", cls: "primary" }]); }
  if (obj && obj.format === "wavex-mini-look") return WX.studio.openLook(obj, file.name);
  let o; try { o = await WX.store.openFile(obj); } catch (e) { return dialog("Can't open that file", `<p>${esc(e.message)}</p>`, [{ label: "Close", cls: "primary" }]); }
  confirmDiscard("Opening " + file.name, () => {
    const regions = o.regions;
    if (!regions.cal.some(v => v !== 0xFF) && S.base) regions.cal = S.base.cal.slice();
    loadEditor(E.fromRegions(regions, Object.assign({ kind: "file", name: file.name }, o.radio || {})));
    if (o.regions.x) S.ed.xo = null; if (o.partial) { S.ed.partial = true; S.ed.xo = PL.newX(); }
    S.unsaved = false; drawAll(); showTab(o.partial ? "studio" : "channels");
    toast("Opened " + file.name + (o.partial ? "" : ": " + plural(countUsed(regions), "channel")) + ". Nothing went to the radio.");
  });
};
function importCsv(text, name) {
  let r; try { r = WX.csv.readChirp(text); } catch (e) { return dialog("Can't import that file", `<p>${esc(e.message)}</p>`, [{ label: "Close", cls: "primary" }]); }
  if (!r.items.length) return dialog("Nothing to import", `<p>No channels could be read from ${esc(name)}.</p>${r.skipped.length ? `<ul class="plain">${r.skipped.slice(0, 8).map(s => `<li>Line ${s.line}: ${esc(s.why)}</li>`).join("")}</ul>` : ""}`, [{ label: "Close", cls: "primary" }]);
  const hasLoc = r.items.every(it => it.loc != null), cut = r.items.filter(it => it.cut).length;
  const opt = (v, t, d, on) => `<label class="opt"><input type="radio" name="impWhere" value="${v}"${on ? " checked" : ""}><div><b>${t}</b><span>${d}</span></div></label>`;
  dialog("Import " + name, `<p><b>${plural(r.items.length, "channel")}</b> read${r.skipped.length ? ", " + plural(r.skipped.length, "line") + " skipped" : ""}${cut ? "; " + plural(cut, "name") + " cut to 12 characters" : ""}.</p>` +
    (r.skipped.length ? `<details class="sk"><summary>Skipped lines</summary><ul>${r.skipped.slice(0, 40).map(s => `<li>Line ${s.line}: ${esc(s.why)}</li>`).join("")}</ul></details>` : "") +
    `<div class="opts">${opt("after", "After the last channel", "In the free slots after the channels already here.", !hasLoc || !!(S.ed && !S.ed.partial))}${hasLoc ? opt("loc", "At their own numbers", "Each at its Location number from the file, replacing what's there.", !S.ed || S.ed.partial) : ""}${opt("replace", "Replace all the channels", "The table's channels go; these come in from channel 1. VFOs and settings stay.", false)}</div>`,
    [{ label: "Cancel" }, { label: "Import", cls: "primary", id: "impGo", run: () => {
      const how = (document.querySelector('input[name="impWhere"]:checked') || {}).value || "after";
      if (!S.ed || S.ed.partial) { loadEditor(E.emptyEditor({ kind: "file", name })); }
      try {
        change("import " + name, () => {
          if (how === "replace") { E.clearSlots(S.ed, [...Array(999).keys()]); r.items.forEach((it, i) => { if (i < 999) E.setCh(S.ed, i, it.ch); }); }
          else if (how === "loc") r.items.forEach(it => E.setCh(S.ed, it.loc, it.ch));
          else { let at = 0; for (let s = 998; s >= 0; s--) if (E.filled(S.ed, s)) { at = s + 1; break; } r.items.forEach(it => { const f = E.firstFree(S.ed, at); if (f < 0) throw new Error("Not enough free slots: " + (999 - E.usedSlots(S.ed).length) + " left."); E.setCh(S.ed, f, it.ch); at = f + 1; }); }
        });
      } catch (e) { toast(e.message, "bad"); return; }
      showTab("channels"); toast("Imported " + plural(r.items.length, "channel") + ".", "ok", { label: "Undo", run: undo });
    } }], { wide: true });
}
// a ready list into the free slots (a channel that is there already is used); zone: a zone of them too
function addPack(p, zone) {
  let at = 0, first = -1, added = 0; const slots = [], have = new Map();
  for (let s = 0; s < 999; s++) { const c = E.getCh(S.ed, s); if (c) { at = s + 1; const k = c.rx + "/" + c.tx + "/" + c.txTone + "/" + c.rxTone; if (!have.has(k)) have.set(k, s); } }
  for (const c of p.list()) {
    let f = have.get(c.rx + "/" + c.tx + "/" + c.txTone + "/" + c.rxTone);
    if (f == null) { f = E.firstFree(S.ed, at); if (f < 0) throw new Error("Not enough free slots."); E.setCh(S.ed, f, c); at = f + 1; added++; }
    if (first < 0) first = f; slots.push(f);
  }
  if (zone) {
    const Z = WX.zones, t = Z.parse(S.ed.x.zones); if (t.state === "foreign") { t.state = "table"; t.zones = []; }
    const old = t.zones.find(z => z.name === p.zone); if (old) slots.forEach(s => Z.put(old, s, true)); else t.zones.push(Z.make(p.zone, slots));
    S.ed.x.zones = Z.build(t);
  }
  return { first, added };
}
function presetsDialog() {
  if (!S.ed || S.ed.partial) { loadEditor(E.emptyEditor({ kind: "empty" })); S.unsaved = true; }
  dialog("Add ready channels", `<div class="packs">${WX.presets.PACKS.map(p => `<label class="opt"><input type="checkbox" data-pack="${p.id}"><div><b>${esc(p.title)}</b><span>${esc(p.lead)}</span></div></label>`).join("")}</div><label class="opt"><input type="checkbox" id="pkZone" checked><div><b>Make a zone of each</b><span>A zone is a group of channels: on the radio UP and DOWN stay in it.</span></div></label><p class="dim small">They go in the free slots after the last channel; ones you already have are used, not added twice. Nothing goes to the radio until you Write.</p>`,
    [{ label: "Cancel" }, { label: "Add", cls: "primary", id: "pkGo", run: () => {
      const picked = [...document.querySelectorAll("input[data-pack]:checked")].map(x => WX.presets.PACKS.find(p => p.id === x.dataset.pack));
      if (!picked.length) { toast("Tick a list first."); return false; }
      const zone = $("pkZone").checked; let first = -1, added = 0;
      try { change("add " + picked.map(p => p.id).join(", "), () => { for (const p of picked) { const r = addPack(p, zone); added += r.added; if (first < 0) first = r.first; } }); }
      catch (e) { toast(e.message, "bad"); return; }
      if (S.tab !== "zones") { showTab("channels"); if (first >= 0) jumpTo(first); }
      toast((added ? "Added " + plural(added, "channel") : "You already had them") + (zone ? ", with " + (picked.length === 1 ? "a zone" : plural(picked.length, "zone")) : "") + ".", "ok", { label: "Undo", run: undo });
    } }], { wide: true });
}
function startDemo(quiet) {
  confirmDiscard("The example", () => {
    const ed = E.emptyEditor({ kind: "demo" }), Z = WX.zones; WX.presets.demo().forEach((c, i) => E.setCh(ed, i, c));
    ed.x.zones = Z.build({ sets: false, zones: [Z.make("HAM", [0, 1, 2, 3, 7]), Z.make("GMRS", [4, 5]), Z.make("WEATHER", [6])] });
    X.tx.set(ed.x.text, "call", "N0CALL"); X.gx.set(ed.x.gx, "tag_name", "ALEX"); X.gxSeal(ed.x.gx); ed.xo = PL.cloneX(ed.x); ed.xo.zones = PL.newX().zones;
    loadEditor(ed); if (quiet !== "stay") showTab("channels"); toast("The example: made up, not from a radio. Look around; read your radio to see its own.");
  });
}
function startEmpty() { confirmDiscard("A new, empty list", () => { loadEditor(E.emptyEditor({ kind: "empty" })); showTab("channels"); }); }

// ---- tabs, menus, keys ----
function showTab(name) {
  if (S.tab === "channels" && name !== "channels") grid.flush();
  S.tab = name;
  document.querySelectorAll("#nav button").forEach(b => { if (b.dataset.tab === name) b.setAttribute("aria-current", "page"); else b.removeAttribute("aria-current"); });
  document.querySelectorAll("main .tab").forEach(t => t.classList.toggle("on", t.id === "tab-" + name));
  if (name === "channels") grid.refresh();
  if (name === "backups") drawBackups();
  redraw();
}
$("nav").onclick = e => { const b = e.target.closest("button[data-tab]"); if (b) showTab(b.dataset.tab); };
function chView(v) { document.querySelectorAll("[data-cv]").forEach(b => b.classList.toggle("on", b.dataset.cv === v)); $("cvCh").hidden = v !== "ch"; $("cvVfo").hidden = v !== "vfo"; if (v === "ch") grid.refresh(); }
document.querySelectorAll("[data-cv]").forEach(b => { b.onclick = () => chView(b.dataset.cv); });
function guide() { showTab("guide"); }
function act(a) {
  closeMenus();
  ({ open: () => pickFile("open"), save: saveCodeplug, import: () => pickFile("import"), export: exportCsv, demo: startDemo, new: startEmpty, presets: presetsDialog,
    "sort-rx": () => sortBy("rx"), "sort-name": () => sortBy("name"), close: closeGaps, guide, last: openLast, connect: () => connect(), read: () => read(), write: () => write(), undo: () => undo(), "tab-studio": () => showTab("studio"), "tab-backups": () => showTab("backups") }[a] || (() => {}))();
}
document.addEventListener("click", e => { const b = e.target.closest("[data-act]"); if (b && !b.disabled) act(b.dataset.act); });
function closeMenus() { for (const [b, m] of [["fileBtn", "fileMenu"], ["sortBtn", "sortMenu"]]) { $(m).hidden = true; $(b).setAttribute("aria-expanded", "false"); } }
for (const [b, m] of [["fileBtn", "fileMenu"], ["sortBtn", "sortMenu"]]) $(b).onclick = e => { e.stopPropagation(); const open = $(m).hidden; closeMenus(); $(m).hidden = !open; $(b).setAttribute("aria-expanded", String(open)); };
document.addEventListener("mousedown", e => { if (!e.target.closest(".menuwrap")) closeMenus(); });
document.addEventListener("keydown", e => {
  const ctrl = e.ctrlKey || e.metaKey, k = e.key.toLowerCase();
  if (!$("modal").hidden) return;
  const typing = /^(INPUT|SELECT|TEXTAREA)$/.test(document.activeElement && document.activeElement.tagName) && !document.activeElement.classList.contains("ged");
  if (ctrl && k === "s") { e.preventDefault(); saveCodeplug(); }
  else if (ctrl && k === "o") { e.preventDefault(); pickFile("open"); }
  else if (ctrl && k === "f" && S.ed) { e.preventDefault(); showTab("channels"); $("q").focus(); $("q").select(); }
  else if (ctrl && k === "z" && !typing && S.ed) { e.preventDefault(); undo(); }
  else if (ctrl && (k === "y" || (k === "z" && e.shiftKey)) && !typing && S.ed) { e.preventDefault(); redo(); }
  else if (k === "escape") closeMenus();
});
window.addEventListener("beforeunload", e => { if (S.busy || (S.ed && S.unsaved)) { e.preventDefault(); e.returnValue = ""; } });

// ---- drawing everything ----
function drawAll() {
  const has = !!S.ed && !S.ed.partial;
  $("chEmpty").hidden = has; $("chWork").hidden = !has;
  if (!has) {
    const l = lastEdits();
    $("eLast").hidden = !l || !!S.ed;
    if (l) $("eLast").innerHTML = `Your last edits (${esc(whenText(l.at))}) are kept in this browser: <button class="linkbtn" data-act="last">open them</button>`;
  }
  if (has) { checkAll(); grid.refresh(); drawStatus(); } else { S.probs = []; S.probBySlot = new Map(); }
  drawVfo(); refresh(); if (S.tab !== "radio" && S.tab !== "live") redraw();
}

// ---- wiring ----
$("bConnect").onclick = () => connect(); $("eConnect").onclick = () => ready() ? read() : connect(true);
$("bRead").onclick = () => read(); $("bWrite").onclick = () => write();
$("gUndo").onclick = undo; $("gRedo").onclick = redo;
$("cAdd").onclick = addChannel; $("cIns").onclick = insertSlot; $("cDup").onclick = dupRows; $("cDel").onclick = e => delRows(e.shiftKey);
$("cUp").onclick = () => moveRows(-1); $("cDown").onclick = () => moveRows(1); $("cFill").onclick = fillDown;
$("q").oninput = () => grid.refresh(); $("fShow").onchange = () => grid.refresh();
$("logClear").onclick = () => { $("log").textContent = ""; };
$("logSave").onclick = () => download("wavex-mini-link-log-" + stamp() + ".txt", $("log").textContent, "text/plain");
$("toneList").innerHTML = WX.TONE_LIST.map(t => `<option value="${t}">`).join("");
WX.ui = { startDemo, S, $, icon, plural, whenText, cap, log, download, stamp, ready, hasX, verText, changes, xTouched, editX, change, chAt, countUsed, chView, jobDialog, pill, refresh, confirmDiscard, presetsDialog, addPack, copyRegions, checkAll, lastEdits, loadEditor, bands, toast, dialog, closeDialog, connect, disconnect, read, write, runWrite, showTab, act, grid, undo, redo, applyCell, putBack, importCsv, drawAll };
try { if (localStorage.getItem("wavex-mini-cps-via") === "bt" && WX.links.bt.supported()) S.via = "bt"; } catch (e) { /* off */ }
log("WaveX Mini CPS " + (WX.TOOL_VERSION || "") + ". Cable: " + (WX.links.cable.supported() ? "yes" : "this browser can't") + ", Bluetooth: " + (WX.links.bt.supported() ? "yes" : "this browser can't") + ".");
WX.start = b64 => { drawAll(); drawBackups(); showTab("radio"); return WX.emu.boot(b64).then(() => { redraw(); }, e => { log("The radio's screen didn't start: " + e.message); }); };
})(window.WX);
