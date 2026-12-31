# OpenVLSI in a browser

`/studio` is the desktop app's engine in a web page: the design database, the schematic and layout code, the process kits and TreeSPICE, compiled from the same C++ into one WebAssembly module. The page is a new interface on the same commands. Nothing is sent to a server, and a project stays in the browser it was made in.

## How it fits together

| Part | What it is |
|---|---|
| `web/core/` | The module, `openvlsi_core.wasm`: `bridge.cpp` takes a command's name and JSON, as `openvlsi-mcp` does, and gives what the editors draw, from `app/scene` and `layout/flatten` |
| `flow/subprocess_web.cpp` | A page starts no programs. TreeSPICE runs inside the module; anything else is refused with what to do instead |
| `web/studio/core-worker.js` | Owns the module, in a worker. The project is the folder `/work` in its memory; every change is written through to the browser's private storage (OPFS) |
| `web/studio/` | The interface, plain modules with no build step: `main` (window, navigator, command palette), `schematic`, `layout` (WebGL 2), `simulate`, `waves`, `rtl` |

Any command can be run from **Find a command** (⌘K): its form is made from its own schema, so a command added to the desktop app is in the browser too.

## Building and testing

Needs Qt for WebAssembly, multi-threaded, with the Emscripten it was built with (6.9.3 and 3.1.70), and Emscripten's SQLite port.

```bash
sh web/core/build.sh            # builds the module, checks it in node, puts it in web/engine
node web/serve.mjs              # the site as Vercel serves it, http://localhost:4173/studio
node web/studio/check.mjs       # the whole page in a real Chrome, by keys and clicks
```

The page needs the headers in `web/vercel.json` (`Cross-Origin-Opener-Policy`, `Cross-Origin-Embedder-Policy`): browsers give threads to isolated pages only.

## Projects

**Project > Export** saves everything as a `.zip`; **Open a project file** reads one. The libraries in it are the desktop's own `.oalib` files, so a project goes either way: unpack it and open `openvlsi.libs` in the desktop app, or zip a desktop workspace and open it here.

A project open in a second tab is worked on in that tab's memory alone, and the page says so: two tabs writing one project would lose work.

## What is not here yet

- **Design rules and LVS** by a process's own deck: they run in KLayout, a separate program. A layout's connections are checked here (`layout_connectivity`).
- **Transistor models** of the open processes: they are Verilog-A compiled to native code. Ideal parts, sources and TreeSPICE's built-in models simulate.
- **Place and route** (OpenROAD). Verilog is synthesized by Yosys in the page.
- A simulation cannot be stopped once it runs, and they run one at a time.
