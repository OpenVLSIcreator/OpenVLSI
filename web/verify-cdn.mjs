#!/usr/bin/env node
// Downloads every file listed in web/studio/engine.json from its configured CDN and verifies SHA-256 SRI + CORP headers.
// Usage: node web/verify-cdn.mjs [cdn-base-url]
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

const webDir = path.dirname(new URL(import.meta.url).pathname);
const manifest = JSON.parse(fs.readFileSync(path.join(webDir, 'studio', 'engine.json'), 'utf8'));
const cdn = (process.argv[2] || manifest.cdn || '').replace(/\/?$/, '/');
if (!cdn || cdn === '/') {
  console.error('No CDN URL provided (pass as arg or set cdn in web/studio/engine.json).');
  process.exit(1);
}

// Scripts (.js) are always loaded same-origin from /e/ (engine.js at()), never from jsDelivr.
const entries = Object.entries(manifest.files).filter(([key]) => !key.endsWith('.js'));
let ok = 0;
let fail = 0;
let totalBytes = 0;

for (const [key, info] of entries) {
  const url = cdn + info.as;
  const r = await fetch(url);
  if (!r.ok) {
    console.error(`[FAIL] ${key} -> ${url} (HTTP ${r.status})`);
    fail++;
    continue;
  }
  const corp = r.headers.get('cross-origin-resource-policy') || '';
  const acao = r.headers.get('access-control-allow-origin') || '';
  const buf = Buffer.from(await r.arrayBuffer());
  totalBytes += buf.length;
  const got = `sha256-${crypto.createHash('sha256').update(buf).digest('base64')}`;
  if (got !== info.sum) {
    console.error(`[FAIL] ${key} checksum mismatch: got ${got}, want ${info.sum}`);
    fail++;
  } else if (corp !== 'cross-origin' || (acao !== '*' && !acao)) {
    console.error(`[FAIL] ${key} missing COEP/CORS headers (corp=${corp}, acao=${acao})`);
    fail++;
  } else {
    ok++;
    console.log(`[OK] ${key} (${(buf.length / 1024).toFixed(1)} KB)`);
  }
}

console.log(`Verified ${ok}/${entries.length} files (${(totalBytes / (1024 * 1024)).toFixed(2)} MB total) from ${cdn}`);
process.exit(fail ? 1 : 0);
