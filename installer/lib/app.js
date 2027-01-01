// WaveX UV-5R Mini installer: the page.
// WaveX / wavexradio.com. Our own code.

import { KINDS, STOCK_HELP, HARDWARE, FIRMWARES, SUFFIXES, SUFFIX_SOON, isSoon, answersToKind } from './kinds.js';
import { readUfw, make88Safe, putApp, put32, sha256, hex } from './ufw.js';
import { checkPatch } from './patch.js';
import { prepareToStock, checkImage, WAVEX_UPDATE_MARK, SYS_AT } from './checks.js';
import { openPackage, makePackage, PackageError, PKG_FORMAT } from './wxpkg.js';
import { embeddedList } from './embedded.js';
import { OPT_FORMAT, TX_HAM, TX_FULL, HOME_NORMAL, asBuilt, cleanCall, appsOff, featurePairs, makeBlock, patchApp,
  checkSlot } from './options.js';
import { identifyStock, stockRecord, checkStored, STOCK_MAX, RECORD_VERSION } from './stockfile.js';
import { runUpdate, explain } from './update.js';
import { readAll, makeBackupFile, openBackupFile, summarize, restore, FORMAT as BACKUP_FORMAT } from './backup.js';
import { hello, bye, WRITABLE, CloneError } from './clone.js';
import { askRadio, sendFast, fastPayload, buildOf } from './fast.js';
import { SerialLink } from './webserial.js';
import { RealClock, Endpoint } from './pipe.js';
import { SimRadio } from './sim.js';
import { buildSynthetic, syntheticKind, prng, practiceCore } from './synth.js';

const VERSION = '1.0';
const $ = id => document.getElementById(id);
const S = {
  practice: false, kind: null, answers: { suffix: '', firmware: '', hardware: '' }, backup: null,
  stockBytes: null, stockName: null, ref: null, image: null, check: null, port: null, busy: false, sim: null, log: [],
  trace: [], session: null, wake: null,
  stockKind: null,          // the kind id the stock bytes (and so S.ref) belong to
  stockKept: false, stockAt: 0,   // kept in this browser (IndexedDB), since when
  target: 'stock',          // step 3: 'stock' (back to stock) or 'wavex' (a WaveX Mini package)
  targetPicked: false,      // chosen by hand (or by a file given): the page doesn't choose any more
  pkg: null,                // the opened WaveX Mini package (checked for S.kind)
  pkgSrc: null,             // its text and where it came from: { text, name, from: 'page' | 'file' | 'practice', sha256 }
  pkgFile: null,            // the last .wxmini file from the computer, kept while the page is open
  embedded: [],             // the WaveX Mini packages built into this page (lib/embedded.js), newest first
  imageFor: '',             // what S.image was built for (target, kind, package): checked again before sending
  edition: 'public',        // 'private' on a copy marked so (tools/build.py --private)
  opts: null,               // the builder's options for the chosen package: { pkg, tx, home, call, apps, shown }
  optTimer: 0,
  backupFrom: '',           // 'radio' (read just now) or 'file' (opened)
  keys: 'PTT-A',            // the update-mode key held with the side key at power-on, for the radio in step 1
};

// ------------------------------------------------------------------------------------------------ small helpers
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const note = (cls, title, html) => `<div class="note ${cls}"><b class="t">${esc(title)}</b>${html}</div>`;
const stamp = () => { const d = new Date(), p = n => String(n).padStart(2, '0'); return `${d.getFullYear()}${p(d.getMonth() + 1)}${p(d.getDate())}-${p(d.getHours())}${p(d.getMinutes())}`; };
function log(s) {
  const line = `[${new Date().toTimeString().slice(0, 8)}] ${s}`;
  S.log.push(line);
  if (S.log.length > 6000) S.log.splice(0, 1000);
  if (!$('logBox').classList.contains('hidden')) $('logBox').textContent = S.log.slice(-400).join('\n');
  if ($('over').classList.contains('on')) $('ovLog').textContent = S.log.slice(-10).join('\n');
}
function trace(dir, what) {
  let w = what;
  if (what instanceof Uint8Array) {
    w = Array.from(what.subarray(0, 48), b => b.toString(16).padStart(2, '0')).join(' ') + (what.length > 48 ? ` ... (${what.length})` : '');
  }
  S.trace.push(`${(performance.now() / 1000).toFixed(3)} ${dir} ${w}`);
  if (S.trace.length > 120000) S.trace.splice(0, 20000);
}
function download(name, data, type = 'application/octet-stream') {
  const url = URL.createObjectURL(new Blob([data], { type }));
  const a = document.createElement('a'); a.href = url; a.download = name; document.body.appendChild(a); a.click();
  setTimeout(() => { URL.revokeObjectURL(url); a.remove(); }, 2000);
}
function checksHtml(checks) {
  return '<ul class="checks">' + checks.map(c => `<li class="${c.ok ? 'y' : 'n'}">${esc(c.what)}${c.detail ? `<span>${esc(c.detail)}</span>` : ''}</li>`).join('') + '</ul>';
}

// ------------------------------------------------------------------------------------------------ storage (this browser)
const DB = {           // put / del say whether it worked; get gives the value (undefined if none)
  db: null,
  async open() {
    if (this.db || !globalThis.indexedDB) return this.db;
    try {
      this.db = await new Promise((res, rej) => {
        const r = indexedDB.open('wavex-uv5rmini', 1);
        r.onupgradeneeded = () => { r.result.createObjectStore('stock'); r.result.createObjectStore('backups', { autoIncrement: true }); };
        r.onsuccess = () => res(r.result); r.onerror = () => rej(r.error);
      });
    } catch (e) { this.db = null; }
    return this.db;
  },
  async op(store, mode, fn) {
    const db = await this.open(); if (!db) return { ok: false };
    try {
      return await new Promise((res, rej) => {
        const t = db.transaction(store, mode); const r = fn(t.objectStore(store));
        t.oncomplete = () => res({ ok: true, value: r && r.result });
        t.onerror = () => rej(t.error); t.onabort = () => rej(t.error);
      });
    } catch (e) { return { ok: false }; }
  },
  async put(store, val, key) { return (await this.op(store, 'readwrite', s => s.put(val, key))).ok; },
  async get(store, key) { return (await this.op(store, 'readonly', s => s.get(key))).value; },
  async del(store, key) { return (await this.op(store, 'readwrite', s => s.delete(key))).ok; },
  /** Delete only if the value there still passes pred, in one transaction (a newer value put meanwhile stays). */
  async delIf(store, key, pred) {
    return (await this.op(store, 'readwrite', s => { const g = s.get(key); g.onsuccess = () => { if (pred(g.result)) s.delete(key); }; return g; })).ok;
  },
};
const remember = (k, v) => { try { localStorage.setItem('wx-mini-' + k, JSON.stringify(v)); } catch (e) { /* private mode */ } };
const recall = k => { try { return JSON.parse(localStorage.getItem('wx-mini-' + k)); } catch (e) { return null; } };

// ------------------------------------------------------------------------------------------------ the cable
async function openLink(baud, signals) {
  if (S.practice) {
    const h = S.sim.host;
    h.setBaud(baud); await h.drain();
    return { link: h, close: async () => {} };
  }
  if (!SerialLink.supported()) throw new Error('This browser has no Web Serial. Use Chrome or Edge on a computer.');
  // the first cable step after the page opens always asks which port: another cable may have been allowed before
  if (!S.port) S.port = (await SerialLink.pick()).port;
  const sl = new SerialLink(S.port);
  try {
    await sl.open(baud, signals);
  } catch (e) {
    S.port = null;
    throw new Error('The cable\'s port could not be opened (' + e.message + '). Another program may be using it (CHIRP, ' +
      'another flasher or a second tab): close it and try again.');
  }
  const info = S.port.getInfo ? S.port.getInfo() : {};
  log(`Cable port open at ${baud} baud (USB ${hex(info.usbVendorId || 0)}:${hex(info.usbProductId || 0)}).`);
  return { link: sl, close: () => sl.close() };
}

// ------------------------------------------------------------------------------------------------ practice mode
async function practiceToggle() {
  if (S.busy) return;
  S.practice = !S.practice;
  document.body.classList.toggle('practice', S.practice);
  $('pracBadge').classList.toggle('hidden', !S.practice);
  $('pr').classList.toggle('on', S.practice);
  $('fastBox').classList.toggle('hidden', S.practice); $('fastHint').classList.toggle('hidden', S.practice);
  $('pracBtn').textContent = S.practice ? 'Leave practice mode' : 'Practice with a pretend radio';
  S.image = null; S.ref = null; S.check = null; S.stockBytes = null; S.stockKind = null; S.backup = null;
  S.pkg = null; S.pkgSrc = null; S.backupFrom = '';
  $('pkgOut').innerHTML = ''; $('stockMsg').innerHTML = '';
  fillPkgPick();
  S.opts = null;
  $('preBackup').checked = false;
  $('fwOut').innerHTML = ''; $('bkOut').innerHTML = ''; $('goOut').innerHTML = '';
  $('restoreBox').classList.add('hidden');
  if (S.practice) {
    if (!S.sim) {
      const synth = buildSynthetic({ seed: 5 });
      const kind = await syntheticKind(synth);
      const clock = new RealClock();
      const [host, line] = Endpoint.pair(clock);
      host.speed = line.speed = 30;                       // the pretend line runs 30 times faster than 9600 baud
      const radio = new SimRadio({ clock, line, installed: synth.image, loaders: [kind.loader], retained: synth.retained,
        log: s => log('(pretend radio) ' + s.replace(/^radio: /, '')) });
      S.sim = { synth, kind, host, radio };
    }
    log('Practice mode: a pretend NRFB V0.05 radio and made-up firmware files. Nothing goes to a real radio.');
    setAnswers({ suffix: 'NRFB', firmware: 'V0.05', hardware: 'V1.7' });
  } else {
    log('Practice mode off.');
    setAnswers(recall('answers') || { suffix: '', firmware: '', hardware: '' });
  }
}
function prTick() {
  if (!S.practice || !S.sim) return;
  $('prScr').textContent = S.sim.radio.screen();
}
function prWire() {
  $('prNormal').onclick = () => { S.sim.radio.powerOff(); S.sim.radio.powerOn('none'); };
  $('prUpdate').onclick = () => { S.sim.radio.powerOff(); S.sim.radio.powerOn('update'); };
  $('prNoKeys').onclick = () => { S.sim.radio.powerOff(); S.sim.radio.powerOn('none'); };
  $('prOff').onclick = () => S.sim.radio.powerOff();
  $('prCut').onclick = () => { S.sim.radio.powerOff(); log('(pretend radio) battery pulled'); };
  $('pr88').onchange = e => S.sim.radio.setAffected(e.target.checked);
  setInterval(prTick, 300);
}

