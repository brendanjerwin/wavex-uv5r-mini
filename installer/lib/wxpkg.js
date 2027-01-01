// WaveX UV-5R Mini installer: WaveX Mini firmware packages (.wxmini).
// WaveX / wavexradio.com. Our own code.
//
// A package carries only WaveX's own app, never Baofeng's bytes. The page puts the app into the to-stock image it
// built from the owner's own stock file (putApp), uses the 0x88-safe directory where the kind needs it and the
// package allows it, and then every image check runs again right before sending, as for stock.

import { sha256 } from './ufw.js';
import { WAVEX_UPDATE_MARK, coreCheck, coreSystemCheck } from './checks.js';
import { packageOptions } from './options.js';
import { updaterOk } from './fast.js';

export const PKG_FORMAT = 'wavex-uv5rmini-app';
export const PKG_FORMAT_VERSION = 1;
const MAX_TEXT = 4 * 1024 * 1024;              // a package is a few hundred KB of base64

export class PackageError extends Error {}

/** Strict base64: only the standard alphabet, padded to a multiple of 4. Returns null on anything else. */
export function b64decode(s) {
  if (typeof s !== 'string' || s.length % 4 !== 0 || !/^[A-Za-z0-9+/]*={0,2}$/.test(s)) return null;
  let bin;
  try { bin = atob(s); } catch (e) { return null; }
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}
export function b64encode(bytes) {
  let bin = '';
  for (let i = 0; i < bytes.length; i += 0x8000) bin += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  return btoa(bin);
}

// text from a package is shown on the page: no control characters, a length limit
function clean(v, max, lines = false) {
  if (typeof v !== 'string') return '';
  const re = lines ? /[\u0000-\u0008\u000B-\u001F\u007F]/g : /[\u0000-\u001F\u007F]/g;
  return v.replace(re, '').slice(0, max);
}

export function indexOf(hay, needle) {
  outer: for (let i = 0; i + needle.length <= hay.length; i++) {
    for (let k = 0; k < needle.length; k++) if (hay[i + k] !== needle[k]) continue outer;
    return i;
  }
  return -1;
}

/**
 * Open and check a package for one kind of radio. text: the file's text. kind: a KINDS entry (or the practice kind).
 * slot: the size of the app slot in that kind's to-stock image. Throws PackageError with a plain message.
 * Returns { name, version, kinds, app, sha256, size, use88Safe, credits, licence, options }. options: what the builder
 * may write into the app's options block (lib/options.js packageOptions): { state: 'none' | 'unusable' | 'ok', ... }.
 * Options never make a package pass or fail: without usable ones it installs as it is.
 */
export async function openPackage(text, kind, slot) {
  if (typeof text !== 'string' || text.length > MAX_TEXT) throw new PackageError('This file is too big to be a WaveX Mini package.');
  let p;
  try { p = JSON.parse(text); } catch (e) { throw new PackageError('This is not a WaveX Mini package (it is not readable as one).'); }
  if (!p || typeof p !== 'object' || p.format !== PKG_FORMAT) throw new PackageError('This is not a WaveX Mini package.');
  if (p.formatVersion !== PKG_FORMAT_VERSION) {
    throw new PackageError(`This package needs a newer installer (package format ${clean(String(p.formatVersion), 8)}). ` +
      'Get the latest installer from wavexradio.com.');
  }
  const kinds = Array.isArray(p.kinds) ? p.kinds.filter(k => typeof k === 'string').map(k => clean(k, 32)) : [];
  if (!kind || !kinds.includes(kind.id)) {
    throw new PackageError(`This package is not for your radio (${kind ? kind.label : 'no radio chosen'}). ` +
      `It was built for: ${kinds.join(', ') || 'no radio listed'}. Nothing was changed.`);
  }
  const a = p.app;
  if (!a || typeof a !== 'object' || !Number.isInteger(a.size) || a.size <= 0) throw new PackageError('The package is damaged: it has no firmware size.');
  if (a.size > slot) {
    throw new PackageError(`The firmware is ${a.size.toLocaleString('en-US')} bytes, but your radio's firmware slot holds ` +
      `${slot.toLocaleString('en-US')}. It is refused.`);
  }
  const app = b64decode(a.base64);
  if (!app || app.length !== a.size) throw new PackageError(`The package is damaged: its firmware is not ${a.size.toLocaleString('en-US')} bytes.`);
  if (typeof a.sha256 !== 'string' || !/^[0-9a-f]{64}$/.test(a.sha256)) throw new PackageError('The package is damaged: it has no SHA-256.');
  const sha = await sha256(app);
  if (sha !== a.sha256) throw new PackageError('The package is damaged: the firmware\'s SHA-256 differs from the one in the package.');
  if (indexOf(app, new TextEncoder().encode(WAVEX_UPDATE_MARK)) < 0) {
    throw new PackageError('This firmware does not declare the WaveX cable update mode, so it is refused: without it the ' +
      'radio could not take another update over the cable.');
  }
  // the update core (app bytes 0..0x5F00) holds the cable update mode: only a core pinned for this kind passes
  const cc = await coreCheck(app, kind);
  if (!cc.ok) {
    throw new PackageError('This firmware doesn\'t carry the known update core, so it could leave the radio without a ' +
      'cable update mode. It is refused.');
  }
  // and the core must start the system: its header must be one this radio's core accepts (else: NO SYSTEM)
  const cs = coreSystemCheck(app, kind);
  if (!cs.coreSystem || !cs.ok) {
    throw new PackageError(`The firmware's system part is not right for your radio: ${cs.why || 'no system header'}. Its ` +
      'core would show "NO SYSTEM" instead of starting it, so it is refused.');
  }
  // the fast update's own sector, from 0.2.7 on: without a good one the package only installs the usual way
  let fast = null;
  if (p.fast && typeof p.fast === 'object') {
    const f = b64decode(p.fast.base64);
    if (!f || p.fast.sha256 !== await sha256(f) || !updaterOk(f, kind)) throw new PackageError('The package is damaged: its fast-update part is not right.');
    fast = f;
  }
  return {
    fast, name: clean(p.name, 40) || 'WaveX Mini', version: clean(p.version, 40) || '?', kinds, app, sha256: sha, size: a.size,
    use88Safe: p.use88Safe === true, credits: clean(p.credits, 4000, true), licence: clean(p.licence, 40000, true),
    coreSystem: true, coreSha: cc.sha, build: clean(cs.head.build, 40), options: packageOptions(app, p.options),
  };
}

/** Make a package text from an app (the WaveX build uses the same format; practice mode makes a pretend one). */
export async function makePackage(app, { name = 'WaveX Mini', version, kinds, use88Safe = true, credits = '', licence = '', options, fast } = {}) {
  return JSON.stringify({
    format: PKG_FORMAT, formatVersion: PKG_FORMAT_VERSION, name, version, kinds,
    app: { size: app.length, sha256: await sha256(app), base64: b64encode(app) },
    use88Safe, credits, licence, ...(options ? { options } : {}),
    ...(fast ? { fast: { size: fast.length, sha256: await sha256(fast), base64: b64encode(fast) } } : {}),
  }, null, 1);
}
