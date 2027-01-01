// TreeSPICE's fast transient on the browser's GPU: acutesim_engine/solvers/fast_kernel.h in WGSL, line by line where the two languages allow. gpu-worker.js
// drives it. NODES and PINS are the sizes a block is compiled for.
struct Step {
  a0: f32, a1: f32, a2: f32, gmin: f32, limit: f32, c0: f32, c1: f32, c2: f32, err_scale: f32, eps: f32, nodes: u32, all: u32, id: u32, still: u32, line: f32,
  sweep: u32, blocks: u32, total: u32, watched: u32,
  kinds: u32, kind_of: u32, elements: u32, tables: u32, values: u32, pins: u32, fan_at: u32, slot_of: u32, watch: u32, next_slots: u32,  // where each list starts in `plan` (the last: in `slots`)
  v: u32, l0: u32, l1: u32, l2: u32, next: u32, q0: u32, q1: u32, own: u32, seen: u32, slope_g: u32, slope_c: u32,                     // and each of the nodes' in `nodes`
  pulled: u32, solved: u32, changed: u32, list: u32,                                                                                 // in `marks` (moved is at 0), in `lists`
}
struct Size { size: u32, first: u32 }  // the blocks of one size: where their list starts
@group(0) @binding(0) var<uniform> s: Step;
@group(0) @binding(1) var<uniform> z: Size;
@group(0) @binding(2) var<storage, read> plan: array<u32>;
@group(0) @binding(3) var<storage, read> cells: array<vec4f>;
@group(0) @binding(4) var<storage, read_write> nodes: array<f32>;
@group(0) @binding(5) var<storage, read_write> slots: array<vec4f>;
@group(0) @binding(6) var<storage, read_write> marks: array<atomic<u32>>;
@group(0) @binding(7) var<storage, read_write> lists: array<atomic<u32>>;  // blocks by size: 0..5 found, 6 the error, 8..13 listed; from s.list the lists
@group(1) @binding(0) var<storage, read_write> other: array<u32>;          // the indirect dispatches, or the nodes read back

const N = NODES;
const P = PINS;
const FIXED = 0x80000000u;
struct Kind { n: u32, p: u32, count: u32, first: u32, size: u32, at: u32, elements: u32, nodes: u32, pins: u32, values: u32, each: u32 }
fn kind_at(block: u32) -> Kind {
  let k = s.kinds + 11u * plan[s.kind_of + block];
  return Kind(plan[k], plan[k + 1u], plan[k + 2u], plan[k + 3u], plan[k + 4u], plan[k + 5u], plan[k + 6u], plan[k + 7u], plan[k + 8u], plan[k + 9u], plan[k + 10u]);
}
fn strange(x: f32) -> bool { return (bitcast<u32>(x) & 0x7fffffffu) >= 0x7f800000u; }  // NaN or infinite, which comparisons in WGSL may not tell

