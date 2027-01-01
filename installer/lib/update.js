// WaveX UV-5R Mini installer: one cable update session (the radio's UPDATE... mode, then its loader).
// WaveX / wavexradio.com. Our own code. Protocol facts from public notes (Open UV-5R Mini docs/UPDATE-MODE.md and
// issue #118, Codeplug Studio's UV-5R Mini firmware notes, the #85 recovery notes); credited on the page.
//
// The radio drives the session: its stock app (in UPDATE... mode) and then the update loader ask for slices of the
// file, and we answer each one with exactly those bytes of the checked image. We never make up a length, an address
// or a result: we only echo the radio's.
//
// WaveX choices, for reliability on NRFB V0.05 radios:
//  * 9600 baud for both stages. The port is never reopened: switching the loader to 38400 (what browser flashers do)
//    is where some V0.05 radios fall back to stock at the hand-over (Open UV-5R Mini issue #118), and the Python
//    flasher at 9600 worked on them. A full update takes about 12 minutes.
//  * No timers in the reply path: a hidden Chrome tab runs timers once a second, which made the loader ask again for
//    blocks. We answer as soon as a request arrives (after a 10 ms pause that does not use timers), and the page keeps
//    the screen awake and warns when it is hidden.
//  * The loader sends every request twice and seems to take the next answer of the right length without checking
//    its address, so an extra answer can be written in place of the next block. Rules, by arrival time of each frame:
//    the second copy of a request (within 100 ms) is not answered; a request is dropped once the loader has shown it
//    moved on (a later different request, a length, a result or a rate frame); a request for the block we answered
//    last is held until our answer has had time to reach the loader (+400 ms), and dropped if the loader moves on.
//  * The length the loader announces must be 0x78000, or we stop without echoing it (the loader erases nothing).
//  * A clean transfer (every block answered exactly once, nothing dropped) is reported, so the page offers the 0x88
//    fix only after clean transfers that failed the same way.

import { CMD, MAX_READ, frame, le32, FrameParser, RADIO_MAX_DATA } from './frames.js';
import { AREA_LEN, AREA_IN_FLASH, readUfw, u32, hex } from './ufw.js';

export const RATE = 9600;
export const BLOCK = 512;
export const TIMING = {
  listen: 2000,       // listen first for a loader that is part-way through an update
  pingEvery: 1000,    // then ping once a second
  pingTotal: 30000,   // for up to 30 s
  settle: 300,        // answers to earlier pings are soaked up for 300 ms
  idle: 60000,        // no frame for 60 s: the radio stopped
  waitLoader: 120000, // resume mode: time to switch the radio on with no keys
  dupWindow: 100,     // the loader's second copy of a request arrives within a few ms of the first
  replyDelay: 10,     // let the loader re-arm its receive before our answer starts
  holdAfter: 400,     // a request for the block we just answered waits until our answer can have arrived + this
};

/** How long an answer of n bytes takes on the wire at 9600 baud (10 bits a byte, 15 bytes of frame). */
export const wireMs = n => (n + 15) * 10000 / RATE;

export class Stopped extends Error {}

/**
 * Run one session. Never throws for radio behaviour: returns an outcome.
 * o: { link, image, mode: 'normal'|'resume', expectLength, log(s), trace(dir, what), progress(info), stop:{requested},
 *      timing }
 * link: { write(bytes), read(ms) -> bytes|null (0 = what is there now), now() -> ms, pause(ms) }
 * Returns { outcome, code, phase, loaderStarted, erased, blocks, totalBlocks, allServed, reasks, seconds, detail }.
 */
