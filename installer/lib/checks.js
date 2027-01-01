// WaveX UV-5R Mini installer: what is checked before anything is sent to a radio, and how images are prepared.
// WaveX / wavexradio.com. Our own code. Every check runs again right before the flash; none can be turned off.

import { readUfw, flashDiff, sha256, make88Safe, hex, u32, cstr } from './ufw.js';
import { applyPatch } from './patch.js';

const eq = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
export const WAVEX_UPDATE_MARK = 'WAVEX-UPDATE-MODE/1';     // our firmware declares its cable update mode with this

// Open UV-5R Mini's core + system layout (their src/module/map.h, src/core/core.c). WaveX Mini runs on their core:
// the core at 0x01E00100 holds the cable update mode and starts the system at 0x01E06000 only if the system's
// 64-byte header passes the test below; otherwise the radio shows NO SYSTEM and waits in update mode.
export const CORE_MARK = 'OPENUV5R-UPDATE-MODE/1';          // the core's own update-mode marker (variant/nrfb.c)
const XIP_APP = 0x01E00100, MAP_SYSTEM = 0x01E06000, MAP_SYSTEM_END = 0x01E52000;
const SYS_MAGIC = 0x3153554F, MAP_LAYOUT = 4;
export const SYS_AT = MAP_SYSTEM - XIP_APP;                 // 0x5F00: where the system header sits in the app

/**
 * Does the app start with a known update core for this kind (app bytes 0..0x5F00, 0xFF-padded)? The core is the part
 * that holds the cable update mode, so only cores pinned in KINDS pass.
 */
export async function coreCheck(app, kind) {
  if (app.length < SYS_AT) return { ok: false, why: 'the firmware is shorter than an update core' };
  const sha = await sha256(app.subarray(0, SYS_AT));
  const cores = Array.isArray(kind.cores) ? kind.cores : [];
  const ok = cores.includes(sha);
  return { ok, sha, why: ok ? '' : cores.length ? 'not a known update core' : 'no update core is known for this kind of radio yet' };
}

/** Is this app Open's core + a system, and is the system header one this radio's core starts? */
export function coreSystemCheck(app, kind) {
  const mark = new TextEncoder().encode(CORE_MARK);
  if (indexOf(app.subarray(0, Math.min(app.length, SYS_AT)), mark) < 0) return { coreSystem: false };
  if (app.length < SYS_AT + 64) return { coreSystem: true, ok: false, why: 'the system part is missing' };
  const head = { magic: u32(app, SYS_AT), layout: u32(app, SYS_AT + 4), kind: u32(app, SYS_AT + 8),
    entry: u32(app, SYS_AT + 12), end: u32(app, SYS_AT + 16), build: cstr(app, SYS_AT + 24, 40) };
  const why = head.magic !== SYS_MAGIC ? 'no system header'
    : head.layout !== MAP_LAYOUT ? 'system layout ' + head.layout + ', the core wants ' + MAP_LAYOUT
      : !kind.sysKind ? 'this installer does not know which system kind your radio needs'
        : head.kind !== kind.sysKind ? `the system is for kind ${head.kind}, your radio needs kind ${kind.sysKind}`
          : head.entry < MAP_SYSTEM || head.entry >= MAP_SYSTEM_END ? 'the system entry ' + hex(head.entry, 8) + ' is outside the system'
            : head.end > MAP_SYSTEM_END || head.end <= head.entry ? 'the system end ' + hex(head.end, 8) + ' is outside the system'
              : head.end - XIP_APP > app.length ? 'the system claims more bytes than the firmware has' : '';
  return { coreSystem: true, ok: !why, why, head };
}

