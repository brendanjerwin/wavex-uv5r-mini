// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com (from the WaveX Channel Manager for the DM-32)
// grid: a table editor that draws only the rows in view (thousands of rows stay quick), with a cell cursor, row
// selection, keyboard editing and an editor laid over the cell. Mini: the columns share the table's width (a column's w
// is its share), so the table never scrolls sideways
(function (WX) {
"use strict";
const esc = v => String(v == null ? "" : v).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
WX.esc = esc;

class Grid {
  // o: { columns: [{key, title, w, type: "text"|"select"|"check"|"ro", align, sticky, tip}], rowH, rows(): [], cell(row, col) -> {t, sub, na, cls, tip},
  //      editor(row, col) -> {value, options, max, list, hint} | null (with a message in .why), commit(rowIdxs, col, value), onSel(), onKey(e) -> handled,
  //      onSort(col), onDragStart(rows, e), empty(): html, after(row) -> where an edited row is now (a list kept sorted) }
  constructor(wrap, o) {
    this.wrap = wrap; this.o = o; this.rowH = o.rowH || 30; this.cur = { r: 0, c: 1 }; this.sel = new Set(); this.anchor = 0; this.rowsCache = [];
    Grid.all.push(this); wrap.classList.add("gridwrap"); wrap.tabIndex = 0;
    wrap.innerHTML = `<table class="grid"><colgroup></colgroup><thead><tr></tr></thead><tbody></tbody></table><div class="gempty" hidden></div>`;
    this.table = wrap.querySelector("table"); this.tbody = wrap.querySelector("tbody"); this.emptyEl = wrap.querySelector(".gempty");
    this.setColumns(o.columns);
    wrap.addEventListener("scroll", () => { if (!this.raf) this.raf = requestAnimationFrame(() => { this.raf = 0; this.draw(); this.placeEditor(); }); });
    wrap.addEventListener("keydown", e => this.key(e));
    this.tbody.addEventListener("mousedown", e => this.mouse(e));
    this.tbody.addEventListener("dblclick", e => { const td = e.target.closest("td"); if (td && !e.target.closest(".ged") && !this.editing) this.edit(null, null, "mouse"); });
    this.table.querySelector("thead").addEventListener("click", e => { const th = e.target.closest("th"); if (th && th.dataset.c && this.o.onSort) this.o.onSort(this.cols[+th.dataset.c]); });
    if (o.onDragStart) {
      this.tbody.addEventListener("dragstart", e => { const tr = e.target.closest("tr[data-r]"); if (!tr) return; const r = +tr.dataset.r; if (!this.sel.has(r)) this.select([r], r); this.o.onDragStart([...this.sel].sort((a, b) => a - b), e); });
    }
    new ResizeObserver(() => this.draw()).observe(wrap);
  }
  setColumns(cols) {
    this.cols = cols;
    const total = cols.reduce((n, c) => n + c.w, 0);
    this.table.querySelector("colgroup").innerHTML = cols.map(c => `<col style="width:${(100 * c.w / total).toFixed(3)}%">`).join("");
    this.table.style.width = "100%";
    this.table.querySelector("thead tr").innerHTML = cols.map((c, i) => `<th data-c="${i}" class="${c.align || ""}" title="${esc(c.tip || (this.o.onSort && c.key !== "num" ? "Sort by " + c.title : ""))}">${esc(c.title)}</th>`).join("");
    if (this.cur.c >= cols.length) this.cur.c = cols.length - 1;
  }
  get rows() { return this.rowsCache; }
  refresh() { this.rowsCache = this.o.rows(); if (this.cur.r >= this.rowsCache.length) this.cur.r = Math.max(0, this.rowsCache.length - 1); for (const r of [...this.sel]) if (r >= this.rowsCache.length) this.sel.delete(r); this.draw(); }
  draw() {
    const n = this.rowsCache.length, h = this.rowH, top = this.wrap.scrollTop, vh = this.wrap.clientHeight || 600;
    const first = Math.max(0, Math.floor(top / h) - 6), last = Math.min(n, Math.ceil((top + vh) / h) + 6);
    this.first = first; this.last = last;
    let html = `<tr class="sp" style="height:${first * h}px"><td colspan="${this.cols.length}"></td></tr>`;
    for (let r = first; r < last; r++) html += this.rowHtml(r);
    html += `<tr class="sp" style="height:${Math.max(0, (n - last) * h)}px"><td colspan="${this.cols.length}"></td></tr>`;
    this.tbody.innerHTML = html;
    this.emptyEl.hidden = n > 0; if (!n && this.o.empty) this.emptyEl.innerHTML = this.o.empty();
  }
  rowHtml(r) {
    const row = this.rowsCache[r], sel = this.sel.has(r), curRow = this.cur.r === r && this.focused();
    let s = `<tr data-r="${r}" class="${sel ? "sel" : ""} ${this.o.rowCls ? this.o.rowCls(row, r) : ""}"${this.o.onDragStart ? ' draggable="true"' : ""}>`;
    this.cols.forEach((c, ci) => {
      const v = this.o.cell(row, c, r) || {};
      const cls = ["c-" + c.key, c.align || "", v.na ? "na" : "", v.cls || "", this.cur.r === r && this.cur.c === ci ? "cur" : ""].join(" ");
      s += `<td class="${cls}"${v.tip ? ` title="${esc(v.tip)}"` : ""}>${v.html != null ? v.html : esc(v.t)}${v.sub ? ` <small>${esc(v.sub)}</small>` : ""}</td>`;
    });
    return s + "</tr>";
  }
  focused() { return document.activeElement === this.wrap || this.wrap.contains(document.activeElement); }
  redrawRow(r) { const tr = this.tbody.querySelector(`tr[data-r="${r}"]`); if (tr) tr.outerHTML = this.rowHtml(r); }
  // ---- selection and cursor ----
  select(rows, anchor) { this.sel = new Set(rows); if (anchor != null) this.anchor = anchor; this.draw(); if (this.o.onSel) this.o.onSel(); }
  selected() { const s = [...this.sel].filter(r => r < this.rowsCache.length).sort((a, b) => a - b); return s.length ? s : this.rowsCache.length ? [this.cur.r] : []; }
  moveTo(r, c, extend, keepSel) {
    const n = this.rowsCache.length; if (!n) return;
    r = Math.max(0, Math.min(n - 1, r)); c = Math.max(1, Math.min(this.cols.length - 1, c == null ? this.cur.c : c));
    this.cur = { r, c };
    if (extend) { const a = Math.min(this.anchor, r), b = Math.max(this.anchor, r); this.sel = new Set(); for (let i = a; i <= b; i++) this.sel.add(i); }
    else if (!keepSel) { this.sel = new Set([r]); this.anchor = r; }
    this.scrollInto(r); this.draw(); if (this.o.onSel) this.o.onSel();
  }
  scrollInto(r) {
    const h = this.rowH, head = this.table.tHead.offsetHeight, w = this.wrap;
    const y = r * h; if (y < w.scrollTop) w.scrollTop = y; else if (y + h > w.scrollTop + w.clientHeight - head) w.scrollTop = y + h - w.clientHeight + head + 2;
  }
  mouse(e) {
    if (e.target.closest(".ged")) return;
    const td = e.target.closest("td"), tr = e.target.closest("tr[data-r]"); if (!td || !tr) return;
    const r = +tr.dataset.r, c = td.cellIndex;
    if (this.editing) this.commitEdit();
    if (e.shiftKey) { e.preventDefault(); this.cur = { r, c: Math.max(1, c) }; const a = Math.min(this.anchor, r), b = Math.max(this.anchor, r); this.sel = new Set(); for (let i = a; i <= b; i++) this.sel.add(i); }
    else if (e.ctrlKey || e.metaKey) { this.cur = { r, c: Math.max(1, c) }; if (this.sel.has(r)) this.sel.delete(r); else this.sel.add(r); this.anchor = r; }
    else {
      this.cur = { r, c: Math.max(1, c) };
      if (!(this.sel.has(r) && c === 0)) { this.sel = new Set([r]); this.anchor = r; }
      const col = this.cols[c];
      if (col && col.type === "check" && e.button === 0 && e.target.closest(".chk")) { setTimeout(() => this.toggle(), 0); }
    }
    this.wrap.focus({ preventScroll: true }); this.draw(); if (this.o.onSel) this.o.onSel();
    // 1.3.1: a double click edits the cell. The rows are drawn again on each press, so the browser never sends its
    // dblclick (the pressed cell is gone by the release): the second press is the double click
    const col = this.cols[this.cur.c];
    if (e.detail === 2 && e.button === 0 && !e.shiftKey && !e.ctrlKey && !e.metaKey && !e.altKey && col && col.type !== "check") { e.preventDefault(); this.edit(null, null, "mouse"); }
  }
  toggle() {
    const col = this.cols[this.cur.c], row = this.rowsCache[this.cur.r]; if (!col || col.type !== "check" || row == null) return;
    const ed = this.o.editor(row, col); if (!ed) return;
    const rows = this.sel.has(this.cur.r) ? this.selected() : [this.cur.r];
    this.o.commit(rows, col, !ed.value);
  }
  // ---- keys ----
  key(e) {
    if (this.editing) return;
    const k = e.key, ctrl = e.ctrlKey || e.metaKey, n = this.rowsCache.length, page = Math.max(1, Math.floor(this.wrap.clientHeight / this.rowH) - 2);
    if (this.o.onKey && this.o.onKey(e)) { e.preventDefault(); return; }
    const mv = r => { e.preventDefault(); this.moveTo(r, null, e.shiftKey); };
    switch (k) {
      case "ArrowDown": return mv(this.cur.r + 1);
      case "ArrowUp": return mv(this.cur.r - 1);
      case "ArrowLeft": e.preventDefault(); return this.moveTo(this.cur.r, this.cur.c - 1, false, true);
      case "ArrowRight": e.preventDefault(); return this.moveTo(this.cur.r, this.cur.c + 1, false, true);
      case "PageDown": return mv(this.cur.r + page);
      case "PageUp": return mv(this.cur.r - page);
      case "Home": e.preventDefault(); return ctrl ? this.moveTo(0, this.cur.c, e.shiftKey) : this.moveTo(this.cur.r, 1, false, true);
      case "End": e.preventDefault(); return ctrl ? this.moveTo(n - 1, this.cur.c, e.shiftKey) : this.moveTo(this.cur.r, this.cols.length - 1, false, true);
      case "Tab": if (!n) return; e.preventDefault(); return this.moveTo(this.cur.r, this.cur.c + (e.shiftKey ? -1 : 1), false, true);
      case "Enter": case "F2": if (!n) return; e.preventDefault(); return this.edit();
      case " ": if (!n) return; e.preventDefault(); if (this.cols[this.cur.c].type === "check") return this.toggle(); return this.edit();
      case "Escape": if (this.sel.size > 1) { e.preventDefault(); this.select([this.cur.r], this.cur.r); } return;
    }
    if (ctrl && (k === "a" || k === "A")) { e.preventDefault(); this.select(this.rowsCache.map((x, i) => i), 0); return; }
    if (!ctrl && !e.altKey && k.length === 1 && n) {	// typing starts an edit with that character
      const col = this.cols[this.cur.c];
      if (col.type === "text") { e.preventDefault(); this.edit(k); }
      else if (col.type === "select") { e.preventDefault(); this.edit(null, k); }
    }
    if (!ctrl && k === "Backspace" && n && this.cols[this.cur.c].type === "text") { e.preventDefault(); this.edit(""); }
  }
  // ---- the cell editor ----
  // how (1.3.1): "mouse" a double click (a cell with a list shows it whole), "retry" back after a value that wasn't taken
  edit(text, typed, how) {
    const row = this.rowsCache[this.cur.r], col = this.cols[this.cur.c]; if (row == null || !col) return;
    if (col.type === "check") return this.toggle();
    if (col.type === "ro" || col.key === "num") { if (this.o.why) this.o.why(row, col); return; }
    const ed = this.o.editor(row, col);
    if (!ed) { if (this.o.why) this.o.why(row, col); return; }
    const rows = this.sel.has(this.cur.r) && this.sel.size > 1 ? this.selected() : [this.cur.r];
    let el;
    if (col.type === "select") {
      el = document.createElement("select"); el.size = Math.max(2, Math.min(12, ed.options.length)); el.className = "ged lb";
      el.innerHTML = ed.options.map(o => `<option value="${esc(o.v)}"${String(o.v) === String(ed.value) ? " selected" : ""}>${esc(o.label)}</option>`).join("");
      if (typed) { const i = ed.options.findIndex(o => String(o.label).toLowerCase().startsWith(typed.toLowerCase())); if (i >= 0) el.selectedIndex = i; }
      el.addEventListener("keydown", e => { if (e.key === "Enter" || e.key === "Tab") { e.preventDefault(); e.stopPropagation(); this.commitEdit(e.key === "Tab" ? (e.shiftKey ? -1 : 1) : 0); } else if (e.key === "Escape") { e.preventDefault(); e.stopPropagation(); this.cancelEdit(); } });
      el.addEventListener("click", e => { if (e.target.tagName === "OPTION") this.commitEdit(); });
    } else {
      el = document.createElement("input"); el.type = "text"; el.className = "ged"; el.spellcheck = false; el.autocomplete = "off";
      if (ed.max) el.maxLength = ed.max; if (ed.list) el.setAttribute("list", ed.list); if (ed.hint) el.placeholder = ed.hint;
      el.value = text != null ? text : ed.value;
      el.addEventListener("keydown", e => {
        if (e.key === "Enter") { e.preventDefault(); e.stopPropagation(); this.commitEdit(0, e.shiftKey ? -1 : 1); }
        else if (e.key === "Tab") { e.preventDefault(); e.stopPropagation(); this.commitEdit(e.shiftKey ? -1 : 1); }
        else if (e.key === "Escape") { e.preventDefault(); e.stopPropagation(); this.cancelEdit(); }
        else if ((e.key === "ArrowUp" || e.key === "ArrowDown") && !el.getAttribute("list")) { e.preventDefault(); e.stopPropagation(); this.commitEdit(0, e.key === "ArrowUp" ? -1 : 1); }
      });
      el.addEventListener("wxpick", e => { if (this.editing && this.editing.el === el) { e.preventDefault(); this.commitEdit(); } });	// 1.3.1: picked from its list: in, as Enter, staying on the cell
    }
    el.addEventListener("blur", () => setTimeout(() => { if (this.editing && this.editing.el === el && document.activeElement !== el) { if (col.type === "select") this.cancelEdit(true); else this.commitEdit(0, 0, true); } }, 0));
    this.editing = { el, rows, col, r: this.cur.r, c: this.cur.c, start: String(ed.value == null ? "" : ed.value) };
    this.wrap.appendChild(el); this.placeEditor();
    el.focus(); if (el.tagName === "INPUT") { if (text != null) el.setSelectionRange(el.value.length, el.value.length); else el.select(); }
    if (ed.list && el.tagName === "INPUT" && WX.pick) WX.pick.start(el, how === "mouse" ? "all" : how !== "retry" && text ? "typed" : "");	// 1.3.1: its list (pick.js)
  }
  placeEditor() {
    const E = this.editing; if (!E) return;
    const tr = this.tbody.querySelector(`tr[data-r="${E.r}"]`), td = tr && tr.cells[E.c];
    if (!td) { E.el.style.visibility = "hidden"; return; }
    const w = this.wrap.getBoundingClientRect(), b = td.getBoundingClientRect();
    E.el.style.visibility = ""; E.el.style.left = (b.left - w.left + this.wrap.scrollLeft) + "px"; E.el.style.top = (b.top - w.top + this.wrap.scrollTop) + "px";
    E.el.style.minWidth = b.width + "px"; if (E.el.tagName === "INPUT") { E.el.style.width = Math.max(b.width, 90) + "px"; E.el.style.height = b.height + "px"; }
  }
  commitEdit(dc = 0, dr = 0, blurred) {
    const E = this.editing; if (!E) return;
    this.editing = null;
    const v = E.el.value; E.el.remove();
    let ok = true;
    try { this.o.commit(E.rows, E.col, v); } catch (err) { ok = false; if (this.o.error) this.o.error(err.message); }
    if (!blurred) this.wrap.focus({ preventScroll: true });
    if (!ok && !blurred) { this.cur = { r: E.r, c: E.c }; this.draw(); return this.edit(v, null, "retry"); }
    const r = ok && this.o.after ? this.o.after(E.r) : E.r;	// (1.7: a list kept in order, the DMR contacts: where the row went)
    if (dc || dr) this.moveTo(r + dr, E.c + dc, false, dc !== 0); else if (r !== E.r) this.moveTo(r, E.c); else this.draw();
  }
  cancelEdit(blurred) { const E = this.editing; if (!E) return; this.editing = null; E.el.remove(); if (!blurred) this.wrap.focus({ preventScroll: true }); this.draw(); }
  // 1.3.1: before a save, an export or a write: a cell being edited goes in (as Enter, staying on it); one opened and
  // not changed just closes
  flush() { const E = this.editing; if (!E) return; if (E.el.value === E.start) this.cancelEdit(); else this.commitEdit(); }
}
Grid.all = [];	// (every table: flushEdits)
WX.Grid = Grid;
})(typeof window !== "undefined" ? (window.WX = window.WX || {}) : (globalThis.WX = globalThis.WX || {}));