export async function runUpdate(o) {
  const { link, image } = o;
  const mode = o.mode || 'normal';
  const log = o.log || (() => {});
  const trace = o.trace || (() => {});
  const progress = o.progress || (() => {});
  const stop = o.stop || { requested: false };
  const t = { ...TIMING, ...(o.timing || {}) };
  const expect = o.expectLength || AREA_LEN;
  const keys = o.keys || 'PTT-A';                 // the kind's update-mode key with the side key (text only)
  const ufw = readUfw(image);
  const fl = ufw.files['flash.bin'];
  if (!ufw.ok || !fl) throw new Error('internal: the image was not checked before the session');
  const areaLo = fl.off + AREA_IN_FLASH;          // file offset of flash 0x4000
  const totalBlocks = Math.ceil(expect / BLOCK);
  const parser = new FrameParser(RADIO_MAX_DATA);
  const t0 = link.now();
  const st = {
    phase: 'listen', loaderStarted: false, erased: false, appReads: 0, appBytes: 0, loaderReads: 0,
    blocks: new Map(), reasks: 0, dropped: 0, last: null, ans: null, resumed: false, preHellos: 0,
  };

  const done = (outcome, extra = {}) => {
    const allServed = st.erased && st.blocks.size >= totalBlocks &&
      [...Array(totalBlocks).keys()].every(i => st.blocks.has(areaLo + i * BLOCK));
    // every block answered exactly once: the loader got one answer per block, so it can't have taken a wrong one
    // (requests we dropped got no answer at all, so they don't count against it)
    const clean = allServed && st.blocks.size === totalBlocks && st.reasks === 0 && [...st.blocks.values()].every(c => c === 1);
    const r = {
      outcome, phase: st.phase, loaderStarted: st.loaderStarted, erased: st.erased, resumed: st.resumed,
      blocks: st.blocks.size, totalBlocks, allServed, clean, reasks: st.reasks, dropped: st.dropped,
      appReads: st.appReads, loaderReads: st.loaderReads, seconds: Math.round((link.now() - t0) / 1000), ...extra,
    };
    trace('note', 'end: ' + JSON.stringify(r));
    return r;
  };
  const checkStop = () => { if (stop.requested) throw new Stopped(); };

  async function send(cmd, data = new Uint8Array(0)) {
    // the outgoing guard: only these frames may leave, and a data answer only with the image's own bytes
    if (cmd === CMD.DATA) {
      const off = u32(data, 0), n = u32(data, 4);
      if (n < 1 || n > MAX_READ || off + n > image.length || data.length !== 8 + n) throw new Error('guard: bad answer');
      for (let i = 0; i < n; i++) if (data[8 + i] !== image[off + i]) throw new Error('guard: answer differs from the image');
      trace('out', `data ${hex(off, 5)}+${n}`);
    } else if (cmd === CMD.BAUD) {
      if (data.length !== 4 || u32(data, 0) !== RATE) throw new Error('guard: rate');
      trace('out', `rate ${RATE}`);
    } else if (cmd === CMD.PING) {
      if (data.length) throw new Error('guard: ping');
      trace('out', 'ping');
    } else if (cmd === CMD.LENGTH) {
      if (data.length !== 4 || u32(data, 0) !== expect) throw new Error('guard: length');
      trace('out', `length echo ${hex(expect, 5)}`);
    } else if (cmd === CMD.RESULT) {
      if (data.length !== 1) throw new Error('guard: result');
      trace('out', `result echo ${hex(data[0], 2)}`);
    } else throw new Error('guard: command ' + cmd);
    await link.write(frame(cmd, data));
  }
  // frames as they arrive, each stamped with its arrival time (the time its last chunk came in)
  async function take(ms) {
    let chunks;
    if (link.readChunks) chunks = await link.readChunks(ms);
    else { const b = await link.read(ms); chunks = b && b.length ? [{ bytes: b, at: link.now() }] : []; }
    const out = [];
    for (const c of chunks) {
      trace('in', c.bytes);
      for (const f of parser.feed(c.bytes)) { f.at = c.at; trace('frame', describe(f)); out.push(f); }
    }
    return out;
  }
  const isHello = f => f.cmd === CMD.BAUD && (f.data.length === 0 || (f.data.length >= 4 && u32(f.data, 0) === RATE));
  const isReq = f => f.cmd === CMD.DATA && f.data.length >= 8;

  try {
    let queue = [];
    // 1. listen: a loader left waiting by a cut update says hello by itself
    log(mode === 'resume'
      ? 'Waiting for the radio\'s loader. Switch the radio on now WITHOUT holding any keys (the screen stays dark).'
      : 'Listening for a radio that is part-way through an update...');
    const listenEnd = link.now() + (mode === 'resume' ? t.waitLoader : t.listen);
    while (link.now() < listenEnd) {
      checkStop();
      const fr = await take(100);
      const h = fr.findIndex(isHello);
      if (h >= 0) {
        queue = fr.slice(h + 1);
        st.phase = 'loader'; st.loaderStarted = true; st.resumed = true;
        log('The radio\'s loader is waiting from an earlier update: continuing it at 9600 baud.');
        await send(CMD.BAUD, le32(RATE));
        break;
      }
    }
    if (st.phase === 'listen') {
      if (mode === 'resume') return done('noloader');
      // 2. ping the radio's update mode
      st.phase = 'ping';
      log(`Looking for the radio in update mode (hold ${keys} and the \u2261 side key, switch on, let go at UPDATE...).`);
      const end = link.now() + t.pingTotal;
      let found = false;
      while (!found) {
        checkStop();
        if (link.now() > end) return done('noradio');
        await send(CMD.PING);
        const until = link.now() + t.pingEvery;
        while (link.now() < until && !found) {
          const fr = await take(100);
          if (fr.some(f => f.cmd === CMD.BAUD && f.data.length === 0)) found = true;
          else if (fr.some(isHello)) {           // a waiting loader answered our ping with its hello
            found = true; st.phase = 'loader'; st.loaderStarted = true; st.resumed = true;
          }
        }
      }
      const settle = link.now() + t.settle;
      while (link.now() < settle) await take(Math.max(1, settle - link.now()));
      if (st.phase === 'loader') {
        log('The radio\'s loader is waiting from an earlier update: continuing it at 9600 baud.');
      } else {
        st.phase = 'app';
        log('The radio answered in update mode. It reads the file first; nothing is written yet.');
      }
      await send(CMD.BAUD, le32(RATE));      // the current rate: this starts the radio's stage
    }

    // 3. answer the radio until it gives a result
    let lastFrame = link.now();
    while (true) {
      checkStop();
      const fr = queue.length ? queue.splice(0) : await take(250);
      if (!fr.length) {
        if (link.now() - lastFrame > t.idle) return done('quiet');
        continue;
      }
      lastFrame = link.now();
      for (let i = 0; i < fr.length; i++) {
        const f = fr[i];
        if (f.cmd === CMD.DATA) {
          if (!isReq(f)) continue;
          const off = u32(f.data, 0), n = u32(f.data, 4);
          if (n < 1 || n > MAX_READ || off + n > image.length) {
            log(`The radio asked for bytes outside the file (${hex(off, 5)}+${n}). Stopped without answering.`);
            return done('outside', { off, n });
          }
          const writing = st.erased && off >= areaLo;
          // the loader has moved on: a later request for something else, or a length, result or rate frame
          const movedOn = g => g !== f && (isReq(g) ? (u32(g.data, 0) !== off || u32(g.data, 4) !== n)
            : g.cmd === CMD.LENGTH || g.cmd === CMD.RESULT || g.cmd === CMD.BAUD);
          const later = () => fr.slice(i + 1).some(movedOn) || queue.some(movedOn);
          // 1. the second copy of the request we just took (by arrival time)
          if (st.last && st.last.off === off && st.last.n === n && f.at - st.last.at < t.dupWindow) {
            trace('note', 'second copy of a request: not answered');
            continue;
          }
          // 2. the loader has already moved on
          if (later()) {
            trace('note', `request ${hex(off, 5)} not answered: the loader has moved on`);
            if (writing) st.dropped++;
            continue;
          }
          // 3. the block we answered last: hold until our answer can have reached the loader; if the loader then moves
          //    on, this request crossed our answer and is dropped
          if (st.ans && st.ans.off === off && st.ans.n === n) {
            const until = st.ans.at + wireMs(n) + t.holdAfter;
            let moved = false;
            while (link.now() < until && !moved) {
              await link.pause(Math.min(20, Math.max(1, until - link.now())));
              queue.push(...await take(0));
              moved = later();
            }
            if (moved) {
              trace('note', `request ${hex(off, 5)} again: it crossed our answer, the loader moved on; not answered`);
              if (writing) st.dropped++;
              continue;
            }
          }
          // 4. a short pause for the loader to re-arm its receive, then the same check
          if (st.phase === 'loader' && t.replyDelay) {
            await link.pause(t.replyDelay);
            queue.push(...await take(0));
            if (later()) {
              trace('note', `request ${hex(off, 5)} not answered: the loader moved on during the pause`);
              if (writing) st.dropped++;
              continue;
            }
          }
          st.last = { off, n, at: f.at };
          const ans = new Uint8Array(8 + n);
          ans.set(f.data.subarray(0, 8)); ans.set(image.subarray(off, off + n), 8);
          await send(CMD.DATA, ans);
          st.ans = { off, n, at: link.now() };
          if (st.phase === 'loader') {
            st.loaderReads++;
            if (writing) {
              const c = (st.blocks.get(off) || 0) + 1;
              if (c > 1) st.reasks++;
              st.blocks.set(off, c);
              const elapsed = (link.now() - st.eraseAt) / 1000;
              const k = st.blocks.size;
              progress({ stage: 'write', blocks: k, total: totalBlocks, fraction: Math.min(0.999, k / totalBlocks),
                seconds: elapsed, left: k > 3 ? Math.round(elapsed / k * (totalBlocks - k)) : null, reasks: st.reasks });
            }
          } else {
            st.appReads++; st.appBytes += n;
            progress({ stage: 'read', bytes: st.appBytes });
          }
        } else if (f.cmd === CMD.BAUD) {
          if (st.phase === 'app' && st.appReads > 0) {
            st.phase = 'loader'; st.loaderStarted = true;
            log('Hand-over: the radio restarted into its update loader. Staying at 9600 baud.');
            progress({ stage: 'handover' });
          } else if (st.phase === 'app') {
            // Rate frames before the app's first read: the app's answer to a ping is empty, and so is a waiting
            // loader's hello. The app sends nothing more after our rate, so a rate frame with 9600 in it, or a second
            // empty one, is a loader that started while we were pinging (a radio switched on with no keys).
            st.preHellos = (st.preHellos || 0) + 1;
            if ((f.data.length >= 4 && u32(f.data, 0) === RATE) || st.preHellos >= 2) {
              st.phase = 'loader'; st.loaderStarted = true; st.resumed = true;
              log('The radio\'s loader is waiting from an earlier update: continuing it at 9600 baud.');
            }
          }
          if (st.phase === 'loader') await send(CMD.BAUD, le32(RATE));
        } else if (f.cmd === CMD.LENGTH) {
          if (f.data.length < 4) continue;
          const len = u32(f.data, 0);
          if (st.phase === 'app') {           // no hand-over seen: what answered our ping was a waiting loader
            st.resumed = true;
            log('It was the radio\'s loader from an earlier update that answered; continuing it.');
          }
          st.phase = 'loader'; st.loaderStarted = true;
          if (len !== expect) {
            log(`The loader announced ${hex(len, 5)} bytes instead of ${hex(expect, 5)}. Not answered, so it erases nothing.`);
            return done('badlength', { len });
          }
          await send(CMD.LENGTH, f.data.subarray(0, 4));
          if (st.erased) continue;                 // the loader repeated it (our echo was late): echoed again
          st.erased = true; st.eraseAt = link.now();
          log(`The radio is erasing its firmware area (${hex(len, 5)} bytes) and writing it. Do not touch the radio or the cable.`);
          progress({ stage: 'erase' });
        } else if (f.cmd === CMD.RESULT) {
          const code = f.data.length ? f.data[0] : -1;
          if (st.phase === 'loader' && f.data.length) await send(CMD.RESULT, f.data.subarray(0, 1));
          progress({ stage: 'result', code });
          return done('result', { code });
        } else {
          trace('note', `frame ${f.cmd} ignored`);
        }
      }
    }
  } catch (e) {
    if (e instanceof Stopped) return done('stopped');
    if (String(e.message).startsWith('guard:')) {
      log('Internal check stopped the session before a wrong frame was sent: ' + e.message);
      return done('guard', { detail: e.message });
    }
    log('The cable link failed: ' + e.message);
    return done('linklost', { detail: e.message });
  }
}

