// WaveX UV-5R Mini installer: the radio's normal-mode programming link (what CHIRP uses), for backup and restore.
// WaveX / wavexradio.com. Our own code. Protocol facts from public notes (Codeplug Studio's UV-5R Mini protocol.md,
// Open UV-5R Mini src/app/program.c comments, UV-5R_MINI_RADIO_MOD's read-only backup tool); credited on the page.
//
// 115200 8N1 (some cables or radios want 38400). PC "PROGRAMCOLORPROU" -> radio 06. Then three magics: "F" -> 16 bytes,
// "M" -> 15 bytes (starts "5RMINI"), "SEND!" + 20 bytes (last byte 00 to read, 01 to write) -> 06.
// Read:  'R' addr(u16 big-endian) 0x40 -> 'R' addr 0x40 + 64 bytes, XOR-scrambled below 0xF000, plain from 0xF000.
// Write: 'W' addr 0x40 + 64 scrambled bytes -> 06. A W at 0xF000-0xFFFF erases the whole calibration sector, so this
//        module refuses every address outside the three areas CHIRP writes (the write fence below).
// The radio ends a session about 2 s after the last byte it receives (and restarts if the last frame was a W).

export const IDENT = new TextEncoder().encode('PROGRAMCOLORPROU');
const SEND = [0x53, 0x45, 0x4E, 0x44, 0x21, 0x05, 0x0D, 0x01, 0x01, 0x01, 0x04, 0x11, 0x08, 0x05, 0x0D, 0x0D,
  0x01, 0x11, 0x0F, 0x09, 0x12, 0x09, 0x10, 0x04];
export const SEND_READ = new Uint8Array([...SEND, 0x00]);
export const SEND_WRITE = new Uint8Array([...SEND, 0x01]);
const KEY = [0x43, 0x4F, 0x20, 0x37];     // "CO 7"
export const BLOCK = 0x40;
export const PLAIN_FROM = 0xF000;

/** The clone XOR. Its own inverse. Byte i of a block uses KEY[i % 4], except where that byte is a space or the data
 *  byte is 00, FF, the key byte or its inverse. */
export function scramble(data) {
  const out = new Uint8Array(data.length);
  for (let i = 0; i < data.length; i++) {
    const k = KEY[i & 3], b = data[i];
    out[i] = k !== 0x20 && b !== 0 && b !== 0xFF && b !== k && b !== (k ^ 0xFF) ? b ^ k : b;
  }
  return out;
}

/** The areas a restore may write (CHIRP's three): channels and VFOs, settings, DTMF/ANI. Nothing else, ever. */
export const WRITABLE = [[0x0000, 0x8040], [0x9000, 0x9040], [0xA000, 0xA1C0]];
export function writeAllowed(addr) {
  if (addr % BLOCK || addr < 0 || addr >= 0xE000) return false;
  return WRITABLE.some(([a, b]) => addr >= a && addr + BLOCK <= b);
}

export class CloneError extends Error {}

/** Wait for one byte equal to `want`, dropping others, for up to ms. */
async function seek(link, want, ms) {
  const end = link.now() + ms;
  while (link.now() < end) {
    const b = await link.readBytes(1, Math.max(1, end - link.now()));
    if (!b) return false;
    if (b[0] === want) return true;
  }
  return false;
}

/** Open a programming session. upload: true for a restore. Returns { f, m, model }. */
export async function hello(link, { upload = false, log = () => {} } = {}) {
  await link.pause(300); await link.drain(); await link.pause(200); await link.drain();
  await link.write(IDENT);
  let ack = await seek(link, 0x06, 1500);
  if (!ack) {
    // a session that is still open ignores a second greeting; it ends 2 s after its last byte
    log('No answer to the greeting yet; trying once more.');
    await link.pause(2200); await link.drain();
    await link.write(IDENT);
    ack = await seek(link, 0x06, 1500);
  }
  if (!ack) {
    throw new CloneError('The radio did not answer. Is it switched on at its normal screen (not in a menu, not in ' +
      'update mode), with the cable pushed all the way in? Close CHIRP or any other program using the cable.');
  }
  await link.drain(); await link.write(new Uint8Array([0x46]));
  const f = await link.readBytes(16, 1000);
  await link.drain(); await link.write(new Uint8Array([0x4D]));
  const m = await link.readBytes(15, 1000);
  await link.drain(); await link.write(upload ? SEND_WRITE : SEND_READ);
  const s = await link.readBytes(1, 1000);
  if (!f || !m || !s) throw new CloneError('The radio stopped part-way through its greeting. Switch it off and on and try again.');
  if (s[0] !== 0x06) throw new CloneError('The radio did not accept the programming greeting. Switch it off and on and try again.');
  const model = String.fromCharCode(...m).replace(/[^\x20-\x7e]/g, '.');
  log(`Radio greeting: model "${model.trim()}"`);
  if (!model.startsWith('5RMINI')) {
    throw new CloneError(`This radio doesn't answer as a UV-5R Mini (it says "${model.trim()}"). Nothing was read or written.`);
  }
  return { f, m, model };
}

/** Read one 64-byte block; returns plain bytes. Retries a few times. */
export async function readBlock(link, addr, tries = 3) {
  const req = new Uint8Array([0x52, addr >> 8, addr & 0xFF, BLOCK]);
  for (let k = 0; k < tries; k++) {
    await link.drain();
    await link.write(req);
    if (!await seek(link, 0x52, 600)) continue;
    const rest = await link.readBytes(3 + BLOCK, 600);
    if (!rest || rest[0] !== req[1] || rest[1] !== req[2] || rest[2] !== BLOCK) continue;
    const data = rest.subarray(3);
    return addr < PLAIN_FROM ? scramble(data) : data.slice();
  }
  throw new CloneError(`The radio did not answer a read at ${addr.toString(16).toUpperCase().padStart(4, '0')}.`);
}

/**
 * A W frame whose payload holds a W command aimed at 0xE000 or above. If the radio ever lost the first byte of the
 * frame it would read the payload as commands, and that one would erase a sector at the top (the calibration). We
 * don't send such a block. Returns the offset in the block, or -1.
 */
export function riskyPayload(scrambled) {
  for (let i = 0; i + 1 < scrambled.length; i++) if (scrambled[i] === 0x57 && scrambled[i + 1] >= 0xE0) return i;
  return -1;
}

/** Write one 64-byte block of plain bytes. Refuses every address outside WRITABLE before sending anything. */
export async function writeBlock(link, addr, plain) {
  if (!writeAllowed(addr) || plain.length !== BLOCK) throw new CloneError(`Refused: ${addr.toString(16)} is outside the areas a restore may write.`);
  const payload = scramble(plain);
  const risky = riskyPayload(payload);
  if (risky >= 0) {
    throw new CloneError(`Refused to write block ${addr.toString(16).toUpperCase().padStart(4, '0')}: byte ${risky} would read as a ` +
      'write command into the calibration area if the radio missed one byte. Change that channel\'s name (often a name ' +
      'ending in W) and try again.');
  }
  const f = new Uint8Array(4 + BLOCK);
  f.set([0x57, addr >> 8, addr & 0xFF, BLOCK]); f.set(payload, 4);
  await link.drain();
  await link.write(f);
  if (!await seek(link, 0x06, 1000)) throw new CloneError(`The radio did not confirm the write at ${addr.toString(16)}.`);
}

export async function bye(link) {
  try { await link.write(new Uint8Array([0x45])); } catch (e) { /* the session ends by itself after 2 s anyway */ }
}
