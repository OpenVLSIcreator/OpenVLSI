// A real Chrome on the Studio page, driven by keys and clicks: for check.mjs, check-lessons.mjs, check-digital.mjs and check-gpu.mjs, which can run side by side. Without an address it serves this
// folder itself. CHROME names the browser.
import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';

const here = path.dirname(new URL(import.meta.url).pathname), port = 4179 + ['check.mjs', 'check-lessons.mjs', 'check-digital.mjs', 'check-gpu.mjs'].indexOf(path.basename(process.argv[1]));
export const at = process.argv[2] ?? `http://localhost:${port}`;
const chrome = process.env.CHROME ?? ['/Applications/Google Chrome.app/Contents/MacOS/Google Chrome', '/usr/bin/google-chrome', '/usr/bin/chromium'].find(existsSync);
if (!chrome) { console.log('SKIP: no Chrome (set CHROME)'); process.exit(0); }
export const sleep = (ms) => new Promise((f) => setTimeout(f, ms));
const server = process.argv[2] ? null : spawn('node', [path.join(here, '../serve.mjs'), String(port)], { stdio: 'ignore' });
const profile = mkdtempSync(path.join(tmpdir(), 'studio-'));
const browser = spawn(chrome, ['--headless=new', `--remote-debugging-port=${port + 5160}`, `--user-data-dir=${profile}`, '--window-size=1400,900', '--no-first-run', '--enable-unsafe-swiftshader', '--enable-unsafe-webgpu', 'about:blank'], { stdio: 'ignore' });
// one left running would answer the next check, with this one's project: they end with this process however it ends
const end = () => { server?.kill(); browser.kill('SIGKILL'); process.exit(1); };
for (const s of ['SIGINT', 'SIGTERM', 'SIGHUP', 'SIGALRM', 'SIGPIPE']) process.on(s, end);
process.stdout.on('error', end);
process.on('exit', () => { server?.kill(); browser.kill('SIGKILL'); });
let bad = 0, n = 0, ws;
export const check = (ok, what) => { console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${what}`); if (!ok) ++bad; };
export const troubles = [];
const waiting = new Map();
export const send = (method, params = {}) => new Promise((yes, no) => { waiting.set(++n, [yes, no]); ws.send(JSON.stringify({ id: n, method, params })); });
export const js = async (expression) => { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text); return r.result.value; };
export const until = async (expression, what, seconds = 20) => { for (let k = 0; k < seconds * 10; ++k) { if (await js(expression).catch(() => false)) return true; await sleep(100); } throw new Error(`waited ${seconds} s for ${what}`); };
export const click = async (x, y, count = 1) => { for (let k = 1; k <= count; ++k) for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x, y, button: type === 'mouseMoved' ? 'none' : 'left', clickCount: k }); await sleep(120); };
export const on = async (find) => { const p = await js(`(() => { const e = ${find}; if (!e) return null; e.scrollIntoView({ block: 'nearest' }); const r = e.getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; })()`); if (!p) throw new Error(`nothing is ${find}`); await click(...p); };
export const button = (text) => `[...document.querySelectorAll('button')].find((b) => b.offsetParent && b.textContent.trim().startsWith(${JSON.stringify(text)}))`;
export const key = async (k) => { const code = { Enter: 13, Escape: 27, Delete: 46 }[k]; await send('Input.dispatchKeyEvent', { type: 'keyDown', key: k, windowsVirtualKeyCode: code ?? k.toUpperCase().charCodeAt(0), ...(k.length === 1 && { text: k }), ...(k === 'Enter' && { text: '\r' }) }); await send('Input.dispatchKeyEvent', { type: 'keyUp', key: k }); await sleep(80); };
export const type = async (text) => { await send('Input.insertText', { text }); await sleep(80); };
export const world = async (x, y) => js(`(() => { const s = studio.shell.active.surface, r = s.canvas.getBoundingClientRect(); return [r.left + s.px(${x}), r.top + s.py(${y})]; })()`);
export const part = async (name, x, y) => { await key('i'); await until(`!!document.querySelector('dialog[open] input')`, 'the parts'); await type(name); await key('Enter'); await until(`!document.querySelector('dialog[open]') && !!studio.shell.active.ghost`, 'the part'); await click(...await world(x, y)); await sleep(150); await key('Escape'); };
export const wire = async (...points) => { await key('w'); for (const p of points) { await click(...await world(...p)); await sleep(150); } await key('Escape'); };

export async function run(body) {
  try {
  for (let k = 0; ; ++k) { try { ws = new WebSocket((await (await fetch(`http://127.0.0.1:${port + 5160}/json`)).json()).find((t) => t.type === 'page').webSocketDebuggerUrl); break; } catch (e) { if (k > 80) throw e; await sleep(100); } }
  await new Promise((f) => { ws.onopen = f; });
  ws.onmessage = ({ data }) => {
    const m = JSON.parse(data);
    if (m.id) { const [yes, no] = waiting.get(m.id); waiting.delete(m.id); m.error ? no(new Error(m.error.message)) : yes(m.result); }
    if (m.method === 'Runtime.exceptionThrown') troubles.push(m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
    if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') troubles.push(m.params.args.map((a) => a.value ?? a.description).join(' '));
  };
  await send('Runtime.enable'); await send('Page.enable');
  await body();
} catch (e) { check(false, e.message); console.log(await js(`document.body.innerText.slice(0, 600)`).catch(() => ''), troubles.slice(0, 5)); console.log('at work:', await js(`JSON.stringify({ busy: document.getElementById('busy')?.hidden === false && document.getElementById('doing').textContent, view: window.studio?.shell.active?.constructor.name, running: !!window.studio?.shell.active?.running, said: window.studio?.shell.active?.said?.textContent, dialog: document.querySelector('dialog[open]')?.innerText.slice(0, 200) })`).catch((x) => x.message)); } finally {
  ws?.close(); server?.kill();
  const gone = new Promise((f) => { browser.once('exit', f); }); browser.kill();
  await Promise.race([gone, sleep(3000).then(() => browser.kill('SIGKILL'))]); await sleep(200);  // one that stays would answer the next check
  rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
}
  console.log(bad ? `FAILED: ${bad}` : 'PASSED');
  process.exit(bad ? 1 : 0);
}