var<private> x: array<f32, N + P>;
var<private> own: array<f32, N>;
var<private> cap: array<f32, N>;
var<private> J: array<f32, N * (N + 1)>;
var<private> pin: array<vec4f, P>;
// a transistor's currents and charges into d, g, s, and their slopes
var<private> fi: vec4f; var<private> fq: vec4f;
var<private> gi: array<vec4f, 3>; var<private> gq: array<vec4f, 3>;  // by d, g, s
fn fet(t: u32, vd: f32, vg: f32, vs: f32) {
  let lo = bitcast<f32>(plan[t]); let inv = bitcast<f32>(plan[t + 1u]); let n = plan[t + 2u];
  let top = f32(n) - 1.001;
  var d = vec3f(vd - lo, vg - lo, vs - lo) * inv;
  let c = vec3u(clamp(d, vec3f(0.0), vec3f(top)));
  d -= vec3f(c);
  let o = plan[t + 3u] + 2u * ((c.x * n + c.y) * n + c.z); let dy = 2u * n; let dx = 2u * n * n;
  for (var k = 0u; k < 2u; k++) {
    let p00 = cells[o + k]; let p01 = cells[o + 2u + k]; let p10 = cells[o + dy + k]; let p11 = cells[o + dy + 2u + k];
    let q00 = cells[o + dx + k]; let q01 = cells[o + dx + 2u + k]; let q10 = cells[o + dx + dy + k]; let q11 = cells[o + dx + dy + 2u + k];
    let s00 = p01 - p00; let s01 = p11 - p10; let s10 = q01 - q00; let s11 = q11 - q10;
    let v00 = p00 + s00 * d.z; let v01 = p10 + s01 * d.z; let v10 = q00 + s10 * d.z; let v11 = q10 + s11 * d.z;
    let g0 = v01 - v00; let g1 = v11 - v10;
    let w0 = v00 + g0 * d.y; let w1 = v10 + g1 * d.y;
    let e0 = s00 + (s01 - s00) * d.y; let e1 = s10 + (s11 - s10) * d.y;
    let value = w0 + (w1 - w0) * d.x; let sd = (w1 - w0) * inv; let sg = (g0 + (g1 - g0) * d.x) * inv; let ss = (e0 + (e1 - e0) * d.x) * inv;
    if (k == 0u) { fi = value; gi[0] = sd; gi[1] = sg; gi[2] = ss; } else { fq = value; gq[0] = sd; gq[1] = sg; gq[2] = ss; }
  }
}
fn draw(k: Kind, b: u32, wi: f32, wq: f32, slopes: bool) {
  let n = k.n; let w = n + 1u;
  for (var r = 0u; r < n; r++) { own[r] = 0.0; cap[r] = 0.0; }
  for (var r = 0u; r < n * w; r++) { J[r] = 0.0; }
  for (var r = 0u; r < k.p; r++) { pin[r] = vec4f(0.0); }
  for (var e = 0u; e < k.elements; e++) {
    let el = s.elements + 7u * (k.at + e);
    let what = plan[el];
    let terms = select(2u, 4u, what == 0u || what == 3u);
    var u: array<f32, 4>; var ref_: array<u32, 4>;
    var I: array<f32, 4>; var Q: array<f32, 4>; var GI: array<vec4f, 4>; var GQ: array<vec4f, 4>;  // GI[t][c]: terminal t's current by c's voltage
    for (var t = 0u; t < terms; t++) { let r = plan[el + 2u + t]; ref_[t] = r; if ((r & FIXED) != 0u) { u[t] = nodes[s.v + (r & 0x7fffffffu)]; } else { u[t] = x[r]; } }
    if (what == 0u) {
      fet(s.tables + 4u * plan[el + 1u], u[0] - u[3], u[1] - u[3], u[2] - u[3]);
      let times = bitcast<f32>(plan[el + 6u]);
      for (var t = 0u; t < 3u; t++) {
        I[t] = fi[t] * times; Q[t] = fq[t] * times;
        GI[t] = vec4f(gi[0][t], gi[1][t], gi[2][t], -(gi[0][t] + gi[1][t] + gi[2][t])) * times;
        GQ[t] = vec4f(gq[0][t], gq[1][t], gq[2][t], -(gq[0][t] + gq[1][t] + gq[2][t])) * times;
      }
      I[3] = -(I[0] + I[1] + I[2]); Q[3] = -(Q[0] + Q[1] + Q[2]);
      GI[3] = -(GI[0] + GI[1] + GI[2]); GQ[3] = -(GQ[0] + GQ[1] + GQ[2]);
    } else if (what == 3u) {  // a current by a voltage elsewhere
      let c = bitcast<f32>(plan[s.values + k.values + b * k.each + plan[el + 1u]]);
      I[0] = c * (u[2] - u[3]); I[1] = -I[0];
      GI[0] = vec4f(0.0, 0.0, c, -c); GI[1] = -GI[0];
    } else {
      let c = bitcast<f32>(plan[s.values + k.values + b * k.each + plan[el + 1u]]);
      let i = select(0.0, c, what == 1u); let q = c - i; let dv = u[0] - u[1];
      I[0] = i * dv; I[1] = -I[0]; Q[0] = q * dv; Q[1] = -Q[0];
      GI[0] = vec4f(i, -i, 0.0, 0.0); GI[1] = -GI[0]; GQ[0] = vec4f(q, -q, 0.0, 0.0); GQ[1] = -GQ[0];
    }
    for (var t = 0u; t < terms; t++) {
      let r = ref_[t];
      if ((r & FIXED) != 0u) { continue; }
      if (r < n) {
        own[r] += wi * I[t] + wq * Q[t];
        if (slopes) { for (var c = 0u; c < terms; c++) { if (ref_[c] < n) { J[r * w + ref_[c]] += wi * GI[t][c] + wq * GQ[t][c]; if (ref_[c] == r) { cap[r] += GQ[t][c]; } } } }
      } else if (slopes) {
        var o = vec4f(I[t], Q[t], 0.0, 0.0);
        for (var c = 0u; c < terms; c++) { if (ref_[c] == r) { o.z += GI[t][c]; o.w += GQ[t][c]; } }
        pin[r - n] += o;
      }
    }
  }
}
fn load(k: Kind, b: u32) {
  for (var r = 0u; r < k.n; r++) { x[r] = nodes[s.v + k.nodes + b * k.n + r]; }
  for (var r = 0u; r < k.p; r++) { x[k.n + r] = nodes[s.v + plan[s.pins + k.pins + b * k.p + r]]; }
}
fn listed(i: u32) -> u32 { return select(0xffffffffu, atomicLoad(&lists[s.list + z.first + i]), i < atomicLoad(&lists[8u + z.size])); }

