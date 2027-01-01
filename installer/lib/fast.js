// WaveX UV-5R Mini installer: the fast update, for a radio that already runs WaveX Mini 0.2.7 or newer.
// WaveX / wavexradio.com. Our own code, for our own radio code (WaveX Mini src/wavex/fup.h, docs/CPS-LINK.md, area 12).
//
// The new WaveX goes over the ordinary programming link at 115200 into free memory of the radio, which checks it, restarts
// and puts it in by itself. The core with the cable update mode isn't sent: the package's must be the pinned one, the same
// the radio has. Baofeng's stock file isn't needed.
//
//   'X' op area off(u32 LE) len(u16 LE) [data] crc16(u16 LE)     -> 06, or 15: refused

import { crc16 } from './ufw.js';
import { crc32 } from './options.js';
import { IDENT, CloneError, bye } from './clone.js';

export const FAST_AREA = 12;
export const FAST_CAP = 0x10;
export const FAST_BLOCK = 512;
const SYS_FROM = 0x5F00;
const SYS_MAX = 0x71000;
const FUP_LEN = 4096;

const le = (v, n) => Array.from({ length: n }, (_, i) => Math.floor(v / 2 ** (8 * i)) & 255);
const u32 = (b, o) => (b[o] | b[o + 1] << 8 | b[o + 2] << 16 | b[o + 3] << 24) >>> 0;

/** Is this the updater a package may carry: a system header the core takes, for that kind, and our name in it. */
export function updaterOk(fup, kind) {
  return !!fup && fup.length === FUP_LEN && u32(fup, 0) === 0x3153554F && u32(fup, 4) === 4 && u32(fup, 8) === kind.sysKind &&
    u32(fup, 12) === 0x01E06080 && u32(fup, 16) === 0x01E07000 && String.fromCharCode(...fup.subarray(24, 36)) === 'WaveX update' &&
    fup.subarray(0x40, 0x50).every(x => x === 0xFF);
}

/** What is sent: the system part, the updater, the lengths and checksums. */
export function fastPayload(app, fup, kind) {
  if (!updaterOk(fup, kind)) throw new Error('This version can\'t be installed the fast way.');
  const n = app.length - SYS_FROM, len = n + 31 & ~31;
  if (n < 0x4D000 || len > SYS_MAX) throw new Error('This version\'s size is not right for the fast way.');
  const out = new Uint8Array(len + FUP_LEN + 16).fill(0xFF);
  out.set(app.subarray(SYS_FROM), 0);
  out.set(fup, len);
  out.set([0x57, 0x58, 0x55, 0x50, ...le(len, 4), ...le(crc32(out, 0, len), 4), ...le(crc32(fup), 4)], len + FUP_LEN);
  return out;
}

/** The number of the build in an app: the radio tells the same for the one it runs. */
export const buildOf = app => u32(app, SYS_FROM + 0x14);

export function xFrame(op, area, off, len, data = null) {
  const f = new Uint8Array(9 + (data ? data.length : 0) + 2);
  f.set([0x58, op, area, ...le(off, 4), ...le(len, 2)]);
  if (data) f.set(data, 9);
  f.set(le(crc16(f.subarray(0, f.length - 2)), 2), f.length - 2);
  return f;
}

async function answer(link, ms) {
  const end = link.now() + ms;
  while (link.now() < end) {
    const b = await link.readBytes(1, Math.max(1, end - link.now()));
    if (!b) return '';
    if (b[0] === 0x06) return 'ok';
    if (b[0] === 0x15) return 'no';
  }
  return '';
}

/** Open a session and ask what runs on the radio: { version, caps, fast }, or null: it answers, but isn't WaveX. */
export async function askRadio(link, { tries = 2 } = {}) {
  for (let k = 0; ; k++) {
    await link.drain();
    await link.write(IDENT);
    if (await answer(link, 1300) === 'ok') break;
    if (k + 1 >= tries) throw new CloneError('The radio did not answer. Is it switched on at its normal screen, with the ' +
      'cable pushed all the way in? Close CHIRP and any other program or tab using the cable.');
    await link.pause(3300);                      // a session still open ends by itself after 3 s
  }
  await link.pause(50); await link.drain();
  await link.write(xFrame(0, 0, 0, 0));
  const head = await link.readBytes(9, 900);
  if (!head || head[0] !== 0x58 || head[1] !== 0 || head[2] !== 0 || head[7] !== 32 || head[8] !== 0) return null;
  const rest = await link.readBytes(34, 900);
  if (!rest) return null;
  const all = new Uint8Array([...head, ...rest]), d = rest.subarray(0, 32);
  if (crc16(all.subarray(0, 41)) !== (all[41] | all[42] << 8) || String.fromCharCode(...d.subarray(0, 4)) !== 'WXM2') return null;
  const version = String.fromCharCode(...d.subarray(4, 20)).replace(/\0.*$/, '').replace(/[^\x20-\x7e]/g, '');
  const caps = u32(d, 20);
  return { version, caps, fast: (caps & FAST_CAP) !== 0, public: (d[24] & 1) === 1, build: u32(d, 28) };
}

/** Send it, in an open session. Nothing the radio uses changes before the commit is accepted. */
export async function sendFast(link, data, { progress = () => {}, stop = { requested: false }, log = () => {} } = {}) {
  let again = 0;
  for (let at = 0; at < data.length; at += FAST_BLOCK) {
    if (stop.requested) { await bye(link); return { ok: false, stopped: true }; }
    const part = data.subarray(at, Math.min(at + FAST_BLOCK, data.length));
    const f = xFrame(2, FAST_AREA, at, part.length, part);
    let r = '';
    for (let k = 0; k < 6 && r !== 'ok'; k++) {
      if (k) { again++; await link.pause(250); }   // the radio drops half a block after 50 ms of quiet
      await link.drain();
      await link.write(f);
      r = await answer(link, 1500);
      if (r === 'no' && at === 0 && k >= 1) {
        throw new CloneError('The radio refused the update. Its battery may be under 20 %: charge it and try again.');
      }
    }
    if (r !== 'ok') throw new CloneError(`The radio stopped answering at ${Math.floor(at / 1024)} KB. Nothing was changed on it: ` +
      'it still has the WaveX it had. Check the cable and try again.');
    progress((at + part.length) / data.length);
  }
  if (again) log(`${again} block(s) sent again.`);
  await link.drain();
  await link.write(xFrame(3, FAST_AREA, data.length, 0));
  const r = await answer(link, 20000);
  if (r !== 'ok') {
    throw new CloneError('The radio checked what it got and did not take it. Nothing was changed on it: it still has the ' +
      'WaveX it had. Try again.');
  }
  await bye(link);
  return { ok: true, again };
}