// ------------------------------------------------------------------------------------------------ step 1
const idOf = (pre, v) => `${pre}-${v}`.toLowerCase().replace(/\./g, '_');        // hw-v1_7, fw-v0_05, sx-nrfb
const picked = name => { const x = document.querySelector(`input[name=${name}]:checked`); return x ? x.value : ''; };
function card(name, pre, value, note, label = value, soon = false) {
  if (soon) {                                      // not tested yet: shown, but nothing to click or reach with the keys
    return `<div class="qc off" id="${idOf(pre, value)}" aria-disabled="true"><input type="radio" disabled tabindex="-1" aria-hidden="true">` +
      `<span class="chip">${esc(label)}</span><span class="soonred">Coming soon</span></div>`;
  }
  return `<label class="qc"><input type="radio" name="${name}" id="${idOf(pre, value)}" value="${esc(value)}">` +
    `<span class="chip">${esc(label)}</span>${note ? `<span class="small">${esc(note)}</span>` : ''}</label>`;
}
/** Can this kind take WaveX from this page: a pinned update core, and a WaveX package here that lists it. */
function waveXFor(kind) {
  if (!kind) return false;
  if (S.practice) return kind.practice === true;
  return kind.cores.length > 0 && (!S.embedded.length || S.embedded.some(e => e.kinds.includes(kind.id)));
}
/** The three questions as cards; the firmware versions offered follow the hardware answer. */
function fillQuestions() {
  $('qHw').innerHTML = HARDWARE.map(h => card('qHw', 'hw', h.id, h.note, h.id, h.soon)).join('');
  $('qSx').innerHTML = SUFFIXES.map(x => card('qSx', 'sx', x, SUFFIX_SOON.includes(x) ? '' : 'tested', '5RMINI ' + x, SUFFIX_SOON.includes(x))).join('');
  fillFirmware('');
  for (const x of document.querySelectorAll('input[name=qHw], input[name=qSx]')) x.onchange = onAnswers;
}
function fillFirmware(keep) {
  const list = FIRMWARES[picked('qHw')] || FIRMWARES['V1.7'];
  $('qFw').innerHTML = list.map(f => card('qFw', 'fw', f.id, f.note, f.id, f.soon)).join('');
  const el = keep && list.some(f => f.id === keep && !f.soon) ? $(idOf('fw', keep)) : null;
  if (el) el.checked = true;
  for (const x of document.querySelectorAll('input[name=qFw]')) x.onchange = onAnswers;
}
function setAnswers(a) {
  for (const x of document.querySelectorAll('input[name=qHw], input[name=qSx]')) x.checked = false;
  const hw = a && HARDWARE.some(h => h.id === a.hardware && !h.soon) ? $(idOf('hw', a.hardware)) : null;
  if (hw) hw.checked = true;
  fillFirmware(a && a.firmware);
  const sx = a && SUFFIXES.includes(a.suffix) && !SUFFIX_SOON.includes(a.suffix) ? $(idOf('sx', a.suffix)) : null;
  if (sx) sx.checked = true;
  onAnswers();
}
/** The update keys follow the radio's hardware: every instruction on the page says the same. */
function renderKeys() {
  for (const x of document.querySelectorAll('.keysTxt')) x.textContent = S.keys;
}
function onAnswers(e) {
  if (e && e.target && e.target.name === 'qHw') fillFirmware(picked('qFw'));   // the versions that hardware shows
  const a = { hardware: picked('qHw'), firmware: picked('qFw'), suffix: picked('qSx') };
  S.answers = a;
  if (!S.practice) remember('answers', a);
  const r = answersToKind(a.hardware, a.firmware, a.suffix);
  S.keys = r.keys;
  renderKeys();
  // practice mode: the pretend radio is an NRFB V0.05 (its made-up kind stands in for the real one)
  const kind = S.practice ? (r.kind && r.kind.id === 'nrfb-v0.05' ? S.sim.kind : null) : r.kind;
  if (kind !== S.kind) {             // another radio: nothing prepared for the last one is used for it
    S.image = null; S.ref = null; S.check = null; S.stockBytes = null; S.stockKind = null; S.pkg = null;
    $('fwOut').innerHTML = ''; $('pkgOut').innerHTML = ''; $('stockMsg').innerHTML = '';
  }
  S.kind = kind;
  const box = $('kindOut');
  box.classList.toggle('hidden', !(r.problem || r.done));
  const say = (cls, title, html) => { box.className = 'note ' + cls; box.innerHTML = `<b class="t">${esc(title)}</b>${html}`; };
  if (r.problem) say('bad', 'These answers don\'t fit together', esc(r.problem));
  else if (r.done && !kind) {
    say('bad', 'Not supported yet', S.practice ? 'The pretend radio is an NRFB V0.05 on hardware V1.7: pick those answers.'
      : `This installer has no stock pin for 5RMINI ${esc(a.suffix)}, firmware ${esc(a.firmware)}, hardware ` +
        `${esc(a.hardware)}, so it sends nothing to it: no WaveX and no back to stock yet. Tell us on the WaveX Discord.`);
  } else if (kind) {
    const k = S.practice ? KINDS['nrfb-v0.05'] : kind;
    say('ok', S.practice ? kind.label : 'UV-5R Mini ' + kind.label, (waveXFor(kind) ? 'WaveX and back to stock. '
      : '<b>WaveX not yet for this radio</b>; back to stock is available. ') +
      `Update mode: hold <b>${esc(kind.keys || S.keys)} + &#8801;</b> while switching on. Stock file: ` +
      `${S.practice ? 'made up for practice' : `<span class="mono">${esc(k.stock.file)}</span>, ` +
        `${k.stock.size.toLocaleString('en-US')} bytes, SHA-256 ${esc(k.stock.sha256.slice(0, 16))}...`}. ` +
      `Flash layout ${esc(kind.layout)}.` + (kind.known88 ? ' Some radios of this kind end every update with error 0x88 ' +
        'because of factory data past the update area; this installer recognises it and fixes it.' : ''));
  }
  renderTargets();
  renderStockState();
  renderOptions();
  if (kind) {
    showStock();
    if (S.target === 'wavex') openPick();          // the chosen package, checked again for this radio
  }
  refreshGo();
}
/** Step 2's two choices: WaveX only where this page has a WaveX package for the radio; back to stock where pinned. */
function renderTargets() {
  const on = !S.kind || waveXFor(S.kind);
  $('chWavex').classList.toggle('off', !on);
  $('chWavex').setAttribute('aria-disabled', String(!on));
  $('wxNotYet').classList.toggle('hidden', on);
  if (!on && S.target === 'wavex') chooseTarget('stock', true);
  // WaveX where this page has one for the radio (a tester pressed Install on the old first choice and got Baofeng's back)
  else if (S.kind && on && !S.targetPicked && S.target === 'stock' && S.embedded.length) chooseTarget('wavex', true);
}

// ------------------------------------------------------------------------------------------------ step 2: backup
async function doBackup() {
  if (S.busy || !S.kind) return;
  S.busy = true;
  const out = $('bkOut'), bar = $('bkBar');
  out.innerHTML = ''; bar.classList.remove('hidden'); bar.firstElementChild.style.width = '0%';
  let L = null;
  try {
    if (S.practice && S.sim.radio.state !== 'normal') throw new CloneError('The pretend radio is not at its normal screen. Press "Switch on" on it first.');
    let read = null;
    for (const baud of S.practice ? [115200] : [115200, 38400]) {
      L = await openLink(baud, { dtr: true, rts: true });
      try {
        log(`Backup: reading 64 KB twice at ${baud} baud.`);
        read = await readAll(L.link, { log, progress: f => { bar.firstElementChild.style.width = (f * 100).toFixed(1) + '%'; } });
        break;
      } catch (e) {
        await L.close(); L = null;
        if (!(e instanceof CloneError) || baud === 38400 || S.practice) throw e;
        log('No answer at 115200; trying 38400.');
        await new Promise(r => setTimeout(r, 2500));
      }
    }
    if (!read.identical) {
      log(`The two reads differ in ${read.differs.length} blocks; reading again.`);
      read = await readAll(L.link, { log, progress: f => { bar.firstElementChild.style.width = (f * 100).toFixed(1) + '%'; } });
      if (!read.identical) throw new Error(`The two reads disagree in ${read.differs.length} blocks. Check the cable and try again; the backup was not kept.`);
    }
    const file = await makeBackupFile(read, { ...S.answers, kind: S.kind.id }, 'WaveX UV-5R Mini installer ' + VERSION, S.practice);
    setBackup(file, read.image, 'read from the radio just now');
    S.backupFrom = 'radio';
    $('preBackup').checked = true;
    const name = `WaveX-UV5RMini-backup-${S.practice ? 'PRACTICE-' : ''}${stamp()}.json`;
    download(name, JSON.stringify(file), 'application/json');
    await DB.put('backups', { at: file.created, kind: S.kind.id, practice: S.practice, file });
    out.insertAdjacentHTML('afterbegin', note('ok', 'Backup done', `Saved as <b>${esc(name)}</b> in your downloads, and kept in ` +
      'this browser. Keep the file somewhere safe: it is your radio\'s only copy of its calibration.'));
    log('Backup done: ' + name + ', SHA-256 ' + file.sha256);
  } catch (e) {
    out.innerHTML = note('bad', 'The backup did not finish', esc(e.message));
    log('Backup failed: ' + e.message);
  } finally {
    if (L) await L.close();
    bar.classList.add('hidden');
    S.busy = false; refreshGo();
  }
}
function setBackup(file, image, how) {
  const sum = summarize(image);
  S.backup = { file, image, summary: sum };
  const c = sum.calibration;
  const ch = sum.first.map(x => `${x.n}: ${esc(x.name || '(no name)')} ${x.mhz.toFixed(4)}`).join(', ');
  $('bkOut').innerHTML = `<div class="note info"><b class="t">Backup ${esc(how)}</b><div class="kv">` +
    `<b>Made</b><span>${esc(new Date(file.created).toLocaleString())}</span>` +
    `<b>Radio says</b><span>${esc(file.radio.model)}</span>` +
    `<b>Channels</b><span>${sum.channels}${ch ? ' (' + ch + (sum.channels > sum.first.length ? ', ...' : '') + ')' : ''}</span>` +
    `<b>Calibration</b><span>${c.present ? 'present' : c.blank ? 'blank (radio uses defaults)' : 'present, first byte blank'}, ` +
    `frequency trim ${esc(c.trimText)}, CRC ${hex(c.crc)}</span>` +
    `<b>SHA-256</b><span class="mono">${esc(file.sha256.slice(0, 32))}...</span></div></div>`;
  $('restoreBox').classList.remove('hidden');
  refreshGo();
}
async function openBackup(f) {
  try {
    const obj = JSON.parse(await f.text());
    const { image, file } = await openBackupFile(obj);
    if (!!file.practice !== S.practice) {
      throw new Error(file.practice ? 'This is a practice backup (made-up data from the pretend radio). It can only be opened in practice mode.'
        : 'This is a backup of a real radio. Leave practice mode to open it.');
    }
    setBackup(file, image, 'opened from ' + f.name);
    S.backupFrom = 'file'; refreshGo();
    log('Backup file opened: ' + f.name);
  } catch (e) {
    $('bkOut').innerHTML = note('bad', 'Can\'t open that file', esc(e.message));
  }
}
async function cableTest() {
  if (S.busy) return;
  S.busy = true;
  let L = null;
  try {
    L = await openLink(115200, { dtr: true, rts: true });
    const info = await hello(L.link, { log });
    await bye(L.link);
    $('bkOut').innerHTML = note('ok', 'The cable works', `The radio answered as <b>${esc(info.model.trim())}</b>. Nothing was read or written.`);
  } catch (e) {
    $('bkOut').innerHTML = note('bad', 'No answer', esc(e.message));
  } finally { if (L) await L.close(); S.busy = false; refreshGo(); }
}
function restoreAreas() {
  const a = [];
  if ($('rsCh').checked) a.push(WRITABLE[0]);
  if ($('rsSet').checked) a.push(WRITABLE[1]);
  if ($('rsDtmf').checked) a.push(WRITABLE[2]);
  return a;
}
async function doRestore(dryRun) {
  if (S.busy || !S.backup) return;
  const areas = restoreAreas();
  if (!areas.length) { $('rsOut').innerHTML = note('warn', 'Nothing chosen', 'Tick at least one area.'); return; }
  if (!dryRun && $('rsGo').dataset.armed !== '1') {
    $('rsGo').dataset.armed = '1'; $('rsGo').textContent = 'Yes, write them to the radio';
    return;
  }
  $('rsGo').dataset.armed = ''; $('rsGo').textContent = 'Restore now';
  S.busy = true;
  let L = null;
  try {
    L = await openLink(115200, { dtr: true, rts: true });
    const r = await restore(L.link, S.backup.image, { log, areas, dryRun, otherRadioOk: $('rsOther').checked,
      expect: S.backup.file.radio && S.backup.file.radio.f ? { f: S.backup.file.radio.f, m: S.backup.file.radio.m } : null });
    if (dryRun) {
      $('rsOut').innerHTML = note(r.sameRadio ? 'info' : 'warn', 'Compared', `${r.todo.length} of ${r.todo.length + r.same} blocks differ from the backup.` +
        (r.todo.length ? ' Press Restore now to write them.' : ' Nothing to write.') +
        (r.sameRadio ? '' : ' <b>This backup was made from another radio</b> (its calibration differs): tick "from another radio" to restore it anyway.') +
        (r.risky && r.risky.length ? ` ${r.risky.length} block(s) can't be written safely as they are (a channel name, often one ending in W): change the name first.` : ''));
      $('rsGo').disabled = !r.todo.length;
    } else {
      $('rsOut').innerHTML = r.verified ? note('ok', 'Restored', `${r.written} blocks written and read back. The radio may restart by itself.`)
        : note('bad', 'Check failed', 'Some blocks read back different. Save the log and try again.');
      $('rsGo').disabled = true;
    }
  } catch (e) {
    $('rsOut').innerHTML = note('bad', 'Stopped', esc(e.message));
  } finally { if (L) await L.close(); S.busy = false; refreshGo(); }
}

