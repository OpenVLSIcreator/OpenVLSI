// A netlist of Yosys's simple gates, and IHP's memories of one port, run gate by gate. Two values, no delays: what a design does from one clock edge to the next.
const KINDS = ['$_BUF_', '$_NOT_', '$_AND_', '$_NAND_', '$_OR_', '$_NOR_', '$_XOR_', '$_XNOR_', '$_ANDNOT_', '$_ORNOT_', '$_MUX_', '$_NMUX_'];

export class Gates {
  constructor({ ports, cells, netnames }) {
    this.ports = ports; let most = 1;
    const at = (b) => { const n = b === '1' ? 1 : typeof b === 'number' ? b : 0; if (n > most) most = n; return n; };  // (Yosys's own numbers start at 2; 0 and 1 are the two levels)
    for (const { bits } of [...Object.values(ports), ...Object.values(netnames)]) bits.forEach(at);
    const gates = [], from = new Map(); this.flops = []; this.rams = [];
    for (const [name, { type, connections: c }] of Object.entries(cells)) {
      const ram = /^RM_IHPSG13_1P_(\d+)x(\d+)_/.exec(type);
      if (ram) { const pins = (p) => (c[`A_${p}`] ?? []).map(at); this.rams.push({ c: pins('CLK')[0], on: [...pins('MEN'), ...pins('WEN'), ...pins('REN'), ...pins('ADDR'), ...pins('DIN'), ...pins('BM')], address: pins('ADDR').length, width: +ram[2], q: pins('DOUT'), held: new Uint8Array(ram[1] * ram[2]), was: 1, next: [] }); continue; }
      const kind = KINDS.indexOf(type), flop = /^\$_DFF_P(?:P([01]))?_$/.exec(type);
      if (kind >= 0) { const g = { kind, a: at(c.A[0]), b: at(c.B?.[0]), s: at(c.S?.[0]), y: at(c.Y[0]), name }; gates.push(g); from.set(g.y, g); }
      else if (flop) this.flops.push({ c: at(c.C[0]), d: at(c.D[0]), q: at(c.Q[0]), r: flop[1] === undefined ? 0 : at(c.R[0]), to: +(flop[1] ?? 0), was: 1, next: 0 });
      else if (type === '$_DLATCH_P_') this.flops.push({ latch: true, c: at(c.E[0]), d: at(c.D[0]), q: at(c.Q[0]), r: 0 });
      else if (!/^\$(scopeinfo|print|check)$/.test(type)) throw new Error(`${name} is a ${type}, which this does not run`);
    }
    // Each gate after those that feed it
    const order = [], state = new Map();
    for (const first of gates) {
      const way = [first];
      while (way.length) {
        const g = way.at(-1);
        if (state.get(g) === 2) { way.pop(); continue; }
        if (state.get(g) === 1) { state.set(g, 2); order.push(g); way.pop(); continue; }
        state.set(g, 1);
        for (const n of [g.a, g.b, g.s]) { const up = from.get(n); if (!up || state.get(up) === 2) continue; if (state.get(up) === 1) throw new Error('some of its gates feed each other in a circle, with no flip-flop between'); way.push(up); }
      }
    }
    this.v = new Uint8Array(most + 1); this.v[1] = 1;
    this.size = gates.length; this.kind = Uint8Array.from(order, (g) => g.kind); this.wires = new Int32Array(order.length * 4);
    order.forEach((g, k) => this.wires.set([g.a, g.b, g.s, g.y], k * 4));
    const inits = new Map();
    for (const { bits, attributes } of Object.values(netnames)) if (attributes?.init) [...attributes.init].reverse().forEach((b, k) => { if (b === '1') inits.set(bits[k], 1); });
    for (const f of this.flops) this.v[f.q] = inits.get(f.q) ?? 0;
    const held = new Set(this.flops.map((f) => f.q));
    this.registers = Object.entries(netnames).filter(([, n]) => !n.hide_name && n.bits.some((b) => held.has(b))).map(([name, n]) => ({ name, bits: n.bits }));
    this.settle();
  }
  flow() {
    const { v, kind, wires: w } = this;
    for (let k = 0, i = 0; k < kind.length; ++k, i += 4) {
      const a = v[w[i]], b = v[w[i + 1]]; let y;
      switch (kind[k]) {
        case 0: y = a; break; case 1: y = a ^ 1; break; case 2: y = a & b; break; case 3: y = (a & b) ^ 1; break; case 4: y = a | b; break; case 5: y = (a | b) ^ 1; break;
        case 6: y = a ^ b; break; case 7: y = a ^ b ^ 1; break; case 8: y = a & (b ^ 1); break; case 9: y = a | (b ^ 1); break; case 10: y = v[w[i + 2]] ? b : a; break; default: y = (v[w[i + 2]] ? b : a) ^ 1;
      }
      v[w[i + 3]] = y;
    }
  }
  // Until nothing moves: a flip-flop takes what its input was before its clock rose, and one may be another's clock
  settle() {
    const { v, flops, rams } = this;
    for (let round = 0; round < 64; ++round) {
      this.flow();
      let moved = false;
      for (const f of flops) {
        const now = f.latch ? (v[f.c] ? v[f.d] : v[f.q]) : f.r && v[f.r] ? f.to : v[f.c] && !f.was ? f.next : v[f.q];
        f.was = v[f.c]; f.now = now;
      }
      for (const f of flops) { if (v[f.q] !== f.now) { v[f.q] = f.now; moved = true; } }
      for (const r of rams) { const rises = v[r.c] && !r.was; r.was = v[r.c]; if (rises && this.recall(r)) moved = true; }
      if (!moved) { for (const f of flops) f.next = v[f.d]; for (const r of rams) r.next = r.on.map((n) => v[n]); return; }
    }
    throw new Error('it does not come to rest');
  }
  // A memory at its clock's edge, by what its pins were before it: a write changes the bits its mask says, a read shows after the edge. Whether its output moved
  recall({ next: [on, write, read, ...rest], address, width, held, q }) {
    if (!on) return false;
    let at = 0, moved = false; for (let k = address - 1; k >= 0; --k) at = at * 2 + rest[k];
    at *= width;
    if (write) for (let k = 0; k < width; ++k) if (rest[address + width + k]) held[at + k] = rest[address + k];
    if (read) q.forEach((n, k) => { const b = held[at + k] ?? 0; if (n > 1 && this.v[n] !== b) { this.v[n] = b; moved = true; } });
    return moved;
  }
  set(port, value) { let n = BigInt(value); for (const b of this.ports[port].bits) { if (b > 1) this.v[b] = Number(n & 1n); n >>= 1n; } }
  read(bits) { let n = 0n; for (let k = bits.length - 1; k >= 0; --k) n = n << 1n | BigInt(typeof bits[k] === 'number' ? this.v[bits[k]] : bits[k] === '1' ? 1 : 0); return n; }
  small(bits) { let n = 0; for (let k = bits.length - 1; k >= 0; --k) n = n * 2 + (typeof bits[k] === 'number' ? this.v[bits[k]] : +(bits[k] === '1')); return n; }  // (the same, for 32 bits at most, and fast)
  get(port) { return this.read(this.ports[port].bits); }
  tick(clock) { this.set(clock, 0); this.settle(); this.set(clock, 1); this.settle(); }
}