@compute @workgroup_size(32) fn solve(@builtin(global_invocation_id) id: vec3u) {
  let block = listed(id.x);
  if (block == 0xffffffffu) { return; }
  let k = kind_at(block); let n = k.n; let w = n + 1u; let b = block - k.first; let base = k.nodes + b * n; let pins = k.pins + b * k.p;
  load(k, b);
  draw(k, b, 1.0, s.a0, true);
  for (var r = 0u; r < n; r++) {
    let g = base + r;
    var at_ = own[r] + s.a1 * nodes[s.q0 + g] + s.a2 * nodes[s.q1 + g] + s.gmin * x[r]; var slope = s.gmin;
    for (var j = plan[s.fan_at + g]; j < plan[s.fan_at + g + 1u]; j++) {
      let o = slots[j]; let d = o.z + s.a0 * o.w;
      at_ += o.x + s.a0 * o.y + d * x[r]; slope += d; cap[r] += o.w;
    }
    J[r * w + r] += slope;
    J[r * w + n] = -at_;
    nodes[s.own + g] = J[r * w + r]; nodes[s.slope_c + g] = cap[r];
  }
  for (var c = 0u; c < n; c++) {
    let d = 1.0 / J[c * w + c];
    for (var r = c + 1u; r < n; r++) { let f = J[r * w + c] * d; if (f != 0.0) { for (var j = c + 1u; j <= n; j++) { J[r * w + j] -= f * J[c * w + j]; } } }
  }
  for (var c = n; c > 0u; c--) {
    let r = c - 1u;
    var y = J[r * w + n];
    for (var j = c; j < n; j++) { y -= J[r * w + j] * own[j]; }
    own[r] = y / J[r * w + r];
  }
  for (var r = 0u; r < n; r++) { let d = own[r]; nodes[s.next + base + r] = x[r] + select(clamp(d, -s.limit, s.limit), s.limit, strange(d)); }
  var bits = 0u;
  for (var r = 0u; r < k.p; r++) {
    let g = plan[s.pins + pins + r];
    if (g >= s.nodes) { continue; }
    var o = pin[r]; let v = x[n + r];
    o.x -= o.z * v; o.y -= o.w * v;
    let d = o - slots[plan[s.slot_of + pins + r]];
    let share_ = f32(plan[s.fan_at + g + 1u] - plan[s.fan_at + g]) + 1.0;
    if (s.still != 0u || abs(d.x + s.a0 * d.y + (d.z + s.a0 * d.w) * v) * share_ > s.eps * nodes[s.slope_g + g]) { bits |= 1u << r; slots[s.next_slots + pins + r] = o; }
  }
  atomicStore(&marks[s.changed + block], bits);
}
@compute @workgroup_size(32) fn commit(@builtin(global_invocation_id) id: vec3u) {
  let block = listed(id.x);
  if (block == 0xffffffffu) { return; }
  let k = kind_at(block); let b = block - k.first;
  for (var r = 0u; r < k.n; r++) {
    let g = k.nodes + b * k.n + r;
    atomicStore(&marks[s.solved + g], s.id);
    nodes[s.slope_g + g] = nodes[s.own + g];
    if (s.still != 0u) { continue; }
    let v = nodes[s.next + g];
    nodes[s.v + g] = v;
    if (abs(v - nodes[s.seen + g]) > s.eps) { nodes[s.seen + g] = v; atomicStore(&marks[g], s.sweep); }
  }
  let bits = atomicLoad(&marks[s.changed + block]);
  for (var r = 0u; r < k.p; r++) { if ((bits & (1u << r)) != 0u) { let i = k.pins + b * k.p + r; slots[plan[s.slot_of + i]] = slots[s.next_slots + i]; atomicStore(&marks[s.pulled + plan[s.pins + i]], s.sweep); } }
}
@compute @workgroup_size(32) fn charge(@builtin(global_invocation_id) id: vec3u) {
  let block = listed(id.x);
  if (block == 0xffffffffu) { return; }
  let k = kind_at(block); let b = block - k.first;
  load(k, b);
  draw(k, b, 0.0, 1.0, false);
  for (var r = 0u; r < k.n; r++) { nodes[s.own + k.nodes + b * k.n + r] = own[r]; }
}

