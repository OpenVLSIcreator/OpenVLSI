// The page's side of the engine: every action is a command of the desktop app's, run in the worker. Listeners hear 'changed' after one that writes.
let worker = null, stopAt = null;  // stopAt: a byte of the engine's memory; a 1 there ends the simulation that runs
const waiting = new Map();
let next = 0;
const bus = new EventTarget();

export const on = (name, f) => { const g = (e) => f(e.detail); bus.addEventListener(name, g); return () => bus.removeEventListener(name, g); };
export const tell = (name, detail) => bus.dispatchEvent(new CustomEvent(name, { detail }));

function engage() {
  worker = new Worker('/studio/core-worker.js');
  worker.onmessage = ({ data }) => {
    if (data.event) return tell(data.event, data);
    const w = waiting.get(data.id);
    waiting.delete(data.id);
    if (!w) return;
    if (w.name && !running()) tell('idle');
    if (data.error !== undefined) w.no(new Error(data.error));
    else w.yes(data.value);
  };
  worker.onerror = (e) => tell('broken', { why: e.message || 'the engine did not load' });
}
engage();

// The command that runs, once it has for a second; the window says so and offers to stop it
const running = () => [...[...waiting.values()].filter((w) => w.name), ...beside].sort((a, b) => a.since - b.since)[0];  // the longest
// Work outside the engine, in a worker of its own, that says so and stops by the same button: end() ends it
const beside = new Set();
export function alongside(name, work, end) {
  const w = { name, end, since: performance.now() };
  beside.add(w);
  return work.finally(() => { beside.delete(w); if (!running()) tell('idle'); });
}
setInterval(() => { const w = running(); if (w && performance.now() - w.since > 1000) tell('busy', { name: w.name, seconds: Math.round((performance.now() - w.since) / 1000) }); }, 250);
// A simulation ends at its next step, a chip's build at the next thing its tool asks of the system. What does not end within three seconds (a rule deck in KLayout; of a build, twenty) goes with the whole engine, which starts again on the
// project as it was saved before that command; what it could undo is then forgotten
export async function stop() {
  const w = running();
  if (!w) return;
  if (w.end) return w.end();
  if (stopAt) Atomics.store(stopAt, 0, 1);
  for (let k = 0; k < (/^flow_/.test(w.name) ? 200 : 30) && running() === w; ++k) await new Promise((f) => setTimeout(f, 100));
  if (running() !== w) return;
  worker.terminate();
  const rest = [...waiting].filter(([, x]) => x !== w);  // what the views had asked meanwhile is asked of the new one
  waiting.clear();
  engage();
  await start();
  tell('idle');
  w.no(new Error('Stopped'));
  for (const [id, x] of rest) { waiting.set(id, x); worker.postMessage(x.message); }
  tell('changed', { name: 'stopped', args: {} });
}

export function ask(what, args = {}, give = []) {
  return new Promise((yes, no) => {
    const id = ++next;
    waiting.set(id, { yes, no, since: performance.now(), name: what === 'call' ? args.name : null, message: { id, ask: what, ...args } });
    worker.postMessage({ id, ask: what, ...args }, give);
  });
}

export let commands = new Map();
export async function start() {
  const { storage, commands: all, stop: flag } = await ask('start');
  stopAt = flag && new Uint8Array(flag.memory, flag.at, 1);
  commands = new Map(all.map((c) => [c.name, c]));
  return storage;
}

// quiet: a read for drawing, not something a person did
export async function call(name, args = {}, { quiet = false } = {}) {
  const c = commands.get(name);
  try {
    const value = await ask('call', { name, args });
    if (!quiet) tell('called', { name, args, value });
    if (!quiet || !c?.readOnly) ask('changed');  // a simulation's or a check's results are files too, though it changes no design
    if (!c?.readOnly) tell('changed', { name, args });
    return value;
  } catch (e) {
    if (!quiet) tell('called', { name, args, error: e.message });
    throw e;
  }
}
export const look = (name, args) => call(name, args, { quiet: true });

// A command that can run in the engine's background, where the rest of the window goes on meanwhile: what it said as it started, its job's name, done, which is over when it is,
// and end(), which stops it
export async function background(name, args) {
  const started = await call(name, { ...args, wait: false }), { job } = (await look('jobs_list', { limit: 1 }))[0];
  return { started, job, ...going(name, args, job) };
}
// done and end() of a job that runs already
export function going(name, args, job) {
  const end = () => call('job_stop', { job }).catch(() => {}), over = async () => {
    for (;;) {
      await new Promise((f) => setTimeout(f, 150));
      const now = (await look('jobs_list', { limit: 100 })).find((j) => j.job === job);
      if (now?.state !== 'running') { ask('changed'); tell('changed', { name, args }); if (!now || /stopped|interrupted/.test(now.state)) throw new Error('Stopped'); return now; }
    }
  };
  return { done: alongside(name, over(), end), end };
}
