// WaveX Mini / wavexradio.com: the phone page. Our own code. build.py puts this file, its modules and page.css into index.html.
import { BleLink, bleSupport } from './ble.js';
import { PhoneLink, TUNE, F } from './proto.js';
import { PretendRadio } from './sim.js';

const $ = id => document.getElementById(id);
const make = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };
let transport = null, link = null, status = null, tab = 'Radio', quick = [], pretend = false, info = null;
const texts = new Map(), aprs = new Map();

/* ------------------------------------------------------------------ connecting */
const sup = bleSupport();
function noBluetooth() {
  const box = $('nope');
  box.hidden = false;
  $('connect').disabled = true;
  box.innerHTML = {
    ios: '<b>iPhone and iPad: Safari can’t do this.</b> Apple’s browsers have no Bluetooth for web pages. The free app <b>Bluefy</b> from the App Store is a browser that does: open this page in it. Or use an Android phone or a computer with Chrome.',
    safari: '<b>Safari can’t do this.</b> It has no Bluetooth for web pages. Open this page in <b>Chrome</b> or <b>Edge</b> on this Mac.',
    firefox: '<b>Firefox can’t do this.</b> It has no Bluetooth for web pages. Open this page in <b>Chrome</b> or <b>Edge</b>.',
    insecure: '<b>This copy of the page has no Bluetooth.</b> Browsers allow it only on https pages. Open it at wavexradio.com/uv5rmini/phone.',
    browser: '<b>This browser has no Bluetooth for web pages.</b> Use <b>Chrome</b> or <b>Edge</b> on Android, Windows or a Mac. On Linux it has to be switched on in Chrome’s flags.',
  }[sup.why];
}
if (!sup.ok) noBluetooth();

const PILL = { off: ['Not connected', ''], choosing: ['Choose the radio', 'mid'], connecting: ['Connecting', 'mid'], pairing: ['Pairing', 'mid'], connected: ['Connected', 'on'], lost: ['Reconnecting', 'mid'] };
function onState(s) {
  const [t, c] = PILL[s];
  $('pill').textContent = pretend && s === 'connected' ? 'Pretend radio' : t;
  $('pill').className = 'pill ' + c;
  $('bye').hidden = s === 'off' || s === 'choosing';
  if (s === 'pairing') msg('startMsg', 'If your phone asks for a code: type the six digits the radio shows.', true);
  if (s === 'connecting' || s === 'lost') link && link.reset();
  if (s === 'lost') {
    $('lost').hidden = false;
    $('lost').textContent = 'The link to the radio dropped. It comes back by itself when the radio is near, Bluetooth is on and its FM radio is off.';
  }
  if (s === 'connected') opened().catch(e => { if (transport && transport.connected) { msg('startMsg', e.message); leave(); } });
  if (s === 'off') closed();
}

async function go(t, isPretend) {
  pretend = isPretend;
  transport = t;
  link = new PhoneLink(t, { onStatus: showStatus, onText: gotText, onAprs: gotAprs });
  msg('startMsg', '');
  $('connect').disabled = $('try').disabled = true;
  try {
    await t.connect();
  } catch (e) {
    const none = e && e.name === 'NotFoundError';
    msg('startMsg', none ? 'No radio chosen. Not in the list? On the radio: Phone, Bluetooth on, Pair a phone.' : 'That didn’t work: ' + plain(e) + ' On the radio, open Phone > Pair a phone and try again.');
    onState('off');
  }
  $('connect').disabled = !sup.ok;
  $('try').disabled = false;
}
const plain = e => String((e && e.message) || e).replace(/^.*?DOMException:\s*/, '').replace(/([^.!?])$/, '$1.');
$('connect').onclick = () => go(new BleLink({ onState }), false);
$('try').onclick = () => go(new PretendRadio({ onState, speed: Number(new URLSearchParams(location.search).get('speed')) || 1 }), true);
const leave = () => { if (transport) transport.disconnect(); };
$('bye').onclick = leave;

