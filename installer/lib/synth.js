// WaveX UV-5R Mini installer: a made-up stock file with the real layout, for the practice radio and the tests.
// WaveX / wavexradio.com. Our own code. It holds no Baofeng code: every byte is generated here, so it can ship with
// the page. Its layout follows an NRFB V0.05 flashable file: flash.bin at 0x200 (0x7B000 bytes), ota.bin at 0x7B200
// (0x4000 bytes, a pretend loader), the app area at flash 0x4000 with app_area_head, app.bin (0x77D4C bytes), VM,
// PRCT, BTIF, and a voice-prompt ("tone") area whose header sits at 0x7BE4C and whose data runs on past 0x7C000.

import { crc16, jlCrypt, areaCrypt, put16, put32, sha256, resealContainer } from './ufw.js';

export function prng(seed) {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6D2B79F5) >>> 0;
    let t = a;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}
function fill(buf, rnd, a = 0, b = buf.length) { for (let i = a; i < b; i++) buf[i] = (rnd() * 256) | 0; }
function name(buf, o, s) { for (let i = 0; i < s.length; i++) buf[o + i] = s.charCodeAt(i); }
function entry(buf, o, nm, addr, len, dataCrc = 0, word14 = 0) {
  buf.fill(0, o, o + 32);
  put16(buf, o + 2, dataCrc); put32(buf, o + 4, addr); put32(buf, o + 8, len); put16(buf, o + 14, word14);
  name(buf, o + 16, nm);
  put16(buf, o, crc16(buf, o + 2, o + 32));
}

export const SYNTH = {
  appLen: 0x77D4C, headLen: 0x100 + 0x77D4C, tonePayload: 97168, toneInFile: 404, loaderLen: 15848,
};

/**
 * Build the made-up flashable file. variant changes the app bytes (a different "firmware").
 * Returns { image, loader, retained (the factory voice data past 0x7C000), app }.
 */
export function buildSynthetic({ seed = 5, variant = 0 } = {}) {
  const rnd = prng(seed);
  const img = new Uint8Array(0x7F200).fill(0xFF);
  // flash.bin
  const fl = new Uint8Array(0x7B000).fill(0xFF);
  const fh = new Uint8Array(32); fill(fh, rnd, 2, 16); put16(fh, 0, crc16(fh, 2, 32));
  fl.set(jlCrypt(fh), 0);
  const ents = [['uboot.boot', 0xA0, 0x1FE8], ['isd_config.ini', 0x2088, 0x71], ['app_dir_head', 0x3000, 0x78000], ['key_mac', 0xFF000, 0x1000]];
  ents.forEach(([n, off, len], i) => {
    const e = new Uint8Array(32); e[0] = i; put32(e, 4, off); put32(e, 8, len); name(e, 16, n);
    put16(e, 2, crc16(e, 4, 32));
    fl.set(jlCrypt(e), 0x20 + 32 * i);
  });
  fill(fl, rnd, 0xA0, 0xA0 + 0x1FE8);
  const ini = new TextEncoder().encode('[SYNTHETIC]\r\nTEST=1\r\n'); fl.set(ini, 0x2088);
  // the app area, plain, then ciphered
  const area = new Uint8Array(0x78000).fill(0xFF);
  const app = new Uint8Array(SYNTH.appLen);
  const arnd = prng(seed * 31 + variant + 1);
  fill(app, arnd);
  name(app, 0x1000, 'UPDATE\0WAVEX PRACTICE IMAGE ' + variant);
  area.set(app, 0x100);
  entry(area, 32, 'app.bin', 0x100, SYNTH.appLen, crc16(app));
  entry(area, 64, 'VM', 0x95000, 0x68000);
  entry(area, 96, 'PRCT', 0x1000, 0x94000);
  entry(area, 128, 'BTIF', 0xFE000, 0x1000);
  // the voice-prompt area: header at headLen, 404 bytes of its data in the file, the rest past 0x7C000
  const payload = new Uint8Array(SYNTH.tonePayload); fill(payload, prng(seed * 7 + 3));
  const toneAt = SYNTH.headLen;
  area.set(payload.subarray(0, SYNTH.toneInFile), toneAt + 32);
  const tone = new Uint8Array(32);
  put16(tone, 2, crc16(payload)); put32(tone, 4, 0x20); put32(tone, 8, 32 + SYNTH.tonePayload); name(tone, 16, 'tone');   // length counts the header (as on real files)
  put16(tone, 0, crc16(tone, 2, 32));
  area.set(tone, toneAt);
  entry(area, 0, 'app_area_head', 0, SYNTH.headLen, crc16(area, 0x20, SYNTH.headLen), 0);
  fl.set(areaCrypt(area, 0), 0x3000);
  img.set(fl, 0x200);
  // ota.bin: a pretend loader
  const loader = new Uint8Array(SYNTH.loaderLen); fill(loader, prng(seed * 13 + 9));
  const le = new Uint8Array(32); put16(le, 2, crc16(loader)); put32(le, 4, 0x20); put32(le, 8, loader.length); put32(le, 12, 0x41);
  name(le, 16, 'uart_user.bin'); put16(le, 0, crc16(le, 2, 32));
  img.set(le, 0x7B200); img.set(loader, 0x7B220);
  // header and file table
  const hdr = new Uint8Array(0x40); put16(hdr, 8, 2); name(hdr, 0x10, 'AC695N');
  img.set(jlCrypt(hdr), 0);
  for (const [i, nm, off, len] of [[0, 'flash.bin', 0x200, 0x7B000], [1, 'ota.bin', 0x7B200, 0x4000]]) {
    const r = new Uint8Array(0x50); r[0] = i ? 100 : 0; put32(r, 8, off); put32(r, 12, len); name(r, 0x40, nm);
    img.set(jlCrypt(r), 0x40 + 0x50 * i);
  }
  resealContainer(img);
  // the retained factory data: what sits in flash from 0x7C000 on
  const retained = payload.slice(SYNTH.toneInFile);
  return { image: img, loader, retained, app };
}

/** A practice "kind" for the made-up file (the real kinds are pinned to real files in kinds.js). */
/** A made-up update core for practice mode (0x5F00 bytes). Only the practice kind pins it; real kinds never do. */
export function practiceCore() {
  const c = new Uint8Array(0x5F00).fill(0xFF);
  const rnd = prng(4242);
  for (let i = 0; i < 0x3000; i++) c[i] = rnd() & 0xFF;
  c.set(new TextEncoder().encode('OPENUV5R-UPDATE-MODE/1 (made-up practice core, not a real one)'), 0x2000);
  return c;
}

export async function syntheticKind(s) {
  return {
    id: 'practice', suffix: 'NRFB', firmware: 'V0.05', hardware: 'V1.7', layout: 'L3', label: 'Practice radio (made up)',
    loader: await sha256(s.loader), flashable: { size: s.image.length, sha256: await sha256(s.image) },
    appWindow: [0x4100, 0x7BE4C], vm: 0x95000, hardLimit: 0x94000, sysKind: 2, known88: true, practice: true,
    cores: [await sha256(practiceCore())],
  };
}