// ------------------------------------------------------------------------------------------------ step 3: firmware
function patchFor(kind) {
  const el = document.getElementById('mm9pdy-' + kind.id);
  return el ? el.textContent : null;
}
const haveStock = () => !!(S.kind && S.stockBytes && S.stockKind === S.kind.id);

/** The radio's kind is set: use the stock file this browser keeps for it, after checking it against its pin again. */
async function showStock() {
  const k = S.kind;
  if (!k) return;
  if (S.practice) { await useStock(S.sim.synth.image, 'made-up practice file'); return; }
  if (haveStock()) { renderStockState(); return; }
  const rec = await DB.get('stock', k.id);
  if (S.kind !== k || haveStock()) return;                     // the answers changed, or a file came, meanwhile
  if (rec !== undefined) {
    const v = await checkStored(rec, k);
    if (S.kind !== k || haveStock()) return;
    if (v.ok) {
      log(`Using the stock file this browser keeps for ${k.id} (${v.name}); its SHA-256 checked again.`);
      await useStock(v.bytes, v.name, { kept: true, at: v.at });
      return;
    }
    // removed unless a file was given meanwhile (a record of ours with another time): that one stays
    const at = rec && typeof rec === 'object' ? rec.at : undefined;
    const newer = cur => !!cur && typeof cur === 'object' && cur.v === RECORD_VERSION && typeof cur.at === 'number' && !Object.is(cur.at, at);
    await DB.delIf('stock', k.id, cur => !newer(cur));
    $('stockMsg').innerHTML = note('warn', 'The kept stock file was removed', `The stock file this browser kept for ` +
      `${esc(k.label)} no longer matches its pinned SHA-256 (${esc(v.why)}), so it was removed and nothing was built ` +
      'from it. Give the file again: drop it on this page or choose it.');
    log(`The stock file kept for ${k.id} no longer matched its pin (${v.why}): removed from this browser.`);
  }
  renderStockState();
}

/** A file the owner picked or dropped: known by its pin, kept in this browser, used if it is for this radio. */
async function takeStock(bytes, name) {
  const msg = $('stockMsg');
  const { kind, sha } = await identifyStock(bytes);
  if (S.busy) return;
  if (!kind) {
    const k = S.practice ? null : S.kind;
    msg.innerHTML = note('bad', 'That is not a stock file this installer knows', `${esc(name)} ` +
      `(${bytes.length.toLocaleString('en-US')} bytes) matches none of the pinned stock files, so it can't be used.` +
      (k ? ` Your radio (${esc(k.label)}) needs Baofeng's stock file of exactly ${k.stock.size.toLocaleString('en-US')} ` +
        `bytes, SHA-256 ${k.stock.sha256.slice(0, 16)}... (see "Where do I get it?").` : '') +
      (haveStock() ? ' Nothing changed: the stock file you gave before is still the one used.' : ''));
    log(`Not a known stock file: ${name}, ${bytes.length} bytes, SHA-256 ${sha || '-'}.`);
    return;
  }
  const kept = await DB.put('stock', stockRecord(bytes, name, kind, sha), kind.id);
  log(`Stock file ${name}: the stock file for ${kind.id} by its SHA-256${kept ? ', kept in this browser' : ' (this browser could not keep it)'}.`);
  if (S.practice) {
    msg.innerHTML = note('info', 'Kept for real mode', `That is the stock file for ${esc(kind.label)}` +
      `${kept ? '; this browser keeps it for when you leave practice mode' : ''}. Practice mode uses its made-up file.`);
    return;
  }
  if (!S.kind) {
    msg.innerHTML = note('ok', 'Stock file recognised', `It is the stock file for ${esc(kind.label)}. Answer step 1 and it is used.`);
    return;
  }
  if (kind.id !== S.kind.id) {
    msg.innerHTML = note('warn', 'That stock file is for another kind of radio', `It is the stock file for ` +
      `<b>${esc(kind.label)}</b>, but step 1 says your radio is <b>${esc(S.kind.label)}</b>, so it is not used for this ` +
      `radio${kept ? ' (this browser keeps it for a radio of that kind)' : ''}. Check step 1, or give the stock file for ` +
      `${esc(S.kind.label)}.`);
    return;
  }
  msg.innerHTML = '';
  await useStock(bytes, name, { kept, at: Date.now() });
}

/** Build the to-stock image (the reference for every check) from a stock file that passed its pin. */
async function useStock(bytes, name, { kept = false, at = 0 } = {}) {
  const k = S.kind;
  if (!k) return;
  try {
    let img;
    if (S.practice) {
      img = bytes;
    } else {
      const text = patchFor(k);
      if (!text || await sha256(new TextEncoder().encode(text)) !== k.patch.sha256) throw new Error('internal: the loader patch in this page is not the pinned file');
      img = await prepareToStock(k, bytes, checkPatch(JSON.parse(text)));
    }
    if (S.kind !== k) return;
    S.stockBytes = bytes; S.stockName = name; S.stockKind = k.id; S.stockKept = kept; S.stockAt = at;
    S.ref = img;                  // the to-stock image: every check compares with it; a WaveX image never replaces it
  } catch (e) {
    if (S.kind !== k) return;
    S.image = null; S.ref = null; S.check = null; S.stockName = null; S.stockBytes = null; S.stockKind = null;
    $('stockMsg').innerHTML = note('bad', 'That file can\'t be used', esc(e.message));
    renderStockState();
    refreshGo();
    return;
  }
  renderStockState();
  await rebuild();
}

async function forgetStock() {
  if (S.busy || S.practice || !S.kind) return;
  const k = S.kind;
  const gone = await DB.del('stock', k.id);
  if (S.kind !== k) return;
  S.stockBytes = null; S.stockName = null; S.stockKind = null; S.stockKept = false; S.stockAt = 0;
  S.ref = null; S.image = null; S.check = null;
  $('stockMsg').innerHTML = note('info', gone ? 'Forgotten' : 'Not forgotten', gone ? `This browser no longer keeps the ` +
    `stock file for ${esc(k.label)}. To install, give it again.` : 'This browser could not remove it.');
  log(gone ? `Stock file for ${k.id} forgotten (removed from this browser).` : 'The stock file could not be removed from this browser.');
  renderStockState();
  await rebuild();
}

