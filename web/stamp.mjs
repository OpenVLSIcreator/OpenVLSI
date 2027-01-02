#!/usr/bin/env node
// Stamp web/engine and web/wasm into content-hashed files under web/e/ and write web/studio/engine.json.
// Usage: node web/stamp.mjs [--cdn <url>] [--raw-core]
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';

const webDir = path.dirname(new URL(import.meta.url).pathname);
const outDir = path.join(webDir, 'e');
const manifestPath = path.join(webDir, 'studio', 'engine.json');

const args = process.argv.slice(2);
let cdnArg = null;
let rawCore = false;
for (let i = 0; i < args.length; i++) {
  if (args[i] === '--cdn' && i + 1 < args.length) cdnArg = args[++i];
  else if (args[i].startsWith('--cdn=')) cdnArg = args[i].slice(6);
  else if (args[i] === '--raw-core') rawCore = true;
}

// Preserve existing cdn URL when --cdn is not passed explicitly
let cdn = '';
if (cdnArg !== null) {
  cdn = cdnArg;
} else if (fs.existsSync(manifestPath)) {
  try { cdn = JSON.parse(fs.readFileSync(manifestPath, 'utf8')).cdn || ''; } catch {}
}
if (cdn && !cdn.endsWith('/')) cdn += '/';

function walk(dir, base = '') {
  const list = [];
  if (!fs.existsSync(dir)) return list;
  for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
    if (ent.name.startsWith('.')) continue;
    const rel = base ? `${base}/${ent.name}` : ent.name;
    const full = path.join(dir, ent.name);
    if (ent.isDirectory()) list.push(...walk(full, rel));
    else if (ent.isFile()) list.push({ rel, full });
  }
  return list.sort((a, b) => a.rel.localeCompare(b.rel));
}

function deterministicGzip(buf) {
  const gz = zlib.gzipSync(buf, { level: 9 });
  // Zero mtime (bytes 4..7) and OS byte (byte 9) for reproducible SHA-256 across runs
  gz[4] = 0; gz[5] = 0; gz[6] = 0; gz[7] = 0; gz[9] = 3;
  return gz;
}

function insertHash(relPath, hash10, addGz) {
  const dir = path.posix.dirname(relPath);
  const base = path.posix.basename(relPath);
  const ext = base.endsWith('.wasm.gz') ? '.wasm.gz' : path.posix.extname(base);
  const stem = ext ? base.slice(0, -ext.length) : base;
  const finalExt = addGz ? `${ext}.gz` : ext;
  const hashed = `${stem}.${hash10}${finalExt}`;
  return dir === '.' ? hashed : `${dir}/${hashed}`;
}

const sources = [
  ...walk(path.join(webDir, 'engine')).map((x) => ({ key: x.rel, full: x.full })),
  ...walk(path.join(webDir, 'wasm')).map((x) => ({ key: `wasm/${x.rel}`, full: x.full })),
];
if (!sources.length) {
  console.error('No files found in web/engine or web/wasm');
  process.exit(1);
}

fs.rmSync(outDir, { recursive: true, force: true });
fs.mkdirSync(outDir, { recursive: true });

const files = {};
let rawTotal = 0;
let outTotal = 0;

for (const { key, full } of sources) {
  const raw = fs.readFileSync(full);
  rawTotal += raw.length;
  const shouldGzip = key.endsWith('.wasm') && !(rawCore && key === 'openvlsi_core.wasm');
  const served = shouldGzip ? deterministicGzip(raw) : raw;
  outTotal += served.length;

  const digest = crypto.createHash('sha256').update(served).digest();
  const hash10 = digest.toString('hex').slice(0, 10);
  const sum = `sha256-${digest.toString('base64')}`;
  const as = insertHash(key, hash10, shouldGzip);

  const dest = path.join(outDir, as);
  fs.mkdirSync(path.dirname(dest), { recursive: true });
  fs.writeFileSync(dest, served);

  files[key] = { as, sum, size: served.length, raw: raw.length };
}

fs.writeFileSync(manifestPath, JSON.stringify({ cdn, files }, null, 2) + '\n');

const mb = (n) => `${(n / (1024 * 1024)).toFixed(2)} MB`;
console.log(`Stamped ${Object.keys(files).length} files into web/e/ (${mb(rawTotal)} -> ${mb(outTotal)}, cdn=${cdn || '""'}${rawCore ? ', raw-core' : ''})`);
