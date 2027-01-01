// node tests/prog_cross.cjs [prog_host]: this tool's cable code against WaveX Mini's own prog.c (with settings.c and
// tones.c) built on this PC (the firmware's tests/host/prog_host.c: the cable on stdin/stdout, the external flash a file,
// a flash stub that fails the run on any erase or program outside 0x0000-0xAFFF). Run with no network (unshare -rn).
const { spawn } = require("child_process"), fs = require("fs"), os = require("os"), path = require("path");
const WX = require("./load.cjs")(), P = WX.proto, E = WX.edit;
const BIN = process.argv[2] || "/tmp/cmx/prog_host";
let pass = 0, fail = 0;
const ok = (c, m) => { if (c) pass++; else { fail++; console.log("FAIL", m); } };
const eqb = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
const dir = fs.mkdtempSync(path.join(os.tmpdir(), "cmx-"));

function image() {
  const f = new Uint8Array(0x200000).fill(0xFF);
  WX.presets.demo().forEach((c, i) => f.set(WX.chEncode(c, null), i * 32));
  f.set(WX.chEncode(WX.presets.ham()[3], null), 500 * 32);
  f.set(WX.chEncode(WX.presets.noaa()[0], null), 998 * 32);
  for (let i = 0; i < 11; i++) f[0xA000 + i] = i < 3 ? i + 1 : 0xFF;
  for (let i = 0; i < 0x220; i++) f[0xF000 + i] = (i * 29 + 7) & 0x7F;
  f.set([0x01, 0x01, 0x36, 0x01, 0x74, 0x01, 0x04, 0x00, 0x05, 0x20, 0x01, 0x02, 0x20, 0x02, 0x60, 0x00, 0x01, 0x03, 0x50, 0x03, 0x55], 0xF230);
  f.set([0x30, 0x30, 0x30, 0x30, 0x30], 0xF251);
  // a VFO log and a settings log with one good slot each (slot 0, header bits all set)
  const v = new Uint8Array(0x42);
  v.set(WX.vfoEncode({ freq: 146520000, offset: 600000, shift: 0, rxTone: 0, txTone: 0, low: true, narrow: false, step: 4, squelch: null }, new Uint8Array(32).fill(0xFF)), 0);
  v.set(WX.vfoEncode({ freq: 446006250, offset: 5000000, shift: 1, rxTone: 885, txTone: 885, low: false, narrow: true, step: 2, squelch: 4 }, new Uint8Array(32).fill(0xFF)), 32);
  const vc = WX.crc16(v.subarray(0, 0x40)); v[0x40] = vc & 255; v[0x41] = vc >> 8; f.set(v, 0x8010);
  const s = new Uint8Array(0x60); [[0, 3], [1, 1], [3, 3], [4, 1], [5, 8], [6, 1], [0x0A, 1], [0x18, 1], [0x1A, 0x11], [0x21, 1]].forEach(([i, b]) => { s[i] = b; });
  const sc = WX.crc16(s.subarray(0, 0x5E)); s[0x5E] = sc & 255; s[0x5F] = sc >> 8; f.set(s, 0x9010);
  return f;
}
class PipeLink {
  constructor(p) { this.p = p; this.buf = []; this.waiters = []; p.stdout.on("data", d => { for (const b of d) this.buf.push(b); const w = this.waiters; this.waiters = []; w.forEach(f => f()); }); }
  now() { return Date.now(); }
  pause(ms) { return new Promise(r => setTimeout(r, ms)); }
  async write(b) { this.p.stdin.write(Buffer.from(b)); this.sent = (this.sent || 0) + b.length; }
  async readBytes(n, ms) {
    const end = Date.now() + ms;
    while (this.buf.length < n) { const left = end - Date.now(); if (left <= 0) break; await new Promise(r => { const t = setTimeout(r, left); this.waiters.push(() => { clearTimeout(t); r(); }); }); }
    return this.buf.length >= n ? Uint8Array.from(this.buf.splice(0, n)) : null;
  }
  async drain() { this.buf = []; }
}
function start(inImg, env = {}) {
  const inF = path.join(dir, "in.bin"), outF = path.join(dir, "out.bin");
  fs.writeFileSync(inF, inImg); try { fs.unlinkSync(outF); } catch (e) {}
  const p = spawn("unshare", ["-rn", BIN, inF, outF], { stdio: ["pipe", "pipe", "pipe"], env: Object.assign({}, process.env, env) });
  let err = ""; p.stderr.on("data", d => { err += d; });
  const done = new Promise(res => p.on("close", code => res({ code, err, out: fs.existsSync(outF) ? new Uint8Array(fs.readFileSync(outF)) : null })));
  return { p, link: new PipeLink(p), done };
}

