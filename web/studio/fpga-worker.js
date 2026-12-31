// From Verilog to an FPGA's bitstream, in a worker of its own: Yosys, nextpnr and the chip's packer, as YoWASP builds them for a page. Fetched when first
// asked for and kept by the browser; the versions are named, so that a design gives the same bitstream tomorrow.
const CDN = 'https://cdn.jsdelivr.net/npm/@yowasp';
const tools = {};
const tool = (name, version) => (tools[name] ??= import(`${CDN}/${name}@${version}/gen/bundle.js`));
const read = (f) => (typeof f === 'string' ? f : new TextDecoder().decode(f));

onmessage = async ({ data: { id, files, top, board, pins, mhz } }) => {
  let log = '', what = '';
  const step = (s) => { what = s; postMessage({ id, step: s }); };
  const hear = (b) => { if (b) log += read(b); };
  const run = async (f, args, given) => {
    log += `\n$ ${what}: ${args.join(' ')}\n`;
    return f(args, given, { stdout: hear, stderr: hear });
  };
  try {
    const ecp5 = board.family === 'ecp5', names = Object.keys(files).filter((f) => /\.s?v$/.test(f));
    step('Fetching Yosys');
    const { runYosys } = await tool('yosys', '0.72.1309');
    step('Synthesizing');
    const net = (await run(runYosys, ['-q', '-p', `read_verilog -sv ${names.join(' ')}; synth_${board.family} ${board.dsp ? '-dsp ' : ''}-top ${top} -json net.json`], files))['net.json'];  // (-q: what it says of ABC otherwise ends this build of it)
    step('Fetching nextpnr');
    const next = await tool(ecp5 ? 'nextpnr-ecp5' : 'nextpnr-ice40', '0.11.825');
    step('Placing and routing');
    const [there, text] = ecp5 ? ['pins.lpf', pins.map(([port, site]) => `LOCATE COMP "${port}" SITE "${site}";\nIOBUF PORT "${port}" IO_TYPE=LVCMOS33;\n`).join('')] : ['pins.pcf', pins.map(([port, site]) => `set_io ${port} ${site}\n`).join('')];
    const about = [`--${board.device}`, '--package', board.package, '--json', 'net.json', '--freq', String(mhz), '--report', 'report.json', '--write', 'placed.json', '--timing-allow-fail'];
    const out = await run(ecp5 ? next.runNextpnrEcp5 : next.runNextpnrIce40, ecp5 ? [...about, '--lpf', there, '--lpf-allow-unconstrained', '--textcfg', 'chip.txt'] : [...about, '--pcf', there, '--pcf-allow-unconstrained', '--asc', 'chip.txt'], { 'net.json': net, [there]: text });
    step('Packing the bitstream');
    const { 'chip.bin': bits } = await run(ecp5 ? next.runEcppack : next.runIcepack, ecp5 ? ['--compress', 'chip.txt', 'chip.bin'] : ['chip.txt', 'chip.bin'], { 'chip.txt': out['chip.txt'] });
    const cells = Object.entries(Object.values(JSON.parse(read(out['placed.json'])).modules)[0]?.cells ?? {}).flatMap(([name, c]) => {
      const at = /^X(\d+)\/Y(\d+)\/(.+)$/.exec(c.attributes?.NEXTPNR_BEL ?? '');
      return at ? [{ name, type: c.type, x: +at[1], y: +at[2], bel: at[3] }] : [];
    });
    postMessage({ id, ok: true, log, report: JSON.parse(read(out['report.json'])), cells, bits: bits instanceof Uint8Array ? bits : new TextEncoder().encode(bits) });
  } catch (e) {
    const why = log.split('\n').filter((l) => /^ERROR|error:/i.test(l)).pop() ?? String(e?.message ?? e);
    postMessage({ id, ok: false, log, why: `${what}: ${why}` });
  }
};
