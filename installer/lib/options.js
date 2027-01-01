// WaveX UV-5R Mini installer: the build options block (WAVEX-OPTIONS/1, 128 bytes), as the WaveX Mini repo's
// docs/BUILD-OPTIONS.md defines it. WaveX / wavexradio.com. Our own code.
//
// Nothing is compiled in the browser: the builder writes the person's choices (the TX range row preselected on the
// first-start screen, a call sign, the home style, apps hidden from the grid, and feature switches as (id, value) pairs)
// into one 128-byte block of a copy of the verified package app. The block is found by its magic, exactly once, 4-byte
// aligned, inside the system part; after patching only those 128 bytes may differ from the verified app and the CRC-32
// must be right. The options never unlock anything: the radio applies each pair through its own Settings row, with
// that row's limits, and every safety rule is the firmware's own.
//
// Block (little-endian): 0 magic "WAVEX-OPTIONS/1\0" (16) | 16 set | 17 tx_range | 18 home | 19 reserved |
// 20 call (10, A-Z 0-9 /, zero-padded) | 30 count (0-38) | 31 reserved | 32 apps_off (16, bit n = app n hidden) |
// 48 features (76: count pairs of id, value; the rest zero) | 124 crc32 (IEEE, zlib's) of bytes 0-123.

import { SYS_AT } from './checks.js';

export const OPT_FORMAT = 'WAVEX-OPTIONS/1';
export const OPT_LEN = 128;
export const MAX_PAIRS = 38;
const CRC_AT = 124, PAIRS_AT = 48, COUNT_AT = 30;
export const OPT_MAGIC = new Uint8Array(16);
OPT_MAGIC.set(new TextEncoder().encode(OPT_FORMAT));
export const TX_HAM = 0;                      // tx_range: the row preselected on the first-start TX range screen
export const TX_FULL = 1;
export const TX_LISTEN = 2;
export const OPT_DEFAULT = 0xFF;              // tx_range / home: the build's own default
export const HOME_NORMAL = 0;
export const HOME_SIMPLE = 1;
const XIP_APP = 0x01E00100;
const MAX_APPS = 128;                         // apps_off: 16 bytes, one bit each

const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    t[n] = c >>> 0;
  }
  return t;
})();
/** IEEE CRC-32 (zlib's crc32), as an unsigned number. */
export function crc32(b, start = 0, end = b.length) {
  let c = 0xFFFFFFFF;
  for (let i = start; i < end; i++) c = CRC_TABLE[(c ^ b[i]) & 0xFF] ^ (c >>> 8);
  return (c ^ 0xFFFFFFFF) >>> 0;
}
const u32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
const put32 = (b, o, v) => { b[o] = v & 0xFF; b[o + 1] = (v >>> 8) & 0xFF; b[o + 2] = (v >>> 16) & 0xFF; b[o + 3] = (v >>> 24) & 0xFF; };
/** Is a block's CRC-32 (bytes 0-123, kept at 124) right? */
export const crcOk = b => b.length >= OPT_LEN && crc32(b, 0, CRC_AT) === u32(b, CRC_AT);
/** Seal a block: its CRC-32 at 124. */
export function seal(b) { put32(b, CRC_AT, crc32(b, 0, CRC_AT)); return b; }

/** Every place the 16-byte magic occurs in the app. */
export function magicAt(app) {
  const out = [];
  outer: for (let i = 0; i + 16 <= app.length; i++) {
    if (app[i] !== 0x57) continue;                                // 'W'
    for (let k = 1; k < 16; k++) if (app[i + k] !== OPT_MAGIC[k]) continue outer;
    out.push(i);
  }
  return out;
}

/** The system part's end in the app, from its header (the package passed the system-header check). */
export function systemEnd(app) {
  return app.length >= SYS_AT + 64 ? Math.min(app.length, u32(app, SYS_AT + 16) - XIP_APP) : 0;
}

/** A block as the build leaves it: magic, set 0, 0xFF for tx_range and home, zeros elsewhere, a valid CRC. */
export function asBuilt() {
  const b = new Uint8Array(OPT_LEN);
  b.set(OPT_MAGIC);
  b[17] = OPT_DEFAULT; b[18] = OPT_DEFAULT;
  return seal(b);
}
export function pristine(block) {
  const want = asBuilt();
  return block.length === OPT_LEN && block.every((v, i) => v === want[i]);
}

const clean = (v, max) => (typeof v === 'string' ? v : '').replace(/[\u0000-\u001F\u007F]/g, '').trim().slice(0, max);
const isOff = label => /^off$/i.test(label);

/**
 * The package's options declaration, checked: { ok, why, txRangeDefault, apps, features }. apps: [{ id, name, group,
 * usual }]; features: [{ id, name, group, values: [[label, value]], default, note, experimental, sends, toggle }].
 * A feature that transmits by itself (sends) must start Off.
 */