// The blocks with something to do, listed by size. A workgroup's go in together and in order: neighbours stay neighbours.
var<workgroup> mine: array<u32, 64>;  // 1 + the size of each that goes in
var<workgroup> starts: array<u32, 6>;
fn add(me: u32, block: u32, yes: bool, size: u32) {
  mine[me] = select(0u, 1u + size, yes);
  workgroupBarrier();
  if (me == 0u) {
    var n: array<u32, 6>;
    for (var i = 0u; i < 64u; i++) { if (mine[i] != 0u) { n[mine[i] - 1u]++; } }
    for (var c = 0u; c < 6u; c++) { if (n[c] != 0u) { starts[c] = atomicAdd(&lists[c], n[c]); } }
  }
  workgroupBarrier();
  if (!yes) { return; }
  var before = 0u;
  for (var i = 0u; i < me; i++) { if (mine[i] == 1u + size) { before++; } }
  atomicStore(&lists[s.list + firsts(size) + starts[size] + before], block);
}
@group(0) @binding(8) var<uniform> first_of: array<vec4u, 2>;
fn firsts(size: u32) -> u32 { return first_of[size / 4u][size % 4u]; }
fn wakes(k: Kind, block: u32) -> bool {
  let b = block - k.first; let was = s.sweep - 1u;
  for (var r = 0u; r < k.n; r++) { let g = k.nodes + b * k.n + r; if (atomicLoad(&marks[g]) == was || atomicLoad(&marks[s.pulled + g]) == was) { return true; } }
  for (var r = 0u; r < k.p; r++) { if (atomicLoad(&marks[plan[s.pins + k.pins + b * k.p + r]]) == was) { return true; } }
  return false;
}
@compute @workgroup_size(64) fn wake(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) me: u32) {
  let real = id.x < s.blocks; let k = kind_at(select(0u, id.x, real));
  add(me, id.x, real && wakes(k, select(0u, id.x, real)), k.size);
}
@compute @workgroup_size(64) fn solved_ones(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) me: u32) {
  let real = id.x < s.blocks; let block = select(0u, id.x, real); let k = kind_at(block);
  add(me, id.x, real && k.n != 0u && atomicLoad(&marks[s.solved + k.nodes + (block - k.first) * k.n]) == s.id, k.size);
}
@compute @workgroup_size(1) fn share() {
  for (var c = 0u; c < 6u; c++) {
    let n = atomicExchange(&lists[c], 0u);
    atomicStore(&lists[8u + c], n);
    other[3u * c] = (n + 31u) / 32u; other[3u * c + 1u] = 1u; other[3u * c + 2u] = 1u;
  }
}

