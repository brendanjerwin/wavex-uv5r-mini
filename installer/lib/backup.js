// WaveX UV-5R Mini installer: backup and restore over the normal-mode link.
// WaveX / wavexradio.com. Our own code.
//
// A backup is the whole 64 KB the programming link can read (0x0000-0xFFFF of the radio's external flash): channels,
// VFOs, settings, DTMF, and the radio's own calibration at 0xF000 (power, squelch, frequency trim), which no firmware
// file holds. It is read twice and kept only when both reads agree. A cable update never writes this flash, but a
// backup is the radio's only copy of its calibration, so it comes first.
//
// A restore writes only CHIRP's three areas (clone.js WRITABLE), only blocks that differ from a read taken just before,
// and reads each one back. Calibration is never written.

import { hello, readBlock, writeBlock, bye, BLOCK, WRITABLE, writeAllowed, scramble, riskyPayload } from './clone.js';
import { sha256, crc16 } from './ufw.js';

export const FORMAT = 'wavex-uv5rmini-backup';
export const SPAN = 0x10000;

function b64(bytes) {
  let s = '';
  for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  return btoa(s);
}
function unb64(s) { const b = atob(s); const o = new Uint8Array(b.length); for (let i = 0; i < b.length; i++) o[i] = b.charCodeAt(i); return o; }
const hx = b => Array.from(b, x => x.toString(16).padStart(2, '0')).join('');

/** Read the 64 KB twice. progress(fraction). Returns { image, info, identical, differs:[addr] }. */
export async function readAll(link, { log = () => {}, progress = () => {}, passes = 2 } = {}) {
  const info = await hello(link, { log });
  const reads = [];
  for (let p = 0; p < passes; p++) {
    const img = new Uint8Array(SPAN);
    for (let a = 0; a < SPAN; a += BLOCK) {
      img.set(await readBlock(link, a), a);
      progress((p * SPAN + a + BLOCK) / (passes * SPAN));
    }
    reads.push(img);
  }
  await bye(link);
  const differs = [];
  for (let a = 0; a < SPAN; a += BLOCK) {
    for (let i = 1; i < reads.length; i++) {
      if (!reads[0].subarray(a, a + BLOCK).every((v, k) => v === reads[i][a + k])) { differs.push(a); break; }
    }
  }
  return { image: reads[0], info, identical: differs.length === 0, differs };
}

/** Build the backup file (an object; JSON.stringify it to save). */
export async function makeBackupFile(read, radio = {}, tool = '', practice = false) {
  return {
    format: FORMAT, version: 1, created: new Date().toISOString(), tool, practice: !!practice,
    radio: { suffix: radio.suffix || '', firmware: radio.firmware || '', hardware: radio.hardware || '', kind: radio.kind || '',
      model: read.info.model.trim(), f: hx(read.info.f), m: hx(read.info.m) },
    span: [0, SPAN], passes: 2, identical: read.identical,
    sha256: await sha256(read.image),
    image: b64(read.image),
  };
}

/** Check and open a backup file (parsed JSON). Returns { image, file } or throws with the reason. */
export async function openBackupFile(obj) {
  if (!obj || obj.format !== FORMAT || obj.version !== 1) throw new Error('This is not a WaveX UV-5R Mini backup file.');
  const image = unb64(obj.image || '');
  if (image.length !== SPAN) throw new Error('The backup file is damaged (wrong size).');
  if (await sha256(image) !== obj.sha256) throw new Error('The backup file is damaged (its SHA-256 does not match).');
  return { image, file: obj };
}

const bcd = (b, o) => {
  let s = '';
  for (let i = 3; i >= 0; i--) { const v = b[o + i]; s += (v >> 4).toString(16) + (v & 15).toString(16); }
  return /^[0-9]{8}$/.test(s) ? parseInt(s, 10) * 10 : null;   // Hz
};
const txt = (b, o, n) => { let s = ''; for (let i = 0; i < n; i++) { const c = b[o + i]; if (!c || c === 0xFF) break; s += c >= 32 && c < 127 ? String.fromCharCode(c) : '?'; } return s.trim(); };

