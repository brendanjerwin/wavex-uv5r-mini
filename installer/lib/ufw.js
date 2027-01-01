// WaveX UV-5R Mini installer: the JieLi .ufw update file (AC695N).
// WaveX / wavexradio.com. Our own code.
//
// The file format facts come from public notes, credited on the page: Open UV-5R Mini's docs/FIRMWARE.md and
// UPDATE-MODE.md, Codeplug Studio's UV-5R Mini reference (firmware.md) and the NRFB V0.05 recovery notes (Open UV-5R
// Mini pull request #85).
//
// Layout of the file:
//   0x000  header, one 0x40-byte block of the JieLi cipher (key 0xFFFF):
//          +0 CRC of header bytes 2..0x3F (plain), +2 CRC of the file table as stored, +8 file count, +0x10 chip "AC695N"
//   0x040  file table, 0x50 bytes a file, each its own cipher block (key 0xFFFF):
//          +4 CRC of the file's bytes as stored, +8 offset, +12 length, +0x40 name
//   files  flash.bin (the image of flash from 0x1000), ota.bin (the update loader, or 0x200 bytes of 0xFF)
// flash.bin: a 32-byte header (+0 CRC of bytes 2..31), 32-byte entries from +0x20 (uboot.boot, isd_config.ini,
//   app_dir_head, ...). The app area starts at flash.bin + 0x3000 (flash 0x4000); each 32-byte block of it is
//   ciphered with key 0xB50F ^ ((offset in the area >> 2) & 0xFFFF).
// App area directory (plain), 32 bytes an entry: +0 CRC of entry bytes 2..31, +2 data CRC, +4 address or offset,
//   +8 length, +14 (app_area_head only) 0 = the loader goes on to check the next area, 1 = this is the last area,
//   +16 name. app_area_head's data CRC covers area bytes 0x20..length; app.bin's covers its own bytes.
// ota.bin: one plain 32-byte entry "uart_user.bin" (+0 entry CRC of bytes 2..31, +2 data CRC, +4 offset, +8 length,
//   +12 attribute 0x41) and the packed loader after it.
//
// Every CRC is CRC-16/XMODEM (poly 0x1021, init 0).

export const FLASH_SOC = 0x1000;       // flash address of flash.bin's first byte
export const AREA_IN_FLASH = 0x3000;   // the app area inside flash.bin
export const AREA_SOC = 0x4000;        // ... at this flash address: the cable update writes from here
export const AREA_END = 0x7C000;       // ... up to here
export const AREA_LEN = AREA_END - AREA_SOC;   // 0x78000, the length the loader announces
export const APP_IN_AREA = 0x100;      // app.bin inside the app area (it runs at 0x01E00100)
export const CHIP_KEY = 0xB50F;
export const TERMINAL_AT = 14;         // app_area_head: the "last area" word

const CRC_TABLE = (() => {
  const t = new Uint16Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i << 8;
    for (let k = 0; k < 8; k++) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xFFFF : (c << 1) & 0xFFFF;
    t[i] = c;
  }
  return t;
})();

/** CRC-16/XMODEM of bytes[start..end). */
export function crc16(bytes, start = 0, end = bytes.length, crc = 0) {
  for (let i = start; i < end; i++) crc = ((crc << 8) & 0xFFFF) ^ CRC_TABLE[((crc >> 8) ^ bytes[i]) & 0xFF];
  return crc;
}

const step = k => (k & 0x8000 ? ((k << 1) ^ 0x1021) : (k << 1)) & 0xFFFF;

/** The JieLi cipher (XOR with a CRC-16 shift-register stream). Its own inverse. Returns a new array. */
export function jlCrypt(src, key = 0xFFFF, start = 0, end = src.length) {
  const out = new Uint8Array(end - start);
  for (let i = start; i < end; i++) { out[i - start] = src[i] ^ (key & 0xFF); key = step(key); }
  return out;
}

/** Cipher or decipher app-area bytes; areaOffset is where src[0] sits in the area (a multiple of 32). */
export function areaCrypt(src, areaOffset = 0) {
  if (areaOffset % 32) throw new Error('area offset must be a multiple of 32');
  const out = new Uint8Array(src.length);
  for (let s = 0; s < src.length; s += 32) {
    let key = CHIP_KEY ^ (((areaOffset + s) >> 2) & 0xFFFF);
    const e = Math.min(s + 32, src.length);
    for (let i = s; i < e; i++) { out[i] = src[i] ^ (key & 0xFF); key = step(key); }
  }
  return out;
}

