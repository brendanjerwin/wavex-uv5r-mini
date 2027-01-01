// node tests/xcheck_x.cjs [xx]: 0.2.0's records as this page makes them, against the firmware's own ext.c, zone.c, sigset.c and
// txp.c built on this PC (tests/xcheck/xx.c), and docs/CPS-LINK.md's table of areas.
const { spawnSync } = require("child_process"), fs = require("fs"), path = require("path");
const WX = require("./load.cjs")(), X = WX.ext, Z = WX.zones;
const BIN = process.argv[2] || "/tmp/cmx/xx";
let pass = 0, fail = 0; const ok = (c, m) => { if (c) pass++; else { if (++fail < 20) console.log("FAIL", m); } };
let seed = 99; const rnd = n => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return (seed >>> 8) % n; };
const hex = u => Buffer.from(u).toString("hex");
const jobs = []; const ask = (l, f) => jobs.push([l, f]);

ask("O", o => { const m = {}; o.split(";").forEach(l => { const [k, a, n] = l.split(" "); m[k] = [+a, +n]; });
  for (const k in X.GXF) { const [off] = X.GXF[k], n = X.flen(X.GXF[k]); if (/^sos\d/.test(k)) { ok(off === m.sos[0] + 24 * +k[3] && n === 24, k); continue; } ok(m[k] && m[k][0] === off && m[k][1] === n, "WxX " + k + " " + JSON.stringify(m[k]) + " " + off + "+" + n); }
  for (const k in m) if (!["sos", "crc", "KF_COUNT", "KEYF_N"].includes(k)) ok(k in X.GXF, "the page knows " + k);
  const doc = fs.readFileSync(path.join(__dirname, "../../../docs/CPS-LINK.md"), "utf8");
  for (const k in m) if (!/^K/.test(k)) { const d = doc.match(new RegExp("^\\| (\\d+) \\| (\\d+) \\| " + k + " \\|", "m")); ok(d && +d[1] === m[k][0] && +d[2] === m[k][1], "docs/CPS-LINK.md: " + k); }
  ok(m.KF_COUNT[0] === X.KF_COUNT && WX.plan.KF.length === X.KF_COUNT && WX.plan.KEY_NAMES.length === m.KEYF_N[0], "key functions: " + m.KF_COUNT[0]); });
for (let k = 0; k < 3000; k++) {          // any bytes at all, then nearly good ones: the radio's limits are the page's
  const r = X.gxDefaults(); const n = k % 3 ? 1 + rnd(12) : 252; for (let i = 0; i < n; i++) { const o = 3 + rnd(249); r[o] = k % 2 ? rnd(256) : rnd(12); }
  if (k % 5 === 0) for (let i = 58; i < 68; i++) r[i] = 32 + rnd(95);
  X.gxSeal(r); const mine = X.gxLimits(r); ask("G " + hex(r), o => ok(o === hex(mine), "gX limits " + k));
}
ask("G " + hex(new Uint8Array(256)), o => ok(o === "no", "not a gX record"));
for (let k = 0; k < 1500; k++) {
  const r = X.aprsDefaults(); for (let i = 0; i < 1 + rnd(20); i++) r[3 + rnd(56)] = k % 2 ? rnd(256) : rnd(11);
  const cm = ["", "WaveX Mini", "ON THE HILL", "X".repeat(32)][rnd(4)]; if (rnd(2)) X.ap.set(r, "cmt", cm); if (rnd(3) === 0) { X.ap.set(r, "cfreq", 14400000 + rnd(400001)); r[16] = 9; }
  // the comment ends at its first 0 for both; bytes past it are the radio's own business: keep them clean as the page does
  X.ap.set(r, "cmt", X.ap.get(r, "cmt")); X.aprsSeal(r);
  ask("A " + hex(r), o => ok(o === hex(r), "APRS record " + k + " " + o.length));
}
for (const c of ["N0CALL", "AB", "ABC", "123", "A1", "K1A", "K1A/P", "k1a", "N0CALL-7", "ABCDEFGH12", "ABCDEFGHI12", "A 1B", ""]) ask("C " + c, o => ok((o === "yes") === X.callOk(c), "call sign " + c));