fn straight(i: u32) -> f32 { return nodes[s.l0 + i] + s.line * (nodes[s.l0 + i] - nodes[s.l1 + i]); }
fn bend(i: u32) -> f32 { return s.c0 * nodes[s.l0 + i] + s.c1 * nodes[s.l1 + i] + s.c2 * nodes[s.l2 + i] - straight(i); }
fn guess(i: u32) -> f32 { let b = bend(i); return straight(i) + select(0.0, b, abs(b) > 2.0 * s.eps); }
@compute @workgroup_size(256) fn begin(@builtin(global_invocation_id) id: vec3u) {
  let i = id.x;
  if (i >= s.total) { return; }
  let free_ = i < s.nodes;
  let v = select(nodes[s.v + i], guess(i), free_);
  nodes[s.v + i] = v;
  if (s.all != 0u || abs(v - nodes[s.seen + i]) > s.eps) { nodes[s.seen + i] = v; atomicStore(&marks[i], s.sweep); }
  else if (free_ && abs(nodes[s.q0 + i] - nodes[s.q1 + i] - nodes[s.slope_c + i] * (nodes[s.l0 + i] - nodes[s.l1 + i])) > s.eps * nodes[s.slope_c + i]) { atomicStore(&marks[s.pulled + i], s.sweep); }
  else if (free_ && atomicLoad(&marks[s.solved + i]) + 1u == s.id && abs(bend(i)) > 0.004 * s.eps) { atomicStore(&marks[s.pulled + i], s.sweep); }
}
var<workgroup> worst: atomic<u32>;
@compute @workgroup_size(256) fn errors(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) me: u32) {
  if (id.x < s.nodes) { atomicMax(&worst, bitcast<u32>(abs(nodes[s.v + id.x] - guess(id.x)))); }
  workgroupBarrier();
  if (me == 0u) { atomicMax(&lists[6], atomicLoad(&worst)); }
}
@compute @workgroup_size(256) fn settle(@builtin(global_invocation_id) id: vec3u) {
  let g = id.x;
  if (g >= s.nodes) { return; }
  let v = nodes[s.v + g];
  var q = nodes[s.q0 + g] + nodes[s.slope_c + g] * (v - nodes[s.l0 + g]);
  if (atomicLoad(&marks[s.solved + g]) == s.id) {
    q = nodes[s.own + g];
    for (var j = plan[s.fan_at + g]; j < plan[s.fan_at + g + 1u]; j++) { let o = slots[j]; q += o.y + o.w * v; }
  }
  nodes[s.q1 + g] = q;
}
@compute @workgroup_size(256) fn keep(@builtin(global_invocation_id) id: vec3u) { if (id.x < s.total) { nodes[s.l2 + id.x] = nodes[s.v + id.x]; } }
@compute @workgroup_size(256) fn read_back(@builtin(global_invocation_id) id: vec3u) { if (id.x < s.watched) { other[id.x] = bitcast<u32>(nodes[s.v + plan[s.watch + id.x]]); } }
