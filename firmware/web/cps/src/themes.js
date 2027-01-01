// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// themes: the five colours of a look (RGB565, 0 = as built), the ready-made ones (the radio's own twelve, from look.c by
// build.py as WX.FW.themes, and more), whether they can be read, and a look as a short code to give to a friend.
(function (WX) {
"use strict";
const KEYS = ["th_accent", "th_bg", "th_card", "th_text", "th_dim"], c = (r, g, b) => WX.pics.to565(r, g, b),
  BUILT = { th_accent: c(10, 132, 255), th_bg: 0, th_card: c(46, 46, 50), th_text: 0xFFFF, th_dim: c(184, 184, 190) };   // wx.h C_*
const MORE = [
  ["Neon", c(57, 255, 20), c(6, 6, 18), c(44, 36, 84), c(255, 255, 255), c(170, 200, 255)],
  ["Ice", c(120, 210, 255), c(18, 30, 48), c(58, 78, 108), c(255, 255, 255), c(196, 216, 238)],
  ["Coffee", c(230, 160, 90), c(28, 16, 10), c(84, 56, 40), c(255, 244, 228), c(222, 194, 166)],
  ["Lava", c(255, 120, 0), c(24, 6, 4), c(92, 32, 20), c(255, 240, 220), c(244, 176, 140)],
  ["High contrast", c(255, 230, 0), 0x0020, c(56, 56, 56), c(255, 255, 255), c(230, 230, 230)],
];
const list = () => ((WX.FW && WX.FW.themes) || [["WaveX", 0, 0, 0, 0, 0]]).concat(MORE);
const of = gx => KEYS.map(k => WX.ext.gx.get(gx, k));
const real = v => v.map((x, i) => x || BUILT[KEYS[i]]);                       // 0 is "as built"
function nameOf(gx) { const v = of(gx), t = list().find(t => v.every((x, i) => x === t[i + 1])); return t ? t[0] : "your own"; }
function lum(c565) { const [r, g, b] = WX.pics.from565(c565).map(v => { v /= 255; return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; }); return 0.2126 * r + 0.7152 * g + 0.0722 * b; }
function contrast(a, b) { const x = lum(a), y = lum(b); return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05); }
/** [{ what, ratio, need, ok }] */
function check(v0) {
  const [ac, bg, card, tx, dim] = real(v0), one = (what, a, b, need) => { const r = contrast(a, b); return { what, ratio: r, need, ok: r >= need }; };
  return [one("Text on the cards", tx, card, 4.5), one("Text on the background", tx, bg, 4.5), one("Second text on the cards", dim, card, 3), one("Accent on the cards", ac, card, 1.5)];
}
/** the text colours moved to black or white until they can be read */
function fix(v0) {
  const v = real(v0), toward = (x, y, need, b1, b2) => { const [r, g, b] = WX.pics.from565(x); for (let k = 0; k <= 20; k++) { const m = WX.pics.to565(...[r, g, b].map(q => Math.round(q + (y - q) * k / 20))) || 0x0020; if (contrast(m, b1) >= need && (!b2 || contrast(m, b2) >= need)) return m; } return y ? 0xFFFF : 0x0020; };
  const light = lum(v[2]) < 0.18, to = light ? 255 : 0;
  if (contrast(light ? 0xFFFF : 0x0020, v[1]) < 4.5) v[1] = v[2];            // background and cards on two sides: no text fits both
  v[3] = toward(v[3], to, 4.5, v[2], v[1]); v[4] = toward(v[4], to, 3, v[2]); v[0] = toward(v[0], to, 1.5, v[2]);
  return v;
}
// ---- a look as a code: WX-, then base32 of: version, 5 colours, home style, home items, a check byte ----
const B32 = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
function toCode(gx) {
  const G = WX.ext.gx, b = [1]; for (const x of of(gx)) b.push(x >> 8, x & 255); b.push(G.get(gx, "home_style"), G.get(gx, "home_items"));
  b.push(b.reduce((s, x) => (s * 31 + x) & 255, 7));
  let bits = 0, n = 0, s = ""; for (const x of b) { bits = bits << 8 | x; n += 8; while (n >= 5) { s += B32[bits >> (n - 5) & 31]; n -= 5; } bits &= (1 << n) - 1; } if (n) s += B32[bits << (5 - n) & 31];
  return "WX-" + s.match(/.{1,6}/g).join("-");
}
function fromCode(t) {
  const s = String(t || "").toUpperCase().replace(/^\s*WX-/, "").replace(/[^A-Z0-9]/g, ""), b = []; let bits = 0, n = 0;
  for (const ch of s) { const v = B32.indexOf(ch); if (v < 0) throw new Error("That isn't a WaveX look code."); bits = bits << 5 | v; n += 5; if (n >= 8) { b.push(bits >> (n - 8) & 255); n -= 8; bits &= (1 << n) - 1; } }
  if (b.length !== 14 || b[0] !== 1 || b.slice(0, 13).reduce((a, x) => (a * 31 + x) & 255, 7) !== b[13] || b[11] > 3) throw new Error("That code isn't whole: copy all of it (WX- and 23 letters and digits).");
  return { colours: [0, 1, 2, 3, 4].map(i => b[1 + 2 * i] << 8 | b[2 + 2 * i]), home_style: b[11], home_items: b[12] };
}
Object.assign(WX, { themes: { KEYS, list, of, real, nameOf, contrast, check, fix, toCode, fromCode } });
})(typeof window !== "undefined" ? (window.WX = window.WX || {}) : (globalThis.WX = globalThis.WX || {}));