const bitsOf = p => { const b = new Uint8Array(128); for (let i = 0; i < 999; i++) if (rnd(p) === 0) b[i >> 3] |= 1 << (i & 7); return b; };
const mk = (n, sets) => ({ sets, zones: Array.from({ length: n }, (x, i) => ({ name: ("ZONE " + (i + 1) + " ABCDEF").slice(0, 1 + rnd(12)).replace(/ $/, "X"), bits: bitsOf(1 + rnd(60)), skip: rnd(2) ? bitsOf(2 + rnd(9)) : new Uint8Array(128) })) });
for (let k = 0; k < 250; k++) {
  const n = k === 0 ? 0 : k === 1 ? 24 : 1 + rnd(24), t = mk(n, k % 3 !== 0), s = Z.build(t);
  ask("Z " + hex(s), o => ok(o === String(n), "ZN_ImageOk takes the page's table " + k + " " + o));
  const p = Z.parse(s); ok(p.state === "table" && Buffer.compare(Buffer.from(Z.build(p)), Buffer.from(s)) === 0, "a table read and built again is the same " + k);
  if (!t.sets) ok(Z.same(p, Object.assign({ state: "table" }, t, { zones: t.zones.map(z => ({ name: z.name, bits: z.bits, skip: new Uint8Array(128) })) })), "members kept " + k);
  // the same edit here and in ZN_Build
  const op = n && n < 24 ? 1 + rnd(4) : n ? 2 + rnd(3) : 1, i = n ? rnd(n) : 0, nm = "NEW " + k, nb = bitsOf(9), q = Z.parse(s);
  if (op === 1) q.zones.push({ name: nm, bits: nb, skip: new Uint8Array(128) }); else if (op === 2) q.zones[i].name = nm; else if (op === 3) q.zones.splice(i, 1);
  else { const z = q.zones[i]; z.bits = nb; z.skip = z.skip.map((v, x) => v & nb[x]); }
  ask(`B ${op} ${i + 1} ${op < 3 ? hex(Buffer.from(nm)) : "-"} ${op === 1 || op === 4 ? hex(nb) : "-"} ${hex(s)}`, o => { q.state = "table"; ok(o === hex(Z.build(q)), "edit " + op + " as ZN_Build " + k + " " + o.slice(0, 40)); });
}
{ const s = Z.build(mk(3, true)); s[0x210] ^= 1; ask("Z " + hex(s), o => ok(o === "no" && Z.parse(s).state === "foreign", "a damaged table is refused by both")); }

const r = spawnSync("unshare", ["-rn", BIN], { input: jobs.map(j => j[0]).join("\n") + "\n", maxBuffer: 1 << 28, encoding: "utf8" });
const out = r.stdout.split("\n"); ok(out.length >= jobs.length, "answers: " + out.length + " of " + jobs.length + " " + r.stderr.slice(0, 200));
jobs.forEach((j, i) => j[1](out[i] || ""));

// the document's table of areas
const doc = fs.readFileSync(path.join(__dirname, "../../../docs/CPS-LINK.md"), "utf8");
for (const [id, size] of [[1, 256], [2, 4096], [3, 32768], [8, 212], [9, 256], [10, 32768], [11, 8]]) { const m = doc.match(new RegExp("^\\| " + id + " \\|[^\\n]*\\| (\\d+) \\| (yes|no) \\| (yes|no) \\|", "m")); ok(m && +m[1] === size && X.SIZE[id] === size, "docs: area " + id); }
ok(/\| 4-7 \|[^\n]*\| 118784 \|/.test(doc) && X.SIZE[4] === 118784, "docs: areas 4-7");
console.log(`0.2.0 records against the firmware's code: ${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
