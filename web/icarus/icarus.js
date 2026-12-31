// Icarus Verilog's programs (build.sh) for whoever has their files: the engine's worker (core-worker.js) or node (check.mjs). fs: the files they read and write,
// an Emscripten FS; programs: {iverilog, ivlpp, ivl, vvp}, each {create, module}; includes: {name: text}. Gives run(name, args, dir), which returns {code, said}
/* exported icarusOn */
function icarusOn(fs, programs, includes = {}, stopped = () => false) {
  fs.mkdirTree('/tools/ivl/include');
  for (const [f, text] of Object.entries(includes)) fs.writeFile(`/tools/ivl/include/${f}`, text);
  // What Icarus looks for beside its programs: that a library is there, and which one its target is
  for (const l of ['system', 'v2005_math', 'va_math', 'v2009', 'vhdl_sys', 'vhdl_textio']) fs.writeFile(`/tools/ivl/${l}.vpi`, 'in the program\n');
  fs.writeFile('/tools/ivl/vvp.tgt', 'in the program\n');
  fs.writeFile('/tools/ivl/vvp.conf', 'functor:cprop\nfunctor:nodangle\nflag:DLL=vvp.tgt\n');
  fs.writeFile('/tools/ivl/vvp-s.conf', 'functor:synth2\nfunctor:synth\nfunctor:syn-rules\nfunctor:cprop\nfunctor:nodangle\nflag:DLL=vvp.tgt\n');
  for (const f of ['null.tgt', 'null.conf', 'null-s.conf']) fs.writeFile(`/tools/ivl/${f}`, 'flag:DLL=null.tgt\n');

  // One program, from start to end, in an instance of its own. given: the bytes it reads; out, err: hear the bytes it writes
  function start(name, args, dir, given, out, err) {
    const { create, module } = programs[name];
    let at = 0;
    const m = {
      thisProgram: name, stdin: () => (given && at < given.length ? given[at++] : null), stdout: (c) => c !== null && out.push(c & 255), stderr: (c) => c !== null && err.push(c & 255), stopped,
      shell: (line) => shell(line, m.FS.cwd(), out, err),
      instantiateWasm(imports, done) { const i = new WebAssembly.Instance(module, imports); done(i, module); return i.exports; },
    };
    create(m);
    for (const d of fs.readdir('/')) if (!['.', '..', 'dev', 'proc', 'home'].includes(d) && fs.isDir(fs.stat(`/${d}`).mode)) { m.FS.mkdirTree(`/${d}`); m.FS.mount(m.PROXYFS, { root: `/${d}`, fs }, `/${d}`); }
    m.FS.chdir(dir || '/tmp');
    try { return (m.callMain(args) ?? 0) & 255; } catch (e) { err.push(...new TextEncoder().encode(`${name}: ${e?.message ?? e}\n`)); return 134; }
  }
  // A line as Icarus writes them: programs with their words, some in "", joined by |, the last one's output to a file with >
  function shell(line, dir, out, err) {
    const parts = [[]];
    for (const [, quoted, bar, more, tail] of line.matchAll(/((?:[^\s|>"]|"[^"]*")+)|(\|)|(>)\s*("[^"]*"|\S+)/g)) {
      if (bar) parts.push([]);
      else if (more) parts.at(-1).to = tail.replaceAll('"', '');
      else parts.at(-1).push(quoted.replaceAll('"', ''));
    }
    let given = null, code = 0;
    parts.forEach((words, k) => {
      const last = k === parts.length - 1, said = last && !words.to ? out : [], name = words[0].split('/').pop();
      code = programs[name] ? start(name, words.slice(1), dir, given, said, err) : 127;
      if (words.to) fs.writeFile(words.to, new Uint8Array(said)); else if (!last) given = said;
    });
    return code;
  }
  return (name, args, dir) => { const said = [], code = start(name, args, dir, null, said, said); return { code, said: new TextDecoder().decode(new Uint8Array(said)) }; };
}
if (typeof module !== 'undefined') module.exports = { icarusOn };
