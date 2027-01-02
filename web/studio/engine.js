// Resolves versioned engine/WASM assets from /studio/engine.json with jsDelivr CDN + SHA-256 SRI,
// idle/stall timeout protection, 24h blocked-CDN caching, download progress, and automatic Vercel /e/ backup.
// Without /studio/engine.json, falls back transparently to plain /engine/* and /wasm/* paths for local development.

const CDN_BLOCK_TTL_MS = 24 * 60 * 60 * 1000;
const CDN_STATE_CACHE = 'openvlsi-cdn-state-v1';
const ASSET_CACHE = 'openvlsi-assets';

let manifestPromise = null;
let manifest = null;
let cdnOkPromise = null;

function localPath(name) {
  return name.startsWith('wasm/') ? `/${name}` : `/engine/${name}`;
}

function stallLimit(isCdn) {
  if (typeof globalThis.__OV_STALL_MS === 'number' && globalThis.__OV_STALL_MS > 0) {
    return globalThis.__OV_STALL_MS;
  }
  return isCdn ? 8000 : 20000;
}

export function ready() {
  if (!manifestPromise) {
    manifestPromise = fetch('/studio/engine.json', { cache: 'no-cache' })
      .then((r) => (r.ok ? r.json() : null))
      .then((data) => { manifest = data && data.files ? data : null; return manifest; })
      .catch(() => { manifest = null; return null; });
  }
  return manifestPromise;
}

export function entry(name) {
  return manifest?.files?.[name] ?? null;
}

export function size(name) {
  const e = entry(name);
  return e ? (e.raw ?? e.size ?? 0) : 0;
}

// Same-origin address for scripts and workers (never cross-origin).
export function at(name) {
  const e = entry(name);
  return e ? `/e/${e.as}` : localPath(name);
}

// Cache blocked-CDN verdict in Cache Storage (available in both Window and Web Workers) for 24h.
function blockCacheKey(cdn) {
  return `https://openvlsi.local/cdn-blocked?u=${encodeURIComponent(cdn)}`;
}

async function isCdnMarkedBlocked(cdn) {
  if (typeof caches === 'undefined') return false;
  try {
    const c = await caches.open(CDN_STATE_CACHE);
    const hit = await c.match(blockCacheKey(cdn));
    if (!hit) return false;
    const { at: ts } = await hit.json();
    if (Date.now() - ts < CDN_BLOCK_TTL_MS) return true;
    await c.delete(blockCacheKey(cdn));
  } catch {}
  return false;
}

async function markCdnBlocked(cdn) {
  if (typeof caches === 'undefined') return;
  try {
    const c = await caches.open(CDN_STATE_CACHE);
    await c.put(blockCacheKey(cdn), new Response(JSON.stringify({ at: Date.now() }), {
      headers: { 'Content-Type': 'application/json' },
    }));
  } catch {}
}

async function clearCdnBlocked(cdn) {
  if (typeof caches === 'undefined') return;
  try {
    const c = await caches.open(CDN_STATE_CACHE);
    await c.delete(blockCacheKey(cdn));
  } catch {}
}

async function cdnAnswers() {
  if (!manifest?.cdn) return false;
  if (!cdnOkPromise) {
    const cdn = manifest.cdn;
    const probeKey = Object.keys(manifest.files)
      .filter((k) => !k.endsWith('.js'))
      .sort((a, b) => (manifest.files[a].size ?? 1e9) - (manifest.files[b].size ?? 1e9))[0];
    const probe = probeKey ? manifest.files[probeKey] : null;
    if (!probe) return false;
    cdnOkPromise = (async () => {
      if (await isCdnMarkedBlocked(cdn)) return false;
      const ac = new AbortController();
      const timer = setTimeout(() => ac.abort(), 4000);
      try {
        const r = await fetch(cdn + probe.as, { mode: 'cors', integrity: probe.sum, signal: ac.signal });
        if (!r.ok) { await markCdnBlocked(cdn); return false; }
        await r.arrayBuffer();
        await clearCdnBlocked(cdn);
        return true;
      } catch {
        await markCdnBlocked(cdn);
        return false;
      } finally {
        clearTimeout(timer);
      }
    })();
  }
  return cdnOkPromise;
}

