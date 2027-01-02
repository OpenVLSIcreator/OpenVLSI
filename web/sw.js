// Offline-capable Service Worker for OpenVLSI & OpenVLSI Studio.
// - Immutable content-hashed /e/* and jsDelivr openvlsi-engine@* assets: cache-first (0 repeat requests).
// - App shell (/ , /studio, CSS, JS, JSON, SVG, WebP): network-first when online, instant cache fallback when offline.
// Preserves COOP/COEP headers on cached responses so crossOriginIsolated stays true offline.

const SHELL_CACHE = 'openvlsi-shell-v1';
const ENGINE_CACHE = 'openvlsi-engine-v1';
const PRECACHE = [
  '/',
  '/studio',
  '/styles.css',
  '/studio/studio.css',
  '/favicon.svg',
  '/studio/engine.js',
  '/studio/core.js',
  '/studio/app.bundle.js',
  '/studio/kits.js',
  '/studio/analysis.js',
  '/studio/core-worker.js',
  '/studio/gpu-worker.js',
  '/studio/gpu.wgsl',
  '/studio/zip.js',
  '/studio/notices.txt',
];

self.addEventListener('install', (ev) => {
  ev.waitUntil(
    caches.open(SHELL_CACHE)
      .then((c) => Promise.all(PRECACHE.map((u) => c.add(u).catch(() => {}))))
      .then(() => self.skipWaiting()),
  );
});

self.addEventListener('activate', (ev) => {
  ev.waitUntil(
    caches.keys()
      .then((keys) => Promise.all(keys.filter((k) => k.startsWith('openvlsi-shell-') && k !== SHELL_CACHE).map((k) => caches.delete(k))))
      .then(() => self.clients.claim()),
  );
});

function isImmutableEngine(url) {
  return (url.origin === self.location.origin && url.pathname.startsWith('/e/'))
    || (url.hostname === 'cdn.jsdelivr.net' && url.pathname.startsWith('/gh/OpenVLSIcreator/openvlsi-engine@'));
}

self.addEventListener('fetch', (ev) => {
  const req = ev.request;
  if (req.method !== 'GET') return;
  const url = new URL(req.url);

  // 1. Immutable content-hashed engine assets: cache-first
  if (isImmutableEngine(url)) {
    ev.respondWith((async () => {
      const cache = await caches.open(ENGINE_CACHE);
      const hit = await cache.match(req);
      if (hit) return hit;
      const res = await fetch(req);
      if (res.ok) cache.put(req, res.clone()).catch(() => {});
      return res;
    })());
    return;
  }

  // 2. Same-origin app shell & assets: network-first with offline cache fallback
  if (url.origin !== self.location.origin) return;
  // Never intercept local dev /engine/*, /wasm/*, or Vercel analytics /_vercel/*
  if (url.pathname.startsWith('/engine/') || url.pathname.startsWith('/wasm/') || url.pathname.startsWith('/_vercel/')) return;

  ev.respondWith((async () => {
    const cache = await caches.open(SHELL_CACHE);
    try {
      const res = await fetch(req);
      if (res.ok && res.type === 'basic') {
        cache.put(req, res.clone()).catch(() => {});
      }
      return res;
    } catch {
      const hit = await cache.match(req) || (req.mode === 'navigate' ? await cache.match(url.pathname) : null);
      if (hit) return hit;
      throw new Error('Offline and not cached');
    }
  })());
});
