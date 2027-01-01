// TreeSPICE's fast transient on this browser's GPU (gpu.wgsl). The engine's thread waits in shared memory while this worker does as the mailbox there says
// (acutesim_engine/solvers/fast_webgpu.cpp): WebGPU answers only between a worker's turns, and the engine's has none during a run.
const SIZES = [[1, 4], [2, 8], [4, 16], [8, 16], [16, 32], [32, 32]], LINE = 256, MOST = 64;  // (sweeps in one go)
const B = { storage: 128, copyTo: 8, copyFrom: 4, uniform: 64, indirect: 256, map: 1 };       // GPUBufferUsage
let memory, at, device, pipes, groups, mapped = null;
const words = (p, n) => new Uint32Array(memory.buffer, p, n), floats = (p, n) => new Float32Array(memory.buffer, p, n);

async function start() {
  const adapter = await navigator.gpu?.requestAdapter({ powerPreference: 'high-performance' });
  if (!adapter) return 'this browser gives no GPU';
  const l = adapter.limits;
  device = await adapter.requestDevice({ requiredLimits: { maxBufferSize: l.maxBufferSize, maxStorageBufferBindingSize: l.maxStorageBufferBindingSize } });
  device.lost.then((x) => { device = null; words(at + 4, 1)[0] = 0; console.warn(`GPU lost: ${x.message}`); });
  const text = await (await fetch('/studio/gpu.wgsl')).text(), V = 4;
  const buffer = (binding, type, hasDynamicOffset = false) => ({ binding, visibility: V, buffer: { type, hasDynamicOffset } });
  const main = device.createBindGroupLayout({ entries: [buffer(0, 'uniform', true), buffer(1, 'uniform', true), buffer(2, 'read-only-storage'), buffer(3, 'read-only-storage'), ...[4, 5, 6, 7].map((b) => buffer(b, 'storage')), buffer(8, 'uniform')] });
  const other = device.createBindGroupLayout({ entries: [buffer(0, 'storage')] });
  const one = device.createPipelineLayout({ bindGroupLayouts: [main] }), two = device.createPipelineLayout({ bindGroupLayouts: [main, other] });
  const program = ([n, p]) => device.createShaderModule({ code: text.replace('= NODES;', `= ${n}u;`).replace('= PINS;', `= ${p}u;`) });
  const modules = SIZES.map(program), pipe = (module, entryPoint, layout = one) => device.createComputePipelineAsync({ layout, compute: { module, entryPoint } });
  const named = async (names, layout) => Object.fromEntries(await Promise.all(names.map(async (n) => [n, await pipe(modules[0], n, layout)])));
  pipes = { main, other, ...await named(['commit', 'wake', 'solved_ones', 'begin', 'errors', 'settle', 'keep']), ...await named(['share', 'read_back'], two),
    solve: await Promise.all(modules.map((m) => pipe(m, 'solve'))), charge: await Promise.all(modules.map((m) => pipe(m, 'charge'))) };
  return '';
}