/** The stock file part of step 3: remembered and ready, or how to give it, with "Where do I get it?". */
function renderStockState() {
  const k = S.kind, have = haveStock();
  const mem = $('stockMem'), where = $('whereBox');
  if (S.practice) {
    mem.className = 'small';
    mem.textContent = 'Practice mode uses a made-up stock file: nothing to give here.';
    for (const id of ['stockLoad', 'stockForget']) $(id).classList.add('hidden');
    where.classList.add('hidden');
    return;
  }
  $('stockLoad').classList.toggle('hidden', have);
  $('stockForget').classList.toggle('hidden', !have || !S.stockKept);
  if (have && S.stockKept) {
    mem.className = 'note ok';
    mem.innerHTML = '<b class="t">Remembered in this browser</b>Your stock file for ' + esc(k.label) + ' is remembered ' +
      `here${S.stockAt ? ' since ' + esc(new Date(S.stockAt).toLocaleDateString()) : ''}, and it was checked again just ` +
      'now: its SHA-256 is still the right one. You won\'t be asked for it again on this computer. It never leaves it.';
  } else if (have) {
    mem.className = 'note info';
    mem.innerHTML = `<b class="t">Ready</b>${esc(S.stockName)}. This browser could not remember it, so it asks again next time.`;
  } else {
    mem.className = 'note info';
    mem.innerHTML = '<b class="t">You give it once</b>' + (k ? `Drop Baofeng's stock file for ${esc(k.label)} anywhere ` +
      'on this page, or choose it. ' : 'Answer step 1 first: each kind of radio has its own stock file. ') +
      'This browser remembers it (it never leaves this computer) and checks it again every time, so later updates ' +
      'don\'t ask for it. You can forget it here any time.';
  }
  if (have) { where.classList.add('hidden'); return; }
  where.classList.remove('hidden');
  const rows = Object.values(KINDS).filter(x => !isSoon(x)).map(x => `<tr${k && x.id === k.id ? ' class="you"' : ''}><td>${esc(x.suffix)}, firmware ` +
    `${esc(x.firmware)}${k && x.id === k.id ? ' (your radio)' : ''}</td><td>${x.stock.size.toLocaleString('en-US')} bytes</td>` +
    `<td class="mono">SHA-256 ${esc(x.stock.sha256.slice(0, 12))}...</td></tr>`).join('');
  where.innerHTML = '<b class="t">Where do I get it?</b>' +
    '<p>Baofeng doesn\'t publish this file: its download page has only the programming software, manuals and ' +
    'certificates. So there is no official copy to link to, and WaveX can\'t put Baofeng\'s firmware in this page.</p>' +
    '<p>The page takes only the exact file for your radio, checked by its SHA-256 (its name doesn\'t matter); anything ' +
    'else is refused, so a wrong or changed file can\'t reach the radio:</p>' +
    `<table class="kinds">${rows}</table>` +
    (k ? `<p class="small">Yours, in full: <span class="mono">${esc(k.stock.sha256)}</span></p>` : '') +
    `<p>Where people find it: the <a href="${esc(STOCK_HELP.url)}" target="_blank" rel="noopener noreferrer">` +
    `${esc(STOCK_HELP.name)} project's README, section "${esc(STOCK_HELP.section)}"</a>. It has the MEGA link.</p>`;
}

// ------------------------------------------------------------------------------------------------ step 3: WaveX Mini
/** The version dropdown: the packages built into this page (newest first, "(latest)" chosen), or a file. */
function fillPkgPick() {
  const sel = $('pkgPick');
  const opts = S.practice ? [{ v: 'practice', t: 'WaveX Mini 0.0 (practice, made up)' }]
    : S.embedded.map(e => ({ v: e.id, t: e.label })).concat([{ v: 'file', t: 'A .wxmini file from this computer...' }]);
  sel.innerHTML = opts.map(o => `<option value="${esc(o.v)}">${esc(o.t)}</option>`).join('');
  sel.value = opts[0].v;
  $('pkgLoad').classList.toggle('hidden', sel.value !== 'file');
}

/** Open the package the dropdown names, for this radio. */
async function openPick() {
  const v = $('pkgPick').value;
  $('pkgLoad').classList.toggle('hidden', v !== 'file');
  if (!S.kind) return;
  if (v === 'practice') return usePackage({ text: await pretendPackage(), name: 'made up in this page', from: 'practice' });
  if (v === 'file') {
    if (S.pkgFile) return usePackage(S.pkgFile);
    S.pkg = null; S.pkgSrc = null; S.image = null; S.check = null;
    $('pkgOut').innerHTML = '<p class="small">Choose the .wxmini file, or drop it anywhere on this page.</p>';
    return rebuild();
  }
  const e = S.embedded.find(x => x.id === v);
  const el = e ? document.getElementById(e.id) : null;
  return usePackage({ text: el ? el.textContent : '', name: 'built into this page', from: 'page', sha256: e ? e.sha256 : '' });
}

/**
 * A WaveX Mini package, from this page or from the computer: the same checks either way (openPackage), after a
 * built-in one's text is checked against the page's own list. The image is built once the stock file is there too.
 */
async function usePackage(src) {
  const out = $('pkgOut');
  const k = S.kind;
  S.pkgSrc = src;
  S.buildGen = (S.buildGen || 0) + 1;                             // a build still running for the last choice is dropped
  S.pkg = null; S.image = null; S.check = null; S.imageFor = ''; refreshGo();   // nothing built for another package stays ready
  try {
    if (!k) throw new PackageError('Choose your radio in step 1 first.');
    if (src.from === 'page' && (!src.text || !src.sha256 || await sha256(new TextEncoder().encode(src.text)) !== src.sha256)) {
      throw new PackageError('The WaveX Mini package built into this page is damaged (it differs from the page\'s own ' +
        'SHA-256), so it is refused. Download the installer again from wavexradio.com.');
    }
    const slot = S.ref ? readUfw(S.ref).appLen : k.appWindow[1] - k.appWindow[0];
    const pkg = await openPackage(src.text, k, slot);
    if (S.kind !== k || S.pkgSrc !== src) return;                 // another choice came meanwhile
    S.pkg = { ...pkg, file: src.name, from: src.from };
    renderOptions();
    const where = src.from === 'page' ? 'built into this page' : src.from === 'file' ? 'file ' + src.name : 'made up for practice';
    out.innerHTML = `<p class="small">Package: <b>${esc(pkg.name)} ${esc(pkg.version)}</b> (${esc(where)}), ` +
      `${pkg.size.toLocaleString('en-US')} bytes${pkg.coreSystem ? ', Open UV-5R Mini core + WaveX system' +
        (pkg.build ? ' (' + esc(pkg.build) + ')' : '') : ''}, SHA-256 ${esc(pkg.sha256.slice(0, 16))}...</p>`;
    log(`WaveX package (${where}): ${pkg.name} ${pkg.version}, app ${pkg.size} bytes, SHA-256 ${pkg.sha256}.`);
  } catch (e) {
    if (S.kind !== k || S.pkgSrc !== src) return;
    S.pkg = null;
    renderOptions();
    out.innerHTML = note('bad', 'That package can\'t be used', esc(e.message));
    log('Package refused: ' + e.message);
  }
  await rebuild();
}

/** A .wxmini file from the computer (picked or dropped). */
async function takePackageFile(text, name) {
  if (S.busy) return;
  if (S.practice) {
    $('pkgOut').innerHTML = note('info', 'Practice mode', 'Practice mode uses its made-up package. Leave practice mode to load a real one.');
    return;
  }
  S.pkgFile = { text, name, from: 'file' };
  $('pkgPick').value = 'file';
  if (S.target !== 'wavex') { S.pkg = null; chooseTarget('wavex'); }      // opens the dropdown's choice: this file
  else await openPick();
}

// ------------------------------------------------------------------------------------------------ step 2: build options
/** The chosen package's build options, if it offers usable ones (lib/options.js). */
const optOf = () => (S.target === 'wavex' && S.pkg && S.pkg.options && S.pkg.options.state === 'ok' ? S.pkg.options : null);
const featDefaults = o => Object.fromEntries((o.features || []).map(f => [f.id, f.default]));
const optDefaults = o => ({ tx: o.txRangeDefault, home: HOME_NORMAL, call: '', apps: 'all', shown: new Set(o.apps.map(a => a.id)),
  feat: featDefaults(o) });
const choiceOf = o => ({ tx: S.opts.tx, home: S.opts.home, call: S.opts.call, off: appsOff(o.apps, S.opts.apps, S.opts.shown),
  feat: { ...S.opts.feat } });
const hex8 = b => Array.from(b, x => x.toString(16).padStart(2, '0')).join('');
/** The options block the choice makes: '' (no options here), 'default' (nothing to patch), 'bad', or the block in hex. */
function optKey() {
  const o = optOf();
  if (!o || !S.opts || S.opts.pkg !== S.pkg.sha256) return '';
  try { const b = makeBlock(choiceOf(o), o); return b ? hex8(b) : 'default'; } catch (e) { return 'bad'; }
}

