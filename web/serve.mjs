// node web/serve.mjs [port]: this folder as Vercel serves it (vercel.json's headers, addresses without .html), for work and tests.
import { createReadStream, readFileSync, statSync } from 'node:fs';
import http from 'node:http';
import path from 'node:path';
const root = path.dirname(new URL(import.meta.url).pathname), rules = JSON.parse(readFileSync(path.join(root, 'vercel.json'))).headers.map((h) => [new RegExp(`^${h.source}$`), h.headers]);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.wasm': 'application/wasm', '.svg': 'image/svg+xml', '.png': 'image/png' };
http.createServer((q, r) => {
  const at = decodeURIComponent(new URL(q.url, 'http://x').pathname);
  const file = [at, `${at}.html`, path.join(at, 'index.html')].map((p) => path.join(root, path.normalize(p))).find((f) => f.startsWith(root) && statSync(f, { throwIfNoEntry: false })?.isFile());
  if (!file) return r.writeHead(404).end('not found');
  for (const [re, hs] of rules) if (re.test(at)) for (const h of hs) r.setHeader(h.key, h.value);
  r.setHeader('Content-Type', types[path.extname(file)] ?? 'application/octet-stream');
  if (!r.getHeader('Cache-Control')) r.setHeader('Cache-Control', 'no-store');
  createReadStream(file).pipe(r);
}).listen(Number(process.argv[2] ?? 4173), '127.0.0.1', function () { console.log(`http://localhost:${this.address().port}/studio`); });