/** The radio's to-stock image: the stock file (checked by its SHA-256) plus MM9PDY's loader patch. */
export async function prepareToStock(kind, stock, patch) {
  if (stock.length !== kind.stock.size || await sha256(stock) !== kind.stock.sha256) {
    throw new Error(`This is not ${kind.stock.file} (its size or SHA-256 differs). It must be the stock file for ` +
      `${kind.label}. Nothing was built.`);
  }
  if (!patch || patch.stock['.ufw'].sha256 !== kind.stock.sha256 || patch.result['.ufw'].sha256 !== kind.flashable.sha256) {
    throw new Error('The loader patch is not the one for this radio. Nothing was built.');
  }
  const out = await applyPatch(patch, stock);
  if (await sha256(out) !== kind.flashable.sha256) throw new Error('internal: unexpected to-stock image');
  return out;
}

/**
 * Check an image for a kind of radio against the kind's own to-stock image (ref). Returns { ok, checks, safe88,
 * toStock, sha }. A to-stock image (and its 0x88-safe copy) passes; so will a WaveX build once it carries our update
 * mode marker. Any other file is refused.
 */
export async function checkImage(img, kind, ref) {
  const checks = [];
  const add = (what, ok, detail = '') => { checks.push({ what, ok: !!ok, detail }); return !!ok; };
  const r = readUfw(img);
  const bad = r.checks.filter(c => !c.ok);
  add('File structure and every CRC', r.ok, r.ok ? r.checks.length + ' checks' : bad.map(c => c.what).join(', '));
  if (!r.ok) return { ok: false, checks, r };
  const lsha = r.loader && !r.loader.blank ? await sha256(r.loader.bytes) : '';
  add('Update loader is the one for this radio', lsha === kind.loader, lsha ? lsha.slice(0, 12) + '...' : 'no loader');
  add('Flash layout matches this radio', r.vm === kind.vm, r.vm ? hex(r.vm, 5) : 'no VM entry');
  const R = readUfw(ref);
  const d = flashDiff(img, ref);
  const safe88 = r.area.terminal === 1;
  const win = [kind.appWindow, [0x4000, 0x4004], [0x4020, 0x4024]];
  if (safe88) win.push([0x400E, 0x4010]);
  const outside = d.lengthDiffers ? ['length'] : d.addrs.filter(a => !win.some(([x, y]) => a >= x && a < y));
  add('Everything outside the app is stock', !outside.length,
    d.lengthDiffers ? 'flash.bin length differs' : outside.length ? 'differs at ' + hex(outside[0], 5) : 'checked ' + R.files['flash.bin'].len + ' bytes');
  const stockApp = eq(r.app, R.app);
  const marker = new TextEncoder().encode(WAVEX_UPDATE_MARK);
  const hasMark = !stockApp && indexOf(r.app, marker) >= 0;
  add('The new firmware keeps the cable update mode', stockApp || hasMark, stockApp ? 'stock app' : hasMark ? 'WaveX update mode' : 'unknown app: refused');
  if (!stockApp) {
    // not stock: the firmware must carry a pinned update core, and that core must start its system
    const cc = await coreCheck(r.app, kind);
    add('The known update core (cable update mode)', cc.ok, cc.ok ? 'core SHA-256 ' + cc.sha.slice(0, 16) + '...' : cc.why);
    const cs = coreSystemCheck(r.app, kind);
    add('Open core: the system header is for this radio', cs.coreSystem && cs.ok, !cs.coreSystem ? 'no core'
      : cs.ok ? `kind ${cs.head.kind}, ${hex(cs.head.end - XIP_APP, 5)} bytes from the core` : cs.why);
  }
  const sha = await sha256(img);
  const safeRefSha = await sha256(make88Safe(ref));
  const toStock = stockApp && (sha === kind.flashable.sha256 || sha === safeRefSha);
  if (stockApp) add('Exactly the stock firmware', toStock, toStock ? (safe88 ? 'stock, 0x88-safe copy' : 'stock') : 'differs');
  return { ok: checks.every(c => c.ok), checks, r, safe88, toStock, sha };
}

function indexOf(hay, needle) {
  outer: for (let i = 0; i + needle.length <= hay.length; i++) {
    for (let k = 0; k < needle.length; k++) if (hay[i + k] !== needle[k]) continue outer;
    return i;
  }
  return -1;
}
