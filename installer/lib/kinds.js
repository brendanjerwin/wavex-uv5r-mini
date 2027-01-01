// WaveX UV-5R Mini installer: the kinds of radio we know, and the pinned files for each.
// WaveX / wavexradio.com. Our own table; the hashes are of the stock files as they are passed around (one exact file
// per kind) and of MM9PDY's to-stock patches, the layout facts from Codeplug Studio's and Open UV-5R Mini's notes.
//
// The cable can't tell a stock radio's kind (V0.04 and V0.05 even share a loader), so the owner tells us: hold 8 while
// switching on (5RMINI NRF or 5RMINI NRFB), and MENU > Radio Info (Firmware and Hardware lines). Sending the V0.04
// file to a V0.05 radio erases its firmware and it doesn't start until the right file is sent.
//
// Baofeng's stock files are Baofeng's: never in this page, a package, a zip or the repo. The owner picks their own
// copy once; the page knows its kind by its SHA-256 and keeps it in that browser only (lib/stockfile.js).

export const MM9PDY_REPO = 'https://github.com/pskillen/mm9pdy-firmware';
export const MM9PDY_COMMIT = '4ed09548074734cd2eba4a71f6f28a229b92db14';

/**
 * "Where do I get it?" in step 3. Baofeng publishes no UV-5R Mini firmware (its download page has only the programming
 * software, manuals and certificates), so there is no official link. The page says so, shows the exact file each kind
 * takes (size and SHA-256, which it checks), and links ONLY to Open UV-5R Mini's project page, whose README section
 * "Which radio" lists where people find the files. Never a direct link to a file host or a mirror, and the page fetches
 * nothing from anywhere.
 */
export const STOCK_HELP = {
  name: 'Open UV-5R Mini', section: 'Which radio',
  url: 'https://github.com/MegaTheLEGEND/Open-UV5R-Mini#which-radio',
};

export const KINDS = {
  'nrfb-v0.05': {
    keys: 'PTT-A',                 // update mode: hold this and the side key at power-on
    id: 'nrfb-v0.05', suffix: 'NRFB', firmware: 'V0.05', hardware: 'V1.7', layout: 'L3',
    label: 'NRFB, firmware V0.05 (sold as "Mini 5")',
    stock: { file: 'stock-nrfb-v0.05-hw1.7.ufw', size: 504832,
      sha256: '054bddccd181b615b6f367179fada95f67b4f1b8611153e4f3d2836b86222772' },
    patch: { file: 'uv5rmini-fw-to-stock-nrfb-v0.05-hw1.7-1.1.2.patch.json',
      sha256: 'bbc7b4afcaa76a688af016cdd76fb7ce68de532ec89a4f1e6c3347cf4cffc016' },
    flashable: { size: 520704, sha256: '6d5e478d4aa6ff80324d766289d5f9ba4e1377404cfc8665abf13d5f1fad0322' },
    loader: 'bb3e038cde0412127992206cb1461b6ce7bc5e21273c1f2b0d2a09a46ca649da',
    appWindow: [0x4100, 0x7BE4C], vm: 0x95000, hardLimit: 0x94000, sysKind: 2,
    // the update cores a WaveX package may carry (app bytes 0..0x5F00, the part with the cable update mode):
    // Open UV-5R Mini's NRFB core from commit e89fffe, 13,600 bytes, 0xFF-padded to 0x5F00
    cores: ['85b3a5ec175b635cb7d9a125804b4c1a69b80a42f50c735f6cd64c7234552ba9'],
    // some V0.05 radios fail the loader's last check (0x88) because the voice-prompt area runs past 0x7C000
    known88: true,
  },
  'nrfb-v0.04': {
    keys: 'PTT-A',                 // update mode: hold this and the side key at power-on
    id: 'nrfb-v0.04', suffix: 'NRFB', firmware: 'V0.04', hardware: 'V1.7', layout: 'L1',
    label: 'NRFB, firmware V0.04',
    stock: { file: 'stock-nrfb-v0.04-hw1.7.ufw', size: 520192,
      sha256: '02419efb44081227faeccf1525bca0e6b0340c9d988ab80b2141c2ee48a7f74e' },
    patch: { file: 'uv5rmini-fw-to-stock-nrfb-v0.04-hw1.7-1.1.2.patch.json',
      sha256: 'b672792a6885c12a907d6035378469af3cd82c5d8850de9e3912749ece95a612' },
    flashable: { size: 520704, sha256: '76efa9bbff67a0690ab854512f01068276c0fa1cd3a8fe83bd15bf8306deddd9' },
    loader: 'bb3e038cde0412127992206cb1461b6ce7bc5e21273c1f2b0d2a09a46ca649da',
    appWindow: [0x4100, 0x7BE1C], vm: 0x95000, hardLimit: 0x94000, sysKind: 2,
    cores: [],                     // no WaveX build is made or tested for this kind yet
    known88: false,
  },
  'nrf-v0.27': {
    keys: 'PTT-A',                 // update mode: hold this and the side key at power-on
    id: 'nrf-v0.27', suffix: 'NRF', firmware: 'V0.27', hardware: 'V1.7', layout: 'L2',
    label: 'NRF, firmware V0.27',
    stock: { file: 'stock-nrf-v0.27-hw1.7.ufw', size: 504832,
      sha256: '811b4b37253e0685c7efbd3ff0a24aac2bcad223e5453d95b5bfc3f42c089128' },
    patch: { file: 'uv5rmini-fw-to-stock-nrf-v0.27-hw1.7-1.1.2.patch.json',
      sha256: 'dd515ff91cd8372671c531327939cf846751b861f21221d919def91c2d0cdd30' },
    flashable: { size: 520704, sha256: 'adaef30b2dc7d9e1126b25e50ae0123ee5323b21bd46dd7cdf07d9e707415670' },
    loader: '957bb486bb1d8cb5c971e366cd5c45a6da3c64fe611203096b56bb799ab02372',
    appWindow: [0x4100, 0x7BBC8], vm: 0x94000, hardLimit: 0x93000, sysKind: 1,
    cores: [],                     // no WaveX build is made or tested for this kind yet
    known88: false,
  },
};

