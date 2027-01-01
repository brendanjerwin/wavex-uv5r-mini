// WaveX UV-5R Mini installer: apply one of MM9PDY's release patches (format 1) to a stock file.
// WaveX / wavexradio.com. Our own code, written from the format's public description (Codeplug Studio's UV-5R Mini
// firmware notes). The patches themselves are MM9PDY's, shipped unmodified with his licence notice: his to-stock
// patches add the update loader the stock file lacks.
//
// Apply: check the stock size and SHA-256, copy, write each edit, cut to `truncate`, append, check the result's size
// and SHA-256. Nothing comes out unless every check passes.

import { sha256 } from './ufw.js';

const HEX = /^(?:[0-9a-f]{2})*$/;
const SHA = /^[0-9a-f]{64}$/;

function fromHex(s) {
  const out = new Uint8Array(s.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(s.substr(i * 2, 2), 16);
  return out;
}

/** Check a patch's shape. Returns the patch or throws with the reason. */
export function checkPatch(p) {
  const bad = why => { throw new Error('This patch file is not one we can use: ' + why + '.'); };
  if (!p || typeof p !== 'object') bad('not JSON');
  if (p.name !== 'baofeng-uv5rmini-firmware') bad('it is not a UV-5R Mini firmware patch');
  if (p.format !== 1) bad('unknown format ' + p.format);
  for (const k of ['stock', 'result']) {
    const v = p[k];
    if (!v || Object.keys(v).length !== 1 || !v['.ufw']) bad(k + ' must name exactly one .ufw');
    if (!SHA.test(v['.ufw'].sha256 || '') || !Number.isInteger(v['.ufw'].size) || v['.ufw'].size <= 0) bad(k + ' hash or size');
  }
  if (!Array.isArray(p.edits) || p.edits.length > 4096) bad('edits');
  if (!Number.isInteger(p.truncate) || p.truncate < 0 || p.truncate > p.stock['.ufw'].size) bad('truncate');
  if (typeof p.append !== 'string' || !HEX.test(p.append)) bad('append');
  let end = 0;
  for (const e of p.edits) {
    if (!Number.isInteger(e.offset) || typeof e.hex !== 'string' || !e.hex.length || !HEX.test(e.hex)) bad('an edit');
    if (e.offset < end || e.offset + e.hex.length / 2 > p.truncate) bad('edits out of order, overlapping or past the cut');
    end = e.offset + e.hex.length / 2;
  }
  if (p.truncate + p.append.length / 2 > 0x100000) bad('the result would pass 1 MB');
  if (p.loader && p.loader.sha256 && !SHA.test(p.loader.sha256)) bad('loader hash');
  return p;
}

/** Apply a checked patch to the stock bytes. Async (SHA-256). Returns the result bytes or throws. */
export async function applyPatch(p, stock) {
  checkPatch(p);
  const want = p.stock['.ufw'];
  if (stock.length !== want.size || await sha256(stock) !== want.sha256) {
    throw new Error('This is not the stock file the patch is for (its size or SHA-256 differs). Nothing was built.');
  }
  const out = new Uint8Array(p.truncate + p.append.length / 2);
  out.set(stock.subarray(0, p.truncate), 0);
  for (const e of p.edits) out.set(fromHex(e.hex), e.offset);
  out.set(fromHex(p.append), p.truncate);
  const res = p.result['.ufw'];
  if (out.length !== res.size || await sha256(out) !== res.sha256) {
    throw new Error('The patched file is not the one the patch promises (size or SHA-256 differs). Nothing was built.');
  }
  return out;
}