async function opened() {
  $('lost').hidden = true;
  info = await link.hello(true);
  msg('startMsg', '');
  $('start').hidden = true;
  $('app').hidden = $('nav').hidden = false;
  $('cIn').value = info.call;
  $('about').textContent = 'WaveX Mini ' + info.version + (pretend ? '. A pretend radio: nothing is sent.' : '. To forget this phone, remove the radio in its Bluetooth settings.');
  quick = await link.quick();
  showQuick();
  await setClock(true);
}
function closed() {
  $('start').hidden = false;
  $('app').hidden = $('nav').hidden = $('lost').hidden = true;
  status = null;
  texts.clear();
  aprs.clear();
  drawTexts();
  drawAprs();
  show('Radio');
}

/* ------------------------------------------------------------------ small parts */
const timers = {};
function msg(id, text, good) {
  $(id).textContent = text;
  $(id).classList.toggle('good', !!good);
  clearTimeout(timers[id]);
  if (text && good && id !== 'startMsg') timers[id] = setTimeout(() => { $(id).textContent = ''; }, 5000);
}
// a request from a button: it waits, then says what came of it
async function act(btn, where, job, done) {
  if (btn) btn.disabled = true;
  try {
    await job();
    msg(where, done || '', true);
    return true;
  } catch (e) {
    msg(where, plain(e));
    return false;
  } finally {
    if (btn) btn.disabled = false;
  }
}
const mhz = hz => { let s = (hz / 1e6).toFixed(5); while (/\.\d{3}\d*0$/.test(s) && !/\.\d{3}$/.test(s)) s = s.slice(0, -1); return s; };
const clock = t => new Date(t).toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' });
function sUnits(dbm, hz) { const s9 = hz > 30e6 ? -93 : -73, u = Math.round((dbm - s9) / 6) + 9; return dbm >= s9 + 10 ? 'S9+' + Math.floor((dbm - s9) / 10) * 10 : 'S' + Math.max(0, Math.min(9, u)); }

function show(name) {
  tab = name;
  for (const b of $('nav').querySelectorAll('button')) { const on = b.dataset.tab === name; b.classList.toggle('on', on); b.setAttribute('aria-current', on ? 'page' : 'false'); }
  for (const t of ['Radio', 'Texts', 'Aprs', 'Set']) $('tab' + t).hidden = t !== name;
  if (name === 'Texts') { seen(); toEnd(); } else window.scrollTo(0, 0);
}
$('nav').onclick = e => { const b = e.target.closest('button'); if (b) show(b.dataset.tab); };

