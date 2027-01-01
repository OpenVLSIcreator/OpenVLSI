// node web/openroad/assets.mjs <OpenROAD-flow-scripts>: writes web/studio/assets.json, which names what the page fetches only when a design uses it, from the open
// project that publishes it: the commit, and of each file its size and SHA-256, which the page checks. Nothing of them is in the site.
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { readdirSync, readFileSync, writeFileSync } from 'node:fs';
import path from 'node:path';

const orfs = path.resolve(process.argv[2]), kit = 'ihp-sg13g2', dir = path.join(orfs, 'flow/platforms', kit), commit = execFileSync('git', ['-C', orfs, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim();
const files = ['lef', 'gds', 'cdl', 'verilog', 'lib'].flatMap((d) => readdirSync(path.join(dir, d)).map((f) => `${d}/${f}`)), things = {};
const described = (f) => { const b = readFileSync(path.join(dir, f)); return [f, b.length, createHash('sha256').update(b).digest('hex')]; };
for (const gds of files.filter((f) => /^gds\/RM_IHPSG13_/.test(f))) {
  const name = path.basename(gds, '.gds');
  things[name] = files.filter((f) => path.basename(f).startsWith(name) && (!f.startsWith('lib/') || f.endsWith('_typ_1p20V_25C.lib'))).map(described);
}
// The pads of a chip
things.sg13g2_io = ['gds/sg13g2_io.gds', 'gds/bondpad_70x70.gds', 'lef/sg13g2_io.lef', 'cdl/sg13g2_io.cdl', 'verilog/sg13g2_io.v'].map(described);
writeFileSync(new URL('../studio/assets.json', import.meta.url), `${JSON.stringify({ [kit]: { from: `https://raw.githubusercontent.com/The-OpenROAD-Project/OpenROAD-flow-scripts/${commit}/flow/platforms/${kit}/`, whose: 'IHP\'s own, from the OpenROAD project\'s repository', things } }, null, 1)}\n`);
console.log(Object.entries(things).map(([n, l]) => `${n}: ${l.length} files, ${(l.reduce((a, [, b]) => a + b, 0) / 1e6).toFixed(1)} MB`).join('\n'));
