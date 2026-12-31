// The page's side of the engine: every action is a command of the desktop app's, run in the worker. Listeners hear 'changed' after one that writes.
const worker = new Worker('/studio/core-worker.js');
const waiting = new Map();
let next = 0;
const bus = new EventTarget();

export const on = (name, f) => { const g = (e) => f(e.detail); bus.addEventListener(name, g); return () => bus.removeEventListener(name, g); };
export const tell = (name, detail) => bus.dispatchEvent(new CustomEvent(name, { detail }));

worker.onmessage = ({ data }) => {
  if (data.event) return tell(data.event, data);
  const w = waiting.get(data.id);
  waiting.delete(data.id);
  if (data.error !== undefined) w.no(new Error(data.error));
  else w.yes(data.value);
};
worker.onerror = (e) => tell('broken', { why: e.message || 'the engine did not load' });

export function ask(what, args = {}, give = []) {
  return new Promise((yes, no) => {
    const id = ++next;
    waiting.set(id, { yes, no });
    worker.postMessage({ id, ask: what, ...args }, give);
  });
}

export let commands = new Map();
export async function start() {
  const { storage, commands: all } = await ask('start');
  commands = new Map(all.map((c) => [c.name, c]));
  return storage;
}

// quiet: a read for drawing, not something a person did
export async function call(name, args = {}, { quiet = false } = {}) {
  const c = commands.get(name);
  try {
    const value = await ask('call', { name, args });
    if (!quiet) tell('called', { name, args, value });
    if (!c?.readOnly) { ask('changed'); tell('changed', { name, args }); }
    return value;
  } catch (e) {
    if (!quiet) tell('called', { name, args, error: e.message });
    throw e;
  }
}
export const look = (name, args) => call(name, args, { quiet: true });