export function parseDecl(d) {
  if (!d || typeof d !== 'object' || Array.isArray(d)) return { ok: false, why: 'its options are not readable' };
  if (d.format !== OPT_FORMAT) return { ok: false, why: 'its options are a newer kind than this installer knows: get the latest installer from wavexradio.com' };
  if (d.txRangeDefault !== TX_HAM && d.txRangeDefault !== TX_FULL) return { ok: false, why: 'its TX range default is not one this installer knows' };
  if (!Array.isArray(d.apps) || d.apps.length > MAX_APPS) return { ok: false, why: 'its app list is not readable' };
  const apps = [], seen = new Set();
  for (const a of d.apps) {
    if (!a || typeof a !== 'object' || !Number.isInteger(a.id) || a.id < 0 || a.id >= MAX_APPS || seen.has(a.id) ||
      !clean(a.name, 24) || typeof a.usual !== 'boolean') return { ok: false, why: 'its app list is not readable' };
    seen.add(a.id);
    apps.push({ id: a.id, name: clean(a.name, 24), group: clean(a.group, 24) || 'Apps', usual: a.usual });
  }
  const list = d.features === undefined ? [] : d.features;
  if (!Array.isArray(list) || list.length > 255) return { ok: false, why: 'its feature list is not readable' };
  const features = [], fids = new Set();
  for (const f of list) {
    const bad = { ok: false, why: 'its feature list is not readable' };
    if (!f || typeof f !== 'object' || !Number.isInteger(f.id) || f.id < 0 || f.id > 255 || fids.has(f.id) || !clean(f.name, 40)) return bad;
    if (!Array.isArray(f.values) || f.values.length < 2 || f.values.length > 32) return bad;
    const values = [];
    for (const v of f.values) {
      if (!Array.isArray(v) || v.length !== 2 || !clean(v[0], 24) || !Number.isInteger(v[1]) || v[1] < 0 || v[1] > 255 ||
        values.some(x => x[1] === v[1] || x[0] === clean(v[0], 24))) return bad;
      values.push([clean(v[0], 24), v[1]]);
    }
    if (!values.some(x => x[1] === f.default)) return bad;
    if ((f.experimental !== undefined && typeof f.experimental !== 'boolean') || (f.sends !== undefined && typeof f.sends !== 'boolean')) return bad;
    if (f.sends === true && !values.some(x => x[1] === f.default && isOff(x[0]))) {
      return { ok: false, why: `its feature "${clean(f.name, 40)}" transmits by itself but doesn't start Off` };
    }
    fids.add(f.id);
    features.push({ id: f.id, name: clean(f.name, 40), group: clean(f.group, 24) || 'Features', values, default: f.default,
      note: clean(f.note, 200), experimental: f.experimental === true, sends: f.sends === true,
      toggle: values.length === 2 && values.some(x => isOff(x[0])) && values.some(x => /^on$/i.test(x[0])) });
  }
  return { ok: true, txRangeDefault: d.txRangeDefault, apps, features };
}

/**
 * What a package offers: { state: 'none' } (no options in this version), { state: 'unusable', why } or
 * { state: 'ok', off, txRangeDefault, apps, features }. decl: the package's options declaration (undefined if none).
 */
export function packageOptions(app, decl) {
  const at = magicAt(app);
  const declared = decl !== undefined && decl !== null;
  if (!declared && !at.length) return { state: 'none' };
  if (!at.length) return { state: 'unusable', why: 'this version lists options but carries no options block' };
  if (at.length > 1) return { state: 'unusable', why: `its options block is there ${at.length} times, so the right one is not known` };
  const off = at[0], end = systemEnd(app);
  if (off % 4) return { state: 'unusable', why: 'its options block is not 4-byte aligned' };
  if (off < SYS_AT + 64 || off + OPT_LEN > end) return { state: 'unusable', why: 'its options block is not inside the firmware\'s system part' };
  const block = app.subarray(off, off + OPT_LEN);
  if (!crcOk(block)) return { state: 'unusable', why: 'its options block is damaged (its CRC-32 is wrong)' };
  if (!pristine(block)) return { state: 'unusable', why: 'its options block is not as the build leaves it' };
  if (!declared) return { state: 'unusable', why: 'the package does not list its options' };
  const p = parseDecl(decl);
  if (!p.ok) return { state: 'unusable', why: p.why };
  return { state: 'ok', off, txRangeDefault: p.txRangeDefault, apps: p.apps, features: p.features };
}

/** A call sign as the block takes it: A-Z, 0-9 and /, up to 10; '' is none. Returns { ok, call, why }. */
export function cleanCall(s) {
  const c = String(s == null ? '' : s).trim().toUpperCase();
  if (!c) return { ok: true, call: '' };
  if (c.length > 10) return { ok: false, call: c, why: 'at most 10 characters' };
  if (!/^[A-Z0-9/]+$/.test(c)) return { ok: false, call: c, why: 'only letters, digits and /' };
  return { ok: true, call: c };
}

/** The ids of the apps hidden at first start for a choice: 'all' (none), 'usual' (the others) or 'pick' (unticked). */
export function appsOff(apps, mode, shown = new Set()) {
  if (mode === 'usual') return apps.filter(a => !a.usual).map(a => a.id);
  if (mode === 'pick') return apps.filter(a => !shown.has(a.id)).map(a => a.id);
  return [];
}

