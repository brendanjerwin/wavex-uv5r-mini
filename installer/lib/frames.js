// WaveX UV-5R Mini installer: frames of the cable update (the radio's "UPDATE..." mode and its loader).
// WaveX / wavexradio.com. Our own code.
//
// A frame: AA 55, length (u16, little-endian: 1 + data length), command, data, CRC-16/XMODEM (u16 LE) of every byte
// before it. Commands: 1 rate, 2 data (a read request from the radio, our answer with the bytes), 3 result,
// 4 length (the area the loader is about to erase), 6 ping.

import { crc16 } from './ufw.js';

export const CMD = { BAUD: 1, DATA: 2, RESULT: 3, LENGTH: 4, PING: 6 };
export const MAX_READ = 0x1000;          // the largest read the radio may ask for
const MAX_FRAME_DATA = MAX_READ + 16;

export function frame(cmd, data = new Uint8Array(0)) {
  const n = data.length;
  const f = new Uint8Array(n + 7);
  f[0] = 0xAA; f[1] = 0x55; f[2] = (n + 1) & 0xFF; f[3] = (n + 1) >> 8; f[4] = cmd;
  f.set(data, 5);
  const c = crc16(f, 0, n + 5);
  f[n + 5] = c & 0xFF; f[n + 6] = c >> 8;
  return f;
}

export const le32 = v => new Uint8Array([v & 0xFF, (v >>> 8) & 0xFF, (v >>> 16) & 0xFF, (v >>> 24) & 0xFF]);

/** The radio's own frames carry at most a few data bytes (a read request is 8): the page parses them with this cap,
 *  so one corrupted length byte can't make it wait for thousands of bytes. */
export const RADIO_MAX_DATA = 40;

/** Bytes in, frames out. Bytes before AA 55 are dropped; a frame with a bad CRC or a length over the cap moves the
 *  search on by one byte. */
export class FrameParser {
  constructor(maxData = MAX_FRAME_DATA) { this.buf = new Uint8Array(0); this.bad = 0; this.junk = 0; this.max = maxData; }
  feed(bytes) {
    if (bytes && bytes.length) {
      const b = new Uint8Array(this.buf.length + bytes.length);
      b.set(this.buf); b.set(bytes, this.buf.length);
      this.buf = b;
    }
    const out = [];
    let i = 0;
    const B = this.buf;
    while (true) {
      while (i + 1 < B.length && !(B[i] === 0xAA && B[i + 1] === 0x55)) { i++; this.junk++; }
      if (i + 4 > B.length) break;
      const len = B[i + 2] | (B[i + 3] << 8);
      if (len === 0 || len > this.max + 1) { i++; this.junk++; continue; }
      const total = len + 6;
      if (i + total > B.length) break;
      const crc = B[i + total - 2] | (B[i + total - 1] << 8);
      if (crc16(B, i, i + total - 2) !== crc) { this.bad++; i++; continue; }
      out.push({ cmd: B[i + 4], data: B.slice(i + 5, i + total - 2) });
      i += total;
    }
    // keep what may start the next frame: a sync (AA 55 ...) waiting for its bytes, or a lone AA at the end
    this.buf = i < B.length && B[i] === 0xAA ? B.slice(i) : new Uint8Array(0);
    return out;
  }
}
