// WaveX UV-5R Mini installer: the WaveX Mini packages built into this page.
// WaveX / wavexradio.com. Our own code.
//
// The build (tools/build.py) puts each .wxmini file's text, byte for byte, in its own <script type="application/json"
// id="wxpkg-N"> and lists them in <script id="wxpkg-list"> with each text's SHA-256. Only WaveX's own firmware is
// there, never Baofeng's. A package from the page is used exactly like a file from the computer: its text is first
// checked against the SHA-256 in the list, then it goes through openPackage (format, kind, size, SHA-256, the marker,
// the pinned update core, the system header), and the image built with it is checked again right before sending.

const ID = /^wxpkg-[0-9]{1,3}$/;
const HEX64 = /^[0-9a-f]{64}$/;

/** "0.1.1b (test)" -> [[0, ''], [1, ''], [1, 'b']]: the leading version number, part by part. */
export function versionKey(v) {
  const m = /^\s*v?([0-9]+(?:\.[0-9]+[a-z]*)*[a-z]*)/i.exec(String(v || ''));
  if (!m) return [];
  return m[1].split('.').map(p => { const q = /^([0-9]+)([a-z]*)$/i.exec(p); return [+q[1], q[2].toLowerCase()]; });
}

/** Negative if a is older than b, positive if newer, 0 if the same number (0.1 < 0.1.1 < 0.1.1b < 0.2 < 0.10). */
export function compareVersions(a, b) {
  const x = versionKey(a), y = versionKey(b);
  for (let i = 0; i < Math.min(x.length, y.length); i++) {
    if (x[i][0] !== y[i][0]) return x[i][0] - y[i][0];
    if (x[i][1] !== y[i][1]) return x[i][1] < y[i][1] ? -1 : 1;
  }
  return x.length - y.length;
}

const clean = (v, max) => (typeof v === 'string' ? v : '').replace(/[\u0000-\u001F\u007F]/g, '').slice(0, max);

/**
 * The page's list of built-in packages (the parsed wxpkg-list), newest first, with the dropdown label; the newest is
 * "(latest)". Entries that are not well formed are left out.
 */
export function embeddedList(list) {
  const out = [];
  for (const e of Array.isArray(list) ? list : []) {
    if (!e || typeof e !== 'object' || !ID.test(e.id) || !HEX64.test(e.sha256)) continue;
    if (out.some(o => o.id === e.id)) continue;
    out.push({ id: e.id, sha256: e.sha256, name: clean(e.name, 40) || 'WaveX Mini', version: clean(e.version, 40) || '?',
      kinds: Array.isArray(e.kinds) ? e.kinds.filter(k => typeof k === 'string').map(k => clean(k, 32)) : [] });
  }
  out.sort((a, b) => compareVersions(b.version, a.version));     // stable: same number keeps the build's order
  out.forEach((e, i) => { e.latest = i === 0; e.label = `${e.name} ${e.version}${i === 0 ? ' (latest)' : ''}`; });
  return out;
}
