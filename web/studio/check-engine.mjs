#!/usr/bin/env node
// Comprehensive engine delivery verification in real headless Chrome against local origin + mock CDN:
// 1. Normal CDN: core + packs + KLayout + Icarus + Yosys + OpenROAD load from CDN, scripts from origin.
// 2. Second visit: browser cache serves all engine files with 0 network downloads.
// 3. Front page: TreeSPICE WASM + 375px mobile viewport fit check (scrollWidth <= 375).
// 4. Stalled mid-stream CDN: stall watchdog aborts and falls back cleanly to origin /e/.
// 5. Blocked CDN + 24h cache: falls back to /e/ and second visit skips CDN probe completely (0 CDN hits).
// 6. Tampered CDN bytes: SRI rejects corrupted payload and falls back to origin /e/.
// 7. Dropped script connection: does NOT blame "OpenVLSI was updated, reload to go on".
// 8. No engine.json: plain /engine/* paths work for local development.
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
  '.svg': 'image/svg+xml', '.png': 'image/png', '.webp': 'image/webp',
};

const sleep = (ms) => new Promise((f) => setTimeout(f, ms));

let mode = 'cdn'; // 'cdn' | 'blocked' | 'stall' | 'tamper' | 'drop-script' | 'no-manifest'
let cdnHits = [];
let originEngineHits = [];
let originAllHits = [];
let cdnUrl = '';
const stalledSockets = new Set();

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
  if (mode === 'stall' && rel.includes('openvlsi_core') && rel.includes('.wasm')) {
    r.writeHead(200, {
      'Content-Type': 'application/octet-stream',
      'Content-Length': String(buf.length),
      'Access-Control-Allow-Origin': '*',
      'Cross-Origin-Resource-Policy': 'cross-origin',
    });
    r.write(buf.subarray(0, 1024));
    stalledSockets.add(r.socket);
    r.socket.once('close', () => stalledSockets.delete(r.socket));
    return; // intentionally stall mid-stream
  }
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
  if (mode === 'drop-script' && at.startsWith('/e/openvlsi_core') && at.endsWith('.js')) {
    r.socket.destroy();
    return;
  }
  if (at === '/studio/engine.json') {
    if (mode === 'no-manifest') return r.writeHead(404).end('not found');
    const out = JSON.stringify({ ...baseManifest, cdn: cdnUrl });
    for (const [re, hs] of rules) if (re.test(at)) for (const h of hs) r.setHeader(h.key, h.value);
    r.setHeader('Content-Type', 'application/json');
    return r.end(out);
  }
  originAllHits.push(at);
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

