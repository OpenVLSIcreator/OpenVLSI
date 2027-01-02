// Resolves versioned engine/WASM assets from /studio/engine.json with optional jsDelivr CDN + SRI and Vercel /e/ fallback.
// Without /studio/engine.json, falls back transparently to plain /engine/* and /wasm/* paths for local development.

let manifestPromise = null;
let manifest = null;
let cdnOkPromise = null;

function localPath(name) {
  return name.startsWith('wasm/') ? `/${name}` : `/engine/${name}`;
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

async function cdnAnswers() {
  if (!manifest?.cdn) return false;
  if (!cdnOkPromise) {
    // Pick the smallest non-JS file in the manifest to test reachability + CORS/CORP + SRI in one tiny probe.
    const probeKey = Object.keys(manifest.files)
      .filter((k) => !k.endsWith('.js'))
      .sort((a, b) => (manifest.files[a].size ?? 1e9) - (manifest.files[b].size ?? 1e9))[0];
    const probe = probeKey ? manifest.files[probeKey] : null;
    if (!probe) return false;
    cdnOkPromise = (async () => {
      const ac = new AbortController();
      const timer = setTimeout(() => ac.abort(), 4000);
      try {
        const r = await fetch(manifest.cdn + probe.as, { mode: 'cors', integrity: probe.sum, signal: ac.signal });
        if (!r.ok) return false;
        await r.arrayBuffer();
        return true;
      } catch {
        return false;
      } finally {
        clearTimeout(timer);
      }
    })();
  }
  return cdnOkPromise;
}

async function fetchUnpacked(url, opts, gz, allowStreamingWasm) {
  const r = await fetch(url, opts);
  if (!r.ok) {
    const err = new Error(r.status === 404 && url.startsWith('/e/')
      ? 'OpenVLSI was updated, reload to go on'
      : `${url}: HTTP ${r.status}`);
    err.status = r.status;
    throw err;
  }
  if (allowStreamingWasm && !gz && typeof WebAssembly.compileStreaming === 'function'
      && (r.headers.get('content-type') || '').includes('application/wasm')) {
    return WebAssembly.compileStreaming(r);
  }
  if (gz) {
    const unpacked = await new Response(r.body.pipeThrough(new DecompressionStream('gzip'))).arrayBuffer();
    return allowStreamingWasm ? WebAssembly.compile(unpacked) : unpacked;
  }
  const buf = await r.arrayBuffer();
  return allowStreamingWasm ? WebAssembly.compile(buf) : buf;
}

// Fetch a big asset: jsDelivr first (with SRI), then same-origin /e/ backup; unpacks .gz transparently.
export async function load(name, { asWasm = false } = {}) {
  await ready();
  const e = entry(name);
  if (!e) {
    const url = localPath(name);
    return fetchUnpacked(url, { credentials: 'same-origin' }, name.endsWith('.gz'), asWasm);
  }
  const gz = e.as.endsWith('.gz');
  if (manifest.cdn && await cdnAnswers()) {
    try {
      return await fetchUnpacked(manifest.cdn + e.as, { mode: 'cors', integrity: e.sum }, gz, asWasm);
    } catch {
      // Blocked, missing, or altered bytes on CDN -> fall back to same-origin Vercel /e/
    }
  }
  return fetchUnpacked(`/e/${e.as}`, { credentials: 'same-origin', integrity: e.sum }, gz, asWasm);
}

export async function wasm(name) {
  return load(name, { asWasm: true });
}

export async function bytes(name) {
  return load(name, { asWasm: false });
}

export async function text(name) {
  const buf = await bytes(name);
  return new TextDecoder().decode(buf);
}

// Helpful error wrapper for classic worker importScripts() on versioned scripts
export function importScript(name) {
  const url = at(name);
  try {
    importScripts(url);
  } catch (err) {
    if (url.startsWith('/e/')) {
      throw new Error(`OpenVLSI was updated, reload to go on (${name})`);
    }
    throw err;
  }
}
