#!/usr/bin/env node
// Verifies versioned engine loading (web/studio/engine.js) in a real headless Chrome against a local origin and mock CDN:
// 1. Normal CDN: big files come from CDN, scripts from origin, Studio boots cleanly.
// 2. CDN blocked: falls back to origin /e/, Studio still boots.
// 3. CDN altered bytes: SRI rejects corrupted payload and falls back to origin /e/.
// 4. Second visit: browser cache serves all /e/ engine files with 0 network downloads (+ times repeat visit).
// 5. No engine.json: plain /engine/* paths work for local dev.
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';

const here = path.dirname(new URL(import.meta.url).pathname);
const webDir = path.join(here, '..');
const chrome = process.env.CHROME ?? [
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  '/usr/bin/google-chrome',
  '/usr/bin/chromium',
].find(fs.existsSync);
if (!chrome) { console.log('SKIP: no Chrome (set CHROME)'); process.exit(0); }

const manifestFile = path.join(webDir, 'studio', 'engine.json');
if (!fs.existsSync(manifestFile)) {
  console.error('Run `node web/stamp.mjs` first so web/e/ and web/studio/engine.json exist.');
  process.exit(1);
}
const baseManifest = JSON.parse(fs.readFileSync(manifestFile, 'utf8'));
const rules = JSON.parse(fs.readFileSync(path.join(webDir, 'vercel.json'), 'utf8')).headers
  .map((h) => [new RegExp(`^${h.source}$`), h.headers]);
const types = {
  '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.css': 'text/css', '.json': 'application/json', '.wasm': 'application/wasm',
  '.svg': 'image/svg+xml', '.png': 'image/png',
};

const sleep = (ms) => new Promise((f) => setTimeout(f, ms));

let mode = 'cdn'; // 'cdn' | 'blocked' | 'tamper' | 'no-manifest'
let cdnHits = [];
let originEngineHits = [];
let cdnUrl = '';

const cdnServer = http.createServer((q, r) => {
  const rel = decodeURIComponent(new URL(q.url, 'http://x').pathname).replace(/^\/+/, '');
  cdnHits.push(rel);
  if (mode === 'blocked') {
    r.writeHead(503, { 'Access-Control-Allow-Origin': '*', 'Cross-Origin-Resource-Policy': 'cross-origin' });
    return r.end('blocked');
  }
  const file = path.join(webDir, 'e', path.normalize(rel));
  if (!file.startsWith(path.join(webDir, 'e')) || !fs.existsSync(file)) {
    r.writeHead(404, { 'Access-Control-Allow-Origin': '*', 'Cross-Origin-Resource-Policy': 'cross-origin' });
    return r.end('not found');
  }
  let buf = fs.readFileSync(file);
  if (mode === 'tamper' && rel.includes('openvlsi_core')) {
    buf = Buffer.from(buf);
    buf[Math.floor(buf.length / 2)] ^= 0xff;
  }
  r.writeHead(200, {
    'Content-Type': types[path.extname(file)] ?? 'application/octet-stream',
    'Access-Control-Allow-Origin': '*',
    'Cross-Origin-Resource-Policy': 'cross-origin',
    'Cache-Control': 'public, max-age=31536000, immutable',
  });
  r.end(buf);
});

const originServer = http.createServer((q, r) => {
  const at = decodeURIComponent(new URL(q.url, 'http://x').pathname);
  if (at === '/studio/engine.json') {
    if (mode === 'no-manifest') return r.writeHead(404).end('not found');
    const out = JSON.stringify({ ...baseManifest, cdn: cdnUrl });
    for (const [re, hs] of rules) if (re.test(at)) for (const h of hs) r.setHeader(h.key, h.value);
    r.setHeader('Content-Type', 'application/json');
    return r.end(out);
  }
  if (at.startsWith('/e/') || at.startsWith('/engine/')) originEngineHits.push(at);
  const file = [at, `${at}.html`, path.join(at, 'index.html')]
    .map((p) => path.join(webDir, path.normalize(p)))
    .find((f) => f.startsWith(webDir) && fs.statSync(f, { throwIfNoEntry: false })?.isFile());
  if (!file) return r.writeHead(404).end('not found');
  for (const [re, hs] of rules) if (re.test(at)) for (const h of hs) r.setHeader(h.key, h.value);
  r.setHeader('Content-Type', types[path.extname(file)] ?? 'application/octet-stream');
  if (!r.getHeader('Cache-Control')) r.setHeader('Cache-Control', 'no-store');
  fs.createReadStream(file).pipe(r);
});

async function listen(srv) {
  await new Promise((f) => srv.listen(0, '127.0.0.1', f));
  return srv.address().port;
}

