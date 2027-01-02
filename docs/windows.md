# OpenVLSI on Windows

Windows 10 (1903 or later) and 11, 64-bit.

## Building

The build uses [MSYS2](https://www.msys2.org)'s UCRT64 environment: the GCC, shell and make that the sources are written for, and programs that run on Windows itself. In its **UCRT64** shell:

```bash
p=mingw-w64-ucrt-x86_64
pacman -S --needed git $p-{gcc,cmake,ninja,qt6-base,qt6-svg,qt6-shadertools,sqlite3,tcl,zlib,python}
git clone --recurse-submodules https://github.com/OpenVLSIcreator/OpenVLSI && cd OpenVLSI
cmake -S . -B build -G Ninja && cmake --build build
PYTHONUTF8=1 ctest --test-dir build
```

## The chip tools

The installer brings them, in `eda` beside the app, and nothing else has to be installed:

| Tool | On Windows |
|---|---|
| TreeSPICE | part of OpenVLSI |
| OpenROAD with OpenSTA | `packaging/windows/openroad`: its own source, built for Windows here, as its project has no such build. Without its macro placer (memories are placed in rows, or where `flow_run` says) and its window |
| Magic | `packaging/windows/magic`: its own source, without its window, for scripts: design rules, GDS, LEF and extraction. Tiny Tapeout's own check runs it |
| Yosys, Icarus Verilog | as MSYS2 builds them for Windows |
| KLayout | as its project builds it for Windows |
| OpenROAD-flow-scripts, with SkyWater 130 and IHP SG13G2 | its scripts unchanged. What its `make`, shell and Python do is `openvlsi-flow` (`flow/orfs_make.cpp`) |
| Verilator, nextpnr, ngspice, Z3, GTKWave | from MSYS2, when wanted (`pacman -S mingw-w64-ucrt-x86_64-verilator` and so on), and then found on `PATH` |

`~/eda` comes before that folder, and `OPENROAD_EXE`, `YOSYS_EXE`, `KLAYOUT_CMD`, `IVERILOG_EXE`, `ORFS_FLOW_HOME` and `MAKE_EXE` before both.

`python3 tools/flow_driver_check.py build/openvlsi-flow` takes one design through a GNU make and through `openvlsi-flow`, where there are both, and compares every file they leave: the same but for the dates.

## Making the installer

```bash
sh packaging/windows/openroad/build.sh                                                        # once, half an hour or more
sh packaging/windows/magic/build.sh                                                           # a few minutes
sh packaging/windows/tools.sh build-openroad-windows/made/src/openroad.exe eda            # the folder of chip tools
sh packaging/windows/chip.sh "$PWD/build/openvlsi-flow.exe" eda                               # a chip on each process with them
sh tools/package_windows.sh build v0.1.4 eda                                                  # the installer and a zip
```

What differs from the other systems is in two files: `flow/subprocess.cpp` starts programs, and `flow/host.cpp` finds them.