// One simulation's memory: the plan as one list of words, everything by node as one list of numbers, and so on
function load(a) {
  for (const b of groups?.buffers ?? []) b.destroy();
  const [nodes, driven, blocks, pins, watched] = a, total = nodes + driven, lists = [];
  let n = 0;
  const offsets = {};
  for (const [k, name] of ['kinds', 'kind_of', 'elements', 'tables', 'values', 'pins', 'fan_at', 'slot_of', 'watch'].entries()) { const [p, size] = [a[5 + 2 * k], a[6 + 2 * k]]; offsets[name] = n; lists.push([p, size]); n += Math.max(size, 1); }
  const [cellsAt, cells] = [a[23], a[24]], slots = Math.max(a[25], 1);
  const buffers = [], make = (size, usage) => { const b = device.createBuffer({ size: Math.max(16, Math.ceil(size / 4) * 4), usage }); buffers.push(b); return b; };
  const plan = make(4 * n, B.storage | B.copyTo), cell = make(16 * cells, B.storage | B.copyTo), node = make(44 * total, B.storage | B.copyTo), slot = make(16 * (slots + pins), B.storage);
  const mark = make(4 * (3 * total + blocks), B.storage | B.copyTo), list = make(4 * (16 + blocks), B.storage | B.copyFrom | B.copyTo), args = make(72, B.storage | B.indirect);
  const back = make(4 * Math.max(watched, 1), B.storage | B.copyFrom), steps = make(LINE * (MOST + 2), B.uniform | B.copyTo), sizes = make(LINE * 6, B.uniform | B.copyTo), firsts = make(32, B.uniform | B.copyTo);
  const read = make(64 + 4 * watched, B.map | B.copyTo);
  const put = (b, p, count) => { const some = 1 << 24; for (let i = 0; i < count; i += some) device.queue.writeBuffer(b, 4 * i, memory.buffer, p + 4 * i, 4 * Math.min(some, count - i)); };
  lists.forEach(([p, size], k) => { let w = offsets[Object.keys(offsets)[k]]; if (size) for (let i = 0; i < size; i += 1 << 24) device.queue.writeBuffer(plan, 4 * (w + i), memory.buffer, p + 4 * i, 4 * Math.min(1 << 24, size - i)); });
  put(cell, cellsAt, 4 * cells);
  const kinds = words(a[5], a[6]), counts = [0, 0, 0, 0, 0, 0], first = new Uint32Array(8);
  for (let k = 0; k < kinds.length; k += 11) counts[kinds[k + 4]] += kinds[k + 2];
  for (let c = 1; c < 6; ++c) first[c] = first[c - 1] + counts[c - 1];
  device.queue.writeBuffer(firsts, 0, first);
  for (let c = 0; c < 6; ++c) device.queue.writeBuffer(sizes, LINE * c, new Uint32Array([c, first[c]]));
  const whole = (b, size) => ({ buffer: b, ...(size && { size }) });
  const main = device.createBindGroup({ layout: pipes.main, entries: [whole(steps, 192), whole(sizes, 16), ...[plan, cell, node, slot, mark, list, firsts].map((b) => whole(b))].map((resource, binding) => ({ binding, resource })) });
  const of = (b) => device.createBindGroup({ layout: pipes.other, entries: [{ binding: 0, resource: { buffer: b } }] });
  groups = { buffers, main, args: of(args), back: of(back), steps, read, lists: list, argsBuffer: args, backBuffer: back, node, mark, counts, nodes, driven, blocks, total, watched, pins, slots, offsets, sweep: 1,
    place: { v: 0, l0: 1, l1: 2, l2: 3, next: 4, q0: 5, q1: 6, own: 7, seen: 8, slope_g: 9, slope_c: 10 } };
}
const ORDER = ['kinds', 'kind_of', 'elements', 'tables', 'values', 'pins', 'fan_at', 'slot_of', 'watch'];

// The numbers of sweep `sweep` of the step at `p` (struct Step, 15 words), at line k of the uniforms
function line(out, k, p, sweep) {
  const g = groups, w = new Uint32Array(out, LINE * k, 46);
  w.set(words(p, 15));
  w.set([sweep, g.blocks, g.total, g.watched, ...ORDER.map((n) => g.offsets[n]), g.slots, ...['v', 'l0', 'l1', 'l2', 'next', 'q0', 'q1', 'own', 'seen', 'slope_g', 'slope_c'].map((n) => g.total * g.place[n]), g.total, 2 * g.total, 3 * g.total, 16], 15);
}
function pass(p, lines, work) {
  const g = groups, uniforms = new ArrayBuffer(LINE * lines.length);
  lines.forEach((sweep, k) => line(uniforms, k, p, sweep));
  device.queue.writeBuffer(g.steps, 0, uniforms);
  const e = device.createCommandEncoder(), c = e.beginComputePass();
  const over = (pipe, n, per, k = 0, group) => { c.setPipeline(pipe); c.setBindGroup(0, g.main, [LINE * k, 0]); if (group) c.setBindGroup(1, group); if (n) c.dispatchWorkgroups(Math.ceil(n / per)); };
  const listed = (pipe, k) => { for (let z = 0; z < 6; ++z) if (g.counts[z]) { c.setPipeline(pipe(z)); c.setBindGroup(0, g.main, [LINE * k, LINE * z]); c.dispatchWorkgroupsIndirect(g.argsBuffer, 12 * z); } };
  const sweep = (k) => { over(pipes.wake, g.blocks, 64, k); over(pipes.share, 1, 1, k, g.args); listed((z) => pipes.solve[z], k); listed(() => pipes.commit, k); };
  const charged = () => { over(pipes.solved_ones, g.blocks, 64); over(pipes.share, 1, 1, 0, g.args); listed((z) => pipes.charge[z], 0); over(pipes.settle, g.nodes, 256); };
  work({ over, sweep, charged });
  c.end();
  return e;
}
async function numbers(e) {  // what a sweep leaves: who is awake, the error, the watched nodes
  const g = groups;
  e.copyBufferToBuffer(g.lists, 0, g.read, 0, 32);
  if (g.watched) e.copyBufferToBuffer(g.backBuffer, 0, g.read, 64, 4 * g.watched);
  device.queue.submit([e.finish()]);
  await g.read.mapAsync(1);
  const got = g.read.getMappedRange(), head = new Uint32Array(got, 0, 8), awake = head.slice(0, 6).reduce((x, y) => x + y, 0), error = new Float32Array(got, 24, 1)[0];
  const seen = new Float32Array(got, 64, g.watched).slice();
  g.read.unmap();
  return [awake, error, seen];
}
const turn = (a, b) => { const p = groups.place; [p[a], p[b]] = [p[b], p[a]]; };