/** Show the options this version offers (or why there are none), set to the choice kept for it. */
function renderOptions() {
  const o = optOf(), none = $('optNone');
  $('optBox').classList.toggle('hidden', !o);
  if (!o) {
    const st = S.target === 'wavex' && S.pkg ? S.pkg.options : null;
    none.classList.toggle('hidden', !st);
    if (st) none.textContent = st.state === 'none' ? 'No options in this version: it installs as it is.'
      : `No options in this version (${st.why}): it installs as it is.`;
    return;
  }
  none.classList.add('hidden');
  if (!S.opts || S.opts.pkg !== S.pkg.sha256) S.opts = { ...optDefaults(o), pkg: S.pkg.sha256 };   // a new version: its defaults
  for (const x of document.querySelectorAll('input[name=optTx]')) x.checked = +x.value === S.opts.tx;
  for (const x of document.querySelectorAll('input[name=optHome]')) x.checked = +x.value === S.opts.home;
  for (const x of document.querySelectorAll('input[name=optApps]')) x.checked = x.value === S.opts.apps;
  $('optCall').value = S.opts.call;
  const groups = [];
  for (const a of o.apps) {
    let g = groups.find(x => x.name === a.group);
    if (!g) groups.push(g = { name: a.group, apps: [] });
    g.apps.push(a);
  }
  $('optAppList').innerHTML = groups.map(g => `<h4>${esc(g.name)}</h4>` + g.apps.map(a => `<label><input type="checkbox" ` +
    `data-app="${a.id}"${S.opts.shown.has(a.id) ? ' checked' : ''}> ${esc(a.name)}${a.usual ? '' : ' <span class="small">(extra)</span>'}` +
    '</label>').join('')).join('');
  for (const x of $('optAppList').querySelectorAll('input')) x.onchange = onOptions;
  renderFeatures(o);
  optShow();
}
/** FEATURES: the package's feature list, grouped; a switch for Off/On, a dropdown for more; what a sending one sends. */
function renderFeatures(o) {
  const list = o.features || [];
  $('featBox').classList.toggle('hidden', !list.length);
  const groups = [];
  for (const f of list) {
    let g = groups.find(x => x.name === f.group);
    if (!g) groups.push(g = { name: f.group, list: [] });
    g.list.push(f);
  }
  $('featList').innerHTML = groups.map(g => `<h4>${esc(g.name)}</h4>` + g.list.map(f => {
    const v = S.opts.feat[f.id];
    const on = f.toggle ? f.values.find(x => /^on$/i.test(x[0]))[1] : null;
    const sw = f.toggle ? `<label class="sw" title="${esc(f.name)}"><input type="checkbox" data-feat="${f.id}"` +
      `${v === on ? ' checked' : ''} aria-label="${esc(f.name)}"><i></i></label>` : '';
    const sel = f.toggle ? '' : `<select data-feat="${f.id}" aria-label="${esc(f.name)}">${f.values.map(x =>
      `<option value="${x[1]}"${x[1] === v ? ' selected' : ''}>${esc(x[0])}</option>`).join('')}</select>`;
    return `<div class="feat" data-fid="${f.id}"><div class="fc">${sw}</div><div><div class="frow"><b>${esc(f.name)}</b>${sel}` +
      (f.experimental ? ' <span class="tag exp">Experimental</span>' : '') + (f.sends ? ' <span class="tag sends">Transmits</span>' : '') +
      `</div>${f.sends ? `<p class="small sends">It transmits by itself: ${esc(f.note || 'see its Settings row on the radio')}. ` +
        'Off unless you switch it on.</p>' : f.note ? `<p class="small">${esc(f.note)}</p>` : ''}</div></div>`;
  }).join('')).join('');
  for (const x of $('featList').querySelectorAll('[data-feat]')) x.onchange = onOptions;
}
/** The feature values the form shows. */
function readFeatures(o) {
  const out = {};
  for (const f of o.features || []) {
    const x = $('featList').querySelector(`[data-feat="${f.id}"]`);
    if (!x) { out[f.id] = f.default; continue; }
    if (f.toggle) out[f.id] = f.values.find(v => (x.checked ? /^on$/i : /^off$/i).test(v[0]))[1];
    else out[f.id] = +x.value;
  }
  return out;
}
function optShow() {
  $('optAppList').classList.toggle('hidden', S.opts.apps !== 'pick');
  $('optFullWarn').classList.toggle('hidden', S.opts.tx !== TX_FULL);
  const c = cleanCall($('optCall').value);
  $('optCall').classList.toggle('bad', !c.ok);
  $('optCallMsg').textContent = !c.ok ? `This call sign can't be used: ${c.why}.` : (c.call ? c.call + ': used' : 'Used') +
    ' by TEXT, CW BEACON and APRS while the radio\'s own call sign setting is empty.';
}
/** The form changed: keep the choice and build again. */
function onOptions() {
  if (S.busy || !optOf() || !S.opts) return;
  clearTimeout(S.optTimer);
  const v = name => (document.querySelector(`input[name=${name}]:checked`) || {}).value;
  S.opts.tx = +v('optTx'); S.opts.home = +v('optHome'); S.opts.apps = v('optApps') || 'all';
  S.opts.call = cleanCall($('optCall').value).call;
  S.opts.shown = new Set([...$('optAppList').querySelectorAll('input:checked')].map(x => +x.dataset.app));
  S.opts.feat = readFeatures(optOf());
  optShow();
  rebuild();
}
function optLog() {
  const o = optOf(), k = optKey();
  if (!o) return 'none in this version';
  if (k === 'default') return 'this version\'s defaults';
  const c = choiceOf(o);
  let pairs = [];
  try { pairs = featurePairs(o.features || [], c.feat); } catch (e) { /* shown by the build */ }
  return `TX range row ${['Ham + GMRS', 'Full', 'Listen only'][c.tx]}, home ${c.home ? 'simple' : 'normal'}, call ${c.call || '-'}, ` +
    `${c.off.length} app(s) hidden, ${pairs.length} feature change(s)${pairs.length ? ' (' + pairs.map(p => p.join('=')).join(' ') + ')' : ''}, block ${k}`;
}

/** Practice mode: a made-up WaveX package for the pretend radio, shaped like the real ones (a core, then a system). */
async function pretendPackage() {
  const app = new Uint8Array(180 * 1024);
  const rnd = prng(99);
  for (let i = 0; i < app.length; i++) app[i] = rnd() & 0xFF;
  const enc = s => new TextEncoder().encode(s);
  app.set(practiceCore(), 0);                 // the practice kind's own made-up core: never accepted in real mode
  app.fill(0, SYS_AT, SYS_AT + 64);
  put32(app, SYS_AT, 0x3153554F); put32(app, SYS_AT + 4, 4); put32(app, SYS_AT + 8, S.kind.sysKind);
  put32(app, SYS_AT + 12, 0x01E06040); put32(app, SYS_AT + 16, 0x01E00100 + app.length);
  app.set(enc('WaveX Mini practice'), SYS_AT + 24);
  app.set(enc('WaveX Mini 0.0 (practice) ' + WAVEX_UPDATE_MARK), SYS_AT + 0x100);
  app.set(asBuilt(), SYS_AT + 0x1000);              // an options block as built, so practice shows the builder too
  return makePackage(app, { version: '0.0 (practice)', kinds: [S.kind.id], use88Safe: true,
    credits: 'Made-up practice firmware: it only exists in this page.',
    options: { format: OPT_FORMAT, txRangeDefault: TX_HAM, apps: [
      { id: 0, name: 'Text', group: 'Radio', usual: true }, { id: 1, name: 'Scanner', group: 'Radio', usual: true },
      { id: 3, name: 'CW beacon', group: 'Radio', usual: false }, { id: 9, name: 'Direction finder', group: 'Tools', usual: false },
      { id: 12, name: 'Games', group: 'Fun', usual: false }],
    features: [
      { id: 1, name: 'Dual watch', group: 'Receive', values: [['Off', 0], ['On', 1]], default: 1, note: 'Listen on both sides.' },
      { id: 2, name: 'Fast scan', group: 'Receive', values: [['Off', 0], ['On', 1]], default: 0, note: 'Made-up practice switch.', experimental: true },
      { id: 3, name: 'Key beep', group: 'Display', values: [['Off', 0], ['Quiet', 1], ['Loud', 2]], default: 1, note: 'Made-up practice dropdown.' },
      { id: 4, name: 'Text receipts', group: 'Text', values: [['Off', 0], ['On', 1]], default: 0, sends: true,
        note: 'a short "got it" message back to whoever sent you a TEXT' }] } });
}

function chooseTarget(t, quiet = false) {
  if (S.busy || (t !== 'stock' && t !== 'wavex')) return;
  if (t === 'wavex' && S.kind && !waveXFor(S.kind)) return;       // "WaveX not yet for this radio"
  S.target = t;
  for (const [id, v] of [['chStock', 'stock'], ['chWavex', 'wavex']]) {
    $(id).classList.toggle('sel', t === v);
    $(id).setAttribute('aria-checked', String(t === v));
  }
  $('pkgBox').classList.toggle('hidden', t !== 'wavex');
  renderOptions();
  if (!quiet) log(t === 'wavex' ? 'Step 2: WaveX Mini.' : 'Step 2: back to stock.');
  if (t === 'wavex' && S.kind && !S.pkg) openPick();              // the version the dropdown shows (the latest)
  else rebuild();
}

/** What an image is built for: the choice, the radio, the stock, the package, the options. Sent only for the same. */
const imageKey = () => `${S.target}|${S.kind ? S.kind.id : ''}|${S.stockKind || ''}|` +
  `${S.target === 'wavex' && S.pkg ? S.pkg.sha256 + '|' + optKey() : ''}`;

/** The firmware slot of a WaveX image against the verified package: only the options block may differ. */
function slotCheck(img) {
  const o = optOf();
  const sc = checkSlot(readUfw(img).app, S.pkg.app, o ? o.off : -1);
  return { what: 'The firmware is the verified package' + (sc.patched ? ', only its 128-byte options block changed' : ''),
    ok: sc.ok, detail: sc.ok ? (sc.patched ? 'your options, CRC-32 right' : 'byte for byte') : sc.why };
}

/**
 * Build and check the image for the current choice (step 3): the package app, with the options block patched in a copy
 * if options were chosen, into the to-stock image, then every check. The to-stock image (S.ref) stays the reference.
 */
async function rebuild() {
  const out = $('fwOut');
  const wavex = S.target === 'wavex';
  const gen = S.buildGen = (S.buildGen || 0) + 1;                 // a later rebuild wins over one still running
  S.image = null; S.check = null; S.imageFor = '';
  $('opt88').classList.add('hidden');
  try {
    if (!S.ref || !haveStock()) {
      out.innerHTML = wavex && S.pkg ? note('info', 'Now load the stock file', 'WaveX Mini goes into your own stock ' +
        'image, so the page needs your stock file too, once (see "Your stock file" in step 1). The package is kept until then.')
        : S.kind ? note('info', 'Waiting for your stock file', 'Give it in step 1: the build starts as soon as it is there.') : '';
      return;
    }
    let img = S.ref, safe = false, patched = false;
    if (wavex) {
      if (!S.pkg) {
        out.innerHTML = $('pkgPick').value === 'file' && !S.pkgFile ? note('info', 'Load the WaveX Mini package',
          'Choose the .wxmini file of the WaveX Mini version you want to install, or pick a version built into this page.') : '';
        return;
      }
      let app = S.pkg.app;
      const o = optOf();
      if (o && S.opts) {
        const block = makeBlock(choiceOf(o), o);                    // null: the version's defaults, nothing to patch
        if (block) {
          const pr = patchApp(S.pkg.app, o.off, block);
          if (!pr.ok) throw new Error(`Your options can't be written: ${pr.why}. Nothing was built.`);
          app = pr.app; patched = true;
        }
      }
      img = putApp(S.ref, app);
      safe = !!(S.kind.known88 && S.pkg.use88Safe);
      if (safe) img = make88Safe(img);
    }
    const key = imageKey();
    const check = await checkImage(img, S.kind, S.ref);
    if (wavex) {                                                   // only the options block may differ from the package
      const sc = slotCheck(img);
      check.checks.push(sc);
      check.ok = check.ok && sc.ok;
    }
    if (gen !== S.buildGen) return;
    S.image = img; S.check = check; S.imageFor = key;
    $('opt88').classList.toggle('hidden', !S.kind.known88 || safe);
    $('opt88note').textContent = S.practice || wavex ? '' : ' With stock firmware this is not tried yet: the stock firmware ' +
      'may look for the voice data the fix skips.';
    const n = S.check.checks.length;
    let html;
    if (!S.check.ok) html = note('bad', 'Refused', 'A check failed; nothing will be sent.');
    else if (wavex) {
      html = note('ok', `Ready: ${S.pkg.name} ${S.pkg.version}`, `Built: your stock image with ${esc(S.pkg.name)} in the firmware ` +
        `slot (${S.pkg.size.toLocaleString('en-US')} bytes); everything else stays stock. ${n} checks passed.` +
        (patched ? ' <b>Your options</b> are in its options block: only those 128 bytes differ from the verified package.'
          : optOf() ? ' Options: this version\'s defaults.' : '') +
        (safe ? ' <b>0x88-safe:</b> on NRFB V0.05 the radio\'s loader checks WaveX and stops before the factory voice ' +
          'data, which WaveX does not use.' : ''));
    } else html = note('ok', 'Ready: back to stock', `Built from ${esc(S.stockName)} with the update loader added. ${n} checks passed.`);
    out.innerHTML = html + `<details><summary>What was checked</summary>${checksHtml(S.check.checks)}` +
      `<p class="small mono">Image SHA-256 ${esc(S.check.sha)}</p>` +
      (wavex && S.pkg.credits ? `<p class="small pre">${esc(S.pkg.credits)}</p>` : '') + `</details>`;
    log(`Firmware built: ${wavex ? `${S.pkg.name} ${S.pkg.version}${safe ? ' (0x88-safe directory)' : ''}, options: ${optLog()}` : 'to-stock image'} ` +
      `for ${S.kind.id}, SHA-256 ${S.check.sha}${S.check.ok ? '' : ' (refused)'}`);
  } catch (e) {
    if (gen !== S.buildGen) return;
    S.image = null; S.check = null;
    out.innerHTML = note('bad', 'Not built', esc(e.message));
  } finally {
    if (gen === S.buildGen) refreshGo();
  }
}

