// WaveX UV-5R Mini installer: the build's check of the WaveX Mini packages it is asked to build into the page.
// WaveX / wavexradio.com. Our own code.
//
// usage: node tools/check_packages.mjs A.wxmini [B.wxmini ...]
// Each file goes through the page's own openPackage (lib/wxpkg.js) for every kind it lists: the format, the kind, the
// size against that kind's slot, strict base64, the SHA-256, the WAVEX-UPDATE-MODE/1 marker, the pinned update core and
// the system header. A package that names a kind this installer doesn't know, or that any listed kind would refuse,
// fails the build, and so does one whose build options (WAVEX-OPTIONS/1, lib/options.js) are there but can't be used
// (listed without a block, a block twice, outside the system part, a wrong CRC, not as built, an unreadable list).
// Prints a JSON array, newest first: { file, sha256 (of the file's bytes), name, version, kinds, size, appSha256,
// coreSha256, build, options }. Exit 1 with the reasons if any package fails.

import { readFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { KINDS } from '../lib/kinds.js';
import { openPackage } from '../lib/wxpkg.js';
import { compareVersions } from '../lib/embedded.js';

const files = process.argv.slice(2);
if (!files.length) { console.error('usage: node tools/check_packages.mjs A.wxmini [B.wxmini ...]'); process.exit(2); }
const out = [], errors = [];
for (const file of files) {
  const raw = readFileSync(file);
  const text = raw.toString('utf8');
  let kinds = [];
  try { kinds = JSON.parse(text).kinds; } catch (e) { /* openPackage says why */ }
  kinds = Array.isArray(kinds) ? kinds : [];
  if (!kinds.length) kinds = [null];
  let first = null;
  for (const id of kinds) {
    const kind = typeof id === 'string' && Object.hasOwn(KINDS, id) ? KINDS[id] : null;
    if (!kind) { errors.push(`${file}: names a kind this installer doesn't know (${JSON.stringify(id)})`); continue; }
    try {
      const p = await openPackage(text, kind, kind.appWindow[1] - kind.appWindow[0]);
      first = first || p;
    } catch (e) {
      errors.push(`${file}: refused for ${kind.id}: ${e.message}`);
    }
  }
  if (first && first.options.state === 'unusable') errors.push(`${file}: its build options can't be used: ${first.options.why}`);
  if (first) {
    const o = first.options;
    out.push({ file, sha256: createHash('sha256').update(raw).digest('hex'), name: first.name, version: first.version,
      kinds: first.kinds, size: raw.length, appSha256: first.sha256, coreSha256: first.coreSha, build: first.build,
      options: o.state === 'ok' ? `block at 0x${o.off.toString(16)}, ${o.apps.length} apps, ${o.features.length} features, TX range default ${o.txRangeDefault}` : o.state });
  }
}
// newest first; the same version twice would make two dropdown entries look the same
out.sort((a, b) => compareVersions(b.version, a.version));
for (let i = 0; i < out.length; i++) {
  for (let j = 0; j < i; j++) {
    if (out[i].sha256 === out[j].sha256) errors.push(`${out[i].file}: the same file as ${out[j].file}`);
    else if (out[i].name === out[j].name && out[i].version === out[j].version) {
      errors.push(`${out[i].file}: ${out[i].name} ${out[i].version} is also ${out[j].file}; build each version once`);
    }
  }
}
if (errors.length) { console.error(errors.join('\n')); process.exit(1); }
console.log(JSON.stringify(out, null, 1));