function describe(f) {
  const d = f.data;
  if (f.cmd === CMD.DATA && d.length >= 8) return `request ${hex(u32(d, 0), 5)}+${u32(d, 4)}`;
  if (f.cmd === CMD.BAUD) return d.length >= 4 ? `rate frame ${u32(d, 0)}` : 'rate frame (empty)';
  if (f.cmd === CMD.LENGTH && d.length >= 4) return `length ${hex(u32(d, 0), 5)}`;
  if (f.cmd === CMD.RESULT) return `result ${d.length ? hex(d[0], 2) : '?'}`;
  return `frame ${f.cmd} (${d.length} bytes)`;
}

/**
 * What an outcome means for the owner: { kind, title, text, next }.
 * kind: done | retry88 | fix88 | resume | untouched | refused | noradio | noloader
 * o.safe88: the image sent was already the 0x88-safe copy. o.known88: this kind of radio can have the 0x88 problem.
 * o.prior88: how many earlier clean transfers of this same image ended in 0x88. o.toStock: the image is stock.
 */
export function explain(r, { safe88 = false, known88 = false, toStock = false, prior88 = 0, target = '', name = '', keys = 'PTT-A' } = {}) {
  const resume = 'Leave the cable in. Switch the radio off, then on WITHOUT holding any keys: the screen stays dark ' +
    'because its loader is waiting. Then press Continue with the same file.';
  // a waiting loader found at the start means an earlier session had already erased the firmware
  const touched = r.erased || r.resumed;
  if (r.outcome === 'result') {
    const c = r.code;
    if (c === 0) {
      return { kind: 'done', title: 'Done', text: target === 'wavex'
        ? `The radio checked what it wrote and restarts by itself into ${name || 'WaveX Mini'}. Check that it starts and ` +
          'shows the WaveX screen. To go back to stock later, choose "Back to stock" in step 2.'
        : target === 'stock'
          ? 'The radio checked what it wrote and restarts by itself with Baofeng\'s stock firmware. Check that it starts ' +
            'normally and that MENU > Radio Info shows the firmware version you installed.'
          : 'The radio checked what it wrote and restarts by itself. Check that it starts normally and that Radio Info ' +
            'shows what you installed.' };
    }
    if (c === 0x88 && r.allServed && r.clean && known88 && !safe88 && prior88 >= 1) {
      return { kind: 'fix88', title: 'Known V0.05 problem (0x88)',
        text: 'Two clean transfers of this file ended the same way: every block arrived once, and the radio\'s loader ' +
          'still failed its last check (0x88). That is the known NRFB V0.05 problem: the voice-prompt data the factory ' +
          'left past 0x7C000 doesn\'t match its header. The radio is safe in its loader (dark screen). The 0x88 fix ' +
          'sends the same firmware again with one directory word changed, so the loader checks the firmware and stops ' +
          'before that data. Only use it on an NRFB V0.05 radio: on another kind it would hide a wrong file.' +
          (toStock ? ' Careful: the fix has brought radios back with other firmware, but nobody has tried it with stock ' +
            'firmware yet, which may look for that voice data. If you would rather not risk it, leave the radio as it is: ' +
            'it waits safely in its loader and takes the next update.' : ''),
        next: 'fix88' };
    }
    if (c === 0x88 && r.allServed && r.clean && known88 && !safe88) {
      return { kind: 'retry88', title: 'The loader\'s last check failed (0x88)',
        text: 'Every block arrived exactly once, but the radio\'s loader failed its final check. The radio is safe in its ' +
          'loader (dark screen). Send the same file once more: ' + resume + ' If a second clean transfer fails the same ' +
          'way, it is the known V0.05 factory problem and this page offers the 0x88 fix.', next: 'resume' };
    }
    if (c === 0x88) return { kind: 'resume', title: 'The loader stopped (0x88)', text: (r.allServed
      ? (safe88 ? 'Even the 0x88-safe copy failed the loader\'s check. Save the log and ask on the WaveX Discord before trying more. '
        : 'Every block arrived, but some had to be sent again, so this does not show the V0.05 problem: the 0x88 fix ' +
          'needs clean transfers. If blocks keep having to be sent again, try another USB port (not a hub) or another ' +
          'cable, and keep this window in front. ')
      : 'The loader gave up part-way. ') + resume, next: 'resume' };
    const why = {
      0x01: 'the file is not for this radio\'s key',
      0x83: 'the file is not for this radio\'s firmware',
      0x86: 'this firmware is already on the radio, or it can\'t be replaced by this file',
      0x87: 'it would not write this file',
      0x8A: 'the file is for another stock version',
      0x8F: 'the file is for another kind of UV-5R Mini (its flash layout differs)',
      0x90: 'the file runs past the area the radio can install',
    }[c] || 'result ' + hex(c, 2);
    if (!touched) {
      return { kind: c === 0x8F || c === 0x83 || c === 0x8A ? 'refused' : 'untouched', title: 'Nothing was installed',
        text: 'The radio said: ' + why + '. Its firmware was not erased. Switch it off and on: it starts as before. ' +
          'Check the kind of radio (hold 8 while switching on, and MENU > Radio Info) before trying again.' };
    }
    if (!r.erased) {
      return { kind: 'refused', title: 'The loader refused this file', text: 'The radio\'s loader said: ' + why + '. ' +
        'An earlier update had already erased the firmware, so the radio stays in its loader (dark screen) until it ' +
        'gets the right file. Check the kind of radio you chose in step 1, then press Continue with the right file.',
        next: 'resume' };
    }
    return { kind: 'resume', title: 'The update did not finish (' + hex(c, 2) + ')', text: resume, next: 'resume' };
  }
  if (r.outcome === 'noradio') return { kind: 'noradio', title: 'No radio in update mode answered',
    text: 'Nothing was sent that the radio acts on. Unplug the cable, plug it back in and push it all the way into the radio. Then switch ' +
      `the radio off, hold ${keys} and the \u2261 side key, switch it on, and let go when UPDATE... shows. Then press Install again.` };
  if (r.outcome === 'noloader') return { kind: 'noloader', title: 'No waiting loader answered',
    text: 'Nothing was sent. Switch the radio off and on with NO keys held. If its normal screen appears, the update had ' +
      'not started and the radio is fine: use Install instead.' };
  const head = { stopped: 'You stopped the update', quiet: 'The radio stopped answering', linklost: 'The cable link was lost',
    outside: 'The radio asked for something outside the file', guard: 'Stopped by a safety check',
    badlength: 'Stopped before the radio erased anything' }[r.outcome] || 'Stopped';
  if (touched) return { kind: 'resume', title: head, text: (r.erased ? '' : 'An earlier update had already erased the ' +
    'firmware. ') + resume, next: 'resume' };
  if (r.loaderStarted) return { kind: 'untouched', title: head, text: 'The loader had started but erased nothing. ' +
    'Switch the radio off and on with no keys: it should start as before. If the screen stays dark, the loader is ' +
    'waiting: press Continue.' };
  return { kind: 'untouched', title: head, text: 'Nothing was written. Switch the radio off and on: it starts as before.' };
}