// Read a fetch response body with an idle/stall watchdog and optional progress reporting.
// Because chunks are consumed inside this call, SRI mismatches and mid-stream stalls reject right here.
async function fetchWithStall(url, opts, { stallMs, expectedBytes = 0, onProgress = null } = {}) {
  const ac = new AbortController();
  let stalled = false;
  let timer = null;
  const reset = () => {
    clearTimeout(timer);
    timer = setTimeout(() => { stalled = true; ac.abort(); }, stallMs);
  };
  reset();
  try {
    const r = await fetch(url, { ...opts, signal: ac.signal });
    if (!r.ok) {
      const err = new Error(r.status === 404 && url.startsWith('/e/')
        ? 'OpenVLSI was updated, reload to go on'
        : `${url}: HTTP ${r.status}`);
      err.status = r.status;
      err.isNetwork = true;
      throw err;
    }
    const total = Number(r.headers.get('content-length')) || expectedBytes || 0;
    if (!r.body || typeof r.body.getReader !== 'function') {
      const buf = new Uint8Array(await r.arrayBuffer());
      if (onProgress) onProgress({ loaded: buf.byteLength, total: total || buf.byteLength });
      return buf;
    }
    const reader = r.body.getReader();
    const chunks = [];
    let loaded = 0;
    let lastReport = 0;
    for (;;) {
      const { done, value } = await reader.read();
      reset();
      if (done) break;
      chunks.push(value);
      loaded += value.byteLength;
      if (onProgress) {
        const now = performance.now();
        if (now - lastReport >= 140) {
          lastReport = now;
          onProgress({ loaded, total });
        }
      }
    }
    if (onProgress) onProgress({ loaded, total: total || loaded });
    const out = new Uint8Array(loaded);
    let off = 0;
    for (const c of chunks) { out.set(c, off); off += c.byteLength; }
    return out;
  } catch (err) {
    if (stalled) {
      const e = new Error(`Download stalled after ${Math.round(stallMs / 1000)} s (${url})`);
      e.isNetwork = true;
      e.stalled = true;
      throw e;
    }
    if (err && typeof err === 'object' && !('isNetwork' in err)) {
      err.isNetwork = err.name === 'TypeError' || err.name === 'AbortError' || err.name === 'NetworkError';
    }
    throw err;
  } finally {
    clearTimeout(timer);
  }
}