/** Step 3's optional download: the image as built, for the person's own records (it holds their own stock bytes). */
function saveUfw() {
  if (S.busy || !S.kind || !S.image || !S.check || !S.check.ok || S.imageFor !== imageKey()) return;
  const what = S.target === 'wavex' && S.pkg ? `WaveX-Mini-${S.pkg.version}${optKey() && optKey() !== 'default' ? '-options' : ''}` : 'stock';
  const name = `${what}-${S.kind.suffix}-${S.kind.firmware}${S.practice ? '-PRACTICE' : ''}-own-build.ufw`.replace(/[^A-Za-z0-9._-]+/g, '-');
  download(name, S.image);
  log(`Saved the build as ${name} (SHA-256 ${S.check.sha}): it holds your own stock file's bytes and stays on this computer.`);
}

// ------------------------------------------------------------------------------------------------ step 4: install
function refreshGo() {
  const ready = !!(S.kind && S.image && S.check && S.check.ok && S.imageFor === imageKey());
  const ticks = [...document.querySelectorAll('input.pre')].every(x => x.checked);
  $('goBtn').disabled = !(ready && ticks) || S.busy;
  $('goBtn').textContent = !S.kind ? 'Install' : S.target === 'stock' ? 'Go back to Baofeng stock' : S.pkg ? `Install ${S.pkg.name} ${S.pkg.version}` : 'Install';
  $('contBtn').disabled = !ready || S.busy;
  $('ufwSave').disabled = !ready || S.busy;
  for (const id of ['fastAsk', 'fastGo', 'bkBtn', 'cableTest', 'rsCheck', 'stockLoad', 'stockForget', 'pkgLoad', 'pkgPick', 'optReset']) $(id).disabled = S.busy;
  for (const id of ['s2', 's3', 's4']) $(id).classList.toggle('locked', !S.kind);
  $('flashPart').classList.toggle('locked', !ready);
  $('s1').classList.toggle('done', !!(S.kind && haveStock()));
  $('s2').classList.toggle('done', !!(S.kind && (S.target === 'stock' || S.pkg)));
  $('s3').classList.toggle('done', ready);
  renderStatus(ready);
}
/** The panel at the top: radio, stock file, version, firmware built, checks, backup. */
function renderStatus(ready) {
  const set = (id, cls, text) => { const el = $(id); el.className = 'st' + (cls ? ' ' + cls : ''); el.querySelector('b').textContent = text; };
  const k = S.kind, ok = x => (x ? 'ok' : '');
  set('stRadio', ok(k), k ? (S.practice ? 'practice radio' : `${k.suffix} ${k.firmware}`) : S.answers && S.answers.other ? 'not supported yet' : 'not chosen');
  set('stStock', ok(haveStock()), !k ? '-' : S.practice ? 'made up (practice)' : haveStock() ? (S.stockKept ? 'remembered' : 'given') : 'not given');
  const ok2 = optKey();
  set('stVer', ok(k && (S.target === 'stock' || S.pkg)), !k ? '-' : S.target === 'stock' ? 'back to stock'
    : S.pkg ? `${S.pkg.name} ${S.pkg.version}${/^[0-9a-f]+$/.test(ok2) ? ', your options' : ''}` : 'not chosen');
  set('stBuilt', ready ? 'ok' : S.check && !S.check.ok ? 'bad' : '', ready ? 'built' : 'not built');
  set('stChecks', !S.check ? '' : S.check.ok ? 'ok' : 'bad', !S.check ? '-' : S.check.ok ? `${S.check.checks.length} passed`
    : `${S.check.checks.filter(c => !c.ok).length} failed`);
  set('stBackup', ok(S.backup), !S.backup ? 'not yet' : S.backupFrom === 'radio' ? 'done' : 'file opened');
}
async function chosenImage(fix88) {
  if (!S.kind || !S.image || !S.check || !S.check.ok || S.imageFor !== imageKey() || (S.target === 'wavex' && !S.pkg)) {
    throw new Error('The firmware choice changed: wait until step 3 says Ready again.');
  }
  const already = !!(S.check && S.check.safe88);                // a WaveX image may be 0x88-safe from the start
  const want88 = !already && (fix88 || (S.kind.known88 && !$('opt88').classList.contains('hidden') && $('use88').checked));
  const img = want88 ? make88Safe(S.image) : S.image;
  const c = await checkImage(img, S.kind, S.ref);                 // every check again, right before sending
  if (S.target === 'wavex') { const sc = slotCheck(img); c.checks.push(sc); c.ok = c.ok && sc.ok; }
  if (!c.ok) throw new Error('A check failed just before sending: ' + c.checks.filter(x => !x.ok).map(x => x.what).join(', '));
  return { img, c };
}