export const u16 = (b, o) => b[o] | (b[o + 1] << 8);
export const u32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
export function put16(b, o, v) { b[o] = v & 0xFF; b[o + 1] = (v >>> 8) & 0xFF; }
export function put32(b, o, v) { b[o] = v & 0xFF; b[o + 1] = (v >>> 8) & 0xFF; b[o + 2] = (v >>> 16) & 0xFF; b[o + 3] = (v >>> 24) & 0xFF; }
export function cstr(b, o, max) {
  let s = '';
  for (let i = o; i < o + max && i < b.length; i++) {
    const c = b[i];
    if (c === 0 || c === 0xFF) break;
    s += String.fromCharCode(c);
  }
  return s;
}
export const hex = (v, n = 4) => '0x' + v.toString(16).toUpperCase().padStart(n, '0');
const printable = s => s.length > 0 && /^[\x20-\x7e]+$/.test(s);

async function subtle() {
  if (globalThis.crypto && globalThis.crypto.subtle) return globalThis.crypto.subtle;
  throw new Error('this browser has no Web Crypto');
}
/** SHA-256 as 64 lowercase hex characters. */
export async function sha256(bytes) {
  const d = new Uint8Array(await (await subtle()).digest('SHA-256', bytes));
  return Array.from(d, x => x.toString(16).padStart(2, '0')).join('');
}

function entry(plain, o) {
  return {
    at: o, crc: u16(plain, o), dataCrc: u16(plain, o + 2), addr: u32(plain, o + 4), len: u32(plain, o + 8),
    attr: u16(plain, o + 12), word14: u16(plain, o + 14), name: cstr(plain, o + 16, 16),
    crcOk: crc16(plain, o + 2, o + 32) === u16(plain, o),
  };
}

/**
 * Read a .ufw and check every CRC in it. Never throws on bad data: problems come back in `checks`.
 * Returns { ok, checks:[{what, ok, detail}], files:{name:{off,len,crc,...}}, area:{...}, loader:{...} }.
 */
