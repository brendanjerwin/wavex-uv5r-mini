// SPDX-License-Identifier: GPL-3.0-or-later
// WaveX Mini CPS, wavexradio.com
// presets: ready channel lists. Generic ones only (the US GMRS channel plan, NOAA weather radio, US ham calling and
// simplex frequencies); nothing local.
(function (WX) {
"use strict";
const MHz = v => Math.round(v * 1e6);
const ch = (name, rx, o = {}) => Object.assign({ rx: MHz(rx), tx: MHz(rx), rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, pttId: 0, ext: { has: false }, name }, o);
function gmrs() {
  const out = [];
  for (let n = 1; n <= 7; n++) out.push(ch("GMRS " + n, 462.5625 + 0.025 * (n - 1)));
  // 8-14: 467 MHz interstitial channels, 12.5 kHz; WaveX keeps them receive only (FCC 95.1767: 0.5 W ERP there)
  for (let n = 8; n <= 14; n++) out.push(ch("GMRS " + n, 467.5625 + 0.025 * (n - 8), { tx: 0, narrow: true }));
  for (let n = 15; n <= 22; n++) out.push(ch("GMRS " + n, 462.550 + 0.025 * (n - 15)));
  for (let n = 15; n <= 22; n++) out.push(ch("GMRS " + n + "R", 462.550 + 0.025 * (n - 15), { tx: MHz(467.550 + 0.025 * (n - 15)) }));
  return out;
}
function noaa() {
  return [162.550, 162.400, 162.475, 162.425, 162.450, 162.500, 162.525].map((f, i) => ch("NOAA " + (i + 1), f, { tx: 0 }));
}
function ham() {
  return [ch("2M CALL", 146.520)].concat([146.550, 146.580, 147.420, 147.450, 147.480, 147.510, 147.540].map(f => ch("2M " + f.toFixed(3), f)),
    [ch("70CM CALL", 446.000)], [446.025, 446.050, 446.075, 446.100].map(f => ch("70CM " + f.toFixed(3), f)));
}
// FRS shares the 22 frequencies with GMRS (12.5 kHz wide there); this radio isn't an FRS radio, so they come in to listen
function frs() {
  const out = []; for (let n = 1; n <= 7; n++) out.push(ch("FRS " + n, 462.5625 + 0.025 * (n - 1), { tx: 0, narrow: true }));
  for (let n = 8; n <= 14; n++) out.push(ch("FRS " + n, 467.5625 + 0.025 * (n - 8), { tx: 0, narrow: true }));
  for (let n = 15; n <= 22; n++) out.push(ch("FRS " + n, 462.550 + 0.025 * (n - 15), { tx: 0, narrow: true }));
  return out;
}
function murs() { return [[151.820, 1], [151.880, 1], [151.940, 1], [154.570, 0], [154.600, 0]].map(([f, n], i) => ch("MURS " + (i + 1), f, { tx: 0, narrow: !!n })); }
const PACKS = [
  { id: "gmrs", zone: "GMRS", title: "GMRS 1-22 and repeaters 15R-22R", lead: "The 22 GMRS channels and the 8 repeater pairs (+5 MHz). Channels 8-14 come in receive only: WaveX doesn't transmit on them. GMRS needs an FCC licence.", list: gmrs },
  { id: "noaa", zone: "NOAA", title: "NOAA weather 1-7", lead: "The seven NOAA Weather Radio channels, receive only.", list: noaa },
  { id: "frs", zone: "FRS", title: "FRS 1-22", lead: "The little walkie-talkies' channels, receive only here (they share GMRS's frequencies: use the GMRS list to talk with a GMRS licence).", list: frs },
  { id: "murs", zone: "MURS", title: "MURS 1-5", lead: "The five MURS channels around 151 and 154 MHz, receive only: this radio isn't certified for MURS.", list: murs },
  { id: "ham", zone: "HAM CALLING", title: "Ham calling and simplex", lead: "2 m: 146.520 and the usual simplex frequencies; 70 cm: 446.000 and four more. Needs an amateur licence to transmit.", list: ham },
];
function demo() {
  return [ch("2M CALL", 146.520), ch("DEMO RPT", 147.000, { tx: MHz(147.600), txTone: 1000, low: true }), ch("70CM CALL", 446.000),
    ch("DEMO RPT 70", 444.000, { tx: MHz(449.000), txTone: 1000, rxTone: 1000 }), ch("GMRS 1", 462.5625), ch("GMRS 15R", 462.550, { tx: MHz(467.550), txTone: 1413 }),
    ch("NOAA 1", 162.550, { tx: 0 }), ch("DEMO DCS", 446.075, { txTone: 1, rxTone: 1, narrow: true })];
}
Object.assign(WX, { presets: { PACKS, gmrs, noaa, ham, frs, murs, demo } });
})(typeof window !== "undefined" ? (window.WX = window.WX || {}) : (globalThis.WX = globalThis.WX || {}));
