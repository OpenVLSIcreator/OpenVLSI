// node web/serve.mjs [port]: this folder as Vercel serves it (vercel.json's headers, addresses without .html), for work and tests.
import { createReadStream, readFileSync, statSync } from 'node:fs';
import http from 'node:http';
import path from 'node:path';

const root = path.dirname(new URL(import.meta.url).pathname);
const rules = JSON.parse(readFileSync(path.join(root, 'vercel.json'))).headers
  .map((h) => [new RegExp(`^${h.source}$`), h.headers]);
const types = {
  '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.css': 'text/css', '.json': 'application/json', '.wasm': 'application/wasm',
  '.svg': 'image/svg+xml', '.png': 'image/png', '.webp': 'image/webp', '.xml': 'application/xml', '.txt': 'text/plain',
};

// Guard local dev/tests against serving stale stamped web/e/ when web/engine/ was rebuilt (or web/e/ is absent).
function manifestMatchesLocal() {
  if (process.env.SERVE_STAMPED === '1') return true;
  const mf = path.join(root, 'studio', 'engine.json');
  const mstat = statSync(mf, { throwIfNoEntry: false });
  if (!mstat?.isFile()) return false;
  try {
    const data = JSON.parse(readFileSync(mf, 'utf8'));
    for (const [key, info] of Object.entries(data.files || {})) {
      const stamped = path.join(root, 'e', info.as);
      const st = statSync(stamped, { throwIfNoEntry: false });
      if (!st?.isFile()) return false;
      const src = key.startsWith('wasm/') ? path.join(root, key) : path.join(root, 'engine', key);
      const sst = statSync(src, { throwIfNoEntry: false });
      if (sst?.isFile()) {
        if (info.raw && sst.size !== info.raw) return false;
        if (sst.mtimeMs > st.mtimeMs + 1000) return false;
      }
    }
    return true;
  } catch {
    return false;
  }
}

let warnedStale = false;
http.createServer((q, r) => {
  const at = decodeURIComponent(new URL(q.url, 'http://x').pathname);
  if (at === '/studio/engine.json' && !manifestMatchesLocal()) {
    if (!warnedStale) {
      warnedStale = true;
      console.warn('serve.mjs: web/e/ is missing or older than web/engine/ -> serving live /engine/* (run `node web/stamp.mjs` to update)');
    }
    return r.writeHead(404).end('not found');
  }
  const file = [at, `${at}.html`, path.join(at, 'index.html')]
    .map((p) => path.join(root, path.normalize(p)))
    .find((f) => f.startsWith(root) && statSync(f, { throwIfNoEntry: false })?.isFile());
  if (!file) return r.writeHead(404).end('not found');
  for (const [re, hs] of rules) if (re.test(at)) for (const h of hs) r.setHeader(h.key, h.value);
  r.setHeader('Content-Type', types[path.extname(file)] ?? 'application/octet-stream');
  if (!r.getHeader('Cache-Control')) r.setHeader('Cache-Control', 'no-store');
  createReadStream(file).pipe(r);
}).listen(Number(process.argv[2] ?? 4173), '127.0.0.1', function () {
  console.log(`http://localhost:${this.address().port}/studio`);
});