if (require.main !== module) { module.exports = { image, PipeLink }; return; }
(async () => {
  const img = image();
  { const R = start(img);
    const got = await P.readRadio(R.link, {});
    const rg = got.regions;
    ok(eqb(rg.ch, img.subarray(0, 0x7D00)), "read: the channel area as in flash");
    ok(eqb(rg.cal, img.subarray(0xF000, 0xF280)), "read: the calibration, plain");
    ok(eqb(rg.dtmf, img.subarray(0xA000, 0xA1C0)), "read: the DTMF block");
    ok(rg.set[0] === 3 && rg.set[0x0A] === 1, "read: the settings block from the log");
    const a = WX.vfoDecode(rg.vfo.subarray(0, 32)), b = WX.vfoDecode(rg.vfo.subarray(32, 64));
    ok(a && a.freq === 146520000 && b && b.freq === 446006250 && b.txTone === 885 && b.squelch === 4, "read: the VFO pair from the log");
    ok(got.info.model === "5RMINI +L00000" && JSON.stringify(got.info.bands) === "[[136,174],[220,260],[400,520]]", "greeting: " + got.info.model + " " + JSON.stringify(got.info.bands));
    // edits: new channels, one deleted, one moved over 999's, VFO A, squelch and busy lock
    const ed = E.fromRegions(rg, {});
    E.setCh(ed, 8, { rx: 462562500, tx: 462562500, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, pttId: 0, ext: { has: false }, name: "GMRS 1" });
    E.setCh(ed, 100, { rx: 147000000, tx: 147600000, rxTone: 0, txTone: 1000, low: true, narrow: false, scan: false, pttId: 0, ext: { has: false }, name: "RPT" });
    E.setCh(ed, 1, null);
    E.setCh(ed, 998, Object.assign(WX.chDecode(ed.ch.subarray(998 * 32, 999 * 32)), { name: "WX LAST" }));
    const v = WX.vfoDecode(ed.vfo.subarray(0, 32)); v.freq = 145500000; v.low = false; ed.vfo.set(WX.vfoEncode(v, ed.vfo.subarray(0, 32)), 0);
    ed.set[WX.SET.squelch.at] = 6; ed.set[WX.SET.bcl.at] = 1;
    const plan = E.diffPlan(rg, ed);
    let before = null;
    const res = await P.writeRadio(R.link, plan, { expect: rg, onBefore: async b => { before = b; } });
    ok(res.verified && res.written.length === 6, "write: 6 blocks, read back the same (" + res.written.map(P.hex4) + ")");
    ok(before && before.size === 6, "the copy before the write: 6 blocks");
    // the guard: nothing is sent for these
    const sent = R.link.sent;
    for (const a of [0xF000, 0xF240, 0xE000, 0xA800, 0x8040, 0xB000]) { let e = null; try { await P.writeBlock(R.link, a, new Uint8Array(64)); } catch (x) { e = x; } ok(e && /Refused/.test(e.message), "fenced: " + P.hex4(a)); }
    ok(R.link.sent === sent, "nothing sent for a fenced address");
    await R.link.pause(3300);                 // a new session after the last one ended
    const again = (await P.readRadio(R.link, {})).regions;
    ok(eqb(again.ch, ed.ch), "read again: the channel area is the editor's");
    ok(eqb(again.vfo.subarray(0, 32), ed.vfo.subarray(0, 32)) && eqb(again.vfo.subarray(32), ed.vfo.subarray(32)), "read again: the VFO pair");
    ok(again.set[0] === 6 && again.set[0x0F] === 1, "read again: squelch 6, busy lock on");
    R.p.stdin.end();
    const d = await R.done;
    ok(d.code === 0 && /outside writes: 0/.test(d.err), "the firmware's flash stub: nothing outside 0x0000-0xAFFF (exit " + d.code + ")");
    ok(d.out && eqb(d.out.subarray(0, 0x7D00), ed.ch), "the flash file holds the channels");
    ok(d.out && eqb(d.out.subarray(0xB000), img.subarray(0xB000)), "the flash file is unchanged from 0xB000 on (calibration included)");
    ok(/\[screen\] PC link \/ Reading/.test(d.err) && /\[screen\] PC link \/ Writing/.test(d.err), "the radio's screen: PC link, Reading / Writing");
  }
  { const R = start(img, { WX_EMPTY: "1" });
    const rg = (await P.readRadio(R.link, {})).regions, ed = E.fromRegions(rg, {});
    E.setCh(ed, 20, { rx: 146550000, tx: 146550000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, pttId: 0, ext: { has: false }, name: "X" });
    let err = null; try { await P.writeRadio(R.link, E.diffPlan(rg, ed), { expect: rg }); } catch (e) { err = e; }
    ok(err && /refused/.test(err.message), "empty battery: the radio refuses, and says so: " + (err && err.message));
    R.p.stdin.end(); const d = await R.done;
    ok(d.out && eqb(d.out.subarray(0, 0x8000), img.subarray(0, 0x8000)), "empty battery: the flash keeps its channels");
  }
  console.log(`prog cross-test (firmware ${fs.existsSync("/tmp/cmx/fw.rev") ? fs.readFileSync("/tmp/cmx/fw.rev", "utf8").trim() : "?"}): ${pass} passed, ${fail} failed`);
  fs.rmSync(dir, { recursive: true, force: true });
  process.exit(fail ? 1 : 0);
})().catch(e => { console.log("FAIL", e.stack); process.exit(1); });
