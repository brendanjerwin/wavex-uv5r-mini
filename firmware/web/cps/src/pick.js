// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX (the DM-32 Channel Manager's, here for the UV-5R Mini CPS), wavexradio.com
// pick (1.3.1): a box with suggestions (a tone, a talk group or ID, a YSF room, a NAC, an M17 or D-STAR reflector, a
// receive list's talk groups) opens its whole list on a click or a double click, and narrows it as you type. The
// browser's own list (<datalist>) only opened once something was typed, and hid itself when the box already held a
// value (1.7 test1, bug 1). The boxes keep their own typing, Enter, Tab and Escape, and the tables their keys: only
// while the list is open are Up, Down, Page Up, Page Down, Escape, and Enter on a marked row the list's. Alt+Down opens
// it from the keyboard (plain Down too, outside the tables, where Down goes to the next row). A pick goes in as if typed
// and is applied the way the box applies what is typed, with its checks and its Undo step (a table's cell: as Enter,
// staying on the cell). A receive list's box adds the pick to its list
(function (WX) {
"use strict";
const MAX = 200;				// rows drawn at once; typing narrows the rest
const MULTI = { dlTgAll: true };		// boxes whose pick is added to a list (a receive list's talk groups)
let pop = null, inp = null, items = [], shown = [], total = 0, act = -1, curRow = -1, whole = false, closeT = 0;

// the browser's list off, ours on: the page sets list="..." on these boxes (again each time it draws them)
const hasOptions = id => { const dl = id && document.getElementById(id); return !!dl && dl.getElementsByTagName("option").length > 0; };
function adopt(el) {
  if (!(el instanceof HTMLInputElement) || !el.hasAttribute("list")) return;
  const id = el.getAttribute("list");
  el.removeAttribute("list");
  if (!id) { el.removeAttribute("data-pick"); return; }
  el.setAttribute("data-pick", id); el.setAttribute("role", "combobox"); el.setAttribute("aria-autocomplete", "list"); el.setAttribute("aria-expanded", "false");
  el.toggleAttribute("data-empty", !hasOptions(id));	// (no chevron while its list is empty)
}
function adoptAll(root) { if (root.matches && root.matches("input[list]")) adopt(root); if (root.querySelectorAll) root.querySelectorAll("input[list]").forEach(adopt); }
new MutationObserver(ms => {
  for (const m of ms) {
    if (m.type === "attributes") { adopt(m.target); continue; }
    m.addedNodes.forEach(n => { if (n.nodeType === 1) adoptAll(n); });
    if (m.target.nodeName === "DATALIST") { const id = m.target.id, on = hasOptions(id); document.querySelectorAll("input[data-pick]").forEach(el => { if (el.getAttribute("data-pick") === id) el.toggleAttribute("data-empty", !on); }); }
  }
  if (inp && !inp.isConnected) close();
}).observe(document.documentElement, { subtree: true, childList: true, attributes: true, attributeFilter: ["list"] });
adoptAll(document);

function optionsOf(el) {
  const dl = document.getElementById(el.getAttribute("data-pick") || "");
  return dl ? Array.from(dl.getElementsByTagName("option"), o => ({ v: o.value, t: (o.label && o.label !== o.value ? o.label : o.textContent || "").trim(), n: o.getAttribute("data-n") })).filter(o => o.v) : [];
}
const multi = el => !!MULTI[el.getAttribute("data-pick")];
// what is typed: the whole box, or in a list's box the part after the last comma
function query(el) { const s = el.value; return (multi(el) ? s.slice(s.lastIndexOf(",") + 1) : s).trim(); }
const first = x => String(x).trim().split(/\s+/)[0].toLowerCase();
// the row of what the box holds ("91" is "91 Worldwide")
function isCur(o, q) { if (!q) return false; const a = q.toLowerCase(), v = o.v.toLowerCase(); return v === a || v.startsWith(a + " "); }
// a list's box: the talk groups its list has (data-have) and those typed before the part being typed
function have(el) {
  const h = new Set(), parts = el.value.split(",");
  for (const n of (el.getAttribute("data-have") || "").split(",")) if (n) h.add("#" + n);
  parts.slice(0, whole ? parts.length : -1).forEach(p => { if (p.trim()) h.add(first(p)); });
  return h;
}
const inList = (o, h) => (o.n != null && h.has("#" + o.n)) || h.has(first(o.v));
// a part of a list's box that is a talk group already (a number, a dPMR ID with *, a name of the list), not a word half typed
function entry(t) {
  if (!t) return false;
  if (/^\d+(\s.*)?$/.test(t) || /^\d*\*+$/.test(t)) return true;
  const a = t.toLowerCase();
  return items.some(o => { const v = o.v.toLowerCase(); return v === a || v.slice(v.indexOf(" ") + 1) === a; });
}

// the box on the screen, not hidden or scrolled out of a scrolling part of the page (a table): its place, else null
function onScreen(el) {
  if (!el.isConnected || !el.getClientRects().length || getComputedStyle(el).visibility === "hidden") return null;
  const r = el.getBoundingClientRect();
  if (r.bottom < 0 || r.top > window.innerHeight) return null;
  for (let p = el.parentElement; p && p !== document.body; p = p.parentElement) {
    const s = getComputedStyle(p);
    if (s.overflowX === "visible" && s.overflowY === "visible") continue;
    const q = p.getBoundingClientRect();
    if (r.bottom <= q.top + 1 || r.top >= q.bottom - 1 || r.right <= q.left + 1 || r.left >= q.right - 1) return null;
  }
  return r;
}
function place() {
  if (!pop || !inp) return;
  const r = onScreen(inp); if (!r) { close(); return; }
  const vw = document.documentElement.clientWidth, vh = window.innerHeight;
  const w = Math.min(Math.max(r.width, shown.some(o => o.t) ? 300 : 200), vw - 16), left = Math.max(8, Math.min(r.left, vw - w - 8));	// (wider with labels)
  const below = vh - r.bottom - 12, above = r.top - 12, up = below < 200 && above > below;	// (above the box when there's no room under it)
  const h = Math.max(100, Math.min(340, up ? above : below));
  Object.assign(pop.style, { left: left + "px", width: w + "px", maxHeight: h + "px", top: up ? "" : r.bottom + 4 + "px", bottom: up ? vh - r.top + 4 + "px" : "" });
}
// a row brought into the list's view (only the list scrolls, nothing else on the page)
function reveal(i, center) {
  const d = pop && pop.children[i]; if (!d) return;
  const top = d.offsetTop, h = d.offsetHeight, ph = pop.clientHeight;
  if (center) pop.scrollTop = Math.max(0, top - (ph - h) / 2);
  else if (top < pop.scrollTop + 4) pop.scrollTop = top - 4;
  else if (top + h > pop.scrollTop + ph - 4) pop.scrollTop = top + h - ph + 4;
}
function draw() {
  pop.textContent = "";
  const q = query(inp), m = multi(inp), h = m ? have(inp) : null;
  shown.forEach((o, i) => {
    const d = document.createElement("div");
    d.className = "r" + ((m ? inList(o, h) : isCur(o, q)) ? " cur" : ""); d.id = "wxpick-" + i; d.setAttribute("role", "option"); d.setAttribute("aria-selected", "false");
    const v = document.createElement("span"); v.className = "v"; v.textContent = o.v; d.appendChild(v);
    if (o.t) { const t = document.createElement("span"); t.className = "t"; t.textContent = o.t; d.appendChild(t); }
    d.addEventListener("mousedown", e => { e.preventDefault(); if (e.button === 0) pick(i); });
    d.addEventListener("mousemove", () => { if (act !== i) { act = i; mark(true); } });
    pop.appendChild(d);
  });
  if (!shown.length || total > shown.length) {
    const n = document.createElement("div"); n.className = "note";
    n.textContent = !shown.length ? "No match: Enter takes what you typed" : shown.length + " of " + total + ": type to narrow it";
    pop.appendChild(n);
  }
  mark(true);
}
function mark(quiet) {
  if (!pop || !inp) return;
  Array.from(pop.children).forEach((d, i) => { if (d.classList.contains("r")) d.setAttribute("aria-selected", i === act ? "true" : "false"); });
  if (act >= 0) { inp.setAttribute("aria-activedescendant", "wxpick-" + act); if (!quiet) reveal(act); }
  else inp.removeAttribute("aria-activedescendant");
}
// all: the whole list (a click; what the box holds is ticked and shown), else what matches every word typed
function open(el, all) {
  clearTimeout(closeT);
  if (el.disabled || el.readOnly) return;
  items = optionsOf(el);
  if (!items.length) { close(); return; }
  if (!pop) { pop = document.createElement("div"); pop.id = "wxpick"; pop.setAttribute("role", "listbox"); pop.addEventListener("mousedown", e => e.preventDefault()); document.body.appendChild(pop); }
  if (inp && inp !== el) { inp.setAttribute("aria-expanded", "false"); inp.removeAttribute("aria-activedescendant"); inp.removeAttribute("aria-controls"); }
  inp = el; whole = !!all; el.setAttribute("aria-expanded", "true"); el.setAttribute("aria-controls", "wxpick");
  const q = query(el), words = q.toLowerCase().split(/\s+/).filter(Boolean), one = !multi(el);
  const list = all || !words.length ? items : items.filter(o => { const s = (o.v + " " + o.t).toLowerCase(); return words.every(w => s.includes(w)); });
  total = list.length; shown = list.slice(0, MAX); act = -1;
  curRow = one && q ? shown.findIndex(o => isCur(o, q)) : -1;
  if (curRow < 0 && one && q) { const k = list.findIndex(o => isCur(o, q)); if (k >= MAX) { const s0 = Math.min(k - 20, list.length - MAX); shown = list.slice(s0, s0 + MAX); curRow = k - s0; } }
  draw(); place();
  if (pop && curRow >= 0) reveal(curRow, true);
}
function close() {
  clearTimeout(closeT);
  if (pop) { pop.remove(); pop = null; }
  if (inp) { inp.setAttribute("aria-expanded", "false"); inp.removeAttribute("aria-activedescendant"); inp.removeAttribute("aria-controls"); }
  inp = null; items = []; shown = []; total = 0; act = -1; curRow = -1;
}
// the pick goes in as if typed (the box's own input handling sees it), then is applied as the box applies what is typed
function pick(i) {
  const o = shown[i], el = inp; if (!o || !el) return;
  let s = o.v;
  if (multi(el)) {	// opened by a click: added after what the box holds; while typing: in place of the part typed
    const v = el.value, k = v.lastIndexOf(","), last = v.slice(k + 1).trim();
    const keep = [k >= 0 ? v.slice(0, k).trim() : "", whole && entry(last) ? last : ""].filter(Boolean).join(", ");
    s = (keep ? keep + ", " : "") + o.v;
  }
  close();
  Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value").set.call(el, s);
  el.dispatchEvent(new Event("input", { bubbles: true }));
  setTimeout(() => apply(el), 0);	// (after the page has taken the input)
}
// a table's cell takes it as Enter does, staying on the cell ('wxpick', grid.js); any other box gets its own Enter, and
// one that applies what is typed on leaving it ('change') gets that too if its Enter didn't bring it
function apply(el) {
  if (!el.isConnected) return;	// (its own input handling took it: a receive list's talk group goes in at once)
  if (!el.dispatchEvent(new CustomEvent("wxpick", { cancelable: true }))) return;
  let changed = false; const seen = () => { changed = true; };
  el.addEventListener("change", seen);
  el.dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", code: "Enter", bubbles: true, cancelable: true }));
  el.removeEventListener("change", seen);
  if (!changed && el.isConnected) el.dispatchEvent(new Event("change", { bubbles: true }));
}

const target = e => { const t = e.target; return t instanceof HTMLInputElement && t.hasAttribute("data-pick") ? t : null; };
const stop = e => { e.preventDefault(); e.stopImmediatePropagation(); };
document.addEventListener("pointerdown", e => {
  let el = target(e), framed = false;
  if (!el && e.target instanceof Element && e.target.closest(".tgs") && !e.target.closest("button")) { el = e.target.closest(".tgs").querySelector("input[data-pick]"); framed = !!el; }	// (a receive list's box: the frame around its talk groups)
  if (el) {
    if (e.button === 0 && !(pop && inp === el)) open(el, true);
    if (framed && e.button === 0) setTimeout(() => { if (inp === el && document.activeElement !== el) el.focus(); }, 0);	// (the box gets the keys, after the press)
    return;
  }
  if (pop && !(e.target instanceof Node && pop.contains(e.target))) close();
}, true);
document.addEventListener("input", e => { const el = target(e); if (el && e.isTrusted) open(el, false); }, true);
document.addEventListener("keydown", e => {
  const el = target(e); if (!el || !e.isTrusted || e.isComposing) return;
  const k = e.key, isOpen = !!pop && inp === el, n = shown.length, mod = e.ctrlKey || e.metaKey || e.shiftKey;
  if (k === "ArrowDown" || k === "ArrowUp") {
    if (mod) return;
    if (isOpen && e.altKey) { stop(e); close(); return; }	// (Alt+Down / Alt+Up close it again)
    if (!isOpen) {	// Alt+Down opens it; plain Down too, but not in a table's cell, where Up and Down go to the next row
      if (e.altKey ? k !== "ArrowDown" : k !== "ArrowDown" || el.closest(".gridwrap")) return;
      if (!hasOptions(el.getAttribute("data-pick")) || el.disabled || el.readOnly) return;	// (nothing to show: the key stays the box's)
      stop(e); open(el, true);
      if (pop && !e.altKey && shown.length) { act = curRow >= 0 ? curRow : 0; mark(); }
      return;
    }
    stop(e); if (!n) return;
    act = act < 0 ? (curRow >= 0 ? curRow : k === "ArrowDown" ? 0 : n - 1) : k === "ArrowDown" ? (act + 1) % n : (act - 1 + n) % n;
    mark();
  } else if (k === "PageDown" || k === "PageUp") {
    if (!isOpen || !n || mod) return;
    stop(e); act = Math.max(0, Math.min(n - 1, (act < 0 ? Math.max(curRow, 0) : act) + (k === "PageDown" ? 8 : -8))); mark();
  } else if (k === "Enter") {
    if (isOpen && act >= 0 && !mod && !e.altKey) { stop(e); pick(act); }
    else if (isOpen) close();	// (nothing marked: the box's own Enter takes what was typed)
  } else if (k === "Escape") {
    if (isOpen) { stop(e); close(); }	// (typing kept; a second Escape is the box's own)
  } else if (k === "Tab") { if (isOpen) close(); }
}, true);
document.addEventListener("focusout", e => { if (pop && e.target === inp) { clearTimeout(closeT); closeT = setTimeout(close, 150); } }, true);
document.addEventListener("focusin", e => { if (pop && inp) { if (e.target === inp) clearTimeout(closeT); else close(); } }, true);
window.addEventListener("scroll", e => { if (pop && !(e.target instanceof Node && pop.contains(e.target))) place(); }, true);
window.addEventListener("resize", () => { if (pop) close(); });
window.addEventListener("blur", () => { if (pop) close(); });

WX.pick = {
  // a table's cell editor, just opened (grid.js): by a double click its whole list shows, with a character typed what matches
  start(el, how) { adopt(el); if (how === "all") open(el, true); else if (how === "typed") open(el, false); },
  open: el => open(el, true), close, get isOpen() { return !!pop; }
};
})(window.WX);