/* ------------------------------------------------------------------ the radio */
function showStatus(s) {
  status = s;
  const f = s.flags, side = f & F.SIDE_B ? 'B' : 'A';
  $('cSide').textContent = side;
  $('cSide').className = 'chip ' + (side === 'A' ? 'blue' : 'orange');
  $('cMode').textContent = f & F.CH ? 'CH ' + s.ch : 'VFO';
  const [st, cls] = f & F.TX ? ['Sending', 'redb'] : f & F.RX ? ['Receiving', 'green'] : f & F.SCAN ? ['Scanning', ''] : ['Quiet', 'gray'];
  $('cState').textContent = st;
  $('cState').className = 'chip ' + cls;
  $('chName').textContent = f & F.CH ? s.name || 'Channel ' + s.ch : 'Frequency';
  $('freq').replaceChildren(mhz(s.rx), ' ', make('small', '', 'MHz'));
  const d = s.tx - s.rx;
  $('split').textContent = !s.tx ? 'Receive only' : !d ? 'Simplex' : Math.abs(d) < 5e7 ? 'Sends ' + (d > 0 ? '+' : '−') + mhz(Math.abs(d)) + ' MHz' : 'Sends on ' + mhz(s.tx) + ' MHz';
  $('sig').textContent = f & F.RX ? sUnits(s.dbm, s.rx) + ', ' + s.dbm + ' dBm' : 'Nothing heard';
  $('bar').style.width = f & F.RX ? Math.max(4, Math.min(100, (s.dbm + 141) / 88 * 100)) + '%' : '0';
  const i = make('i');
  i.style.setProperty('--p', (s.batt === null ? 0 : s.batt) + '%');
  if (s.batt !== null && s.batt < 20) i.style.setProperty('--c', 'var(--red)');
  $('batt').replaceChildren(s.batt === null ? '?' : s.batt + ' %', i);
  $('left').textContent = s.min === null ? '' : s.min >= 60 ? Math.floor(s.min / 60) + ' h ' + s.min % 60 + ' min left' : s.min + ' min left';
  for (const b of ['up', 'down', 'side', 'mode']) $(b).disabled = !!(f & (F.TX | F.SIMPLE));
  $('why').textContent = f & F.SIMPLE ? 'The radio is in simple mode: no texts from here.' : s.why ? why(s.why) : '';
  $('badge').hidden = !s.unread || tab === 'Texts';
  $('badge').textContent = s.unread;
  if (s.unread && tab === 'Texts' && document.visibilityState === 'visible') seen();
  $('tIn').maxLength = s.maxChars;
  countUp();
  $('posNow').textContent = f & F.POS ? 'The radio has a position' + (f & F.APRS_POS ? ', and APRS has one too.' : '. APRS has none.') : f & F.APRS_POS ? 'Only APRS has a position.' : 'The radio has no position yet.';
  $('posOff').hidden = !(f & (F.POS | F.APRS_POS));
  $('aPos').textContent = f & F.APRS_POS ? '' : 'APRS has no position yet: set it under Setup, with the box for APRS ticked.';
  $('beacon').disabled = !(f & F.APRS_POS);
  if (!(f & F.CLOCK)) $('clkNow').textContent = 'The radio doesn’t know the time.';
}
const why = w => /call sign/i.test(w) ? 'No texts yet: set your call sign under Setup.' : 'No text can go out here: ' + w + '.';
const tune = (what, v) => act(null, 'radioMsg', () => link.tune(what, v));
$('up').onclick = () => tune(TUNE.UP);
$('down').onclick = () => tune(TUNE.DOWN);
$('side').onclick = () => tune(TUNE.SIDE);
$('mode').onclick = () => tune(TUNE.MODE);
$('fForm').onsubmit = e => {
  e.preventDefault();
  const t = $('fIn').value.trim().replace(',', '.');
  if (/^\d{1,3}$/.test(t)) tune(TUNE.CHANNEL, Number(t)).then(ok => { if (ok) $('fIn').value = ''; });
  else if (/^\d{2,4}\.\d{1,6}$/.test(t)) act(null, 'radioMsg', () => link.setFrequency(Math.round(Number(t) * 1e6))).then(ok => { if (ok) $('fIn').value = ''; });
  else msg('radioMsg', 'A frequency like 146.520, or a channel number 1 to 999.');
};