export function readUfw(u) {
  const checks = [];
  const add = (what, ok, detail = '') => { checks.push({ what, ok: !!ok, detail }); return !!ok; };
  const r = { size: u.length, checks, files: {}, ok: false };
  if (!add('Size', u.length >= 0x40 + 0x50 && u.length <= 0x100000, u.length + ' bytes')) return r;

  const hdr = jlCrypt(u, 0xFFFF, 0, 0x40);
  r.chip = cstr(hdr, 0x10, 16);
  add('Chip', r.chip === 'AC695N', r.chip || 'none');
  add('Header CRC', crc16(hdr, 2, 0x40) === u16(hdr, 0));
  const n = u16(hdr, 8);
  r.count = n;
  if (!add('File table', n >= 1 && n <= 8 && 0x40 + 0x50 * n <= u.length, n + ' files')) return r;
  add('File table CRC', crc16(u, 0x40, 0x40 + 0x50 * n) === u16(hdr, 2));
  for (let i = 0; i < n; i++) {
    const at = 0x40 + 0x50 * i;
    const rec = jlCrypt(u, 0xFFFF, at, at + 0x50);
    const f = { name: cstr(rec, 0x40, 16), at, crc: u16(rec, 4), off: u32(rec, 8), len: u32(rec, 12), head: rec.slice(0, 8) };
    if (!add('File ' + (f.name || '#' + i), printable(f.name) && f.off + f.len <= u.length && f.off >= 0x40 + 0x50 * n,
      printable(f.name) ? hex(f.off, 5) + ' + ' + hex(f.len, 5) : 'unreadable record')) continue;
    f.crcOk = crc16(u, f.off, f.off + f.len) === f.crc;
    add(f.name + ' CRC', f.crcOk);
    r.files[f.name] = f;
  }
  const fl = r.files['flash.bin'], ota = r.files['ota.bin'];
  add('Holds flash.bin and ota.bin', fl && ota && n === 2, Object.keys(r.files).join(', '));
  if (!fl) return finish(r);

  // flash.bin header and its entries
  const fh = jlCrypt(u, 0xFFFF, fl.off, fl.off + 32);
  add('flash.bin header CRC', crc16(fh, 2, 32) === u16(fh, 0));
  r.flashEntries = [];
  for (let i = 0; i < 8; i++) {
    const o = fl.off + 0x20 + 32 * i;
    if (o + 32 > fl.off + fl.len) break;
    const e = jlCrypt(u, 0xFFFF, o, o + 32);
    const name = cstr(e, 16, 16);
    if (!printable(name)) break;
    r.flashEntries.push({ name, type: e[0], crc: u16(e, 2), off: u32(e, 4), len: u32(e, 8), attr: u32(e, 12) });
  }
  const dir = r.flashEntries.find(e => e.name === 'app_dir_head');
  add('App area at flash 0x4000', dir && dir.off === AREA_IN_FLASH, dir ? hex(dir.off + FLASH_SOC, 5) : 'no app_dir_head');
  add('flash.bin ends at or below 0x7C000', FLASH_SOC + fl.len <= AREA_END, hex(FLASH_SOC + fl.len, 5));

  // the app area
  const aStart = fl.off + AREA_IN_FLASH, aEnd = fl.off + fl.len;
  if (aEnd - aStart < 0x400) { add('App area', false, 'too short'); return finish(r); }
  const area = areaCrypt(u.subarray(aStart, aEnd), 0);
  const head = entry(area, 0), app = entry(area, 32);
  r.area = { start: aStart, length: aEnd - aStart, head, app, entries: [] };
  for (let o = 0; o < 0x400; o += 32) {
    const e = entry(area, o);
    if (!printable(e.name)) break;
    r.area.entries.push(e);
  }
  add('app_area_head', head.name === 'app_area_head' && head.crcOk, head.name || 'missing');
  add('app_area_head data CRC', head.len > 0x20 && head.len <= area.length && crc16(area, 0x20, head.len) === head.dataCrc,
    hex(head.len, 5));
  add('app.bin entry', app.name === 'app.bin' && app.crcOk && app.addr === APP_IN_AREA, app.name || 'missing');
  add('app.bin data CRC', app.addr + app.len <= area.length && crc16(area, app.addr, app.addr + app.len) === app.dataCrc,
    hex(app.len, 5) + ' bytes');
  add('App slot fills the area', head.len === APP_IN_AREA + app.len, hex(head.len, 5));
  r.area.terminal = head.word14;
  add('Last-area word', head.word14 === 0 || head.word14 === 1, head.word14 === 1 ? '1 (0x88-safe)' : String(head.word14));
  r.app = area.slice(app.addr, app.addr + app.len);
  r.appLen = app.len;
  // the next area's header sits right after the app area (the voice-prompt "tone" area on stock files)
  if (head.len + 32 <= area.length) {
    const t = entry(area, head.len);
    r.area.next = { ...t, socAt: AREA_SOC + head.len, bytesInFile: area.length - head.len };
  }
  for (const e of r.area.entries) if (e.name === 'VM') r.vm = e.addr;

  // ota.bin: the update loader
  if (ota) {
    const blank = u.subarray(ota.off, ota.off + ota.len).every(b => b === 0xFF);
    r.loader = { blank };
    if (!blank) {
      const e = u.subarray(ota.off, ota.off + 32);
      const le = { crc: u16(e, 0), dataCrc: u16(e, 2), off: u32(e, 4), len: u32(e, 8), attr: u32(e, 12), name: cstr(e, 16, 16) };
      const okEntry = le.name === 'uart_user.bin' && le.attr === 0x41 && crc16(e, 2, 32) === le.crc &&
        le.off >= 32 && le.off + le.len <= ota.len;
      add('Loader entry', okEntry, le.name || 'unreadable');
      if (okEntry) {
        const bytes = u.slice(ota.off + le.off, ota.off + le.off + le.len);
        add('Loader CRC', crc16(bytes) === le.dataCrc, le.len + ' bytes');
        Object.assign(r.loader, le, { bytes, fileOff: ota.off + le.off });
      }
    }
  }
  return finish(r);
}

function finish(r) {
  r.ok = r.checks.every(c => c.ok);
  return r;
}

