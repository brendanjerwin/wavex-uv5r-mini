// node tests/link_x.cjs [prog_host]: this page's reads and writes of every extension area against WaveX Mini's own prog.c and
// proglink.c (tests/host/prog_host.c on this PC, with a flash model that fails the run on any write outside the areas).
const fs = require("fs"), os = require("os"), path = require("path"), { spawn } = require("child_process");
const WX = require("./load.cjs")(), P = WX.proto, E = WX.edit, X = WX.ext, PL = WX.plan, Z = WX.zones, PX = WX.pics;
const BIN = process.argv[2] || "/tmp/cmx/prog_host"; const { image, PipeLink } = require("./prog_cross.cjs");
let pass = 0, fail = 0; const ok = (c, m) => { if (c) pass++; else { fail++; console.log("FAIL", m); } };
const eqb = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
const dir = fs.mkdtempSync(path.join(os.tmpdir(), "cmxx-"));
function start(img, env = {}) { const a = path.join(dir, "in.bin"), b = path.join(dir, "out.bin"); fs.writeFileSync(a, img); const p = spawn("unshare", ["-rn", BIN, a, b], { env: Object.assign({}, process.env, { WX_X: "1" }, env) }); let err = ""; p.stderr.on("data", d => { err += d; }); return { p, link: new PipeLink(p), done: new Promise(r => p.on("close", code => r({ code, err, out: new Uint8Array(fs.readFileSync(b)) }))) }; }
async function readAll(link) { const r = (await P.readRadio(link, {})).regions; await link.pause(100); await P.hello(link); let info, a; try { info = await X.info(link); a = await X.readAll(link); } finally { await P.bye(link); } await link.pause(100); r.x = a.x; return { r, info, status: a.status }; }
function photo(k) { const px = new Uint8ClampedArray(320 * 240 * 4); for (let y = 0; y < 240; y++) for (let x = 0; x < 320; x++) { const o = 4 * (y * 320 + x); px[o] = (x * 255 / 319 + k * 40) & 255; px[o + 1] = y; px[o + 2] = (x ^ y) & 255; px[o + 3] = 255; } return px; }
const pic = (k, name) => { const s = PX.makeSlot(photo(k), name); return { name, crc: X.crc32(s.subarray(64)), data: s }; };
const quiet = async (R, f) => { let e = null; try { await f(); } catch (x) { e = x; } return e; };
(async () => {
  const img = image(); let mid;
  { const R = start(img), t0 = Date.now(), A = await readAll(R.link), st = A.status;
    ok(A.info && A.info.ext && A.info.pics && /^(0\.2|1\.)/.test(A.info.version), "info: " + JSON.stringify(A.info));
    ok(st.batt === 84 && st.volts === 7.62 && st.left === null && st.chip === "FD6818B" && st.mem, "status " + JSON.stringify(st));
    ok(X.tx.get(A.r.x.text, "call") === "N0CALL" && X.tx.get(A.r.x.text, "quick1") === "ON MY WAY" && X.gxGood(A.r.x.gx) && Z.parse(A.r.x.zones).state === "blank" && A.r.x.pics.every(q => q === null), "the areas read");
    const scr = await (async () => { await P.hello(R.link); try { return await X.xRead(R.link, X.AREA.SCREEN); } finally { await P.bye(R.link); } })(); ok(scr.length === 32768 && scr.some(v => v), "the screen, 32 KB"); await R.link.pause(100);
    const ed = E.fromRegions(A.r, {}), x = ed.x;
    E.setCh(ed, 30, { rx: 146550000, tx: 146550000, rxTone: 0, txTone: 0, low: false, narrow: false, scan: true, pttId: 0, ext: { has: false }, name: "NEW ONE" });
    x.zones = Z.build({ sets: false, zones: [Z.make("HAM", [0, 1, 30]), Z.make("GMRS", [4, 5])] });
    X.gx.set(x.gx, "key_fn", [2, 0, 0, 13, 0, 0, 0, 0, 9]); X.gx.set(x.gx, "simple_ch", Array.from({ length: 16 }, (q, i) => i < 3 ? i : 65535)); X.gx.set(x.gx, "sos0", "ALEX DOE"); X.gx.set(x.gx, "th_accent", 0xF81F); X.gx.set(x.gx, "wallpaper", 2); X.gx.set(x.gx, "apps_off", [0, 16, 0, 0, 0, 0, 0, 0]); X.gx.set(x.gx, "pos_set", 1); X.gx.set(x.gx, "pos_lat", -4170000); X.gx.set(x.gx, "pos_lon", 7270000); x.gx = X.gxLimits(x.gx);
    X.tx.set(x.text, "call", "N0CALL/P"); X.tx.set(x.text, "flags", 6); X.tx.set(x.text, "quick7", "A QUICK TEXT OF 24 CHARS");
    X.ap.set(x.aprs, "cmt", "WaveX Mini"); X.ap.set(x.aprs, "every", 5); X.ap.set(x.aprs, "pos", 1); X.ap.set(x.aprs, "lat", 4170000); X.aprsSeal(x.aprs);
    x.boot = new Uint8Array(32768).map((v, i) => i < 4 ? 0xFF : i & 1 ? i * 5 : i >> 5); PX.bootSeal(x.boot);
    x.pics[1] = pic(1, "SUNSET");
    const xp = PL.diffX(A.r.x, ed), plan = E.diffPlan(A.r, ed); let kept = null; const stages = [];
    ok(PL.describeX(xp, A.r.x).map(w => w.title).join() === "The look,WaveX settings,Text,APRS,2 zones,Pictures", "in words: " + PL.describeX(xp, A.r.x).map(w => w.title));
    const res = await PL.writeAll(R.link, plan, xp, { expect: A.r, expectX: A.r.x, onBefore: async (b, todo, now) => { kept = now; }, stage: n => stages.push(n) });
    ok(res.verified && res.xwrote.join() === "zones,text,aprs,boot,pic1,gx" && res.written.length === 1, "everything written and read back: " + res.xwrote + " " + res.bad);
    ok(kept && kept.gx && kept.boot === null && kept.pics[1] === null && stages[0] === 0 && stages.includes(3), "what it had was looked at first");
    await R.link.pause(200); const B = await readAll(R.link), y = B.r.x;
    ok(eqb(y.gx.subarray(0, 232), x.gx.subarray(0, 232)) && eqb(y.text, x.text) && eqb(y.aprs, x.aprs) && eqb(y.zones, x.zones) && eqb(y.boot, x.boot) && y.pics[1] && y.pics[1].crc === x.pics[1].crc && y.pics[1].name === "SUNSET", "read again: every area is the editor's");
    ok(PL.sizeX(PL.diffX(y, ed)) === 0 && E.planSize(E.diffPlan(B.r, ed)) === 0, "nothing left to write");
    // changed on the radio meanwhile: the other fields merge, the same one stops it
    const e2 = E.fromRegions(B.r, {}); X.gx.set(e2.x.gx, "talk", 2); e2.x.gx = X.gxLimits(e2.x.gx);
    const old = PL.cloneX(y); X.gx.set(old.gx, "home_style", 1); X.gxSeal(old.gx);
    const m = await PL.writeAll(R.link, E.diffPlan(B.r, e2), PL.diffX(old, Object.assign(e2, { xo: PL.cloneX(y) })), { expect: B.r, expectX: old }); ok(m.verified, "a field changed on the radio and another one here: both stay");
    const old2 = PL.cloneX(y), e3 = E.fromRegions(B.r, {}); X.gx.set(old2.gx, "talk", 1); X.gxSeal(old2.gx); e3.x.gx = old2.gx.slice(); X.gx.set(e3.x.gx, "talk", 0); e3.x.gx = X.gxLimits(e3.x.gx); e3.xo = PL.cloneX(old2);
    let er = await quiet(R, () => PL.writeAll(R.link, E.diffPlan(B.r, e3), PL.diffX(old2, e3), { expect: B.r, expectX: old2 })); ok(er && er.conflicts && er.conflicts[0].what === "The voice", "the same field on both sides: stops, " + (er && er.message));
    // emptied; refused things
    const e4 = E.fromRegions(B.r, {}); e4.x.pics[1] = null; const d4 = PL.diffX(y, e4); let k4 = null; const r4 = await PL.writeAll(R.link, E.diffPlan(B.r, e4), d4, { expect: B.r, expectX: y, onBefore: async (b, t, now) => { k4 = now; } });
    ok(r4.verified && k4.pics[1] && PX.slotGood(k4.pics[1].data) && k4.pics[1].crc === x.pics[1].crc, "a picture deleted; the one it had was kept whole first");
    await R.link.pause(200); await P.hello(R.link);
    const bad = X.textDefaults(); X.tx.set(bad, "call", "abc"); er = await quiet(R, () => X.xWrite(R.link, 8, bad)); ok(er && /didn't take them/.test(er.message), "a call sign the radio doesn't take: refused by the radio");
    er = await quiet(R, () => X.xWrite(R.link, 1, new Uint8Array(256))); ok(er, "not a gX record: refused");
    const sent = R.link.sent; for (const [a, o, n] of [[0, 0, 4], [10, 0, 4], [11, 0, 4], [12, 0, 4], [1, 0, 257], [1, 200, 100], [4, 118784, 1], [3, -1, 4], [2.5, 0, 1]]) { let t = null; try { X.guardX(a, o, n); } catch (q) { t = q; } ok(t && /Refused/.test(t.message), "fenced " + a + " " + o + " " + n); }
    er = await quiet(R, () => X.xWrite(R.link, 10, new Uint8Array(32768))); ok(er && R.link.sent === sent, "nothing sent for the screen's area"); await P.bye(R.link);
    await R.link.pause(100); R.p.stdin.end(); const d = await R.done; mid = d.out;
    ok(d.code === 0 && /outside writes: 0/.test(d.err), "the flash model: nothing outside the areas (exit " + d.code + ") " + d.err.split("\n").filter(l => /OUTSIDE/.test(l))[0]);
    ok(eqb(d.out.subarray(0xF000, 0xF280), img.subarray(0xF000, 0xF280)) && eqb(d.out.subarray(0xD000, 0xC0000), img.subarray(0xD000, 0xC0000)), "the calibration and all the rest as they were");
    console.log("  (" + ((Date.now() - t0) / 1000).toFixed(0) + " s)"); }
  { const R = start(mid, { WX_EMPTY: "1" }), A = await readAll(R.link), ed = E.fromRegions(A.r, {}); X.gx.set(ed.x.gx, "talk", 1); ed.x.gx = X.gxLimits(ed.x.gx);
    ok(Z.parse(A.r.x.zones).zones.length === 2 && X.gx.get(A.r.x.gx, "sos0") === "ALEX DOE", "after switching off and on: still there");
    const er = await quiet(R, () => PL.writeAll(R.link, E.diffPlan(A.r, ed), PL.diffX(A.r.x, ed), { expect: A.r, expectX: A.r.x })); ok(er && /refused/.test(er.message), "empty battery: refused, " + (er && er.message)); R.p.stdin.end(); const d = await R.done; ok(d.code === 0, "exit"); }
  { const R = start(mid, { WX_ONAIR: "1" }), A = await readAll(R.link), ed = E.fromRegions(A.r, {}); ed.x.pics[0] = pic(2, "X"); const er = await quiet(R, () => PL.writeAll(R.link, E.diffPlan(A.r, ed), PL.diffX(A.r.x, ed), { expect: A.r, expectX: A.r.x })); ok(er && /on the air/.test(er.message), "a picture on the air: refused"); R.p.stdin.end(); await R.done; }
  console.log(`extension against the firmware's prog.c and proglink.c: ${pass} passed, ${fail} failed`);
  fs.rmSync(dir, { recursive: true, force: true }); process.exit(fail ? 1 : 0);
})().catch(e => { console.log("FAIL", e.stack); process.exit(1); });
