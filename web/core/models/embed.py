#!/usr/bin/env python3
"""embed.py OSDI_DIR OUT_DIR: compiled Verilog-A models (openvaf-wasm.sh) made ready to be linked into one module.

A page's module loads no shared libraries, so the models are part of it. Every OSDI library exports the same names; here each gets its own (two
characters of a name become the library's number, its length kept, so that nothing in the object moves), and models.cpp has the loader's dlopen and dlsym (ov_: web/core/CMakeLists.txt), which
find them by the file's name. The files themselves need only be there: TREESPICE_OSDI_PATH names a folder with an empty file for each."""
import pathlib, re, subprocess, sys

LEFT_OUT = {"bsim3", "ekv"}  # their sources do not say that they may be passed on
src, out = map(pathlib.Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)
libs, objects = [], []
for n, lib in enumerate(sorted(p for p in src.glob("*.osdi") if p.stem not in LEFT_OUT)):
    names = [l.split()[-1] for l in subprocess.run(["llvm-nm", "--defined-only", "--extern-only", lib], capture_output=True, text=True, check=True).stdout.splitlines()]
    data, table = lib.read_bytes(), []
    for name in names:
        new = f"{name[0]}{n:02d}{name[3:]}"
        old = bytes([len(name)]) + name.encode()  # as the linking section writes a name: its length first
        if len(name) > 127 or old not in data:
            sys.exit(f"{lib}: the name {name} is not where it is expected")
        data = data.replace(old, bytes([len(name)]) + new.encode())
        if re.match(r"OSDI_|osdi_log$", name):
            table.append((name, new))
    (out / (lib.stem + ".o")).write_bytes(data)
    objects.append(str(out / (lib.stem + ".o")))
    libs.append((lib.name, table))
if not libs:
    sys.exit(f"no .osdi files in {src}")

cpp = ["// made by web/core/models/embed.py", "#include <cstring>", "#include <string>", 'extern "C" {']
cpp += [f"extern char {new};" for _, table in libs for _, new in table]
cpp += ["}", "namespace {", "struct Name { const char* name; void* at; };", "struct Lib { const char* file; const Name* names; int count; };"]
for n, (_, table) in enumerate(libs):
    cpp.append(f"const Name names{n}[] = {{" + ", ".join(f'{{"{a}", &{b}}}' for a, b in table) + "};")
cpp += ["const Lib libs[] = {" + ", ".join(f'{{"{f}", names{n}, {len(t)}}}' for n, (f, t) in enumerate(libs)) + "};", "thread_local std::string wrong;", "}",
        'extern "C" const char* ov_model_files() { return "' + " ".join(f for f, _ in libs) + '"; }',
        'extern "C" void* ov_dlopen(const char* path, int) {',
        "    const char* file = path ? std::strrchr(path, '/') : nullptr;",
        "    file = file ? file + 1 : path ? path : \"\";",
        "    for (const Lib& l : libs) if (!std::strcmp(l.file, file)) return (void*)&l;",
        '    wrong = std::string(file) + " is not among the compiled models of this page, and a page loads no others";',
        "    return nullptr;", "}",
        'extern "C" void* ov_dlsym(void* h, const char* name) {',
        "    const Lib& l = *(const Lib*)h;",
        "    for (int n = 0; n < l.count; ++n) if (!std::strcmp(l.names[n].name, name)) return l.names[n].at;",
        "    return nullptr;", "}",
        'extern "C" int ov_dlclose(void*) { return 0; }',
        'extern "C" char* ov_dlerror() { return wrong.empty() ? nullptr : wrong.data(); }', ""]
(out / "models.cpp").write_text("\n".join(cpp))
print(f"{len(libs)} compiled models: " + " ".join(f for f, _ in libs))