/** A short, readable summary of a backup image, so the owner can see it is his radio. */
export function summarize(img) {
  const ch = [];
  for (let i = 0; i < 999; i++) {
    const o = i * 32;
    if (img[o] === 0xFF) continue;
    const hz = bcd(img, o);
    if (!hz) continue;
    ch.push({ n: i + 1, mhz: hz / 1e6, name: txt(img, o + 20, 12) });
  }
  const cal = img.subarray(0xF000, 0xF280);
  const calPresent = img[0xF000] !== 0xFF;
  const pa = [0, 0x40, 0x80].map(f => [0, 0x10, 0x20, 0x30].map(r => cal.subarray(f + r, f + r + 16).filter(v => v && v !== 0xFF).length));
  const trim = img[0xF216];
  const suffix = txt(img, 0xF250, 5);
  return {
    channels: ch.length, first: ch.slice(0, 6),
    calibration: {
      present: calPresent, blank: cal.every(v => v === 0xFF), crc: crc16(cal),
      paRows: pa, trimIndex: trim, trimText: trim <= 16 ? (trim === 8 ? 'none' : ((trim - 8) * 0.5).toFixed(1) + ' ppm') : 'default',
      modelDigits: suffix, region: img[0xF255],
    },
  };
}

/**
 * Restore the CHIRP areas of a backup: read the radio first, write only the blocks that differ, read them back.
 * areas: which of WRITABLE to restore (default all three). Returns { written, same, verified }.
 */
export async function restore(link, image, { log = () => {}, progress = () => {}, areas = WRITABLE, dryRun = false,
  expect = null, otherRadioOk = false } = {}) {
  const plan = [];
  for (const [a, b] of areas) {
    if (!WRITABLE.some(([x, y]) => x === a && y === b)) throw new Error('Refused: not a restorable area.');
    for (let addr = a; addr < b; addr += BLOCK) plan.push(addr);
  }
  if (!plan.every(writeAllowed)) throw new Error('Refused: the plan leaves the restorable areas.');
  // one session: the read greeting (CHIRP sends it for writes too), the read-before, the writes, the read-back
  const info = await hello(link, { log, upload: false });
  const hx2 = b => Array.from(b, x => x.toString(16).padStart(2, '0')).join('');
  if (expect && (hx2(info.f) !== expect.f || hx2(info.m) !== expect.m)) {
    await bye(link);
    throw new Error('This radio greets differently from the radio the backup was made from (another model, region or ' +
      'firmware). Nothing was written.');
  }
  // the calibration tells radios apart: another radio's backup needs the owner's say-so
  let sameRadio = true;
  for (let a = 0xF000; a < 0xF280; a += BLOCK) {
    const now = await readBlock(link, a);
    if (!now.every((v, k) => v === image[a + k])) { sameRadio = false; break; }
  }
  if (!sameRadio && !otherRadioOk && !dryRun) {
    await bye(link);
    throw new Error('This backup was made from another radio (its calibration differs from this one\'s). Tick "from ' +
      'another radio" to restore its channels and settings anyway; the calibration is never written. Nothing was written.');
  }
  const todo = [];
  for (let i = 0; i < plan.length; i++) {
    const now = await readBlock(link, plan[i]);
    const want = image.subarray(plan[i], plan[i] + BLOCK);
    if (!now.every((v, k) => v === want[k])) todo.push(plan[i]);
    progress(0.4 * (i + 1) / plan.length);
  }
  log(`${todo.length} of ${plan.length} blocks differ from the backup.`);
  const risky = todo.filter(a => riskyPayload(scramble(image.subarray(a, a + BLOCK))) >= 0);
  if (dryRun || !todo.length) { await bye(link); return { written: 0, same: plan.length - todo.length, verified: true, todo, sameRadio, risky }; }
  if (risky.length) {
    await bye(link);
    throw new Error(`Block ${risky[0].toString(16).toUpperCase()} can't be written safely (a byte pattern that would read as a ` +
      'write into the calibration if the radio missed one byte). Change that channel\'s name and try again. Nothing was written.');
  }
  for (let i = 0; i < todo.length; i++) {
    await writeBlock(link, todo[i], image.subarray(todo[i], todo[i] + BLOCK));
    progress(0.4 + 0.4 * (i + 1) / todo.length);
  }
  let verified = true;
  for (let i = 0; i < todo.length; i++) {
    const back = await readBlock(link, todo[i]);
    if (!back.every((v, k) => v === image[todo[i] + k])) { verified = false; log(`Block ${todo[i].toString(16)} reads back different.`); }
    progress(0.8 + 0.2 * (i + 1) / todo.length);
  }
  await bye(link);
  return { written: todo.length, same: plan.length - todo.length, verified, todo, sameRadio };
}
