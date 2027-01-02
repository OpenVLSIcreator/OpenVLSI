#!/usr/bin/env node
// Bundles OpenVLSI Studio's static ES modules into a single minified web/studio/app.bundle.js
// to cut initial Studio HTTP requests from ~30 down to ~7 (keeping core.js, engine.js, and lazy views external).
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const webDir = path.dirname(new URL(import.meta.url).pathname);
const studioDir = path.join(webDir, 'studio');
const entry = path.join(studioDir, 'main.js');
const outfile = path.join(studioDir, 'app.bundle.js');

const externals = [
  './core.js',
  './engine.js',
  './kits.js',
  './analysis.js',
  './device.js',
  './eye.js',
  './field.js',
  './board.js',
  './soc.js',
  '/studio/*',
];

const tmpfile = `${outfile}.tmp`;
execFileSync('npx', [
  '--yes', 'esbuild', entry,
  '--bundle',
  '--format=esm',
  '--target=es2022',
  '--minify',
  '--keep-names',
  ...externals.map((e) => `--external:${e}`),
  `--outfile=${tmpfile}`,
], { stdio: 'inherit' });
fs.renameSync(tmpfile, outfile);

const kb = (fs.statSync(outfile).size / 1024).toFixed(1);
console.log(`Bundled Studio UI -> web/studio/app.bundle.js (${kb} KB)`);
