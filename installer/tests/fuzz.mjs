// WaveX UV-5R Mini installer: random faults against the pretend radio (node tests/fuzz.mjs [runs]).
// Every run must end either in a correct radio (result 0, flash equal to the image) or in an outcome that says to
// Continue (and then Continue must finish it). Never a "Done" with wrong bytes.
import { readUfw, AREA_LEN, make88Safe } from '../lib/ufw.js';
import { runUpdate, explain } from '../lib/update.js';
import { VClock, Endpoint } from '../lib/pipe.js';
import { SimRadio } from '../lib/sim.js';
import { buildSynthetic, syntheticKind, prng } from '../lib/synth.js';

const S = buildSynthetic({ seed: 5 });
const KIND = await syntheticKind(S);
const runs = +(process.argv[2] || 40);
const eq = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
let bad = 0, stuck = 0;
for (let k = 0; k < runs; k++) {
  const r = prng(1000 + k);
  const clock = new VClock();
  const [host, line] = Endpoint.pair(clock);
  const affected = r() < 0.3;
  const radio = new SimRadio({ clock, line, installed: S.image, loaders: [KIND.loader], retained: S.retained, affected,
    loseEvery: r() < 0.5 ? 5 + Math.floor(r() * 60) : 0, lateEvery: r() < 0.5 ? 3 + Math.floor(r() * 40) : 0 });
  // the radio's side of the line: late copies, split chunks, some lag
  line.jitter = r() < 0.5 ? Math.floor(r() * 300) : 0; line.splitProb = r() < 0.5 ? r() * 0.5 : 0;
  line.lag = r() < 0.3 ? Math.floor(r() * 300) : 0; line.rnd = prng(5000 + k);
  // a page that is sometimes slow, and a line that sometimes drops or splits bytes
  const w = host.write.bind(host);
  const slow = r() < 0.5 ? 20 + Math.floor(r() * 120) : 0;
  let n = 0;
  host.write = async b => { if (slow && b.length > 500 && ++n % slow === 0) await clock.sleep(200 + r() * 1500); return w(b); };
  const cut = r() < 0.25 ? Math.floor(r() * 900) : null;
  radio.cutAtBlock = cut;
  radio.powerOn('update');
  // the page's two-strike rule for the 0x88 fix
  let prior88 = 0;
  const judge = (res, safe) => {
    const ex = explain(res, { known88: true, safe88: safe, prior88 });
    if (res.outcome === 'result' && res.code === 0x88 && res.clean && !safe) prior88++;
    return ex;
  };
  let img = S.image, res = await clock.drive(runUpdate({ link: host, image: img }));
  let ex = judge(res, false);
  let steps = [ex.kind];
  for (let tries = 0; tries < 6 && ex.kind !== 'done'; tries++) {
    if (ex.kind === 'fix88') img = make88Safe(S.image);
    else if (ex.kind !== 'resume' && ex.kind !== 'retry88') break;
    if (radio.state === 'off') radio.powerOn('none');
    res = await clock.drive(runUpdate({ link: host, image: img, mode: 'resume' }));
    ex = judge(res, img !== S.image);
    steps.push(ex.kind);
  }
  if (ex.kind === 'fix88' && !affected) { console.log('BAD: the fix was offered to a radio without the problem'); bad++; }
  await clock.drive(clock.sleep(3000));
  const flashOk = eq(radio.flash.subarray(0x4000, 0x7C000), img.subarray(0x3200, 0x3200 + AREA_LEN));
  // safe: either done with the right bytes, or not done and the radio still waiting in its loader for Continue
  const done = ex.kind === 'done' && flashOk && radio.bootCheck().ok;
  const waiting = ex.kind !== 'done' && !!radio.record && ['resume', 'retry88'].includes(ex.kind);
  const ok = done || waiting;
  if (!ok) bad++;
  if (!done) stuck++;
  console.log(`${!ok ? 'BAD ' : done ? 'ok  ' : 'wait'} run ${k}: affected ${affected} lose ${radio.loseEvery} late ${radio.lateEvery} slow ${slow} cut ${cut} jit ${line.jitter} lag ${line.lag} -> ${steps.join(' > ')}` +
    `${flashOk ? '' : ' FLASH DIFFERS'} reasks ${res.reasks}`);
}
console.log(`\n${runs - bad} of ${runs} runs safe (${runs - bad - stuck} done with the right bytes, ${stuck} left waiting in the loader); ${bad} unsafe`);
process.exit(bad ? 1 : 0);