function overlay(on) {
  $('over').classList.toggle('on', on);
  document.body.style.overflow = on ? 'hidden' : '';
}
function ovSet({ title, stage, pct, blocks, time, left }) {
  if (title != null) $('ovTitle').textContent = title;
  if (stage != null) $('ovStage').textContent = stage;
  if (pct != null) { $('ovPct').textContent = Math.floor(pct) + '%'; $('ovBar').style.width = pct.toFixed(1) + '%'; }
  if (blocks != null) $('ovBlocks').textContent = blocks;
  if (time != null) $('ovTime').textContent = time;
  if (left != null) $('ovLeft').textContent = left;
}
const mmss = s => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, '0')}`;
async function keepAwake(on) {
  try {
    if (on && navigator.wakeLock && document.visibilityState === 'visible') S.wake = await navigator.wakeLock.request('screen');
    if (!on && S.wake) { await S.wake.release(); S.wake = null; }
  } catch (e) { /* not allowed here */ }
}
const guard = e => { e.preventDefault(); e.returnValue = ''; };

const fail88Key = sha => 'fail88-' + sha;
/** One session, with the full-screen view. mode: normal | resume. */
async function session(mode, { fix88 = false } = {}) {
  if (S.busy) return;
  S.fast = null; $('fastGo').classList.add('hidden');
  S.busy = true; refreshGo();                                     // at once: a second click does nothing
  for (const id of ['doFix', 'doCont', 'doAgain']) { const b = $(id); if (b) b.disabled = true; }
  let chosen;
  try { chosen = await chosenImage(fix88); } catch (e) {
    S.busy = false; refreshGo();
    $('goOut').innerHTML = note('bad', 'Not sent', esc(e.message));
    if ($('over').classList.contains('on')) $('ovResult').insertAdjacentHTML('afterbegin', note('bad', 'Not sent', esc(e.message)));
    return;
  }
  const sess = { stop: { requested: false } };
  S.session = sess; refreshGo();
  const target = S.target, what = target === 'wavex' && S.pkg ? `${S.pkg.name} ${S.pkg.version}` : 'stock firmware';
  const title = fix88 ? 'Running the 0x88 fix' : mode === 'resume' ? 'Continuing the update' : 'Installing ' + what;
  overlay(true);
  $('ovResult').innerHTML = ''; $('ovClose').classList.add('hidden'); $('ovStop').classList.remove('hidden');
  $('ovStop').textContent = 'Stop'; $('ovStop').dataset.armed = '';
  $('ovDont').classList.remove('hidden');
  $('ovPct').classList.remove('hidden'); $('ovBar').parentElement.classList.remove('hidden');
  $('ovDont').textContent = 'Don\'t unplug the cable, switch off the radio or close this page until it says Done.';
  const keys = S.kind.keys || S.keys;
  ovSet({ title, stage: mode === 'resume' ? 'Switch the radio on WITHOUT holding any keys (the screen stays dark).' :
    `Switch the radio off, hold ${keys} and \u2261, switch it on, let go at UPDATE...`, pct: 0, blocks: '', time: '', left: '' });
  window.addEventListener('beforeunload', guard);
  await keepAwake(true);
  const stop = sess.stop;
  let L = null, res = null;
  const t0 = performance.now();
  log(`${title}${title.includes(what) ? '' : ' (' + what + ')'}: image SHA-256 ${chosen.c.sha}${chosen.c.safe88 ? ' (0x88-safe directory)' : ''}, mode ${mode}` +
    `${target === 'wavex' ? ', options: ' + optLog() : ''}.`);
  try {
    L = await openLink(9600, { dtr: false, rts: false });
    res = await runUpdate({
      link: L.link, image: chosen.img, mode, log, trace, stop, keys,
      timing: S.practice ? { idle: 12000, waitLoader: 60000 } : undefined,
      progress: p => {
        if (p.stage === 'read') ovSet({ stage: `The radio is reading the file (${Math.round(p.bytes / 1024)} KB). Nothing is written yet.` });
        if (p.stage === 'handover') ovSet({ stage: 'Hand-over: the radio restarted into its update loader.' });
        if (p.stage === 'erase') ovSet({ stage: 'The radio is erasing its firmware area...' });
        if (p.stage === 'write') ovSet({ stage: 'Writing the new firmware.', pct: p.fraction * 100, blocks: `block ${p.blocks} of ${p.total}`,
          time: `${mmss(p.seconds)} so far`, left: p.left != null ? `about ${mmss(p.left)} left` : '' });
        if (p.stage === 'result') ovSet({ stage: 'The radio is checking what it wrote...' });
      },
    });
  } catch (e) {
    res = { outcome: 'linklost', detail: e.message, erased: false, loaderStarted: false };
    log('Could not start: ' + e.message);
  } finally {
    if (L) await L.close();
    await keepAwake(false);
    window.removeEventListener('beforeunload', guard);
    S.busy = false; S.session = null; refreshGo();
  }
  // the 0x88 fix is offered only after a second clean transfer of the same file ends in 0x88
  const key = fail88Key(chosen.c.sha);
  const prior88 = +(recall(key) || 0);
  const ex = explain(res, { safe88: chosen.c.safe88, known88: S.kind.known88, toStock: chosen.c.toStock && !S.practice, prior88,
    target, name: what, keys });
  if (res.outcome === 'result' && res.code === 0x88 && res.clean && !chosen.c.safe88) remember(key, prior88 + 1);
  if (ex.kind === 'done') remember(key, 0);
  log(`Result: ${ex.title} [${res.outcome}${res.code != null ? ' ' + hex(res.code, 2) : ''}], ${Math.round((performance.now() - t0) / 1000)} s.`);
  S.lastOutcome = { res, ex, mode, fix88, target };
  showResult(ex, res);
}
function showResult(ex, res) {
  $('ovStop').classList.add('hidden'); $('ovClose').classList.remove('hidden');
  const waiting = ['resume', 'fix88', 'retry88'].includes(ex.kind) || (ex.kind === 'refused' && ex.next === 'resume');
  $('ovDont').classList.toggle('hidden', !waiting);
  $('ovDont').textContent = 'Leave the cable in. The radio is waiting in its update loader (dark screen); it is safe there.';
  const done = ex.kind === 'done';
  $('ovPct').classList.toggle('hidden', !done);
  $('ovBar').parentElement.classList.toggle('hidden', !done);
  $('ovLeft').textContent = '';
  if (done) ovSet({ title: 'Done', pct: 100, stage: S.lastOutcome && S.lastOutcome.target === 'wavex'
    ? 'The radio restarts into WaveX Mini.' : 'The radio restarts by itself.' });
  else ovSet({ title: ex.title, stage: waiting ? 'The update has not finished yet.' : 'Nothing was changed on the radio.' });
  const cls = ex.kind === 'done' ? 'ok' : ['fix88', 'resume', 'retry88'].includes(ex.kind) ? 'warn' : ex.kind === 'refused' ? 'bad' : 'info';
  let html = note(cls, ex.title, esc(ex.text));
  if (ex.kind === 'fix88') {
    html += `<label class="tick"><input type="checkbox" id="fixSure"> <span>Before this update the radio showed <b>5RMINI NRFB</b>
      (hold 8) and <b>Firmware V0.05</b> (Radio Info).</span></label>
      <div class="row"><button class="warn" id="doFix" disabled>Run the 0x88 fix</button></div>
      <p class="small">Leave the cable in. Press the button, then switch the radio off and on with no keys held.</p>`;
  } else if (ex.kind === 'resume' || ex.kind === 'retry88' || (ex.kind === 'refused' && ex.next === 'resume')) {
    html += `<div class="row"><button class="warn" id="doCont">Continue</button></div>`;
  } else if (ex.kind === 'noradio' || ex.kind === 'untouched' || ex.kind === 'noloader') {
    html += `<div class="row"><button id="doAgain">Try again</button></div>`;
  }
  html += `<p class="small">${res.blocks != null && res.totalBlocks ? `Blocks sent: ${res.blocks} of ${res.totalBlocks}. ` : ''}` +
    `${res.reasks ? `Blocks asked for again: ${res.reasks}. ` : ''}Save the log (below the page) if you want to report it.</p>`;
  $('ovResult').innerHTML = html;
  const fix = $('doFix'), cont = $('doCont'), again = $('doAgain'), sure = $('fixSure');
  if (sure) sure.onchange = () => { fix.disabled = !sure.checked || S.busy; };
  if (fix) fix.onclick = () => { if (sure && sure.checked) session('resume', { fix88: true }); };
  if (cont) cont.onclick = () => session('resume', { fix88: !!(S.lastOutcome && S.lastOutcome.fix88) });
  if (again) again.onclick = () => session(S.lastOutcome.mode, { fix88: S.lastOutcome.fix88 });
  $('goOut').innerHTML = note(cls, ex.title, esc(ex.text));
}
// ------------------------------------------------------------------------------------------------ the fast update
const FAST_KIND = KINDS['nrfb-v0.05'];              // the only radio WaveX runs on so far; the radio checks its kind again
/** The package a fast update sends: a file given by hand, else the newest one built into this page. */
async function fastPackage() {
  let text = S.pkgFile && $('pkgPick').value === 'file' ? S.pkgFile.text : null;
  if (text == null) {
    const e = S.embedded[0], el = e && document.getElementById(e.id);
    text = el ? el.textContent : null;
    if (text != null && await sha256(new TextEncoder().encode(text)) !== e.sha256) throw new PackageError('The WaveX Mini in this page is damaged: download the installer again.');
  }
  if (text == null) throw new PackageError('This page has no WaveX Mini built in: choose a .wxmini file in step 2 first.');
  const p = await openPackage(text, FAST_KIND, FAST_KIND.appWindow[1] - FAST_KIND.appWindow[0]);
  if (!p.fast) throw new PackageError(`${p.name} ${p.version} can only be installed the usual way (the steps below).`);
  return p;
}
async function fastAsk() {
  if (S.busy || S.practice) return;
  S.busy = true; S.fast = null; refreshGo();
  const out = $('fastOut');
  $('fastGo').classList.add('hidden');
  out.innerHTML = '<p class="small">Asking the radio...</p>';
  let L = null;
  try {
    const pkg = await fastPackage();
    L = await openLink(115200, { dtr: true, rts: true });
    const info = await askRadio(L.link);
    await bye(L.link);
    log(`Fast update: the radio says ${info ? `WaveX ${info.version}, caps ${hex(info.caps)}` : 'nothing WaveX would say'}.`);
    if (!info) {
      out.innerHTML = note('info', 'This radio doesn\'t run WaveX yet', 'Install it the usual way with the steps below. After that, updates are fast.');
    } else if (!info.fast) {
      out.innerHTML = note('warn', `WaveX ${esc(info.version)} can't do it yet`, 'Fast updates start with 0.2.7. Install ' +
        `${esc(pkg.name)} ${esc(pkg.version)} one last time the usual way (the steps below, about 10 minutes); the next one is fast.`);
    } else {
      S.fast = { pkg, from: info.version };
      const same = info.build === buildOf(pkg.app);
      out.innerHTML = note('ok', `Your radio has WaveX ${esc(info.version)}`, same ? 'That is the version this page has. You can install it again.'
        : `This page has ${esc(pkg.version)}.`);
      $('fastGo').textContent = `${same ? 'Install again' : 'Update to'} ${pkg.name} ${pkg.version}`;
      $('fastGo').classList.remove('hidden');
    }
  } catch (e) {
    out.innerHTML = note('bad', 'Not ready', esc(e.message));
    log('Fast update: ' + e.message);
  } finally { if (L) await L.close(); S.busy = false; refreshGo(); }
}
async function fastGo() {
  if (S.busy || S.practice || !S.fast) return;
  const { pkg } = S.fast, want = buildOf(pkg.app), sess = { stop: { requested: false } };
  S.busy = true; S.session = sess; refreshGo();
  overlay(true);
  $('ovResult').innerHTML = ''; $('ovClose').classList.add('hidden'); $('ovStop').classList.remove('hidden');
  $('ovStop').textContent = 'Stop'; $('ovStop').dataset.armed = '';
  for (const x of [$('ovDont'), $('ovPct'), $('ovBar').parentElement]) x.classList.remove('hidden');
  $('ovDont').textContent = 'Don\'t switch off the radio, unplug the cable or close this page until it says Done.';
  ovSet({ title: `Updating to ${pkg.name} ${pkg.version}`, stage: 'Asking the radio...', pct: 0, blocks: '', time: '', left: '' });
  window.addEventListener('beforeunload', guard);
  await keepAwake(true);
  const t0 = performance.now(), secs = () => (performance.now() - t0) / 1000;
  let L = null, cls = 'bad', title = 'The update stopped', text = '', done = false;
  try {
    const data = fastPayload(pkg.app, pkg.fast, FAST_KIND);
    log(`Fast update to ${pkg.name} ${pkg.version}: app SHA-256 ${pkg.sha256}, ${data.length} bytes to send.`);
    L = await openLink(115200, { dtr: true, rts: true });
    const info = await askRadio(L.link);
    if (!info || !info.fast) throw new CloneError('The radio no longer answers as a WaveX that can do this. Press Check my radio again.');
    const r = await sendFast(L.link, data, { log, stop: sess.stop, progress: f => ovSet({ stage: 'Sending the new WaveX. The radio still has the old one.',
      pct: f * 75, blocks: `${Math.round(f * data.length / 1024)} of ${Math.round(data.length / 1024)} KB`, time: `${mmss(secs())} so far`,
      left: f > 0.03 ? `about ${mmss(secs() / f * (1 - f) + 40)} left` : '' }) });
    if (r.stopped) { cls = 'info'; title = 'Stopped'; text = 'Nothing was changed: the radio still has the WaveX it had.'; }
    else {
      log(`Sent in ${Math.round(secs())} s; the radio took it.`);
      $('ovStop').classList.add('hidden');
      const t1 = secs();
      let now = null, soon = false;
      while (secs() - t1 < 150 && !(now && now.build === want)) {
        ovSet({ stage: 'The radio is installing it by itself. Its screen shows Updating WaveX.', pct: 75 + 24 * Math.min(1, (secs() - t1) / 45),
          blocks: '', time: `${mmss(secs())} so far`, left: '' });
        await L.link.pause(1000);
        if (secs() - t1 < 15) continue;
        try { now = await askRadio(L.link, { tries: 1 }); await bye(L.link); soon = !!now; } catch (e) { if (!(e instanceof CloneError)) throw e; }
        if (now && now.build !== want && secs() - t1 > 60) break;
      }
      if (now && now.build === want) {
        done = true; cls = 'ok'; title = 'Done'; text = `The radio runs ${esc(pkg.name)} ${esc(pkg.version)} now. It took ${mmss(secs())}.`;
      } else if (soon) {
        cls = 'warn'; title = 'The radio kept the version it had'; text = `It says WaveX ${esc(now.version)}. Try again, or use the steps below. Please send us the log.`;
      } else {
        cls = 'warn'; title = 'The radio hasn\'t answered yet'; text = 'Look at its screen. <b>Updating WaveX</b>: wait until it restarts. ' +
          'Its normal screen: the update is in (MENU, About shows the version). Dark or stuck: switch it off and on once, it carries on by itself. ' +
          'If it says NO SYSTEM, use the steps below: PTT-A + &#8801; always works.';
      }
    }
  } catch (e) { text = esc(e.message); } finally {
    if (L) await L.close();
    await keepAwake(false);
    window.removeEventListener('beforeunload', guard);
    S.busy = false; S.session = null; S.fast = null; $('fastGo').classList.add('hidden'); refreshGo();
  }
  log(`Fast update: ${title}, ${Math.round(secs())} s.`);
  $('ovStop').classList.add('hidden'); $('ovClose').classList.remove('hidden'); $('ovDont').classList.add('hidden');
  if (done) ovSet({ title, stage: '', pct: 100, left: '' });
  else { ovSet({ title, stage: '', left: '' }); $('ovPct').classList.add('hidden'); $('ovBar').parentElement.classList.add('hidden'); }
  $('ovResult').innerHTML = $('fastOut').innerHTML = note(cls, title, text);
}