/* ------------------------------------------------------------------ texts */
const STATE = {
  1: m => m.tries > 1 ? 'Sending, try ' + m.tries + ' of ' + m.max : 'Sending',
  2: m => 'Delivered' + (m.report ? ', heard there at ' + sUnits(m.report, status ? status.rx : 146e6) : ''),
  3: () => 'Not sent', 4: () => 'Stopped', 5: () => 'Sent', 6: () => 'Sent, no receipt', 7: () => 'Sent, no receipt', 8: () => 'Channel busy, not sent',
};
function gotText(m) {
  const isNew = !texts.has(m.id);
  if (!isNew) m.at = texts.get(m.id).at;
  texts.set(m.id, m);
  drawTexts();
  if (tab === 'Texts' && isNew) toEnd();
}
function drawTexts() {
  const box = $('chat');
  if (!texts.size) { box.replaceChildren(make('p', 'empty', 'No texts yet. What the radio hears while this page is connected shows here.')); return; }
  box.replaceChildren(...[...texts.values()].sort((a, b) => a.at - b.at).map(m => {
    const e = make('div', 'm' + (m.mine ? ' me' : ''));
    e.append(make('div', 'b', m.text));
    const line = make('div', 's', m.mine ? STATE[m.st](m) + ' · ' + clock(m.at) : sUnits(m.dbm, status ? status.rx : 146e6) + ' · ' + clock(m.at));
    if (m.st === 2) line.classList.add('ok');
    if ([3, 4, 8].includes(m.st)) line.classList.add('bad');     // no receipt isn't a failure: it may well be there
    if (m.mine && m.st === 1) { const b = make('button', '', 'Stop'); b.onclick = () => act(b, 'why', () => link.stop()); line.append(b); }
    if (m.mine && [3, 6, 7, 8].includes(m.st)) { const b = make('button', '', 'Send again'); b.onclick = () => sendText(m.text); line.append(b); }
    e.append(line);
    return e;
  }));
}
const toEnd = () => requestAnimationFrame(() => window.scrollTo(0, document.body.scrollHeight));
let telling = false;
async function seen() {
  if (!status || !status.unread || telling) return;
  telling = true;
  try { await link.seen(); } catch { /* the next status asks again */ }
  telling = false;
}
document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'visible' && tab === 'Texts') seen(); });
// what the radios can show: capital letters, digits and the usual signs
const radioText = s => s.normalize('NFD').replace(/[̀-ͯ]/g, '').replace(/[‘’]/g, "'").replace(/[“”]/g, '"').replace(/[–—]/g, '-').replace(/…/g, '...').toUpperCase().replace(/[^ -~]/g, '');
function countUp() { const max = $('tIn').maxLength, n = radioText($('tIn').value).trim().length; $('count').textContent = n ? max - n : ''; $('tSend').disabled = !n || n > max; }
$('tIn').oninput = countUp;
function sendText(t) {
  return act(null, 'why', () => link.send(t)).then(ok => { toEnd(); return ok; });
}
$('tForm').onsubmit = async e => {
  e.preventDefault();
  const t = radioText($('tIn').value).trim();
  if (!t) return;
  $('tSend').disabled = true;
  if (await sendText(t)) $('tIn').value = '';
  countUp();
};
function showQuick() {
  $('quick').replaceChildren(...quick.filter(Boolean).map(q => { const b = make('button', '', q); b.type = 'button'; b.onclick = () => { $('tIn').value = q; countUp(); $('tIn').focus(); }; return b; }));
  $('qList').replaceChildren(...Array.from({ length: 8 }, (_, i) => { const l = make('label', '', 'Quick text ' + (i + 1)), x = make('input'); x.maxLength = 24; x.value = quick[i] || ''; l.append(x); return l; }));
}

/* ------------------------------------------------------------------ APRS */
const ASTATE = { 0: 'Heard', 1: 'Sent', 2: 'Received there', 3: 'Refused there', 4: 'Confirmed by us' };
function gotAprs(m) { if (aprs.has(m.id)) m.at = aprs.get(m.id).at; aprs.set(m.id, m); drawAprs(); }
function drawAprs() {
  $('aList').replaceChildren(...[...aprs.values()].reverse().map(m => {
    const c = make('div', 'card');
    c.append(make('b', '', (m.mine ? 'To ' : 'From ') + m.who), make('div', '', m.text), make('div', 's' + (m.st === 2 ? ' ok' : ''), ASTATE[m.st] + ' · ' + clock(m.at)));
    c.lastChild.style.padding = '2px 0 0';
    return c;
  }));
}
$('beacon').onclick = () => { msg('aMsg', 'The radio opens APRS and sends.', true); act($('beacon'), 'aMsg', () => link.beacon(), 'Beacon sent.'); };
$('aForm').onsubmit = e => {
  e.preventDefault();
  const to = $('aTo').value.trim().toUpperCase(), t = $('aTxt').value.normalize('NFD').replace(/[^ -~]/g, '').trim();
  if (!/^[A-Z0-9]{3,6}(-\d{1,2})?$/.test(to)) return msg('aMsg', 'To whom? A call sign like N0CALL-9.');
  if (!t) return msg('aMsg', 'Write a message first.');
  msg('aMsg', 'The radio opens APRS and sends.', true);
  act(e.submitter, 'aMsg', () => link.aprsMessage(to, t), 'Sent. Its state shows below.').then(ok => { if (ok) $('aTxt').value = ''; });
};

