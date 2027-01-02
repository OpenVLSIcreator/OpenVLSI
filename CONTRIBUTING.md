# Contributing to OpenVLSI

Contributions, bug reports, PDK kits, and verification benchmarks are welcome.

## Development Setup

1. Clone with submodules:
   ```bash
   git clone --recursive https://github.com/OpenVLSIcreator/OpenVLSI.git
   cd OpenVLSI
   ```
2. Build and run the desktop C++ test suite:
   ```bash
   cmake -B build -DCMAKE_BUILD_TYPE=Release
   cmake --build build -j
   ctest --test-dir build --output-on-failure
   ```
3. Run the web site and Studio checks (requires Node.js and Chrome):
   ```bash
   node web/bundle-studio.mjs
   node web/studio/check-site.mjs
   node web/studio/check.mjs
   node web/studio/check-engine.mjs
   ```

## Guidelines

- Keep tests green for the area you modify (`ctest` for C++, `check*.mjs` for `web/`).
- Avoid adding mock or placeholder data to analysis windows; return clear empty states when a tool or report has not been run yet.
- Do not commit proprietary foundry PDK files, leaked manuals, or personal paths/credentials.
- Keep documentation concise and factual.
- See `docs/web.md` for building the WebAssembly engine and `docs/rebuild.md` for packaging releases.