function stopClick() {
  const b = $('ovStop');
  if (b.dataset.armed !== '1') { b.dataset.armed = '1'; b.textContent = S.fast ? 'Yes, stop (the radio keeps what it has)' : 'Yes, stop (the radio waits; you can Continue later)'; return; }
  if (S.session) S.session.stop.requested = true;
  b.disabled = true;
  setTimeout(() => { b.disabled = false; }, 1500);
}

// ------------------------------------------------------------------------------------------------ files: picked or dropped
const PKG_TEXT_MAX = 4 * 1024 * 1024;
/** A JSON file's text if it starts like one (after an optional byte-order mark), else null. */
function jsonText(bytes) {
  let i = bytes[0] === 0xEF && bytes[1] === 0xBB && bytes[2] === 0xBF ? 3 : 0;
  while (i < bytes.length && i < 64 && (bytes[i] === 0x20 || bytes[i] === 0x09 || bytes[i] === 0x0A || bytes[i] === 0x0D)) i++;
  return bytes[i] === 0x7B && bytes.length <= PKG_TEXT_MAX ? new TextDecoder().decode(bytes) : null;
}
/**
 * Files from the pickers or dropped anywhere on the page: what they are is decided by their content, not their name.
 * A WaveX Mini package goes to the WaveX choice, a backup opens in step 2, anything else must be a stock file that
 * matches a pin. Nothing is taken while the radio is busy.
 */
async function takeFiles(files, from = 'drop') {
  for (const f of files.slice(0, 4)) {
    if (S.busy) { log('A file came while the radio was busy: ignored.'); return; }
    if (f.size > PKG_TEXT_MAX) {
      $(from === 'package' ? 'pkgOut' : 'stockMsg').innerHTML = note('bad', 'That file is too big', `${esc(f.name)} is ` +
        `${f.size.toLocaleString('en-US')} bytes: not a stock file or a WaveX Mini package.`);
      continue;
    }
    const bytes = new Uint8Array(await f.arrayBuffer());
    const text = jsonText(bytes);
    let j = null;
    if (text != null) { try { j = JSON.parse(text); } catch (e) { j = null; } }
    if (j && j.format === PKG_FORMAT || from === 'package') {
      if (text == null && from === 'package') {
        $('pkgOut').innerHTML = note('bad', 'That package can\'t be used', 'This is not a WaveX Mini package (it is not readable as one).');
        continue;
      }
      log(`Package file ${from === 'drop' ? 'dropped' : 'chosen'}: ${f.name}`);
      await takePackageFile(text, f.name);
    } else if (j && j.format === BACKUP_FORMAT) {
      log(`Backup file dropped: ${f.name}`);
      await openBackup(f);
    } else if (bytes.length <= STOCK_MAX || from === 'stock') {
      await takeStock(bytes, f.name);
    } else {
      $('stockMsg').innerHTML = note('bad', 'That file is not one this page takes', `${esc(f.name)} is not a stock file, ` +
        'a WaveX Mini package or a backup.');
    }
  }
}
function wireDrop() {
  let depth = 0;
  const hasFiles = e => !!(e.dataTransfer && Array.from(e.dataTransfer.types || []).includes('Files'));
  const off = () => { depth = 0; document.body.classList.remove('dropping'); };
  window.addEventListener('dragenter', e => {
    if (!hasFiles(e)) return;
    e.preventDefault();
    if (!S.busy) { depth++; document.body.classList.add('dropping'); }
  });
  window.addEventListener('dragover', e => {
    if (!hasFiles(e)) return;
    e.preventDefault();                       // without this the browser would open the file in place of this page
    e.dataTransfer.dropEffect = S.busy ? 'none' : 'copy';
  });
  window.addEventListener('dragleave', e => { if (hasFiles(e) && --depth <= 0) off(); });
  window.addEventListener('drop', e => {
    e.preventDefault();                       // never leave this page for a dropped file: an update may be running
    off();
    if (!hasFiles(e)) return;
    if (S.busy) { log('A file was dropped while the radio was busy: ignored.'); return; }
    takeFiles(Array.from(e.dataTransfer.files || []));
  });
}

// ------------------------------------------------------------------------------------------------ the log
function logText() {
  const head = [
    'WaveX UV-5R Mini installer ' + VERSION + ' log' + (S.edition === 'private' ? ' (private copy)' : ''),
    'Saved ' + new Date().toISOString(), navigator.userAgent,
    'Radio: ' + (S.kind ? S.kind.id : 'not chosen') + (S.practice ? ' (practice)' : ''),
    'Built-in packages: ' + (S.embedded.map(e => `${e.name} ${e.version} (${e.sha256.slice(0, 16)}...)`).join(', ') || 'none'),
    'Firmware: ' + (S.target === 'wavex' ? (S.pkg ? `${S.pkg.name} ${S.pkg.version} (${S.pkg.from === 'page' ? 'built in' : S.pkg.from}, ` +
      `app SHA-256 ${S.pkg.sha256})` : 'WaveX, no package') : 'back to stock'),
    'Stock file: ' + (haveStock() ? (S.stockKept ? 'kept in this browser' : 'given this time') : 'none'),
    'Options: ' + (S.target === 'wavex' && S.pkg ? optLog() : '-'),
    'Image: ' + (S.check ? S.check.sha : 'none'), '',
  ];
  return head.concat(S.log, ['', '--- byte log ---'], S.trace).join('\n');
}

// ------------------------------------------------------------------------------------------------ start
function init() {
  if (!SerialLink.supported()) $('noSerial').classList.remove('hidden');
  S.edition = document.body.dataset.edition === 'private' ? 'private' : 'public';
  $('privBadge').classList.toggle('hidden', S.edition !== 'private');
  $('privNote').classList.toggle('hidden', S.edition !== 'private');
  try { S.embedded = embeddedList(JSON.parse((document.getElementById('wxpkg-list') || {}).textContent || '[]')); } catch (e) { S.embedded = []; }
  for (const x of document.querySelectorAll('.wxIn')) x.classList.toggle('hidden', !S.embedded.length);
  fillPkgPick();
  $('mmLicence').textContent = (document.getElementById('mm9pdy-licence') || {}).textContent || '';
  $('pracBtn').onclick = practiceToggle;
  prWire();
  fillQuestions();
  for (const x of document.querySelectorAll('input[name=optTx], input[name=optHome], input[name=optApps]')) x.onchange = onOptions;
  $('optCall').oninput = () => { optShow(); clearTimeout(S.optTimer); S.optTimer = setTimeout(onOptions, 350); };
  $('optCall').onchange = onOptions;
  $('optReset').onclick = () => {
    const o = optOf();
    if (!o || S.busy) return;
    S.opts = { ...optDefaults(o), pkg: S.pkg.sha256 };
    renderOptions();
    rebuild();
  };
  $('featReset').onclick = e => {
    e.preventDefault();
    const o = optOf();
    if (!o || S.busy || !S.opts) return;
    S.opts.feat = featDefaults(o);
    renderFeatures(o);
    rebuild();
  };
  $('ufwSave').onclick = saveUfw;
  $('bkBtn').onclick = doBackup;
  $('bkOpen').onclick = () => $('bkFile').click();
  $('bkFile').onchange = e => { if (e.target.files[0]) openBackup(e.target.files[0]); e.target.value = ''; };
  $('cableTest').onclick = cableTest;
  $('portAgain').onclick = () => { S.port = null; log('The next step will ask for the cable port again.'); $('bkOut').innerHTML = note('info', 'Port forgotten', 'The next step asks which port the cable is on.'); };
  $('rsCheck').onclick = () => doRestore(true);
  $('rsGo').onclick = () => doRestore(false);
  $('stockLoad').onclick = () => { if (!S.busy) $('stockFile').click(); };
  $('stockFile').onchange = async e => {
    const f = e.target.files[0]; e.target.value = '';
    if (f) await takeFiles([f], 'stock');
  };
  $('stockForget').onclick = forgetStock;
  $('use88').onchange = refreshGo;
  $('chStock').onclick = () => { if (!S.busy) S.targetPicked = true; chooseTarget('stock'); };
  $('chWavex').onclick = () => { if (!S.busy) S.targetPicked = true; chooseTarget('wavex'); };
  for (const id of ['chStock', 'chWavex']) $(id).onkeydown = e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); $(id).click(); } };
  $('pkgPick').onchange = () => { if (!S.busy) openPick(); };
  $('pkgLoad').onclick = () => { if (!S.busy && !S.practice) $('pkgFile').click(); };
  $('pkgFile').onchange = async e => {
    const f = e.target.files[0]; e.target.value = '';
    if (f) await takeFiles([f], 'package');
  };
  wireDrop();
  for (const x of document.querySelectorAll('input.pre')) x.onchange = refreshGo;
  $('fastAsk').onclick = fastAsk;
  $('fastJump').onclick = () => { $('fastBox').scrollIntoView({ block: 'start' }); $('fastAsk').focus(); };
  $('fastGo').onclick = fastGo;
  $('goBtn').onclick = () => session('normal');
  $('contBtn').onclick = () => session('resume');
  $('ovStop').onclick = stopClick;
  $('ovClose').onclick = () => overlay(false);
  $('logSave').onclick = () => download(`WaveX-UV5RMini-log-${stamp()}.txt`, logText(), 'text/plain');
  $('logShow').onclick = () => { const b = $('logBox'); b.classList.toggle('hidden'); b.textContent = S.log.slice(-400).join('\n'); };
  document.addEventListener('visibilitychange', () => {
    if (!S.session) return;   // only while an update session runs
    if (document.visibilityState === 'hidden') { log('The page was hidden during the update.'); $('hiddenWarn').classList.remove('hidden'); }
    else keepAwake(true);
  });
  if (navigator.serial) navigator.serial.addEventListener('disconnect', e => { if (S.port && e.target === S.port) { log('The cable was unplugged.'); S.port = null; } });
  setAnswers(recall('answers') || { suffix: '', firmware: '', hardware: '' });
  log('WaveX UV-5R Mini installer ' + VERSION + (S.edition === 'private' ? ' (private copy)' : '') + ' ready. Built in: ' +
    (S.embedded.map(e => `${e.name} ${e.version}`).join(', ') || 'no WaveX Mini package') + '.');
  refreshGo();
}
init();