const commands = {
  async 1(a) { device.pushErrorScope('out-of-memory'); device.pushErrorScope('validation'); load(a); const bad = await device.popErrorScope() ?? await device.popErrorScope(); if (bad) throw new Error(bad.message); },
  async 2([voltages, step]) {  // every node at these, as the last point and those before it
    const g = groups, v = floats(voltages, g.total).slice();
    for (const n of ['v', 'l0', 'l1', 'l2', 'next']) device.queue.writeBuffer(g.node, 4 * g.total * g.place[n], v);
    device.queue.writeBuffer(g.node, 4 * g.total * g.place.seen, new Float32Array(g.total).fill(1e30));
    device.queue.writeBuffer(g.mark, 0, new Uint32Array(g.total).fill(g.sweep));
    const now = ++g.sweep;
    device.queue.submit([pass(step, [now], (w) => { w.sweep(0); w.charged(); }).finish()]);
    turn('q0', 'q1');
    device.queue.submit([pass(step, [now], (w) => w.charged()).finish()]);  // (the charge before is the same)
  },
  async 3([step, driven, sweeps], out) {
    const g = groups, lines = [];
    if (driven) { device.queue.writeBuffer(g.node, 4 * (g.total * g.place.v + g.nodes), floats(driven, g.driven).slice()); lines.push(++g.sweep); }
    for (let k = 0; k < sweeps; ++k) lines.push(++g.sweep);
    lines.push(g.sweep + 1);
    device.queue.writeBuffer(g.lists, 24, new Uint32Array(1));
    const e = pass(step, lines, ({ over, sweep }) => {
      if (driven) over(pipes.begin, g.total, 256);
      for (let k = driven ? 1 : 0; k < lines.length - 1; ++k) sweep(k);
      over(pipes.wake, g.blocks, 64, lines.length - 1);  // who would be awake in another one
      over(pipes.errors, g.nodes, 256);
      over(pipes.read_back, g.watched, 256, 0, g.back);
    });
    const [awake, error, seen] = await numbers(e);
    device.queue.writeBuffer(g.lists, 0, new Uint32Array(6));
    out[0] = awake; new Float32Array(out.buffer, out.byteOffset + 4, 1)[0] = error;
    floats(out[2], g.watched).set(seen);
  },
  async 4([step]) { device.queue.submit([pass(step, [groups.sweep], ({ over, charged }) => { charged(); over(pipes.keep, groups.total, 256); }).finish()]); turn('q0', 'q1'); const p = groups.place; [p.l0, p.l1, p.l2] = [p.l2, p.l0, p.l1]; },
  async 5() { for (const b of groups?.buffers ?? []) b.destroy(); groups = null; },
};

// The mailbox: [0] what to do (0: nothing), [1] whether there is a GPU, [2] how it went (1 well), [3] .. what it is about, [40] .. what it gives, [48] .. why not
onmessage = async ({ data }) => {
  memory = data.memory; at = data.at;
  const why = await start().catch((e) => e.message), box = () => new Int32Array(memory.buffer, at, 128);
  const say = (text) => { const b = new TextEncoder().encode(text).subarray(0, 300), to = new Uint8Array(memory.buffer, at + 192, 304); to.fill(0); to.set(b); };
  if (why) say(why);
  box()[1] = why ? 0 : 1;
  postMessage({ gpu: !why, why });
  for (;;) {
    const b = box();
    if (Atomics.load(b, 0) === 0) { const w = Atomics.waitAsync ? Atomics.waitAsync(b, 0, 0) : null; if (w) { if (w.async) await w.value; } else await new Promise((f) => setTimeout(f, 1)); continue; }
    const what = Atomics.load(b, 0);
    let ok = 1;
    try { if (!device) throw new Error('the GPU was lost'); await commands[what](words(at + 12, 37).slice(), words(at + 160, 8)); } catch (e) { ok = 0; say(String(e.message ?? e)); }
    const now = box();
    now[2] = ok;
    Atomics.store(now, 0, 0);
    Atomics.notify(now, 0);
  }
};
