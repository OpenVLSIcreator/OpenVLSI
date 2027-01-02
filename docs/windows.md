# OpenVLSI on Windows

Windows 10 (1903 or later) and 11, 64-bit.

## Building

The build uses [MSYS2](https://www.msys2.org)'s UCRT64 environment: the GCC, shell and make that the sources are written for, and programs that run on Windows itself. In its **UCRT64** shell:

```bash
p=mingw-w64-ucrt-x86_64
pacman -S --needed git $p-{gcc,cmake,ninja,qt6-base,qt6-svg,qt6-shadertools,sqlite3,tcl,zlib,python}
git clone --recurse-submodules https://github.com/OpenVLSIcreator/OpenVLSI && cd OpenVLSI
cmake -S . -B build -G Ninja && cmake --build build
ctest --test-dir build
```

## The chip tools

| Tool | On Windows |
|---|---|
| TreeSPICE | part of OpenVLSI |
| Icarus Verilog, Verilator, Yosys, nextpnr, ngspice, Z3, GTKWave | programs of Windows, from MSYS2 (`pacman -S mingw-w64-ucrt-x86_64-iverilog`, `-verilator`, `-yosys` and so on) |
| KLayout | a program of Windows, from [klayout.de](https://www.klayout.de/build.html) |
| Scripts (`#!/bin/sh`, `#!/usr/bin/env python3`) | run with the program their first line names, from `PATH` |

What differs from the other systems is in two files: `flow/subprocess.cpp` starts programs, and `flow/host.cpp` finds them.