/**
 * Step 1's three questions, as the radio shows them. Marked soon: not tested, so the page shows them but they can't be
 * picked. The Hardware line (MENU > Radio Info): V1.0 (nobody has tested one with this installer; its PTT-A and PTT-B are swapped and its update mode is PTT-B
 * + the side key). The firmware versions offered follow the hardware. The hold-8 screen says 5RMINI NRF or NRFB.
 */
export const HARDWARE = [
  { id: 'V1.7', note: 'tested', keys: 'PTT-A' },
  { id: 'V1.0', note: '', keys: 'PTT-B', experimental: true, soon: true },
];
export const FIRMWARES = {
  'V1.7': [{ id: 'V0.27', note: '', suffix: 'NRF', soon: true }, { id: 'V0.04', note: '', suffix: 'NRFB', soon: true },
    { id: 'V0.05', note: 'tested', suffix: 'NRFB' }],
  'V1.0': [{ id: 'V0.27', note: '', suffix: 'NRF', soon: true }, { id: 'V0.26', note: '', suffix: 'NRF', soon: true }],
};
export const SUFFIXES = ['NRF', 'NRFB'];
export const SUFFIX_SOON = ['NRF'];
/** Only the radio WaveX has been tested on can be picked (soon: shown greyed out, "Coming soon", never chosen). */
export const isSoon = k => !!(k && (HARDWARE.find(h => h.id === k.hardware) || {}).soon
  || k && FIRMWARES['V1.7'].concat(FIRMWARES['V1.0']).some(f => f.id === k.firmware && f.soon));

/**
 * The three answers -> { kind, keys, problem, done }. done: all three answered and they fit together. problem: a
 * contradiction, in plain words. kind: the pinned kind, or null when this installer has no stock pin for that radio
 * (then nothing is sent to it). keys: the update-mode key held with the side key at power-on, for that hardware.
 */
export function answersToKind(hardware, firmware, suffix) {
  const hw = HARDWARE.find(h => h.id === hardware);
  const fw = hw ? FIRMWARES[hw.id].find(f => f.id === firmware) : null;
  const keys = hw ? hw.keys : 'PTT-A';
  if (!hw || !fw || !SUFFIXES.includes(suffix)) return { kind: null, keys, problem: '', done: false };
  if (fw.suffix !== suffix) {
    return { kind: null, keys, done: false, problem: `Firmware ${fw.id} is on ${fw.suffix} radios, but you saw 5RMINI ` +
      `${suffix} on the hold-8 screen. One of the two answers is off: look at the radio again (MENU \u203a Radio Info, ` +
      'and hold 8 while switching on).' };
  }
  const kind = kindFor(suffix, firmware, hardware);
  return { kind, keys: kind ? kind.keys : keys, problem: '', done: true };
}

/** The kind for an answer to the three questions, or null. */
export function kindFor(suffix, firmware, hardware) {
  for (const k of Object.values(KINDS)) {
    if (k.suffix === suffix && k.firmware === firmware && k.hardware === hardware) return k;
  }
  return null;
}

/** Which kind a stock file is, by its SHA-256 (the hash decides, not the file name). */
export function kindOfStockSha(sha) {
  return Object.values(KINDS).find(k => k.stock.sha256 === sha) || null;
}