let bad = 0;
const check = (ok, msg) => { console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${msg}`); if (!ok) bad++; };

async function withChrome(debugPort, fn) {
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'ov-engine-'));
  const browser = spawn(chrome, [
    '--headless=new', `--remote-debugging-port=${debugPort}`,
    `--user-data-dir=${profile}`, '--window-size=1280,800', '--no-first-run', 'about:blank',
  ], { stdio: 'ignore' });
  let ws;
  let seq = 0;
  const waiting = new Map();
  const send = (method, params = {}) => new Promise((yes, no) => {
    waiting.set(++seq, [yes, no]);
    ws.send(JSON.stringify({ id: seq, method, params }));
  });
  const js = async (expression) => {
    const res = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
    if (res.exceptionDetails) throw new Error(res.exceptionDetails.exception?.description ?? res.exceptionDetails.text);
    return res.result.value;
  };
  const until = async (expr, what, sec = 30) => {
    for (let k = 0; k < sec * 10; k++) {
      if (await js(expr).catch(() => false)) return;
      await sleep(100);
    }
    throw new Error(`timeout waiting for ${what}`);
  };
  try {
    for (let k = 0; ; k++) {
      try {
        const targets = await (await fetch(`http://127.0.0.1:${debugPort}/json`)).json();
        ws = new WebSocket(targets.find((t) => t.type === 'page').webSocketDebuggerUrl);
        break;
      } catch (e) {
        if (k > 80) throw e;
        await sleep(100);
      }
    }
    await new Promise((f) => { ws.onopen = f; });
    ws.onmessage = ({ data }) => {
      const m = JSON.parse(data);
      if (m.id) {
        const [yes, no] = waiting.get(m.id);
        waiting.delete(m.id);
        m.error ? no(new Error(m.error.message)) : yes(m.result);
      }
    };
    await send('Runtime.enable');
    await send('Page.enable');
    await fn({ send, js, until });
  } finally {
    ws?.close();
    browser.kill('SIGKILL');
    await sleep(150);
    fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
  }
}

const cdnPort = await listen(cdnServer);
const originPort = await listen(originServer);
cdnUrl = `http://127.0.0.1:${cdnPort}/`;
const studioUrl = `http://127.0.0.1:${originPort}/studio`;
const homeUrl = `http://127.0.0.1:${originPort}/`;

try {
  // 1 & 4: Normal CDN + Repeat visit cache check (same Chrome profile!)
  mode = 'cdn';
  cdnHits = []; originEngineHits = [];
  await withChrome(9361, async ({ send, js, until }) => {
    const t0 = performance.now();
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (CDN)');
    const coldMs = performance.now() - t0;
    const coreCdn = cdnHits.some((p) => p.includes('openvlsi_core') && p.includes('.wasm'));
    const bigOrigin = originEngineHits.filter((p) => p.endsWith('.wasm') || p.endsWith('.wasm.gz') || p.endsWith('.zip'));
    const jsOrigin = originEngineHits.some((p) => p.includes('openvlsi_core') && p.endsWith('.js'));
    check(coreCdn && bigOrigin.length === 0 && jsOrigin,
      `normal CDN: core wasm from CDN, 0 big files from origin, scripts from origin (cold ${coldMs.toFixed(0)} ms)`);

    // 4. Repeat visit in the same profile: zero engine downloads on second load
    cdnHits = []; originEngineHits = [];
    const t1 = performance.now();
    await send('Page.navigate', { url: 'about:blank' });
    await sleep(150);
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio reload (cached)');
    const warmMs = performance.now() - t1;
    check(cdnHits.length === 0 && originEngineHits.length === 0,
      `second visit: 0 engine downloads (cdn=${cdnHits.length}, origin=${originEngineHits.length}, warm ${warmMs.toFixed(0)} ms)`);

    // Also test front page TreeSPICE WASM loads through engine.js
    await send('Page.navigate', { url: homeUrl });
    await until('/WASM Ready/.test(document.getElementById("wasm-status")?.textContent || "")', 'front page TreeSPICE WASM');
    const st = await js('document.getElementById("wasm-status").textContent');
    check(/WASM Ready/.test(st), `front page TreeSPICE via engine.js: ${st}`);
  });

  // 2. CDN blocked -> falls back to Vercel /e/
  mode = 'blocked';
  cdnHits = []; originEngineHits = [];
  await withChrome(9362, async ({ send, until }) => {
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (CDN blocked)');
    const coreBackup = originEngineHits.some((p) => p.startsWith('/e/') && p.includes('openvlsi_core') && p.includes('.wasm'));
    check(coreBackup, `CDN blocked: fell back cleanly to origin /e/ backup`);
  });

  // 3. CDN sends altered bytes -> SRI rejects and falls back to Vercel /e/
  mode = 'tamper';
  cdnHits = []; originEngineHits = [];
  await withChrome(9363, async ({ send, until }) => {
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (CDN tampered)');
    const triedCdn = cdnHits.some((p) => p.includes('openvlsi_core'));
    const coreBackup = originEngineHits.some((p) => p.startsWith('/e/') && p.includes('openvlsi_core') && p.includes('.wasm'));
    check(triedCdn && coreBackup, `CDN tampered bytes: SRI rejected altered payload and fell back to origin /e/`);
  });

  // 5. No engine.json -> plain /engine/* works for local development
  mode = 'no-manifest';
  cdnHits = []; originEngineHits = [];
  await withChrome(9364, async ({ send, until }) => {
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (no engine.json)');
    const usedPlain = originEngineHits.some((p) => p === '/engine/openvlsi_core.js')
      && originEngineHits.some((p) => p === '/engine/openvlsi_core.wasm');
    check(usedPlain && cdnHits.length === 0, `no engine.json: plain /engine/* paths work cleanly`);
  });
} finally {
  cdnServer.close();
  originServer.close();
}

console.log(bad ? `FAILED: ${bad}` : 'PASSED');
process.exit(bad ? 1 : 0);