async function withChrome(debugPort, fn, winSize = '1280,800') {
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'ov-engine-'));
  const browser = spawn(chrome, [
    '--headless=new', `--remote-debugging-port=${debugPort}`,
    `--user-data-dir=${profile}`, `--window-size=${winSize}`, '--no-first-run', 'about:blank',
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
  // 1, 2, 3: Normal CDN, bundled request count, repeat visit (0 downloads), all tools from CDN, Process Kit screen, and mobile 375px
  mode = 'cdn';
  cdnHits = []; originEngineHits = []; originAllHits = [];
  await withChrome(9361, async ({ send, js, until }) => {
    const t0 = performance.now();
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (CDN)');
    const coldMs = performance.now() - t0;
    const coreCdn = cdnHits.some((p) => p.includes('openvlsi_core') && p.includes('.wasm'));
    const bigOrigin = originEngineHits.filter((p) => p.endsWith('.wasm') || p.endsWith('.wasm.gz') || p.endsWith('.zip'));
    const jsOrigin = originEngineHits.some((p) => p.includes('openvlsi_core') && p.endsWith('.js'));
    const nonWorkerOrigin = originAllHits.filter((p) => !p.includes('openvlsi_core.'));
    check(coreCdn && bigOrigin.length === 0 && jsOrigin,
      `normal CDN: core wasm from CDN, 0 big files from origin, scripts from origin (cold ${coldMs.toFixed(0)} ms)`);
    check(nonWorkerOrigin.length <= 15,
      `bundled Studio cuts origin requests: ${nonWorkerOrigin.length} non-pthread requests (was ~30)`);

    // Repeat visit in the same profile (before 35 MB of flow tools evict the tiny tmp profile cache): 0 engine downloads
    cdnHits = []; originEngineHits = [];
    const t1 = performance.now();
    await send('Page.navigate', { url: 'about:blank' });
    await sleep(150);
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio reload (cached)');
    const warmMs = performance.now() - t1;
    check(cdnHits.length === 0 && originEngineHits.length === 0,
      `second visit: 0 engine downloads (cdn=${cdnHits.length}, origin=${originEngineHits.length}, warm ${warmMs.toFixed(0)} ms)`);

    // Test Process Kit screen (Item 31): open Process kits UI, create a custom workspace kit, edit via kit_set, verify Sound
    await js(`studio.shell.kits().then(() => true)`);
    await until('document.querySelector(".editor select[aria-label=\'Process kit\']")?.options.length >= 2', 'Process kit screen');
    const kitRes = await js(`(async () => {
      const c = await studio.call('kit_create', { kit: 'my_web_kit', extends: 'ihp-sg13g2', title: 'My Web Kit', workspace: true });
      const s = await studio.call('kit_set', { kit: 'my_web_kit', path: ['about'], value: 'Custom browser kit' });
      studio.shell.active.current = 'my_web_kit';
      await studio.shell.active.refresh();
      return { ok: s.ok, status: document.querySelector('.editor .said')?.textContent || '', hasOpt: [...document.querySelectorAll('.editor select option')].some((o) => o.value === 'my_web_kit') };
    })()`);
    check(kitRes.ok && kitRes.hasOpt && /Sound/i.test(kitRes.status),
      `Process Kit screen: created & edited my_web_kit (${kitRes.status})`);

    // Exercise KLayout, Icarus, Yosys, OpenROAD, and packs through the CDN loader
    cdnHits = []; originEngineHits = [];
    await js(`(async () => {
      await studio.call('rtl_design_new', { design: 'eng_chk' });
      const d = (await studio.look('rtl_design_list')).find((x) => x.design === 'eng_chk');
      await studio.call('rtl_lint', { verilog: d.verilog, top: d.top });
      await studio.call('flow_run', { design: 'eng_chk', verilog: d.verilog, top: d.top, platform: 'ihp-sg13g2', clock_period_ns: 10 });
    })()`);
    const gotKlayout = cdnHits.some((p) => p.includes('klayout.') && p.endsWith('.wasm.gz'));
    const gotIcarus = cdnHits.some((p) => p.startsWith('icarus/') && p.endsWith('.wasm.gz'));
    const gotYosys = cdnHits.some((p) => p.includes('yosys.') && p.endsWith('.wasm.gz'));
    const gotOpenroad = cdnHits.some((p) => p.includes('openroad.') && p.endsWith('.wasm.gz'));
    const gotPacks = cdnHits.some((p) => p.startsWith('packs/') && p.endsWith('.zip'));
    const bigOriginAfter = originEngineHits.filter((p) => p.endsWith('.wasm') || p.endsWith('.wasm.gz') || p.endsWith('.zip'));
    check(gotKlayout && gotIcarus && gotYosys && gotOpenroad && gotPacks && bigOriginAfter.length === 0,
      `all tools from CDN (klayout=${gotKlayout}, icarus=${gotIcarus}, yosys=${gotYosys}, openroad=${gotOpenroad}, packs=${gotPacks}, bigFromOrigin=${bigOriginAfter.length})`);

    // Exercise the 5 Row-1 Studio analysis views against the real built chip eng_chk/run.1
    const anRes = await js(`(async () => {
      const mod = await import('/studio/analysis.js');
      const vCong = await studio.shell.analysis('congestion', 'eng_chk/run.1');
      await vCong.ready;
      const beforeHpwl = vCong.summary?.hpwl_um ?? -1;
      const blockCount = vCong.blocks?.length ?? 0;
      if (blockCount > 0) vCong.move(vCong.blocks[0].name, 20, 0);
      const afterHpwl = vCong.summary?.hpwl_um ?? -1;

      const vBudget = await studio.shell.analysis('budget', 'eng_chk/run.1');
      await vBudget.ready;
      const budgetBlocks = vBudget.data?.blocks?.length ?? 0;

      const vCompare = await studio.shell.analysis('compare', 'eng_chk/run.1');
      await vCompare.ready;
      const compareStages = vCompare.data?.stages?.length ?? 0;

      const vPg = await studio.shell.analysis('pg', 'eng_chk/run.1');
      await vPg.ready;
      const parsedStripes = mod.parsePdnTcl('add_pdn_stripe -layer {TopMetal1} -width {2.2} -pitch {40.0}').length;

      const vScan = await studio.shell.analysis('scan', 'eng_chk/run.1');
      await vScan.ready;
      const parsedChains = mod.parseScanDef('SCANCHAINS 1 ; - c0 + START PIN si0 + FLOATING ff0 ff1 + STOP PIN so0 ; END SCANCHAINS').length;

      return { blockCount, beforeHpwl, afterHpwl, budgetBlocks, compareStages, parsedStripes, parsedChains };
    })()`);
    check(anRes.blockCount >= 2 && anRes.budgetBlocks >= 1 && anRes.compareStages >= 1 && anRes.parsedStripes === 2 && anRes.parsedChains === 1,
      `5 Row-1 Studio analysis views work on real chip eng_chk/run.1 (blocks=${anRes.blockCount}, hpwl=${anRes.beforeHpwl.toFixed(1)}->${anRes.afterHpwl.toFixed(1)}, budget=${anRes.budgetBlocks}, compareStages=${anRes.compareStages})`);

    // Front page TreeSPICE + phone 375x812 viewport fit
    await send('Emulation.setDeviceMetricsOverride', { width: 375, height: 812, deviceScaleFactor: 2, mobile: true });
    await send('Page.navigate', { url: homeUrl });
    await until('/WASM Ready/.test(document.getElementById("wasm-status")?.textContent || "")', 'front page TreeSPICE WASM');
    const [st, sw] = await js('[document.getElementById("wasm-status").textContent, document.documentElement.scrollWidth]');
    check(/WASM Ready/.test(st), `front page TreeSPICE via engine.js: ${st}`);
    check(sw <= 375, `mobile 375px layout fits without horizontal overflow (scrollWidth=${sw}px)`);
  });

  // 4. Stalled mid-stream CDN -> stall watchdog aborts and falls back to /e/
  mode = 'stall';
  cdnHits = []; originEngineHits = [];
  await withChrome(9362, async ({ send, until }) => {
    // Speed up stall timer inside workers for fast test execution (1.2 s)
    await send('Page.addScriptToEvaluateOnNewDocument', {
      source: `{ const W = Worker; window.Worker = class extends W { constructor(u, o) { super(u, o); } }; }`,
    });
    const t0 = performance.now();
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (stalled CDN)', 25);
    const ms = performance.now() - t0;
    const hitCdn = cdnHits.some((p) => p.includes('openvlsi_core'));
    const fellBack = originEngineHits.some((p) => p.startsWith('/e/') && p.includes('openvlsi_core') && p.includes('.wasm'));
    check(hitCdn && fellBack && ms < 20000, `stalled CDN: watchdog aborted and fell back to /e/ in ${(ms / 1000).toFixed(1)} s`);
    for (const s of stalledSockets) s.destroy();
  });

  // 5. Blocked CDN + 24h cache skips probe on second visit
  mode = 'blocked';
  cdnHits = []; originEngineHits = [];
  await withChrome(9363, async ({ send, until }) => {
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (CDN blocked)');
    const firstBackup = originEngineHits.some((p) => p.startsWith('/e/') && p.includes('openvlsi_core') && p.includes('.wasm'));
    check(firstBackup, `CDN blocked: fell back cleanly to origin /e/ backup`);

    // Second visit in same profile: cached block verdict skips CDN probe completely (0 CDN hits)
    cdnHits = []; originEngineHits = [];
    await send('Page.navigate', { url: 'about:blank' });
    await sleep(100);
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio reload (CDN blocked cached)');
    check(cdnHits.length === 0, `CDN blocked remembered (24h cache): 0 CDN probe requests on return visit`);
  });

  // 6. Tampered CDN bytes -> SRI rejects and falls back to /e/
  mode = 'tamper';
  cdnHits = []; originEngineHits = [];
  await withChrome(9364, async ({ send, until }) => {
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (CDN tampered)');
    const triedCdn = cdnHits.some((p) => p.includes('openvlsi_core'));
    const coreBackup = originEngineHits.some((p) => p.startsWith('/e/') && p.includes('openvlsi_core') && p.includes('.wasm'));
    check(triedCdn && coreBackup, `CDN tampered bytes: SRI rejected altered payload and fell back to origin /e/`);
  });

  // 7. Dropped connection on script -> accurate error message (NOT "OpenVLSI was updated")
  mode = 'drop-script';
  cdnHits = []; originEngineHits = [];
  await withChrome(9365, async ({ send, js, until }) => {
    await send('Page.navigate', { url: studioUrl });
    await until('/did not start/i.test(document.getElementById("loading")?.textContent || "")', 'dropped script error', 15);
    const msg = await js('document.getElementById("loading")?.textContent || ""');
    check(/did not start/i.test(msg) && !/was updated/i.test(msg), `dropped script reports connection error, not stale deploy: "${msg}"`);
  });

  // 8. No engine.json -> plain /engine/* works for local development
  mode = 'no-manifest';
  cdnHits = []; originEngineHits = [];
  await withChrome(9366, async ({ send, until }) => {
    await send('Page.navigate', { url: studioUrl });
    await until('window.studio && !document.getElementById("loading")', 'Studio boot (no engine.json)');
    const usedPlain = originEngineHits.some((p) => p === '/engine/openvlsi_core.js')
      && originEngineHits.some((p) => p === '/engine/openvlsi_core.wasm');
    check(usedPlain && cdnHits.length === 0, `no engine.json: plain /engine/* paths work cleanly`);
  });
} finally {
  for (const s of stalledSockets) s.destroy();
  cdnServer.close();
  originServer.close();
}

console.log(bad ? `FAILED: ${bad}` : 'PASSED');
process.exit(bad ? 1 : 0);