/** The feature pairs a choice makes: the features whose value differs from the package's default, in list order. */
export function featurePairs(features, chosen = {}) {
  for (const id of Object.keys(chosen)) {
    if (!features.some(f => String(f.id) === id)) throw new Error('internal: a feature id the package does not list');
  }
  const out = [];
  for (const f of features) {
    if (!Object.prototype.hasOwnProperty.call(chosen, f.id)) continue;
    const v = chosen[f.id];
    if (!f.values.some(x => x[1] === v)) throw new Error(`internal: "${f.name}" has no value ${v}`);
    if (v !== f.default) out.push([f.id, v]);
  }
  return out;
}

/**
 * The block for a choice { tx, home, call, off: [app ids], feat: { id: value } } against the version's own defaults:
 * null when nothing differs from them (the block stays as built, set 0), else a block with set 1, only the chosen
 * fields (0xFF for tx_range and home left at their defaults) and the changed features as pairs.
 */
export function makeBlock(choice, opt) {
  const c = cleanCall(choice.call);
  if (!c.ok) throw new Error('The call sign can\'t be used: ' + c.why + '.');
  if (![TX_HAM, TX_FULL, TX_LISTEN].includes(choice.tx)) throw new Error('internal: no such TX range row');
  const off = Array.from(new Set(choice.off || []));
  if (off.some(id => !opt.apps.some(a => a.id === id))) throw new Error('internal: an app id the package does not list');
  const pairs = featurePairs(opt.features || [], choice.feat || {});
  if (pairs.length > MAX_PAIRS) throw new Error(`At most ${MAX_PAIRS} feature changes fit in the options block; this choice has ${pairs.length}.`);
  const txChosen = choice.tx !== opt.txRangeDefault, homeChosen = choice.home === HOME_SIMPLE;
  if (!txChosen && !homeChosen && !c.call && !off.length && !pairs.length) return null;
  const b = new Uint8Array(OPT_LEN);
  b.set(OPT_MAGIC, 0);
  b[16] = 1;
  b[17] = txChosen ? choice.tx : OPT_DEFAULT;
  b[18] = homeChosen ? HOME_SIMPLE : OPT_DEFAULT;
  b.set(new TextEncoder().encode(c.call), 20);
  b[COUNT_AT] = pairs.length;
  for (const id of off) b[32 + (id >> 3)] |= 1 << (id & 7);
  pairs.forEach(([id, v], i) => { b[PAIRS_AT + 2 * i] = id; b[PAIRS_AT + 2 * i + 1] = v; });
  return seal(b);
}

/** Did only bytes inside [off, off + 128) change between two apps of the same length? */
export function onlyBlockDiffers(base, patched, off) {
  if (!base || !patched || base.length !== patched.length) return false;
  for (let i = 0; i < base.length; i++) if (base[i] !== patched[i] && (i < off || i >= off + OPT_LEN)) return false;
  return true;
}

/**
 * Patch a copy of the verified app: { ok, app, why }. Checks after patching: the magic is still at off (and only
 * there), only the 128 block bytes differ from the verified app, and the block's CRC-32 is right.
 */
export function patchApp(app, off, block) {
  if (!block || block.length !== OPT_LEN || off % 4 || off < SYS_AT + 64 || off + OPT_LEN > app.length) {
    return { ok: false, why: 'the options block is not where it may be patched' };
  }
  const out = app.slice();
  out.set(block, off);
  const at = magicAt(out);
  if (at.length !== 1 || at[0] !== off) return { ok: false, why: 'the options block\'s magic is not where it was' };
  if (!crcOk(out.subarray(off, off + OPT_LEN))) return { ok: false, why: 'the options block\'s CRC-32 is wrong' };
  if (!onlyBlockDiffers(app, out, off)) return { ok: false, why: 'more than the options block would change' };
  return { ok: true, app: out };
}

/**
 * Right before sending: the app slot of the image against the verified package app. Only the options block (if
 * patched) may differ, the rest of the slot is the 0xFF padding putApp leaves, and a patched block's CRC is right.
 */
export function checkSlot(slot, pkgApp, off = -1) {
  if (!slot || slot.length < pkgApp.length) return { ok: false, why: 'the firmware slot is shorter than the package' };
  const app = slot.subarray(0, pkgApp.length);
  for (let i = pkgApp.length; i < slot.length; i++) if (slot[i] !== 0xFF) return { ok: false, why: 'the slot holds bytes past the package' };
  let same = true;
  for (let i = 0; i < pkgApp.length; i++) if (app[i] !== pkgApp[i]) { same = false; break; }
  if (same) return { ok: true, patched: false };
  if (off < 0) return { ok: false, why: 'it differs from the verified package' };
  if (!onlyBlockDiffers(pkgApp, app, off)) return { ok: false, why: 'it differs from the verified package outside the options block' };
  if (!crcOk(app.subarray(off, off + OPT_LEN))) return { ok: false, why: 'the options block\'s CRC-32 is wrong' };
  return { ok: true, patched: true };
}
