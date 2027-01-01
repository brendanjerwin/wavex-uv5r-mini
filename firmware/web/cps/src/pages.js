// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// pages: Your radio, Zones, Settings, Live screen. Each draws itself from what is being edited (app.js S) and changes it
// through editX / change, so Undo, the change list and the write work the same everywhere.
(function (WX) {
"use strict";
const U = WX.ui, S = U.S, $ = U.$, esc = WX.esc, X = WX.ext, Z = WX.zones, PL = WX.plan, E = WX.edit, icon = U.icon;
const X0 = PL.newX(), xv = () => S.ed ? S.ed.x : X0;
const AIR = `<span class="air" title="Transmits without you pressing anything, when it is on">${`<svg class="ic sm"><use href="#i-air"/></svg>`}sends by itself</span>`;
const oldNote = () => U.ready() && !U.hasX() ? `<div class="note"><strong>This radio doesn't have this yet.</strong> It needs WaveX Mini 1.0. You can try everything here; it goes to a radio that has it.</div>` : "";
WX.html = { AIR, oldNote };

// ==== Your radio ====
let firstTime = true;
S.pages.radio = function () {
  const on = U.ready(), r = S.radio, ed = S.ed, has = ed && !ed.partial, st = S.status, g = xv().gx;
  const via = `<div class="seg" role="group" aria-label="Connect by">${[["cable", "plug", "Cable"], ["bt", "bt", "Bluetooth"]].map(([k, i, t]) => `<button data-via="${k}" class="${S.via === k ? "on" : ""}"${S.busy ? " disabled" : ""}>${icon(i)}${t}</button>`).join("")}</div>`;
  const step = (n, a, b) => `<li><i>${n}</i><span><b>${a}</b>${b}</span></li>`;
  const bt = S.via === "bt";
  const left = on ? `
      <div class="herohead"><h1>Your UV-5R Mini</h1><span class="pill on" id="heroPill"><i></i><span>Connected</span></span></div>
      <p class="lead">${esc(U.verText())}${r.bt ? " over Bluetooth" : " on the cable"}.${S.baseAt ? " Read " + esc(U.whenText(new Date(S.baseAt).toISOString()).toLowerCase()) + "." : ""}</p>
      ${st ? `<div class="stats">
        <div class="stat"><div class="bat"><i style="width:${st.batt == null ? 0 : st.batt}%" class="${st.batt != null && st.batt <= 15 ? "low" : ""}"></i></div><b>${st.batt == null ? "?" : st.batt + " %"}</b><small>battery${st.volts ? ", " + st.volts.toFixed(2) + " V" : ""}</small></div>
        <div class="stat"><b>${st.left == null ? "&ndash;" : st.left >= 60 ? Math.floor(st.left / 60) + " h " + st.left % 60 + " min" : st.left + " min"}</b><small>${st.left == null ? "time left: not known yet" : "time left"}</small></div>
        <div class="stat"><b>${st.mem ? "OK" : "Fault"}</b><small>memory chip</small></div></div>` : `<div class="note"><strong>Channels, VFOs and the basic settings work with this radio.</strong> Zones, Studio, Pictures and the newer settings need WaveX Mini 1.0: put it on with the WaveX installer.</div>`}
      <div class="btns"><button class="btn primary" data-act="read">${icon("save")}Read the radio</button><button class="btn ghost" data-act="write"${has || ed ? "" : " disabled"}>${icon("up2")}Write to radio</button><button class="btn ghost" data-act="connect">Disconnect</button></div>` : `
      <div class="herohead"><h1>${has ? "Ready when your radio is" : "Everything on your radio, in one place"}</h1></div>
      <p class="lead">Channels, zones, settings, the look of the screen and pictures for your UV-5R Mini with WaveX. No internet, nothing to install.</p>
      <ol class="hsteps">${step(1, "Turn the radio on", "Leave it on its home screen.")}${bt ? step(2, "Turn Bluetooth on at the radio", "Open Phone on it. The first time: Pair a phone, and type the six digits it shows.") : step(2, "Plug in the programming cable", "Push the plug all the way in. Close CHIRP and other pages that use it.")}${step(3, "Press Connect", bt ? "Pick the radio in the list. Reading takes a few minutes over Bluetooth." : "Pick the cable: often \"USB Serial\" or \"CH340\". It reads the radio by itself.")}</ol>
      <div class="btns big">${via}<button class="btn primary big" id="heroConnect"${S.busy ? " disabled" : ""}>${icon(bt ? "bt" : "plug")}Connect</button></div>
      <p class="dim small">No radio here? <button class="linkbtn" id="heroDemo">Try the example</button> or <button class="linkbtn" data-act="open">open a file</button>.${firstTime && U.lastEdits() && !ed ? ` Or <button class="linkbtn" data-act="last">go on with your last edits</button>.` : ""}</p>`;
  const tile = (tab, c, i, big, t, sub) => `<button class="tile" data-go="${tab}" style="--c:${c}"><i>${icon(i)}</i><b>${esc(big)}</b><span>${esc(t)}</span><small>${esc(sub)}</small></button>`;
  const t = Z.parse(xv().zones), p = xv().pics.filter(Boolean).length, call = X.tx.get(xv().text, "call");
  $("pgRadio").innerHTML = `
    ${seen("wavex-mini-cps-note") ? "" : `<div class="note once"><span><strong>Good to know.</strong> Studio, Zones, Pictures and the newer settings need <b>WaveX Mini 1.0</b> on the radio. With an older one, channels and the basic settings still work here.</span><button class="btn ghost sm" id="onceOk">Got it</button></div>`}
    <section class="hero card"><div class="heroL">${left}</div><div class="heroR"><div id="heroRadio"></div><p class="dim small">The real WaveX screen. Press its keys.</p></div></section>
    <div class="tiles">
      ${tile("channels", "#30d158", "list", has ? U.countUsed(ed) : "Channels", has ? "Channels" : "up to 999", has ? "of 999" : "as easy as a spreadsheet")}
      ${tile("zones", "#5e5ce6", "pin", t.zones.length || "Zones", t.zones.length ? (t.zones.length === 1 ? "Zone" : "Zones") : "up to 24", t.zones.length ? t.zones.map(z => z.name).slice(0, 3).join(", ") : "groups of channels")}
      ${tile("settings", "#8e8e98", "gear", call || "Settings", call ? "Settings" : "all of them", call ? "keys, Text, APRS and more" : "keys, Text, APRS and more")}
      ${tile("studio", "#ff375f", "brush", WX.themes.nameOf(g), "Studio: the look", ["home as built", "tall digits", "big channel name", "minimal home"][X.gx.get(g, "home_style")])}
      ${tile("pictures", "#bf5af2", "image", p || "Pictures", p ? "of 4 pictures" : "4 places", "to send with SSTV")}
    </div>
    <div class="rgrid g3">
      <div class="card"><h2>Files</h2><p class="dim">Keep everything in one file, or bring channels in from CHIRP or a repeater list.</p><div class="btns end"><button class="btn ghost sm" data-act="save"${ed ? "" : " disabled"}>Save a file</button><button class="btn ghost sm" data-act="open">Open a file</button><button class="btn ghost sm" data-act="import">Import CSV</button><button class="btn ghost sm" data-act="export"${has ? "" : " disabled"}>Export CSV</button></div></div>
      <div class="card"><h2>Kept copies</h2><p class="dim">Each read, and what the radio had before each write, stays in this browser. One press undoes the last write.</p><div class="btns end"><button class="btn ghost sm" data-act="tab-backups">See the copies</button></div></div>
      <div class="card"><h2>${on ? "About this radio" : "First time?"}</h2>${on ? `<div class="kv">${[["Radio", r.model], ["Linked by", r.chip + (r.ids ? " (" + r.ids + ")" : "")], r.bands.length && ["Factory range", r.bands.map(b => b[0] + "-" + b[1]).join(", ") + " MHz"], st && ["RF chip", st.chip], ["Its ID", r.cal + " (from its calibration)"]].filter(Boolean).map(([k, v]) => `<b>${esc(k)}</b><span>${esc(v)}</span>`).join("")}</div>` : `<p class="dim">The quick guide shows the steps and what to do when the radio doesn't answer.</p><div class="btns end"><button class="btn ghost sm" data-act="guide">Quick guide</button></div>`}</div>
    </div>`;
  if ($("onceOk")) $("onceOk").onclick = () => { try { localStorage.setItem("wavex-mini-cps-note", "1"); } catch (e) { /* off */ } noted = true; S.pages.radio(); };
  WX.studio.show(); WX.emu.mount($("heroRadio"));
  const c = $("heroConnect"); if (c) c.onclick = () => U.connect(true);
  const d = $("heroDemo"); if (d) d.onclick = () => { U.act("demo"); };
  $("pgRadio").querySelectorAll("[data-via]").forEach(b => { b.onclick = () => { S.via = b.dataset.via; try { localStorage.setItem("wavex-mini-cps-via", S.via); } catch (e) { /* off */ } S.pages.radio(); }; });
  $("pgRadio").querySelectorAll("[data-go]").forEach(b => { b.onclick = () => U.showTab(b.dataset.go); });
};
let noted = false;
const seen = k => { try { return noted || localStorage.getItem(k) === "1"; } catch (e) { return noted; } };

// ==== Zones ====
const zs = { z: 0, q: "", only: "all", sel: new Set(), last: -1, drag: null };
const table = () => Z.parse(xv().zones);
function editZ(label, f) { U.editX(label, x => { const t = Z.parse(x.zones); if (t.state === "foreign") t.state = "table"; f(t); x.zones = Z.build(t); }); }
const chName = (s, ch) => ch.name || WX.mhzText(ch.rx);
function zoneProblems(t) {
  const out = [], seenN = new Map();
  t.zones.forEach((z, i) => {
    const m = Z.members(z), empty = m.filter(s => !U.chAt(s));
    if (!m.length) out.push([i, "\"" + z.name + "\" has no channels: the radio can't open it."]);
    else if (empty.length === m.length) out.push([i, "\"" + z.name + "\" points only at empty channels."]);
    else if (empty.length) out.push([i, "\"" + z.name + "\" points at " + U.plural(empty.length, "empty channel") + " (" + empty.slice(0, 5).map(s => s + 1).join(", ") + "): the radio skips " + (empty.length === 1 ? "it" : "them") + ".", empty]);
    const k = z.name.toLowerCase(); if (seenN.has(k)) out.push([i, "Two zones are called \"" + z.name + "\"."]); seenN.set(k, i);
    const none = m.filter(s => { const c = U.chAt(s); return c && !((z.skip[s >> 3] >> (s & 7)) & 1) && (t.sets || c.scan); }).length;
    if (m.length > empty.length && !none) out.push([i, "Nothing in \"" + z.name + "\" is in its scan."]);
  });
  return out;
}
S.pages.zones = function () {
  const host = $("pgZones"), has = S.ed && !S.ed.partial;
  if (!has) {
    host.innerHTML = `<div class="phead"><h1>Zones</h1><p class="dim">Groups of channels: home, trips, weather. On the radio UP and DOWN stay inside the zone you pick.</p></div>
      <div class="ecard mid"><i class="bigi" style="--c:#5e5ce6">${icon("pin")}</i><h2>Zones are made of your channels</h2><p class="dim">Read the radio first, or try it with the example.</p><div class="btns center"><button class="btn primary" id="zConn">${U.ready() ? "Read the radio" : "Connect and read"}</button><button class="btn ghost" id="zDemo">Try the example</button></div></div>`;
    $("zConn").onclick = () => U.ready() ? U.read() : U.connect(true); $("zDemo").onclick = () => { U.startDemo("stay"); };
    return;
  }
  const t = table(); if (zs.z >= t.zones.length) zs.z = Math.max(0, t.zones.length - 1);
  const z = t.zones[zs.z], probs = zoneProblems(t), foreign = t.state === "foreign";
  const mem = z ? Z.members(z) : [];
  host.innerHTML = `<div class="phead row"><div><h1>Zones</h1><p class="dim">Groups of channels. On the radio UP and DOWN stay inside the zone you pick (hold V/M, or the Zones app). A channel can be in several.</p></div><div class="spacer"></div><button class="btn ghost" id="zReady">${icon("star")}Ready zones</button><button class="btn primary" id="zNew">${icon("plus")}New zone</button></div>
    ${oldNote()}${foreign ? `<div class="note"><strong>Another firmware's data is where the zones go.</strong> The radio shows no zones. Making one here replaces that data when you write.</div>` : ""}
    <div class="zgrid">
      <div class="card zl"><h2>Zones <span class="cnt">${t.zones.length} of 24</span></h2><div class="zlist2" id="zList" role="listbox" aria-label="Zones">${t.zones.map((q, i) => `<div class="zi${i === zs.z ? " on" : ""}" draggable="true" data-z="${i}" role="option" tabindex="0" aria-selected="${i === zs.z}"><svg class="ic sm grip"><use href="#i-grip"/></svg><b>${esc(q.name)}</b>${probs.some(p => p[0] === i) ? `<u title="Look at the checks below"></u>` : ""}<em>${Z.count(q.bits)}</em></div>`).join("") || `<p class="dim small">None yet. <b>Ready zones</b> makes GMRS, weather and calling zones in one press; <b>New zone</b> starts an empty one.</p>`}</div>
        ${t.zones.length > 1 ? `<p class="dim small">Drag to change the order.</p>` : ""}</div>
      <div class="card zm">${z ? `<div class="cardhead"><input id="zName" class="zname" maxlength="12" value="${esc(z.name)}" aria-label="The zone's name" spellcheck="false"><button class="tbtn" id="zDup" title="Duplicate this zone">${icon("copy")}<span>Duplicate</span></button><button class="tbtn danger2" id="zDel" title="Delete this zone (its channels stay)">${icon("trash")}<span>Delete</span></button></div>
        <div class="droplist" id="zMem" data-drop="in">${mem.map(s => { const c = U.chAt(s), skip = z.skip[s >> 3] >> (s & 7) & 1; return `<div class="cr" draggable="true" data-s="${s}"><span class="n">${s + 1}</span><b>${c ? esc(chName(s, c)) : "<i>empty channel</i>"}</b><span class="f">${c ? WX.mhzText(c.rx) : ""}</span>${t.sets ? `<label class="sc" title="In this zone's scan"><input type="checkbox" data-scan="${s}"${skip ? "" : " checked"}>scan</label>` : c ? `<span class="sc dim" title="The channel's own Scan mark (Channels)">${c.scan ? "scan" : ""}</span>` : ""}<button class="ibtn sm" data-out="${s}" title="Take it out of the zone">${icon("x")}</button></div>`; }).join("") || `<div class="dropempty">${icon("plus")}<b>Drag channels here</b><span>or tick them on the right</span></div>`}</div>
        <p class="dim small">${U.plural(mem.length, "channel")}. The radio goes through them in channel order: move a channel in Channels to change its place.</p>` : `<div class="dropempty tall">${icon("pin")}<b>No zone picked</b><span>Make one, or use Ready zones.</span></div>`}</div>
      <div class="card za"><h2>All channels</h2><div class="row"><label class="search"><svg class="ic"><use href="#i-search"/></svg><input id="zq" type="search" placeholder="Find" value="${esc(zs.q)}" aria-label="Find a channel" spellcheck="false"></label><select class="tsel" id="zOnly" aria-label="Show"><option value="all">All</option><option value="out">In no zone</option></select></div><div class="droplist" id="zAll" data-drop="out"></div>
        <p class="dim small">Tick to put a channel in the zone. Shift+click ticks a run.</p></div>
    </div>
    <div class="card checks"><h2>Checks</h2>${probs.length ? `<ul class="cklist">${probs.slice(0, 12).map((p, k) => `<li class="w"><span>${esc(p[1])}</span>${p[2] ? `<button class="tbtn" data-fix="${k}">Take them out</button>` : ""}</li>`).join("")}</ul>` : `<ul class="cklist"><li class="g"><span>${t.zones.length ? "All good: every zone has channels and a name of its own." : "Nothing to check yet."}</span></li></ul>`}</div>`;
  $("zOnly").value = zs.only;
  const all = () => {
    const q = zs.q.toLowerCase(), inAny = new Uint8Array(128); t.zones.forEach(o => o.bits.forEach((v, k) => { inAny[k] |= v; }));
    const rows = []; for (let s = 0; s < 999; s++) { const c = U.chAt(s); if (!c) continue; if (zs.only === "out" && inAny[s >> 3] >> (s & 7) & 1) continue; if (q && !(s + 1 + " " + c.name + " " + WX.mhzText(c.rx)).toLowerCase().includes(q)) continue; rows.push(s); }
    zs.rows = rows;
    $("zAll").innerHTML = rows.map(s => { const c = U.chAt(s), h = WX.txHint(c); return `<label class="cr${z && Z.has(z, s) ? " in" : ""}" draggable="true" data-s="${s}"><input type="checkbox" data-in="${s}"${z && Z.has(z, s) ? " checked" : ""}${z ? "" : " disabled"}><span class="n">${s + 1}</span><b>${esc(chName(s, c))}</b><span class="f">${WX.mhzText(c.rx)}</span><span class="txb ${h.k}" title="${esc(h.tip)}">${esc(h.k === "warn" ? "RX" : h.t)}</span></label>`; }).join("") || `<p class="dim small pad">No channel matches.</p>`;
  };
  all();
  $("zq").oninput = e => { zs.q = e.target.value; all(); }; $("zOnly").onchange = e => { zs.only = e.target.value; all(); };
  $("zNew").onclick = () => { if (t.zones.length >= 24) return U.toast("24 zones is all the radio has room for.", "bad"); let n = 1; while (t.zones.some(q => q.name === "ZONE " + n)) n++; zs.z = t.zones.length; editZ("a new zone", q => q.zones.push(Z.make("ZONE " + n))); const i = $("zName"); i.focus(); i.select(); };
  $("zReady").onclick = () => U.presetsDialog();
  $("zList").onclick = e => { const i = e.target.closest("[data-z]"); if (i) { zs.z = +i.dataset.z; S.pages.zones(); } };
  $("zList").onkeydown = e => { const i = e.target.closest("[data-z]"); if (!i) return; const d = { ArrowUp: -1, ArrowDown: 1 }[e.key]; if (e.key === "Enter" || e.key === " ") { e.preventDefault(); zs.z = +i.dataset.z; S.pages.zones(); } else if (d) { e.preventDefault(); const a = +i.dataset.z, b = a + d; if (b < 0 || b >= t.zones.length) return; zs.z = b; if (e.altKey) editZ("move a zone", q => { const [o] = q.zones.splice(a, 1); q.zones.splice(b, 0, o); }); else S.pages.zones(); document.querySelector(`#zList [data-z="${b}"]`).focus(); } };
  host.querySelectorAll("[data-fix]").forEach(b => { b.onclick = () => { const p = probs[+b.dataset.fix]; editZ("take empty channels out", q => p[2].forEach(s => Z.put(q.zones[p[0]], s, false))); }; });
  // ---- drag: a zone up or down; channels into the zone, onto another zone, or out of it ----
  const put = (list, on, zi = zs.z) => editZ(on ? "put channels in a zone" : "take channels out of a zone", q => list.forEach(s => Z.put(q.zones[zi], s, on)));
  host.ondragstart = e => { const a = e.target.closest("[data-z]"), c = e.target.closest(".cr"); zs.drag = a ? { z: +a.dataset.z } : c ? { s: +c.dataset.s, from: c.closest("[data-drop]").dataset.drop } : null; if (zs.drag) { e.dataTransfer.effectAllowed = "move"; e.dataTransfer.setData("text/plain", "zone"); } };
  const over = e => { const d = zs.drag; if (!d) return null; const q = e.target.closest("[data-z]"), l = e.target.closest("[data-drop]"); if (d.z != null) return q && +q.dataset.z !== d.z ? q : null; if (q) return q; return l && z && l.dataset.drop !== { in: "in", out: "out" }[d.from] ? l : null; };
  host.ondragover = e => { host.querySelectorAll(".dropon").forEach(x => x.classList.remove("dropon")); const o = over(e); if (o) { e.preventDefault(); o.classList.add("dropon"); } };
  host.ondrop = e => { const o = over(e), d = zs.drag; zs.drag = null; if (!o) return; e.preventDefault();
    if (d.z != null) { const b = +o.dataset.z; zs.z = b; editZ("move a zone", q => { const [m] = q.zones.splice(d.z, 1); q.zones.splice(b, 0, m); }); }
    else if (o.dataset.z != null) { put([d.s], true, +o.dataset.z); U.toast("In " + t.zones[+o.dataset.z].name + " too."); }
    else put([d.s], o.dataset.drop === "in"); };
  host.ondragend = () => { zs.drag = null; host.querySelectorAll(".dropon").forEach(x => x.classList.remove("dropon")); };
  if (!z) return;
  $("zName").onchange = e => { const n = e.target.value.trim(); if (!Z.nameOk(n)) { U.toast("A zone's name has 1 to 12 plain letters, digits or signs.", "bad"); e.target.value = z.name; return; } editZ("rename a zone", q => { q.zones[zs.z].name = n; }); };
  $("zName").onkeydown = e => { if (e.key === "Enter") e.target.blur(); };
  $("zDup").onclick = () => { if (t.zones.length >= 24) return U.toast("24 zones is all the radio has room for.", "bad"); const i = zs.z; editZ("duplicate a zone", q => { const o = q.zones[i]; q.zones.splice(i + 1, 0, { name: (o.name.slice(0, 10) + " 2"), bits: o.bits.slice(), skip: o.skip.slice() }); }); zs.z = i + 1; S.pages.zones(); };
  $("zDel").onclick = () => { const n = z.name; editZ("delete a zone", q => q.zones.splice(zs.z, 1)); U.toast("Deleted the zone " + n + ". Its channels stay.", "", { label: "Undo", run: U.undo }); };
  $("zAll").onclick = e => { const i = e.target.closest("input[data-in]"); if (!i) return; const s = +i.dataset.in, on = i.checked, a = zs.rows.indexOf(s); let l = [s]; if (e.shiftKey && zs.last >= 0) l = zs.rows.slice(Math.min(a, zs.last), Math.max(a, zs.last) + 1); zs.last = a; const top = $("zAll").scrollTop; put(l, on); $("zAll").scrollTop = top; };
  $("zMem").onclick = e => { const b = e.target.closest("[data-out]"); if (b) { const top = $("zMem").scrollTop; put([+b.dataset.out], false); $("zMem").scrollTop = top; } };
  $("zMem").onchange = e => { const c = e.target.closest("[data-scan]"); if (c) editZ("a zone's scan", q => { const s = +c.dataset.scan, k = 1 << (s & 7); if (c.checked) q.zones[zs.z].skip[s >> 3] &= ~k; else q.zones[zs.z].skip[s >> 3] |= k; }); };
};

// ==== Settings ====
// a row: what it is, a line of help, its control. data-f: "record.field[#index|&bit]"
const sw = (f, on) => `<label class="sw"><input type="checkbox" data-f="${f}"${on ? " checked" : ""}><i></i></label>`;
const sel = (f, opts, v) => `<select data-f="${f}">${opts.map(([x, l]) => `<option value="${x}"${String(x) === String(v) ? " selected" : ""}>${esc(l)}</option>`).join("")}</select>`;
const inp = (f, v, o = {}) => `<input data-f="${f}" value="${esc(v)}" maxlength="${o.max || 40}" placeholder="${esc(o.ph || "")}" spellcheck="false"${o.up ? ' data-up="1" style="text-transform:uppercase"' : ""}${o.w ? ` class="w${o.w}"` : ""}>`;
const row = (t, help, ctl, o = {}) => `<div class="sr${o.air ? " isair" : ""}${o.off ? " off" : ""}"><div><b>${t}${o.air ? " " + AIR : ""}</b>${help ? `<small>${help}</small>` : ""}</div><div class="ct">${ctl}</div></div>`;
const card = (t, lead, rows) => `<div class="card scard2"><h2>${t}</h2>${lead ? `<p class="dim">${lead}</p>` : ""}<div class="srs">${rows}</div></div>`;
const gget = k => X.gx.get(xv().gx, k), tget = k => X.tx.get(xv().text, k), aget = k => X.ap.get(xv().aprs, k);
const TABS = [["radio", "Radio", "radio"], ["keys", "Keys", "grip"], ["simple", "Simple mode", "check"], ["sos", "Emergency card", "warn"], ["text", "Text", "book"], ["who", "Name and relay", "air"], ["aprs", "APRS", "pin"], ["voice", "Voice, weather, scan", "star"], ["bt", "Bluetooth", "bt"]];
const KEYSEL = { fm: [0, 1], lamp: [2, 3], "*": [4, 5], "#": [6, 7], pttb: [8] }, KEYT = { fm: "The \u2261 side key", lamp: "The flashlight key", "*": "The * key", "#": "The # key", pttb: "PTT B" };
let keyOn = "fm";
const SEC = {
  radio() {
    const has = S.ed && !S.ed.partial;
    const rows = Object.keys(WX.SET).map(k => { const d = WX.SET[k], v = has ? S.ed.set[d.at] : null, opts = d.options.slice(); if (has && !opts.some(o => o[0] === v)) opts.push([v, "Other (" + v + ")"]); return row(esc(d.label), esc(d.help), has ? k === "dual" || k === "bcl" ? sw("set." + k, v) : sel("set." + k, opts, v) : `<span class="dim">read the radio first</span>`, { off: !has }); }).join("");
    return card("Listening and screen", "The radio's basic settings. They work with every WaveX Mini.", rows) +
      card("When the light's time is up", "", row("Then", "Dims and stays on: it never goes dark by itself. Uses more battery.", sel("gx.light_dim", [[0, "Dims, then goes off"], [1, "Dims and stays on"]], gget("light_dim"))) +
        row("Longer than 20 s", "Only with Backlight above set to 20 s.", sel("gx.light_long", [[0, "No, 20 s"], [1, "30 s"], [2, "1 minute"], [3, "2 minutes"]], gget("light_long")))) +
      card("Key beep", "", row("A short tone at each key", "Only you hear it, nothing is sent. Needs WaveX 1.0.4 on the radio.", sw("gx.key_beep", gget("key_beep")))) +
      card("Set on the radio itself", "", `<p class="dim">Transmit range, time-out, mic gain, roger beep, brightness, volume, PTT swap and slides are kept in a place only the radio writes: Settings on the radio.</p><div class="kv"><b>Time-out now</b><span>${has && S.ed.set[WX.SET_TOT] ? S.ed.set[WX.SET_TOT] * 15 + " s or longer" : "read the radio to see it"}</span></div>`);
  },
  keys() {
    const fn = gget("key_fn"), ks = KEYSEL[keyOn];
    const opts = i => [[0, PL.KEY_BUILT[i] + " (as built)"], ...PL.KF.map((n, v) => [v, n]).filter(([v]) => v > 0 && v !== PL.KEY_DEF[i])];
    return `<div class="card keysc"><div class="kradio" id="keyRadio"></div><div class="kside"><h2>Give the keys another job</h2><p class="dim">Click a blue key on the radio, then choose what it does on the home screen. Locked keys: * held always unlocks them.</p>
      <div class="kchips">${Object.keys(KEYSEL).map(k => `<button class="${k === keyOn ? "on" : ""}" data-key="${k}">${esc(KEYT[k])}${KEYSEL[k].some(i => fn[i]) ? "<u></u>" : ""}</button>`).join("")}</div>
      <div class="kbox"><h3>${esc(KEYT[keyOn])}</h3>${ks.map((i, n) => `<label class="fld"><span>${keyOn === "pttb" ? "What it does" : n ? "Held down" : "Pressed"}</span>${sel("gx.key_fn#" + i, opts(i), fn[i])}</label>`).join("")}${keyOn === "pttb" ? `<p class="dim small">As built it talks on side B. With another job it no longer transmits.</p>` : ""}</div>
      <div class="btns"><button class="btn ghost sm" id="keyReset"${fn.some(v => v) ? "" : " disabled"}>All keys as built</button></div></div></div>`;
  },
  simple() {
    const on = gget("simple_on"), fl = gget("simple_flags"), pin = gget("simple_pin"), ch = gget("simple_ch").filter(c => c < 999), has = S.ed && !S.ed.partial;
    const free = []; if (has) for (let s = 0; s < 999; s++) { const c = U.chAt(s); if (c && !ch.includes(s)) free.push([s, (s + 1) + "  " + chName(s, c)]); }
    return `<div class="note info"><strong>A radio to hand to somebody.</strong> Only the channels you pick, with large letters; UP and DOWN change the channel, PTT talks, the flashlight works. MENU held leaves it. It stays on after switching off and on.</div>` +
      card("Simple mode", "", row("Start in simple mode", "After writing, the radio goes into it right away.", sw("gx.simple_on", on)) + row("No transmitting", "PTT does nothing: a listening radio.", sw("gx.simple_flags&1", fl & 1)) + row("Say the channel", "The voice says each channel when it changes.", sw("gx.simple_flags&2", fl & 2)) + row("Games", "MENU opens Snake, Tetris and 2048. This and the two below need WaveX 1.0.5 on the radio.", sw("gx.simple_flags&4", fl & 4)) + row("FM radio", "MENU opens it; 0 switches it off.", sw("gx.simple_flags&8", fl & 8)) + row("Squelch", "MENU changes it, 1 to 9.", sw("gx.simple_flags&16", fl & 16)) + row("At power-on", "Left with MENU, the radio is back in simple mode the next time it is switched on. Needs WaveX 1.0.6.", sw("gx.simple_flags&32", fl & 32)) +
        row("Code to leave it", "Four digits. Empty: holding MENU is enough. Forgotten? Switch the radio on with EXIT held for 5 seconds.", `<input id="pin" class="w6" inputmode="numeric" maxlength="4" placeholder="none" value="${pin[0] > 9 ? "" : pin.join("")}">`)) +
      card(`Its channels <span class="cnt">${ch.length} of 16</span>`, "In this order on the radio.", `<div class="sclist" id="scList">${ch.map((c, i) => { const q = has && U.chAt(c); return `<div class="cr" draggable="true" data-i="${i}"><svg class="ic sm grip"><use href="#i-grip"/></svg><span class="n">${c + 1}</span><b>${q ? esc(chName(c, q)) : has ? "<i>empty channel</i>" : "channel " + (c + 1)}</b><button class="ibtn sm" data-scout="${i}" title="Take it out">${icon("x")}</button></div>`; }).join("") || `<p class="dim small">None yet: simple mode needs at least one.</p>`}</div>
        ${has ? ch.length < 16 ? `<div class="row"><select id="scAdd" aria-label="Add a channel"><option value="">Add a channel...</option>${free.map(([v, l]) => `<option value="${v}">${esc(l)}</option>`).join("")}</select></div>` : "" : `<p class="dim small">Read the radio to pick from its channels.</p>`}`);
  },
  sos() {
    const L = [["Your name", "ALEX DOE"], ["A phone to call", "555 0100"], ["What helpers must know", "ALLERGIES, MEDICINE"]];
    return `<div class="two2">${card("Emergency card", "Three lines somebody else can read when you can't speak: on the radio it is the SOS card app, and in simple mode * held. It is only shown, never sent.", L.map(([t, ph], i) => `<label class="fld"><span>${t}</span>${inp("gx.sos" + i, gget("sos" + i), { max: 24, ph })}<small class="cntr">${24 - gget("sos" + i).length} left</small></label>`).join(""))}
      <div class="card soscard"><div class="sosp"><i>${icon("warn")} Emergency card</i>${[0, 1, 2].map(i => `<b class="${i ? "" : "l"}">${esc(gget("sos" + i)) || "&nbsp;"}</b>`).join("")}</div><p class="dim small">About how it reads on the radio.</p></div></div>`;
  },
  text() {
    const f = tget("flags"), call = tget("call");
    return `<div class="note info"><strong>Text</strong> sends short messages between WaveX radios. It needs your call sign on the ham bands.</div>` +
      card("Your call sign", "", row("Call sign", call && !X.callOk(call) ? `<span class="bad">The radio takes 3 to 10 letters, digits or /, with at least one letter and one digit.</span>` : "Also used by APRS and the name tag.", inp("text.call", call, { max: 10, ph: "N0CALL", up: 1, w: 10 }))) +
      card("How it works", "", row("Receipts", "Your radio answers each text it hears, so the sender sees Delivered.", sw("text.flags&1", f & 1), { air: 1 }) + row("Listen in the background", "Texts come in on every screen, not only in Text.", sw("text.flags&2", f & 2)) + row("Power", "For texts only.", sel("text.high", [[0, "Low"], [1, "High"]], f & 4 ? 1 : 0)) + row("Send on GMRS", "Short, once, with a pause between: needs a GMRS licence.", sw("text.flags&8", f & 8))) +
      card("Quick texts", "Eight ready answers, picked with a key while you text.", `<div class="qts">${[0, 1, 2, 3, 4, 5, 6, 7].map(i => `<label class="fld"><span>${i + 1}</span>${inp("text.quick" + i, tget("quick" + i), { max: 24 })}</label>`).join("")}</div>`);
  },
  who() {
    const call = tget("call");
    return card("Who's talking", "At the end of each transmission your radio can add your name and call sign; other WaveX radios show it. Ham bands only.", row("Send my name", X.callOk(call) ? "One short data burst after you let go of PTT." : `<span class="bad">Set your call sign in Text first: without one nothing is sent.</span>`, sw("gx.tag_on", gget("tag_on")), { air: 1 }) + row("Name", "Up to 10 letters.", inp("gx.tag_name", gget("tag_name"), { max: 10, ph: "ALEX", w: 10 })) + row("Show the names heard", "In the bar at the top and in Recent. Works while Send my name is on.", sw("gx.tag_show_off!", !gget("tag_show_off")))) +
      card("Morse call sign after a chat", "On the ham bands Text sends your call sign in Morse when a chat is over.", row("Quiet before it goes out", "How long nobody has texted. It only follows your own texts.", sel("gx.id_quiet", [[0, "2 minutes (as built)"], ...[1, 2, 3, 4, 5, 6, 7, 8, 9].map(v => [v, v + (v === 1 ? " minute" : " minutes")])], gget("id_quiet")))) +
      card("Relay", "", `<p>A radio left on a hill can pass texts along: it hears a text, waits for a quiet moment and repeats it once. ${AIR}</p><p class="dim">It is switched on at the radio only (Settings &gt; Text &gt; Relay), works on the ham bands with your call sign, and is off again after every power-on. That is on purpose: a relay should never start by surprise, so there is no switch for it here.</p>`) +
      card("My position", "Used to show distance and direction to others, and in weather warnings.", row("Where I am", "A grid square or latitude and longitude. It is only sent when you send it.", `<input id="posIn" class="w12" placeholder="FN31pr" value="${gget("pos_set") ? X.gridText(gget("pos_lat"), gget("pos_lon")) : ""}">`));
  },
  aprs() {
    const b = aget("band"), cf = aget("cfreq"), call = tget("call"), ssid = [[0, "none"], [5, "-5  phone"], [7, "-7  handheld"], [8, "-8  boat"], [9, "-9  car"], [1, "-1"], [2, "-2"], [3, "-3"], [4, "-4"], [6, "-6"], [10, "-10"], [11, "-11"], [12, "-12"], [13, "-13"], [14, "-14"], [15, "-15"]];
    return card("You on the map", X.callOk(call) ? "Sent as " + esc(call) + (aget("ssid") ? "-" + aget("ssid") : "") + "." : `<span class="bad">Set your call sign in Text first.</span>`, row("Number after the call", "So your handheld and your car are two.", sel("aprs.ssid", ssid, aget("ssid"))) + row("Icon", "What others see on their map.", sel("aprs.sym", WX.FW.syms.map((s, i) => [i, s]), aget("sym"))) + row("Position", "A grid square or latitude and longitude.", `<input id="apPos" class="w12" placeholder="FN31pr" value="${aget("pos") ? X.gridText(aget("lat"), aget("lon")) : ""}">`) + row("Comment", "After the position, up to 32 letters.", inp("aprs.cmt", aget("cmt"), { max: 32, ph: "WaveX Mini" }))) +
      card("On the air", "", row("Beacon", "Sends your position again and again, only while the APRS app is open.", sel("aprs.every", X.APRS_EVERY.map((m, i) => [i, m ? "every " + m + " minutes" : "Off"]), aget("every")), { air: 1 }) + row("Answer messages", "Tells the sender a message arrived.", sw("aprs.ack", aget("ack")), { air: 1 }) + row("Frequency", "Each region has its own.", sel("aprs.band", X.APRS_FREQ, b)) + (b === 9 || cfAsk ? row("Its own frequency", "144.000 to 148.000 MHz.", `<input id="apF" class="w10" placeholder="144.390" value="${cf ? (cf / 1e5).toFixed(3) : ""}">`) : "") + row("Path", "Through how many digipeaters it may go.", sel("aprs.path", [[0, "WIDE1-1, WIDE2-1 (normal)"], [1, "WIDE2-1 (high places)"], [2, "None (direct only)"]], aget("path"))) + row("Modem", "Hear nothing? Try the other one.", sel("aprs.modem", [[0, "1200/1800 (normal)"], [2, "1200/2400"]], aget("modem"))));
  },
  voice() {
    return card("The voice", "WaveX's own voice says channels and frequencies: handy in the dark or when driving.", row("The voice speaks", "When asked: give a key the job \"Say where I am\" (Keys).", sel("gx.talk", [[0, "Off"], [1, "When asked"], [2, "At every channel change too"]], gget("talk"))) + row("Says keys and menus too", "", sw("gx.talk_what&1", gget("talk_what") & 1)) + row("Its volume", "", sel("gx.talk_vol", [[0, "As the radio"], ...Array.from({ length: 15 }, (x, i) => [i + 1, i + 1])], gget("talk_vol")))) +
      card("Weather warnings", "NOAA Weather Radio sends warnings as data; the radio reads them and shows them in words. USA and Canada. Only listens.", row("Warnings", "In the background it looks at the weather channel now and then while you use the radio.", sel("gx.wx_alert", [[0, "Off"], [1, "While on the weather channel"], [2, "Watch in the background"]], gget("wx_alert"))) + row("Weather channel", "The one you hear best.", sel("gx.wx_ch", [162.550, 162.400, 162.475, 162.425, 162.450, 162.500, 162.525].map((f, i) => [i, "NOAA " + (i + 1) + "   " + f.toFixed(3)]), gget("wx_ch")))) +
      card("Smart scan", "", row("Look at busy channels more often", "The scan learns which channels have people on them.", sw("gx.smart_scan", gget("smart_scan"))));
  },
  bt() {
    return card("Bluetooth", "Connects a phone or this page without the cable.", row("On from power-on", "Uses some battery. The FM radio and Bluetooth can't run at the same time.", sw("gx.bt_on", gget("bt_on")))) +
      card("Pairing", "", `<ol class="guide"><li><b>On the radio open Phone</b><span>Turn Bluetooth on and choose Pair a phone. It shows six digits for two minutes.</span></li><li><b>Here choose Bluetooth and press Connect</b><span>Pick the radio and type the six digits. That is needed once for each phone or computer.</span></li></ol><p class="dim small">Only a paired phone or computer can read or change the radio. Nothing sent over Bluetooth can press PTT.</p>`);
  },
};
let cfAsk = false;
S.pages.settings = function () {
  const k = S.setTab || "radio", host = $("pgSettings"), sc = host.parentElement.scrollTop;
  const act = document.activeElement && document.activeElement.dataset ? document.activeElement.dataset.f : null;
  host.innerHTML = `<div class="phead"><h1>Settings</h1><p class="dim">${AIR} marks what transmits without you pressing a key. Those are off as built and only work on the ham bands with your call sign.</p></div>
    <div class="subnav" role="tablist">${TABS.map(([id, t, i]) => `<button role="tab" data-st="${id}" class="${id === k ? "on" : ""}">${icon(i)}${t}</button>`).join("")}</div>${k === "radio" ? "" : oldNote()}<div class="setpage">${SEC[k]()}</div>`;
  host.parentElement.scrollTop = sc;
  host.querySelectorAll("[data-st]").forEach(b => { b.onclick = () => { S.setTab = b.dataset.st; host.parentElement.scrollTop = 0; S.pages.settings(); }; });
  if (act) { const e = host.querySelector(`[data-f="${CSS.escape(act)}"]`); if (e) e.focus(); }
  const label = e => { const r = e.closest(".sr"); return r ? r.querySelector("b").firstChild.textContent.trim().toLowerCase() : "a setting"; };
  host.querySelectorAll("[data-f]").forEach(e => { e.onchange = () => {
    const f = e.dataset.f, v = e.type === "checkbox" ? (e.checked ? 1 : 0) : e.tagName === "SELECT" ? +e.value : e.dataset.up ? e.value.trim().toUpperCase() : e.value.trim();
    if (e.tagName === "INPUT" && e.type !== "checkbox" && /[^\x20-\x7E]/.test(v)) { U.toast("The radio shows the plain letters, digits and signs of a keyboard (no accents or emoji).", "bad"); return S.pages.settings(); }
    if (f.startsWith("set.")) { const d = WX.SET[f.slice(4)]; return U.change(d.label.toLowerCase(), () => { S.ed.set[d.at] = v; }); }
    const m = f.match(/^(\w+)\.(\w+?)(?:#(\d+)|&(\d+)|(!))?$/), rec = { gx: X.gx, text: X.tx, aprs: X.ap }[m[1]];
    if (f === "aprs.band" && v === 9 && !aget("cfreq")) { cfAsk = true; S.pages.settings(); const i = $("apF"); i.focus(); U.toast("Type the frequency first."); return; }
    cfAsk = false;
    if (f === "text.high") return U.editX("the power for texts", x => rec.set(x.text, "flags", (rec.get(x.text, "flags") & ~4) | (v ? 4 : 0)));
    U.editX(label(e), x => { const r = x[m[1]]; if (m[3]) { const a = rec.get(r, m[2]); a[+m[3]] = v; rec.set(r, m[2], a); } else if (m[4]) rec.set(r, m[2], (rec.get(r, m[2]) & ~+m[4]) | (v ? +m[4] : 0)); else rec.set(r, m[2], m[5] ? (v ? 0 : 1) : v); });
    if (f === "text.call" && v && !X.callOk(v)) U.toast("That isn't a call sign the radio takes.", "bad");
    if (S.tab === "settings") S.pages.settings();
  }; });
  const place = (id, rec, name, on, la, lo) => { const e = $(id); if (e) e.onchange = () => { let p; try { p = X.placeParse(e.value); } catch (er) { U.toast(er.message, "bad"); return; } U.editX("the position", x => { rec.set(x[name], on, p ? 1 : 0); rec.set(x[name], la, p ? p[0] : 0); rec.set(x[name], lo, p ? p[1] : 0); }); }; };
  place("posIn", X.gx, "gx", "pos_set", "pos_lat", "pos_lon"); place("apPos", X.ap, "aprs", "pos", "lat", "lon");
  const apF = $("apF"); if (apF) apF.onchange = () => { let hz; try { hz = WX.mhzParse(apF.value); } catch (e) { return U.toast("Type it in MHz: 144.390", "bad"); } if (hz < 144e6 || hz > 148e6) return U.toast("APRS sends on 2 m only: 144.000 to 148.000 MHz.", "bad"); cfAsk = false; U.editX("the APRS frequency", x => { X.ap.set(x.aprs, "cfreq", Math.round(hz / 10)); X.ap.set(x.aprs, "band", 9); }); };
  const pin = $("pin"); if (pin) pin.onchange = () => { const v = pin.value.trim(); if (v && !/^\d{4}$/.test(v)) { U.toast("The code is four digits, or empty for none.", "bad"); return S.pages.settings(); } U.editX("simple mode's code", x => X.gx.set(x.gx, "simple_pin", v ? [...v].map(Number) : [255, 255, 255, 255])); };
  const setList = l => U.editX("simple mode's channels", x => X.gx.set(x.gx, "simple_ch", Array.from({ length: 16 }, (q, i) => i < l.length ? l[i] : 0xFFFF)));
  const add = $("scAdd"), list = $("scList"), cur = () => gget("simple_ch").filter(c => c < 999);
  if (add) add.onchange = () => { if (add.value !== "") setList(cur().concat(+add.value)); };
  if (list) { let from = -1; list.onclick = e => { const b = e.target.closest("[data-scout]"); if (b) { const l = cur(); l.splice(+b.dataset.scout, 1); setList(l); } };
    list.ondragstart = e => { const r = e.target.closest("[data-i]"); from = r ? +r.dataset.i : -1; e.dataTransfer.setData("text/plain", "ch"); }; list.ondragover = e => { if (e.target.closest("[data-i]")) e.preventDefault(); };
    list.ondrop = e => { const r = e.target.closest("[data-i]"); if (!r || from < 0) return; e.preventDefault(); const l = cur(), [o] = l.splice(from, 1); l.splice(+r.dataset.i, 0, o); setList(l); }; }
  if (k === "keys") {
    const fn = gget("key_fn"); WX.studio.show();
    WX.emu.mount($("keyRadio"), { pick: { keys: Object.keys(KEYSEL), on: keyOn, set: q => KEYSEL[q].some(i => fn[i]), go: q => { keyOn = q; S.pages.settings(); } } });
    host.querySelectorAll("[data-key]").forEach(b => { b.onclick = () => { keyOn = b.dataset.key; S.pages.settings(); }; });
    $("keyReset").onclick = () => U.editX("all keys as built", x => X.gx.set(x.gx, "key_fn", new Array(9).fill(0)));
  }
  if (k === "sos") host.querySelectorAll("[data-f^='gx.sos']").forEach((e, i) => { e.oninput = () => { host.querySelectorAll(".sosp b")[i].textContent = e.value || "\u00a0"; e.parentElement.querySelector(".cntr").textContent = 24 - e.value.length + " left"; }; });
};

// ==== Live screen ====  (0.2.2: a picture as soon as the page opens, and again and again while "Keep it going" is on)
const live = { shot: null, at: 0, auto: false, tried: null, why: "", last: null, link: null };
S.pages.live = function () {
  const host = $("pgLive"), on = U.ready(), ok = U.hasX(), hasLook = () => !!(S.radio && S.radio.ext && S.radio.ext.look);
  host.innerHTML = `<div class="phead"><h1>Live screen</h1><p class="dim">What the radio shows, as a picture. It comes by itself when you open this page; save it, or share it when you ask for help.</p></div>
    ${on && !ok ? `<div class="note"><strong>This radio can't send its screen.</strong> That needs WaveX Mini 1.0 on it.</div>` : ""}
    <div class="livegrid"><div class="card liveb"><div class="lscreen"><canvas id="lvC" width="512" height="512"></canvas>${live.shot ? "" : `<div class="lvempty">${icon("screen")}<b>${on ? "No picture yet" : "Connect the radio first"}</b><span>${on ? "It is on its way, or press the button." : "This one needs a radio on the cable or Bluetooth."}</span></div>`}</div>${live.shot ? `<p class="dim small">Taken ${esc(U.whenText(new Date(live.at).toISOString()).toLowerCase())}. 128 x 128 points.</p>` : ""}</div>
      <div class="card"><h2>Take it</h2><p class="dim">Leave the radio on the screen you want. ${hasLook() ? "It takes a second or so" : `It takes about ${S.radio && S.radio.bt ? "half a minute over Bluetooth" : "four seconds"}`}; the radio can't transmit meanwhile.</p>${live.why ? `<div class="note"><strong>No picture.</strong> ${esc(live.why)}</div>` : ""}
        <div class="btns"><button class="btn primary" id="lvGo"${on && ok && !S.busy ? "" : " disabled"}>${icon("cam")}${live.shot ? "Take another" : "Get the screen"}</button>${on ? "" : `<button class="btn ghost" data-act="connect">Connect</button>`}</div>
        <label class="row" style="margin-top:12px;gap:10px;align-items:center"><input type="checkbox" id="lvAuto"${live.auto ? " checked" : ""}${on && ok ? "" : " disabled"}><span>Keep it going <span class="dim small">a new picture ${hasLook() ? "every second or two" : "every few seconds, slows the radio down"}, no transmitting meanwhile</span></span></label>
        <h2 style="margin-top:22px">Keep it</h2><div class="row"><label class="dim small" for="lvS">Size</label><select id="lvS" class="tsel"><option value="1">128 x 128</option><option value="4" selected>512 x 512</option><option value="8">1024 x 1024</option></select></div>
        <div class="btns"><button class="btn ghost" id="lvSave"${live.shot ? "" : " disabled"}>${icon("save")}Save as PNG</button><button class="btn ghost" id="lvCopy"${live.shot ? "" : " disabled"}>${icon("copy")}Copy</button></div></div></div>`;
  const draw = (cv, n) => { const t = document.createElement("canvas"); t.width = t.height = 128; t.getContext("2d").putImageData(new ImageData(WX.pics.rgba565(live.shot), 128, 128), 0, 0); cv.width = cv.height = n; const x = cv.getContext("2d"); x.imageSmoothingEnabled = false; x.drawImage(t, 0, 0, n, n); };
  if (live.shot) draw($("lvC"), 512);
  const take = async quiet => {
    if (S.busy || !U.ready()) return; S.busy = true;
    // (0.2.8) while it keeps going only the picture changes on the page, and the radio sends only what changed on its screen
    const small = quiet && live.auto && !!live.shot, t0 = performance.now(), packed = hasLook();
    if (!small) { U.refresh(); U.pill("busy", "Getting the screen..."); $("lvGo").disabled = true; }
    const P = WX.proto; let got = null, why = null;
    if (live.link !== S.link) { live.link = S.link; live.last = null; }
    try {
      await P.peek(S.link, U.log);
      try {
        if (packed) { live.last = await X.xLook(S.link, live.last); got = live.last.shot; }
        else got = await X.xRead(S.link, X.AREA.SCREEN, 0, 32768, f => { U.pill("busy", "Screen " + Math.round(f * 100) + "%"); });
      } finally { await P.bye(S.link); }
    } catch (e) { why = e; live.last = null; }
    const took = performance.now() - t0;
    S.busy = false; if (got) { live.shot = got; live.at = Date.now(); live.why = ""; if (!small) U.log("The radio's screen: " + (packed ? live.last.bytes + " bytes" : "32 KB") + ", " + (took / 1000).toFixed(1) + " s"); } else { live.auto = false; live.why = why ? U.cap(why.message) : ""; }
    if (small && got) { if (S.tab === "live" && $("lvC")) draw($("lvC"), 512); } else U.refresh();
    if (why && !quiet) U.dialog("No picture", `<p>${esc(U.cap(why.message))}</p>`, [{ label: "Close", cls: "primary" }]);
    // the radio does nothing else while it sends: it gets at least three times as long for itself
    if (live.auto && S.tab === "live") setTimeout(() => { if (live.auto && S.tab === "live") take(true); }, Math.max(700, 3 * took));
  };
  $("lvGo").onclick = () => take(false);
  $("lvAuto").onchange = e => { live.auto = e.target.checked; if (live.auto) take(true); };
  if (S.tab !== "live" || !on) { live.auto = false; if (!on) live.tried = null; }
  else if (ok && !S.busy && live.tried !== S.link) { live.tried = S.link; setTimeout(() => { if (S.tab === "live") take(true); }, 50); }
  $("lvSave").onclick = () => { const c = document.createElement("canvas"); draw(c, 128 * +$("lvS").value); c.toBlob(b => U.download("wavex-mini-screen-" + U.stamp() + ".png", b, "image/png")); };
  $("lvCopy").onclick = () => { const c = document.createElement("canvas"); draw(c, 128 * +$("lvS").value); c.toBlob(b => { navigator.clipboard.write([new ClipboardItem({ "image/png": b })]).then(() => U.toast("Copied. Paste it anywhere.", "ok"), () => U.toast("The browser wouldn't copy it: save it instead.", "bad")); }); };
};
})(window.WX);
