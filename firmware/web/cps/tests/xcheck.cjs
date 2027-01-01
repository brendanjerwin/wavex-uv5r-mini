// node tests/xcheck.cjs [path-to-chx]: the tool's record code against Open UV-5R Mini's channels.c / settings.c built
// on this PC (tests/xcheck/chx.c; built from the firmware tree into /tmp, run with no network: unshare -rn)
const { spawn } = require("child_process");
const WX = require("./load.cjs")(["mini"]);
const BIN = process.argv[2] || "/tmp/cmx/chx";
let pass = 0, fail = 0, seed = 777;
const ok = (c, m) => { if (c) pass++; else if (fail++ < 15) console.log("FAIL", m); };
const rnd = n => { seed = (seed * 1103515245 + 12345) >>> 0; return seed % n; };
const hex = b => Array.from(b, x => x.toString(16).padStart(2, "0")).join("");
const unhex = s => Uint8Array.from(s.match(/../g).map(h => parseInt(h, 16)));
function bcdByte() { return rnd(5) ? (rnd(10) << 4 | rnd(10)) : rnd(256); }
function randRec() {
  const r = new Uint8Array(32).map(() => rnd(256));
  if (rnd(6)) for (let i = 0; i < 8; i++) r[i] = bcdByte();
  if (!rnd(5)) r.fill(0xFF, 4, 8);
  if (!rnd(7)) r.fill(0, 4, 8);
  if (!rnd(3)) r[19] = (0x5A ^ ((r[16] + r[17] + r[18]) & 255)) & 255;
  if (rnd(2)) { const n = rnd(13); for (let i = 0; i < 12; i++) r[20 + i] = i < n ? 32 + rnd(95) : 0; }
  if (!rnd(8)) r[0] = 0xFF;
  const tones = [0, 0xFFFF, 885, 1000, 2541, 1, 105, 106, 210, 211, 599, 3001, 12345];
  if (rnd(2)) { const t = tones[rnd(tones.length)]; r[8] = t & 255; r[9] = t >> 8; }
  return r;
}
function randVfo() {
  const r = new Uint8Array(32).map(() => rnd(256));
  if (rnd(6)) for (let i = 0; i < 8; i++) r[i] = rnd(10);
  if (rnd(4)) for (let i = 20; i < 27; i++) r[i] = rnd(10);
  if (rnd(2)) r[19] = rnd(12);
  if (rnd(2)) r[31] = 0xA0 | rnd(12);
  return r;
}
const cases = [], expect = [];
for (let k = 0; k < 3000; k++) {
  const r = randRec(); cases.push("D " + hex(r));
  const d = WX.chDecode(r);
  expect.push(d ? [d.rx / 10, d.tx / 10, d.rxTone, d.txTone, d.low ? 1 : 0, d.narrow ? 1 : 0, d.scan ? 1 : 0, d.pttId, d.ext.has ? 1 : 0, d.ext.has ? d.ext.mode : 0, d.ext.has ? d.ext.mod : 0, d.ext.has ? d.ext.modeIdx : 0, d.ext.has ? d.ext.step : 0, d.ext.has ? d.ext.squelch : 0].join(" ") + " |" + d.name + "|" : "null");
}
for (let k = 0; k < 3000; k++) {
  const old = randRec(), od = WX.chDecode(old);
  const name = Array.from({ length: rnd(13) }, () => String.fromCharCode(33 + rnd(94))).join("");
  const ch = { rx: (1 + rnd(99999998)) * 10, tx: rnd(4) ? (1 + rnd(99999998)) * 10 : 0, rxTone: [0, 885, 1000, 1, 106, 210][rnd(6)], txTone: [0, 670, 2541, 5, 150][rnd(5)], low: !!rnd(2), narrow: !!rnd(2), scan: !!rnd(2), pttId: rnd(4), ext: od ? od.ext : { has: false }, name };
  cases.push(["E", hex(old), ch.rx / 10, ch.tx / 10, ch.rxTone, ch.txTone, +ch.low, +ch.narrow, +ch.scan, ch.pttId, name ? hex(new TextEncoder().encode(name)) : "-"].join(" "));
  expect.push(hex(WX.chEncode(ch, old)));
}
for (let k = 0; k < 2000; k++) {
  const r = randVfo(), d = WX.vfoDecode(r); cases.push("V " + hex(r));
  expect.push(d ? [d.freq / 10, d.offset / 10, d.shift, d.rxTone, d.txTone, d.low ? 1 : 0, d.narrow ? 1 : 0, d.step, d.squelch == null ? 255 : d.squelch].join(" ") : "null");
}
for (let k = 0; k < 2000; k++) {
  const base = randVfo(), v = { freq: (1 + rnd(99999998)) * 10, offset: rnd(9999999) * 100, shift: [0, 1, -1][rnd(3)], rxTone: [0, 885, 2, 107][rnd(4)], txTone: [0, 1000, 210][rnd(3)], low: !!rnd(2), narrow: !!rnd(2), step: rnd(9), squelch: rnd(3) ? rnd(10) : null };
  cases.push(["W", hex(base), v.freq / 10, v.offset / 10, v.shift, v.rxTone, v.txTone, +v.low, +v.narrow, v.step, v.squelch == null ? 255 : v.squelch].join(" "));
  expect.push(hex(WX.vfoEncode(v, base)));
}
const p = spawn("unshare", ["-rn", BIN], { stdio: ["pipe", "pipe", "inherit"] });
let out = "";
p.stdout.on("data", d => { out += d; });
p.on("close", code => {
  const lines = out.split("\n").filter(l => l.length);
  ok(code === 0 && lines.length === cases.length, "ran all " + cases.length + " (got " + lines.length + ", exit " + code + ")");
  lines.forEach((l, i) => ok(l === expect[i], cases[i].slice(0, 80) + "\n  C:  " + l + "\n  JS: " + expect[i]));
  console.log(`xcheck against Open's channels.c / settings.c: ${pass} passed, ${fail} failed`);
  process.exit(fail ? 1 : 0);
});
p.stdin.end(cases.join("\n") + "\n");