async function gunzip(bytes) {
  const ds = new DecompressionStream('gzip');
  const stream = new Blob([bytes]).stream().pipeThrough(ds);
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

// Download raw/unpacked bytes with CDN-first + stall/SRI fallback to /e/.
// Only network/HTTP/SRI/stall errors fall back; OOM / Wasm compile errors never trigger a second download.
async function downloadBytes(name, { onProgress = null } = {}) {
  await ready();
  const e = entry(name);
  if (!e) {
    const url = localPath(name);
    const raw = await fetchWithStall(url, { credentials: 'same-origin' }, {
      stallMs: stallLimit(false), onProgress,
    });
    return name.endsWith('.gz') ? gunzip(raw) : raw;
  }
  const gz = e.as.endsWith('.gz');
  let raw = null;
  if (manifest.cdn && await cdnAnswers()) {
    try {
      raw = await fetchWithStall(manifest.cdn + e.as, { mode: 'cors', integrity: e.sum }, {
        stallMs: stallLimit(true), expectedBytes: e.size || 0, onProgress,
      });
    } catch (err) {
      if (!err?.isNetwork) throw err;
      if (err.stalled) await markCdnBlocked(manifest.cdn);
    }
  }
  if (!raw) {
    raw = await fetchWithStall(`/e/${e.as}`, { credentials: 'same-origin', integrity: e.sum }, {
      stallMs: stallLimit(false), expectedBytes: e.size || 0, onProgress,
    });
  }
  return gz ? gunzip(raw) : raw;
}

export async function bytes(name, opts = {}) {
  const u8 = await downloadBytes(name, opts);
  return u8.buffer.slice(u8.byteOffset, u8.byteOffset + u8.byteLength);
}

export async function text(name, opts = {}) {
  const u8 = await downloadBytes(name, opts);
  return new TextDecoder().decode(u8);
}

export async function wasmWithSize(name, opts = {}) {
  const u8 = await downloadBytes(name, opts);
  // Compile runs outside CDN fallback: OOM or invalid Wasm never re-downloads from Vercel.
  const module = await WebAssembly.compile(u8);
  return { module, bytes: u8.byteLength };
}

export async function wasm(name, opts = {}) {
  const { module } = await wasmWithSize(name, opts);
  return module;
}

export async function load(name, { asWasm = false, onProgress = null } = {}) {
  return asWasm ? wasm(name, { onProgress }) : bytes(name, { onProgress });
}

// Accurate script loader for classic workers: only blames "OpenVLSI was updated" on an actual 404.
export async function importScript(name) {
  await ready();
  const url = at(name);
  try {
    importScripts(url);
  } catch (err) {
    if (typeof navigator !== 'undefined' && navigator.onLine === false) {
      throw new Error(`You appear to be offline while loading ${name}`);
    }
    if (url.startsWith('/e/')) {
      const ac = new AbortController();
      const timer = setTimeout(() => ac.abort(), 4000);
      try {
        const probe = await fetch(url, { method: 'HEAD', cache: 'no-store', signal: ac.signal });
        if (probe.status === 404) {
          throw new Error('OpenVLSI was updated, reload to go on');
        }
      } catch (probeErr) {
        if (probeErr?.message === 'OpenVLSI was updated, reload to go on') throw probeErr;
        throw new Error(`Connection dropped while loading ${name}`);
      } finally {
        clearTimeout(timer);
      }
    }
    throw new Error(`Could not load ${name}: ${err?.message ?? err}`);
  }
}

// Derive a jsDelivr mirror for raw.githubusercontent.com files <= 19 MB so memories/pads have a backup.
function mirrorUrls(primaryUrl, expectedBytes) {
  const urls = [primaryUrl];
  const m = /^https:\/\/raw\.githubusercontent\.com\/([^/]+)\/([^/]+)\/([^/]+)\/(.+)$/.exec(primaryUrl);
  if (m && (!expectedBytes || expectedBytes <= 19 * 1024 * 1024)) {
    urls.push(`https://cdn.jsdelivr.net/gh/${m[1]}/${m[2]}@${m[3]}/${m[4]}`);
  }
  return urls;
}

// Shared stall-guarded, SHA-256-verified, Cache-API-backed downloader for external open-PDK assets (memories, pads).
export async function fetchChecked(primaryUrl, sha256Hex, { expectedBytes = 0, onProgress = null } = {}) {
  const kept = typeof caches !== 'undefined' ? await caches.open(ASSET_CACHE).catch(() => null) : null;
  const verifyHex = async (u8) => [...new Uint8Array(await crypto.subtle.digest('SHA-256', u8))]
    .map((x) => x.toString(16).padStart(2, '0')).join('');

  if (kept) {
    const cached = await kept.match(primaryUrl).catch(() => null);
    if (cached && cached.ok) {
      const u8 = new Uint8Array(await cached.arrayBuffer());
      if (await verifyHex(u8) === sha256Hex) return u8;
      await kept.delete(primaryUrl).catch(() => {});
    }
  }

  const urls = mirrorUrls(primaryUrl, expectedBytes);
  let lastErr = null;
  for (const url of urls) {
    try {
      const u8 = await fetchWithStall(url, { mode: 'cors' }, {
        stallMs: stallLimit(true), expectedBytes, onProgress,
      });
      if (await verifyHex(u8) !== sha256Hex) {
        const e = new Error(`${url} failed SHA-256 verification`);
        e.isNetwork = true;
        throw e;
      }
      if (kept) {
        await kept.put(primaryUrl, new Response(u8, {
          headers: { 'Content-Type': 'application/octet-stream' },
        })).catch(() => {});
      }
      return u8;
    } catch (err) {
      lastErr = err;
      if (!err?.isNetwork) throw err;
    }
  }
  throw lastErr ?? new Error(`Failed to fetch ${primaryUrl}`);
}