/** Recompute the CRCs above the app area: the flash.bin record, the file table and the header. In place. */
export function resealContainer(u) {
  const hdr = jlCrypt(u, 0xFFFF, 0, 0x40);
  const n = u16(hdr, 8);
  for (let i = 0; i < n; i++) {
    const at = 0x40 + 0x50 * i;
    const rec = jlCrypt(u, 0xFFFF, at, at + 0x50);
    const off = u32(rec, 8), len = u32(rec, 12);
    put16(rec, 4, crc16(u, off, off + len));
    u.set(jlCrypt(rec, 0xFFFF), at);
  }
  put16(hdr, 2, crc16(u, 0x40, 0x40 + 0x50 * n));
  put16(hdr, 0, crc16(hdr, 2, 0x40));
  u.set(jlCrypt(hdr, 0xFFFF), 0);
  return u;
}

/**
 * The 0x88-safe copy of an image: app_area_head's last-area word set to 1, so the V0.05 loader checks the app and
 * stops before the voice-prompt area that runs past 0x7C000. Only that word and the CRCs around it change (nine bytes
 * of the file: 0-3, the flash.bin record CRC, and three bytes of app_area_head). Returns a new array.
 */
export function make88Safe(img) {
  const r = readUfw(img);
  if (!r.ok) throw new Error('the image does not check out: ' + r.checks.filter(c => !c.ok).map(c => c.what).join(', '));
  const out = img.slice();
  const at = r.area.start;
  const head = areaCrypt(out.subarray(at, at + 32), 0);
  if (cstr(head, 16, 16) !== 'app_area_head') throw new Error('unexpected app area');
  if (u16(head, TERMINAL_AT) !== 0) throw new Error('this image is already 0x88-safe');
  put16(head, TERMINAL_AT, 1);
  put16(head, 0, crc16(head, 2, 32));
  out.set(areaCrypt(head, 0), at);
  resealContainer(out);
  const changed = [];
  for (let i = 0; i < out.length; i++) if (out[i] !== img[i]) changed.push(i);
  const allowed = new Set([0, 1, 2, 3, r.files['flash.bin'].at + 4, r.files['flash.bin'].at + 5, at, at + 1, at + TERMINAL_AT, at + TERMINAL_AT + 1]);
  if (!changed.every(i => allowed.has(i))) throw new Error('internal: the 0x88-safe copy changed more than it may');
  return out;
}

/**
 * Put an app into an image (a flashable stock image: stock file plus loader). The slot keeps its stock length; the
 * app is padded with 0xFF, so nothing outside the app window and the CRC fields changes. Returns a new array.
 */
export function putApp(img, app) {
  const r = readUfw(img);
  if (!r.ok) throw new Error('the base image does not check out');
  const slot = r.area.head.len - APP_IN_AREA;
  if (app.length > slot) throw new Error('the app is ' + app.length + ' bytes; the slot holds ' + slot);
  const at = r.area.start;
  const plain = areaCrypt(img.subarray(at, at + r.area.length), 0);
  plain.fill(0xFF, APP_IN_AREA, APP_IN_AREA + slot);
  plain.set(app, APP_IN_AREA);
  put32(plain, 32 + 8, slot);
  put16(plain, 32 + 2, crc16(plain, APP_IN_AREA, APP_IN_AREA + slot));
  put16(plain, 32, crc16(plain, 32 + 2, 64));
  put16(plain, 2, crc16(plain, 0x20, r.area.head.len));
  put16(plain, 0, crc16(plain, 2, 32));
  const out = img.slice();
  out.set(areaCrypt(plain, 0), at);
  return resealContainer(out);
}

/**
 * Which bytes of an image's flash.bin differ from a reference image's, as flash addresses. Both are compared as
 * stored: the cipher is keyed by address, so equal stored bytes are equal plain bytes.
 */
export function flashDiff(img, ref) {
  const a = readUfw(img), b = readUfw(ref);
  const fa = a.files['flash.bin'], fb = b.files['flash.bin'];
  if (!fa || !fb) throw new Error('no flash.bin');
  const out = [];
  if (fa.len !== fb.len) return { lengthDiffers: true, a: fa.len, b: fb.len, addrs: out };
  for (let i = 0; i < fa.len; i++) if (img[fa.off + i] !== ref[fb.off + i]) out.push(FLASH_SOC + i);
  return { lengthDiffers: false, addrs: out };
}