/* ------------------------------------------------------------------ setup */
function grid(lat, lon) {
  let a = lon + 180, b = lat + 90;
  const A = n => String.fromCharCode(65 + n), g = A(Math.floor(a / 20)) + A(Math.floor(b / 10)) + Math.floor(a % 20 / 2) + Math.floor(b % 10);
  a = a % 2 * 12; b = b % 1 * 24;
  return g + A(Math.floor(a)).toLowerCase() + A(Math.floor(b)).toLowerCase();
}
function readPos() {
  const m = $('posIn').value.match(/^\s*(-?\d{1,2}(?:\.\d+)?)\s*[, ]\s*(-?\d{1,3}(?:\.\d+)?)\s*$/);
  const lat = m && Number(m[1]), lon = m && Number(m[2]);
  return m && Math.abs(lat) < 90 && Math.abs(lon) < 180 ? [lat, lon] : null;
}
$('posIn').oninput = () => { const p = readPos(); $('posGrid').textContent = p ? 'Grid ' + grid(...p) : ''; $('posSet').disabled = !p; };
$('loc').onclick = () => {
  if (!navigator.geolocation) { $('posBox').hidden = false; $('posIn').oninput(); return msg('posMsg', 'This browser gives no location. Type it in.'); }
  $('loc').disabled = true;
  msg('posMsg', 'Asking the phone', true);
  navigator.geolocation.getCurrentPosition(p => {
    $('loc').disabled = false;
    $('posBox').hidden = false;
    $('posIn').value = p.coords.latitude.toFixed(5) + ', ' + p.coords.longitude.toFixed(5);
    $('posIn').oninput();
    msg('posMsg', 'Within about ' + Math.round(p.coords.accuracy) + ' m. Not on the radio yet.', true);
  }, e => {
    $('loc').disabled = false;
    $('posBox').hidden = false;
    $('posIn').oninput();
    msg('posMsg', e.code === 1 ? 'The phone didn’t allow it. Type it in, or allow location for this page.' : 'No location right now. Try again outside, or type it in.');
  }, { enableHighAccuracy: true, timeout: 20000, maximumAge: 60000 });
};
$('posSet').onclick = () => { const p = readPos(); if (p) act($('posSet'), 'posMsg', () => link.setPosition(p[0], p[1], $('posAprs').checked), 'The radio has it.'); };
$('posOff').onclick = () => act($('posOff'), 'posMsg', () => link.clearPosition(true), 'Taken out, for APRS too.');
async function setClock(quiet) {
  const ok = await act(quiet ? null : $('clk'), 'setMsg', () => link.setClock(new Date()), quiet ? '' : 'The clock is set.');
  if (ok) $('clkNow').textContent = 'Set from this phone at ' + clock(Date.now()) + '. The radio forgets it when it is off.';
}
$('clk').onclick = () => setClock(false);
$('cForm').onsubmit = e => {
  e.preventDefault();
  const c = $('cIn').value.trim().toUpperCase();
  act(e.submitter, 'setMsg', () => link.setCall(c), c ? 'Call sign saved.' : 'Call sign taken out.').then(ok => { if (ok) $('cIn').value = c; });
};
$('qForm').onsubmit = async e => {
  e.preventDefault();
  const want = [...$('qList').querySelectorAll('input')].map(x => radioText(x.value).trim());
  await act(e.submitter, 'setMsg', async () => { for (let i = 0; i < 8; i++) if (want[i] !== (quick[i] || '')) await link.setQuick(i, want[i]); }, 'Quick texts saved.');
  quick = await link.quick().catch(() => quick);
  showQuick();
};
drawTexts();
countUp();
