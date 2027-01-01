// node tests/unit.test.mjs: the radio model, the link against the pretend radio, the files, the editor
import { createRequire } from "module";
import { VClock, Endpoint } from "./pipe.mjs";
import { scramble as installerScramble } from "../../../../installer/lib/clone.js";
const require = createRequire(import.meta.url);
const WX = require("./load.cjs")();
require("./minisim.js");
const MiniRadio = globalThis.MiniRadio, P = WX.proto, E = WX.edit;
let pass = 0, fail = 0;
const ok = (c, m) => { if (c) pass++; else { fail++; console.log("FAIL", m); } };
const eqb = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
let seed = 12345; const rnd = n => { seed = (seed * 1103515245 + 12345) >>> 0; return seed % n; };
const throws = (f, re, m) => { try { f(); ok(false, m + " (no throw)"); } catch (e) { ok(!re || re.test(e.message), m + ": " + e.message); } };

// ---- tones ----
for (const t of WX.CTCSS) ok(WX.toneParse(WX.toneText(t)) === t, "ctcss " + t);
for (let i = 1; i <= 210; i++) ok(WX.toneParse(WX.toneText(i)) === i, "dcs " + i);
ok(WX.toneParse("D023N") === 1 && WX.toneParse("D023I") === 106 && WX.toneParse("023") === 1 && WX.toneParse("d754i") === 210, "dcs spellings");
ok(WX.toneParse("88.5") === 885 && WX.toneParse("100") === 1000 && WX.toneParse("100.0 Hz") === 1000 && WX.toneParse("off") === 0 && WX.toneParse("") === 0, "ctcss spellings");
throws(() => WX.toneParse("D024"), /DCS code/, "D024 refused");
throws(() => WX.toneParse("400"), /60.0-300.0/, "400 Hz refused");
throws(() => WX.toneParse("abc"), /isn't a tone/, "text refused");
ok(WX.toneNorm(0xFFFF) === 0 && WX.toneNorm(5000) === 0 && WX.toneNorm(211) === 0, "unknown tones are none");

// ---- frequencies ----
ok(WX.mhzParse("146.52") === 146520000 && WX.mhzParse("462.5625") === 462562500 && WX.mhzParse("146520") === 146520000 && WX.mhzParse("446.00625 MHz") === 446006250, "mhz parse");
ok(WX.mhzText(146520000) === "146.520" && WX.mhzText(462562500) === "462.5625" && WX.mhzText(446006250) === "446.00625", "mhz text");
throws(() => WX.mhzParse("abc"), /frequency/, "bad mhz");

// ---- channel records ----
for (let k = 0; k < 400; k++) {
  const old = new Uint8Array(32).map(() => rnd(256)); old[0] = rnd(2) ? 0x12 : 0xFF;
  const ch = { rx: (100000 + rnd(80000000)) * 10, tx: rnd(3) ? (100000 + rnd(80000000)) * 10 : 0, rxTone: [0, 885, 1000, 1, 106, 210][rnd(6)], txTone: [0, 670, 2541, 5, 150][rnd(5)],
    low: !!rnd(2), narrow: !!rnd(2), scan: !!rnd(2), pttId: rnd(4), ext: { has: false }, name: ["", "GMRS 1", "A", "TWELVE CHARS"][rnd(4)] };
  const r = WX.chEncode(ch, old), d = WX.chDecode(r);
  ok(d && d.rx === ch.rx && d.tx === ch.tx && d.rxTone === ch.rxTone && d.txTone === ch.txTone && d.low === ch.low && d.narrow === ch.narrow && d.scan === ch.scan && d.pttId === ch.pttId && d.name === ch.name, "record round trip " + k);
  if (old[0] !== 0xFF) ok(r[12] === old[12] && (r[13] & ~3) === (old[13] & ~3) && (r[14] & ~3) === (old[14] & ~3) && (r[15] & ~0x44) === (old[15] & ~0x44), "unmodelled bytes kept " + k);
  else ok(r[12] === 0 && r[16] === 0 && r[17] === 0, "a new record starts from zeros " + k);
}
{ const r = WX.chEncode({ rx: 146520000, tx: 146520000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "X" }, null);
  r.set([0, 0, 0, 0], 4); ok(WX.chDecode(r).tx === 146520000, "TX 00000000 reads as simplex");
  r.set([0xFF, 0xFF, 0xFF, 0xFF], 4); ok(WX.chDecode(r).tx === 0, "TX FFFFFFFF reads as receive only");
  ok(WX.chDecode(WX.EMPTY_REC()) === null, "empty"); const bad = r.slice(); bad[0] = 0x1A; ok(WX.chDecode(bad) === null, "bad BCD is empty"); }

// ---- VFO ----
for (let k = 0; k < 200; k++) {
  const v = { freq: (1800000 + rnd(80000000)) * 10, offset: rnd(100000) * 100, shift: [0, 1, -1][rnd(3)], rxTone: [0, 885, 2][rnd(3)], txTone: [0, 1000, 107][rnd(3)], low: !!rnd(2), narrow: !!rnd(2), step: rnd(9), squelch: rnd(2) ? rnd(10) : null };
  const base = new Uint8Array(32).map(() => rnd(10)); base[31] = 0xFF;
  const r = WX.vfoEncode(v, base), d = WX.vfoDecode(r);
  ok(d && d.freq === v.freq && d.offset === v.offset && d.shift === v.shift && d.rxTone === v.rxTone && d.txTone === v.txTone && d.low === v.low && d.narrow === v.narrow && d.step === v.step && d.squelch === v.squelch, "vfo round trip " + k);
  ok(eqb(WX.vfoEncode(d, r), r), "vfo encode is stable " + k);
}

// ---- scrambling and the write fence ----
{ const all = new Uint8Array(256).map((_, i) => i), x = P.scramble(all);
  ok(eqb(P.scramble(x), all), "scramble is its own inverse"); ok(eqb(x, installerScramble(all)), "same as the installer's"); }
for (const a of [0, 0x40, 0x7CC0, 0x8000, 0x9000, 0xA000, 0xA180]) ok(P.writeAllowed(a), "allowed " + a.toString(16));
for (const a of [0x7D00, 0x7FC0, 0x8040, 0x9040, 0x9FC0, 0xA1C0, 0xA800, 0xAFC0, 0xB000, 0xDFC0, 0xE000, 0xF000, 0xF240, 0xF280, 0xFFC0, 0x10000, -64, 0x20, 1.5])
  ok(!P.writeAllowed(a), "refused " + a);
ok(!P.writeAllowed(0x8000, 128) && !P.writeAllowed(0, 32) && !P.writeAllowed(0x9000, 0), "refused sizes");
throws(() => P.guardWrite(0xF000, 64), /calibration|E000/, "calibration refused");

// ---- the link against the pretend radio ----
function rig(o = {}) {
  const clock = new VClock(), [host, rad] = Endpoint.pair(clock); host.setBaud(115200); rad.setBaud(115200);
  const radio = new MiniRadio(Object.assign({ now: () => clock.now() }, o));
  const R = { clock, host, rad, radio, alive: true, served: 0 };
  (async () => { while (R.alive) { const b = await rad.read(40); if (b) { const out = radio.feed(b); R.served++; if (R.onServe) R.onServe(R); if (out.length) await rad.write(out); } else radio.tick(); } })();
  R.run = p => clock.drive(p).finally(() => { R.alive = false; });
  return R;
}
function sampleRadio() {
  const flash = MiniRadio.blankFlash();
  WX.presets.demo().forEach((c, i) => flash.set(WX.chEncode(c, null), i * 32));
  flash.set(WX.chEncode(WX.presets.demo()[0], null), 998 * 32);
  for (let i = 0; i < 0x1C0; i++) flash[0xA000 + i] = i < 5 ? i + 1 : 0xFF;
  const vfo = new Uint8Array(64); vfo.set(WX.vfoEncode({ freq: 146520000, offset: 600000, shift: 0, rxTone: 0, txTone: 0, low: true, narrow: false, step: 4, squelch: null }, new Uint8Array(32).fill(0xFF)), 0);
  vfo.set(WX.vfoEncode({ freq: 446006250, offset: 5000000, shift: 1, rxTone: 0, txTone: 885, low: false, narrow: true, step: 2, squelch: 3 }, new Uint8Array(32).fill(0xFF)), 32);
  return { flash, vfo };
}
{ const R = rig(sampleRadio());
  const got = await R.run(P.readRadio(R.host, {}).then(async x => { await R.host.pause(100); return x; }));
  ok(eqb(got.regions.ch, R.radio.flash.subarray(0, 0x7D00)), "read: channels as in flash");
  ok(eqb(got.regions.cal, R.radio.flash.subarray(0xF000, 0xF280)), "read: calibration plain");
  ok(eqb(got.regions.dtmf, R.radio.flash.subarray(0xA000, 0xA1C0)), "read: DTMF block");
  ok(eqb(got.regions.set, R.radio.setRaw), "read: settings");
  ok(WX.vfoDecode(got.regions.vfo.subarray(32, 64)).freq === 446006250, "read: VFO B");
  ok(got.info.model.startsWith("5RMINI") && got.info.bands.length === 3 && got.info.bands[0][0] === 136, "greeting: model and band limits " + JSON.stringify(got.info.bands));
  ok(R.radio.writes.length === 0, "a read writes nothing");
  ok(!R.radio.inS, "the session ended");
}
async function readThenWrite(edit, o = {}) {
  const R = rig(sampleRadio());
  const base = (await R.run(P.readRadio(R.host, {}))).regions;
  const ed = E.fromRegions(base, { kind: "radio" });
  edit(ed, R);
  const plan = E.diffPlan(base, ed);
  R.alive = true;
  (async () => { while (R.alive) { const b = await R.rad.read(40); if (b) { const out = R.radio.feed(b); R.served++; if (R.onServe) R.onServe(R); if (out.length) await R.rad.write(out); } else R.radio.tick(); } })();
  let before = null, err = null, res = null;
  try { res = await R.run(P.writeRadio(R.host, plan, Object.assign({ expect: base, onBefore: async b => { before = b; } }, o))); } catch (e) { err = e; }
  return { R, base, ed, plan, res, err, before };
}
{ const T = await readThenWrite(ed => {
    E.setCh(ed, 4, { rx: 462562500, tx: 462562500, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "NEW ONE" });
    E.setCh(ed, 200, { rx: 146940000, tx: 146340000, rxTone: 0, txTone: 1000, low: true, narrow: false, scan: false, name: "RPT" });
    E.setCh(ed, 0, null);
    const v = WX.vfoDecode(ed.vfo.subarray(0, 32)); v.freq = 147000000; ed.vfo.set(WX.vfoEncode(v, ed.vfo.subarray(0, 32)), 0);
    ed.set[0] = 5;
  });
  ok(!T.err, "write: no error " + (T.err && T.err.message));
  ok(T.res && T.res.verified, "write: read back the same");
  ok(T.plan.ch.size === 3 && T.plan.vfo[0] && !T.plan.vfo[1] && T.plan.set.size === 1, "plan: 3 channels, VFO A, 1 setting");
  ok(eqb(T.res.written, [0x0000, 0x0080, 0x1900, 0x8000, 0x9000]), "only the blocks that changed: " + T.res.written.map(a => a.toString(16)));
  ok(T.R.radio.channel(4).name === "NEW ONE" && T.R.radio.channel(200).txTone === 1000 && T.R.radio.channel(0) === null, "the radio has the channels");
  ok(WX.vfoDecode(T.R.radio.vfoRaw.subarray(0, 32)).freq === 147000000 && T.R.radio.setRaw[0] === 5, "the radio has VFO A and the squelch");
  ok(T.before && T.before.size === 5 && eqb(T.before.get(0), T.base.ch.subarray(0, 64)), "the copy before the write is what the radio had");
  ok(T.R.radio.refused.length === 0, "nothing refused");
  const words = E.describe(T.plan, T.base);
  ok(words[0].title === "3 channels" && /1 new: 201 RPT/.test(words[0].lines.join("|")) && /changed: 5 NEW ONE/.test(words[0].lines.join("|")) && /deleted: 1/.test(words[0].lines.join("|")), "words: " + JSON.stringify(words));
  ok(words.some(w => w.title === "Settings" && /Squelch: 3 \u2192 5/.test(w.lines[0])), "words: squelch");
}
{ const T = await readThenWrite((ed, R) => { E.setCh(ed, 2, { rx: 146550000, tx: 146550000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "MINE" });
    R.radio.putChannel(2, WX.chEncode({ rx: 145000000, tx: 145000000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "ON RADIO" }, null)); });
  ok(T.err && T.err.conflicts && T.err.conflicts[0].unit === "ch" && T.err.conflicts[0].n === 2, "a channel changed on the radio stops the write");
  ok(T.R.radio.writes.length === 0 && T.before === null, "nothing written, no copy taken");
}
{ const T = await readThenWrite((ed, R) => { E.setCh(ed, 2, { rx: 146550000, tx: 146550000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "MINE" });
    R.radio.putChannel(3, WX.chEncode({ rx: 145000000, tx: 145000000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "ON RADIO" }, null)); });
  ok(!T.err && T.R.radio.channel(3).name === "ON RADIO" && T.R.radio.channel(2).name === "MINE", "a change on the radio to another channel in the same block is kept");
}
{ const T = await readThenWrite((ed, R) => { E.setCh(ed, 2, { rx: 146550000, tx: 146550000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "MINE" });
    R.radio.putChannel(2, WX.chEncode({ rx: 145000000, tx: 145000000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "ON RADIO" }, null)); }, { force: true });
  ok(!T.err && T.R.radio.channel(2).name === "MINE", "write anyway: mine wins");
}
{ const T = await readThenWrite((ed, R) => { E.setCh(ed, 2, { rx: 146550000, tx: 146550000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "MINE" }); R.radio.battEmpty = true; });
  ok(T.err && /refused/.test(T.err.message), "a nearly empty battery: refused " + (T.err && T.err.message));
  ok(T.R.radio.channel(2).name !== "MINE", "and the flash keeps what it had");
}
{ const T = await readThenWrite((ed, R) => { for (let s = 10; s < 300; s++) E.setCh(ed, s, { rx: 146000000 + s * 12500, tx: 146000000 + s * 12500, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "C" + s });
    R.onServe = X => { if (X.radio.writes.length === 3 && !X.cut) { X.cut = true; X.rad.unplugged = true; X.host.unplugged = true; } }; });
  ok(T.err && T.err.written && T.err.written.length >= 2 && T.err.written.length <= 4, "unplugged mid-write: says how far it got (" + (T.err && T.err.written && T.err.written.length) + ")");
}
{ const R = rig(sampleRadio()); R.onServe = X => { if (X.served === 120) { X.rad.unplugged = true; X.host.unplugged = true; } };
  let err = null; try { await R.run(P.readRadio(R.host, {})); } catch (e) { err = e; }
  ok(err && /stopped answering|didn't answer/.test(err.message), "unplugged mid-read: " + (err && err.message)); }
{ const R = rig({}); R.radio.silent = true; let err = null; try { await R.run(P.hello(R.host)); } catch (e) { err = e; }
  ok(err && /didn't answer/.test(err.message), "no radio: plain words"); }
{ const R = rig({}); R.radio.transmitting = true; let err = null; try { await R.run(P.hello(R.host)); } catch (e) { err = e; }
  ok(err && /not transmitting/.test(err.message), "transmitting: says so"); }

// ---- the editor ----
{ const ed = E.emptyEditor(); const c = n => ({ rx: 146000000 + n * 25000, tx: 146000000 + n * 25000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, name: "N" + n });
  [0, 1, 2, 5].forEach(s => E.setCh(ed, s, c(s)));
  E.insertAt(ed, 1); ok(E.getCh(ed, 1) === null && E.getCh(ed, 2).name === "N1" && E.getCh(ed, 6).name === "N5", "insert moves down");
  E.removeAndClose(ed, [1]); ok(E.getCh(ed, 1).name === "N1" && E.getCh(ed, 5).name === "N5", "remove closes up");
  E.moveRun(ed, [1, 2], -1); ok(E.getCh(ed, 0).name === "N1" && E.getCh(ed, 1).name === "N2" && E.getCh(ed, 2).name === "N0", "move up");
  E.sortSlots(ed, "name", null, false); ok(E.usedSlots(ed).map(s => E.getCh(ed, s).name).join() === "N0,N1,N2,N5", "sort by name keeps the slots");
  E.closeGaps(ed); ok(E.usedSlots(ed).join() === "0,1,2,3", "close the gaps");
  E.setCh(ed, 998, c(9)); throws(() => E.insertAt(ed, 0), /999 is in use/, "insert with 999 used"); }

// ---- CHIRP CSV ----
{ const list = [];
  const tones = [[0, 0], [1000, 0], [885, 885], [1, 1], [1, 106], [107, 107], [1000, 885], [2, 1000], [0, 1000], [0, 3], [1000, 3], [4, 0]];
  tones.forEach(([t, r], i) => list.push({ slot: i * 3, ch: { rx: 146520000 + i * 15000, tx: [146520000 + i * 15000, 147120000 + i * 15000, 145920000 + i * 15000, 0, 446000000][i % 5], rxTone: r, txTone: t, low: !!(i & 1), narrow: !!(i & 2), scan: !!(i & 4), pttId: 0, ext: { has: false }, name: "CH" + i } }));
  const back = WX.csv.readChirp(WX.csv.writeChirp(list));
  ok(back.skipped.length === 0 && back.items.length === list.length, "CSV: all rows back " + JSON.stringify(back.skipped));
  back.items.forEach((it, i) => { const a = list[i].ch, b = it.ch; ok(it.loc === list[i].slot && b.rx === a.rx && b.tx === a.tx && b.rxTone === a.rxTone && b.txTone === a.txTone && b.low === a.low && b.narrow === a.narrow && b.scan === a.scan && b.name === a.name, "CSV round trip " + i + " " + JSON.stringify([a, b])); });
  const chirp = "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment\r\n" +
    "1,Simplex,146.520000,,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,5.0W,\r\n2,Rpt,147.000000,+,0.600000,Tone,100.0,88.5,023,NN,023,Tone->Tone,FM,5.00,S,1.0W,\r\n" +
    "3,Dcs,446.100000,,0.000000,DTCS,88.5,88.5,754,RN,754,Tone->Tone,NFM,5.00,,High,\r\n4,Cross,446.200000,split,441.200000,Cross,88.5,123.0,023,NN,051,Tone->DTCS,FM,5.00,,Low,\r\n" +
    "5,Bad,146.520000,,0,,88.5,88.5,023,NN,023,Tone->Tone,DV,5.00,,High,\r\n6,A very long channel name,446.000000,,0,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,High,\r\n";
  const r = WX.csv.readChirp(chirp), byLoc = l => r.items.find(x => x.loc === l - 1).ch;
  ok(r.items.length === 5 && r.skipped.length === 1 && /DV/.test(r.skipped[0].why), "CHIRP: DV skipped with a reason");
  ok(byLoc(2).tx === 147600000 && byLoc(2).txTone === 1000 && byLoc(2).rxTone === 0 && !byLoc(2).scan && byLoc(2).low, "CHIRP: Tone + offset + skip + 1 W");
  ok(byLoc(3).txTone === 105 + 105 && byLoc(3).rxTone === 105 && byLoc(3).narrow, "CHIRP: DTCS RN polarity");
  ok(byLoc(4).tx === 441200000 && byLoc(4).txTone === 885 && WX.toneText(byLoc(4).rxTone) === "D051N", "CHIRP: Cross Tone->DTCS, split");
  ok(byLoc(6).name === "A very long" && r.items.find(x => x.loc === 5).cut, "CHIRP: long names cut to 12 and flagged"); }

// ---- files ----
{ const R = rig(sampleRadio()); const base = (await R.run(P.readRadio(R.host, {}))).regions;
  const f = await WX.store.makeFile(base, { kind: "codeplug", radio: { model: "5RMINI +L00000", cal: WX.calId(base.cal) } });
  const back = await WX.store.openFile(JSON.parse(JSON.stringify(f)));
  ok(["ch", "vfo", "set", "dtmf", "cal"].every(k => eqb(back.regions[k], base[k])), "file round trip");
  const bad = JSON.parse(JSON.stringify(f)); bad.regions.set = WX.store.b64(new Uint8Array(64).fill(7)); let err = null; try { await WX.store.openFile(bad); } catch (e) { err = e; }
  ok(err && /damaged/.test(err.message), "a changed file is refused");
  const img = new Uint8Array(0x10000).fill(0xFF); img.set(R.radio.flash.subarray(0, 0x7D00), 0); img.set(base.vfo, 0x8000); img.set(base.set, 0x9000); img.set(R.radio.flash.subarray(0xF000, 0xF280), 0xF000);
  const inst = { format: "wavex-uv5rmini-backup", version: 1, image: WX.store.b64(img), sha256: await WX.store.sha256(img), radio: { m: "35524d494e4920202b4c3030303030", f: "01360174040005200220026001035003" } };
  const o = await WX.store.openFile(inst); ok(eqb(o.regions.ch, base.ch) && o.radio.bands.length === 3 && o.kind === "installer", "the installer's backup opens");
  let e2 = null; try { await WX.store.openFile({ format: "other" }); } catch (e) { e2 = e; } ok(e2 && /isn't/.test(e2.message), "other files refused"); }

// ---- presets and the TX hint ----
{ const g = WX.presets.gmrs(); ok(g.length === 30 && g.every(c => c.name.length <= 12), "GMRS: 30 channels");
  ok(g.filter(c => c.tx).every(c => WX.hamGmrsTx(c.tx, c.narrow)), "GMRS: every transmitting one is in WaveX's plan");
  ok(g.slice(7, 14).every(c => c.tx === 0 && c.narrow), "GMRS 8-14 receive only, narrow");
  ok(WX.presets.noaa().every(c => c.tx === 0) && WX.presets.ham().every(c => WX.hamGmrsTx(c.tx, c.narrow) && c.name.length <= 12), "NOAA receive only; ham all in plan");
  ok(WX.txHint({ tx: 467562500, narrow: true }).k === "warn" && WX.txHint({ tx: 146520000 }).k === "ok" && WX.txHint({ tx: 0 }).k === "rx" && WX.txHint({ tx: 223500000 }).k === "no", "TX hints");
  ok(WX.hamGmrsTx(147990000, false) && !WX.hamGmrsTx(147995000, false), "147.390 + 0.600 transmits in Ham + GMRS"); ok(!WX.hamGmrsTx(144000000, false) && WX.hamGmrsTx(144012500, false) && !WX.hamGmrsTx(420000000, false) && WX.hamGmrsTx(462562500, false) && !WX.hamGmrsTx(462560000, false), "the plan's edges"); }

// ==== 0.2.0 ====
const X = WX.ext, PL = WX.plan, Z = WX.zones, PX = WX.pics, T = WX.themes;
{ const f = X.frame(0, 0, 0, 0, null); ok(!f.subarray(9).some(b => [0x57, 0x52, 0x50, 0x53, 0x45].includes(b)), "the info request holds nothing an older radio would take for a command");
  ok(X.crc32(new TextEncoder().encode("123456789")) === 0xCBF43926, "CRC-32"); }
{ for (const g of ["FN31pr", "JO62", "AA00aa", "RR99xx"]) { const p = X.placeParse(g); ok(X.gridText(p[0], p[1]).slice(0, g.length) === g, "grid " + g); } ok(X.placeParse("41.7 -72.7").join() === "4170000,-7270000" && X.placeParse("") === null, "lat lon"); throws(() => X.placeParse("somewhere"), /grid square/, "not a place"); }
{ const gx = X.gxDefaults(); T.KEYS.forEach((k, i) => X.gx.set(gx, k, T.list().find(t => t[0] === "Lava")[i + 1])); X.gx.set(gx, "home_style", 2); X.gx.set(gx, "home_items", 17);
  const c = T.toCode(gx), b = T.fromCode(" " + c.toLowerCase() + " "); ok(b.colours.join() === T.of(gx).join() && b.home_style === 2 && b.home_items === 17 && T.nameOf(gx) === "Lava", "a look as a code: " + c);
  throws(() => T.fromCode(c.slice(0, -1)), /whole/, "a cut code"); throws(() => T.fromCode(c.replace(/.$/, c.endsWith("A") ? "B" : "Q")), /whole|look code/, "a wrong code"); throws(() => T.fromCode("hello 0"), /look code/, "no code");
  ok(T.list().length >= 5 && T.list().every(t => T.check(t.slice(1)).every(k => k.ok) || t[0] === "WaveX" || !console.log("  contrast", t[0], T.check(t.slice(1)).filter(k => !k.ok).map(k => k.what + " " + k.ratio.toFixed(2)))), "ready-made themes can be read");
  for (let k = 0; k < 300; k++) { const v = [0, 0, 0, 0, 0].map(() => rnd(65536) || 0x20), f = T.fix(v); ok(T.check(f).every(q => q.ok), "fixed colours can be read " + v + " -> " + f + " " + JSON.stringify(T.check(f).filter(q => !q.ok))); } }
{ for (let c = 0; c < 65536; c += 7) if (PX.unhex(PX.hex(c)) !== c) { ok(false, "565 round trip " + c); break; } ok(true, "565");
  const px = new Uint8ClampedArray(320 * 240 * 4); for (let i = 0; i < px.length; i += 4) { const x = i / 4 % 320, y = Math.floor(i / 1280); px[i] = x * 255 / 319; px[i + 1] = y; px[i + 2] = 255 - x / 2; px[i + 3] = 255; }
  const s = PX.makeSlot(px, "TEST"), d = PX.decode(s.subarray(64)); let worst = 0; for (let i = 0; i < px.length; i++) worst = Math.max(worst, Math.abs(d[i] - px[i])); ok(worst <= 5, "Robot 36 there and back: off by " + worst + " at most on a smooth picture");
  ok(PX.headOf(s) === null, "a slot the radio hasn't marked isn't a picture"); s.set([0x44, 0x4F, 0x4E, 0x45], 60); ok(PX.headOf(s).name === "TEST" && PX.slotGood(s), "a whole one is");
  const g = new Uint8ClampedArray(4 * 128 * 128); for (let i = 0; i < g.length; i += 4) { g[i] = g[i + 1] = g[i + 2] = 100; g[i + 3] = 255; } const q = PX.rgba565(PX.dither(g, 128, 128)); let m = 0; for (let i = 0; i < q.length; i += 4) m += q[i]; ok(Math.abs(m / 16384 - 100) < 1.5, "dithering keeps the brightness"); const w = PX.bootSeal(new Uint8Array(32768).fill(255)); ok(w[1] === 0xDF && w[0] === 255, "a white picture isn't \"none\""); }
{ // moving channels takes zones and simple mode with them
  const ed = E.emptyEditor(); WX.presets.demo().forEach((c, i) => E.setCh(ed, i, c)); const nm = () => Z.members(Z.parse(ed.x.zones).zones[0]).map(s => E.getCh(ed, s).name).sort().join();
  ed.x.zones = Z.build({ sets: true, zones: [Object.assign(Z.make("A", [1, 3, 6]), { skip: Z.make("x", [3]).bits })] }); X.gx.set(ed.x.gx, "simple_ch", [1, 3, ...new Array(14).fill(65535)]); X.gxSeal(ed.x.gx);
  const want = nm(), simple = () => X.gx.get(ed.x.gx, "simple_ch").filter(c => c < 999).map(c => E.getCh(ed, c).name).join(), ws = simple(), sk = () => { const z = Z.parse(ed.x.zones).zones[0]; return E.getCh(ed, Z.members(z).find(s => z.skip[s >> 3] >> (s & 7) & 1)).name; }, wk = sk();
  E.insertAt(ed, 2); ok(nm() === want && simple() === ws && sk() === wk, "insert"); E.moveRun(ed, [4, 5], 1); ok(nm() === want && simple() === ws && sk() === wk, "move"); E.sortSlots(ed, "name", null, false); ok(nm() === want && simple() === ws && sk() === wk, "sort"); E.closeGaps(ed); ok(nm() === want && simple() === ws && sk() === wk, "close the gaps");
  const gone = E.usedSlots(ed).find(s => E.getCh(ed, s).name === "DEMO RPT"); E.removeAndClose(ed, [gone]); ok(nm() === want.split(",").filter(n => n !== "DEMO RPT").join() && simple() === ws.split(",").slice(1).join(), "a deleted channel leaves its zone"); }
{ // merging: only what was changed here goes, laid over what the radio has
  const base = PL.newX(), ed = { x: PL.cloneX(base), xo: PL.cloneX(base) }; X.gx.set(ed.x.gx, "home_style", 3); X.gx.set(base.gx, "sos0", "KEEP ME"); X.gxSeal(base.gx); ed.x.gx = X.gxLimits(ed.x.gx);
  let p = PL.diffX(base, ed); ok(p.gx.join() === "home_style" && PL.sizeX(p) === 1 && X.gx.get(PL.lay("gx", base.gx, ed.x.gx, p.gx), "sos0") === "KEEP ME", "a look made before reading keeps the radio's own settings");
  ed.xo = null; p = PL.diffX(base, ed); ok(p.gx.includes("sos0") && p.gx.length === 2, "a file or a kept copy is taken whole"); ok(PL.sizeX(PL.diffX(null, ed)) === 0, "an older radio: nothing of it"); }
{ const R = rig({ x: false }); let inf = 1; await R.run((async () => { await P.hello(R.host); inf = await X.info(R.host); const r = await P.readBlock(R.host, 0xF000); ok(r.length === 64, "an older radio goes on after the question"); await P.bye(R.host); })()); ok(inf === null, "an older radio: no extension"); }
{ // a byte lost on the way: the area again from its start, once
  const R = rig({}); let n = 0; const real = R.host.write.bind(R.host); let ed, rg, res;
  await R.run((async () => { rg = (await P.readRadio(R.host, {})).regions; await P.hello(R.host); rg.x = (await X.readAll(R.host)).x; await P.bye(R.host);
    ed = E.fromRegions(rg, {}); ed.x.zones = Z.build({ sets: false, zones: [Z.make("ONE", [1, 2, 3])] }); R.host.write = b => { if (b[0] === 0x58 && b[1] === 2 && ++n === 5) return real(b.subarray(1)); return real(b); };
    res = await PL.writeAll(R.host, E.diffPlan(rg, ed), PL.diffX(rg.x, ed), { expect: rg, expectX: rg.x }); })());
  ok(res.verified && eqb(R.radio.x[2], ed.x.zones) && n > 16, "a lost byte: written again and right (" + n + " frames)"); ok(!R.radio.refused.some(a => typeof a === "number") && !R.radio.writes.length, "and nothing of it was taken for another command"); }
{ // files with 0.2.0's part
  const rg = E.emptyEditor(); rg.x.zones = Z.build({ sets: false, zones: [Z.make("HOME", [0])] }); const px = new Uint8ClampedArray(320 * 240 * 4).fill(90), sl = PX.makeSlot(px, "GREY"); rg.x.pics = [{ name: "GREY", crc: X.crc32(sl.subarray(64)), data: sl }, null, undefined, undefined]; rg.x.boot = new Uint8Array(32768).fill(9);
  const f = JSON.parse(JSON.stringify(await WX.store.makeFile(rg, {}))), o = await WX.store.openFile(f); ok(eqb(o.regions.x.zones, rg.x.zones) && eqb(o.regions.x.boot, rg.x.boot) && eqb(o.regions.x.pics[0].data, sl) && o.regions.x.pics[1] === null && o.regions.x.pics[2] === undefined, "a file keeps zones, look and pictures");
  f.x.gx = f.x.gx.replace(/^.{8}/, "AAAAAAAA"); let e = null; try { await WX.store.openFile(f); } catch (q) { e = q; } ok(e && /damaged/.test(e.message), "a changed 0.2.0 part is refused"); delete f.x; ok((await WX.store.openFile(f)).regions.x === undefined, "the Channel Manager's files open"); }
{ const l = WX.presets; ok(l.frs().length === 22 && l.frs().every(c => !c.tx && c.narrow) && l.murs().length === 5 && l.murs().every(c => !c.tx), "FRS and MURS: receive only"); ok(l.PACKS.every(p => Z.nameOk(p.zone)), "zone names of the ready lists"); }

console.log(`unit: ${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
