// WaveX UV-5R Mini installer: the owner's own stock file, known by its pin and kept in their own browser.
// WaveX / wavexradio.com. Our own code.
//
// Baofeng's stock file is never in this page. The owner picks (or drops) their copy once; the page knows which kind it
// is by its size and SHA-256 (the name doesn't matter) and keeps it in that browser (IndexedDB), so later updates
// don't ask again. Every time a kept file is used it is checked against its pin again; one that no longer matches is
// dropped with a plain message. Nothing here leaves the computer.

import { sha256 } from './ufw.js';
import { KINDS } from './kinds.js';

export const STOCK_MAX = 1 << 20;            // a stock file is about 500 KB
export const RECORD_VERSION = 2;

/** Which kind a file is, by its size and SHA-256 against every pinned stock file. Returns { kind (or null), sha }. */
export async function identifyStock(bytes, kinds = KINDS) {
  if (!(bytes instanceof Uint8Array) || !bytes.length || bytes.length > STOCK_MAX) return { kind: null, sha: '' };
  const sha = await sha256(bytes);
  const kind = Object.values(kinds).find(k => k && k.stock && k.stock.size === bytes.length && k.stock.sha256 === sha) || null;
  return { kind, sha };
}

/** What the page keeps in this browser for a recognised stock file (key: the kind's id). */
export function stockRecord(bytes, name, kind, sha, at = Date.now()) {
  return { v: RECORD_VERSION, kind: kind.id, name: String(name || kind.stock.file).slice(0, 120), at,
    size: bytes.length, sha256: sha, bytes: bytes.slice() };
}

/**
 * Check a kept record against the kind's pin, as if it were picked again. Returns { ok: true, bytes, name, at } or
 * { ok: false, why } (why: a few plain words for the message). Anything unreadable, another size or another SHA-256
 * fails; the page then drops the record.
 */
export async function checkStored(rec, kind) {
  if (!rec || typeof rec !== 'object') return { ok: false, why: 'it could not be read' };
  let b = rec.bytes;
  if (b instanceof ArrayBuffer) b = new Uint8Array(b);
  if (!(b instanceof Uint8Array)) return { ok: false, why: 'it could not be read' };
  if (b.length !== kind.stock.size) return { ok: false, why: 'its size changed' };
  if (await sha256(b) !== kind.stock.sha256) return { ok: false, why: 'its SHA-256 changed' };
  return { ok: true, bytes: b, name: typeof rec.name === 'string' && rec.name ? rec.name.slice(0, 120) : kind.stock.file,
    at: Number.isFinite(rec.at) ? rec.at : 0 };
}
