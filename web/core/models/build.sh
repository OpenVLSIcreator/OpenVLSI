#!/bin/sh
# The transistor models of the browser's engine, compiled from their Verilog-A, and the processes' own model files packed for the page. Run once, before
# web/core/build.sh. Needs a checkout of OpenVAF-reloaded with openvaf-wasm32.patch applied and built (its README; LLVM 18 to 21):
#   OPENVAF_DIR=/path/to/OpenVAF SKY130_MODELS=/path/to/skywater-pdk-libs-sky130_fd_pr IHP_PDK=/path/to/ihp-sg13g2 ORFS=/path/to/OpenROAD-flow-scripts web/core/models/build.sh
set -eu
: "${OPENVAF_DIR:?set OPENVAF_DIR to an OpenVAF checkout with openvaf-wasm32.patch}"
cd "$(dirname "$0")/../../.."
. "${EMSDK_ENV:-$HOME/Qt/emsdk/emsdk_env.sh}" >/dev/null 2>&1
out=$PWD/build-web; packs=$PWD/web/engine/packs
rm -rf "$out/osdi" "$out/models" "$packs"; mkdir -p "$out/osdi/datasets/osdi" "$packs"
export OPENVAF_WASM="$OPENVAF_DIR/target/release/openvaf-r" PATH="$EMSDK/upstream/bin:$PATH"
if [ -n "${IHP_PDK:-}" ]; then mkdir -p "$out/osdi/datasets/pdk/ihp"; ln -s "$IHP_PDK" "$out/osdi/datasets/pdk/ihp/ihp-sg13g2"; fi
OPENVAF=$PWD/web/core/models/openvaf-wasm.sh OSDI_OUT="$out/osdi/datasets/osdi" sh acutesim_engine/tests/build_osdi.sh
python3 web/core/models/embed.py "$out/osdi/datasets/osdi" "$out/models"
# Only the files the kits read
if [ -n "${SKY130_MODELS:-}" ]; then
  python3 - "$SKY130_MODELS" kits/sky130hd/models/sky130.lib <<'PY' | (cd "$SKY130_MODELS" && zip -q -9 -X "$packs/sky130hd.zip" LICENSE -@)
import os, re, sys
root, lib = sys.argv[1:]
todo, seen = re.findall(r'\$MODELS/([^"\s]+\.spice)', open(lib).read()), set()
while todo:  # what an included file includes is beside it
    f = os.path.normpath(todo.pop())
    if f not in seen:
        seen.add(f)
        todo += [os.path.join(os.path.dirname(f), i) for i in re.findall(r'(?im)^\s*\.inc(?:lude)?\s+["\']?([^"\'\s]+)', open(os.path.join(root, f), errors="replace").read())]
print("\n".join(sorted(seen)))
PY
fi
if [ -n "${IHP_PDK:-}" ]; then
  (cd "$IHP_PDK" && find libs.tech/ngspice/models -name '*.lib' | sort | zip -q -9 -X "$packs/ihp-sg13g2.zip" -@)
fi
# Their rule decks, technology files and cells' netlists, as OpenROAD-flow-scripts has them, under flow/ in the same packs
if [ -n "${ORFS:-}" ]; then
  rm -rf "$out/packs"; mkdir -p "$out/packs/flow"
  for f in sky130hd:drc/sky130hd.lydrc sky130hd:lvs/sky130hd.lylvs sky130hd:cdl/sky130hd.cdl sky130hd:lef/sky130_fd_sc_hd.tlef ihp-sg13g2:drc/sg13g2_maximal.lydrc ihp-sg13g2:lvs/sg13g2.lvs ihp-sg13g2:lvs/rule_decks ihp-sg13g2:cdl/sg13g2_stdcell.cdl ihp-sg13g2:lef/sg13g2_tech.lef; do
    kit=${f%%:*}; file=${f#*:}
    rm -rf "$out/packs/flow"; mkdir -p "$out/packs/flow/$(dirname "$file")"
    cp -R "$ORFS/flow/platforms/$kit/$file" "$out/packs/flow/$file"
    (cd "$out/packs" && zip -q -9 -X -r "$packs/$kit.zip" flow)
  done
fi
# Who wrote each model and on what terms, as its source says: the comment it opens with
python3 - "$out/models/models.cpp" "$OPENVAF_DIR/integration_tests" "${IHP_PDK:-}/libs.tech/verilog-a" acutesim_engine/tests/models > web/engine/models-notices.txt <<'PY'
import itertools, pathlib, re, sys
made, *roots = sys.argv[1:]
names = re.search(r'ov_model_files\(\) \{ return "([^"]*)"', open(made).read())[1].replace(".osdi", "").split()
files = [f for r in roots for f in sorted(pathlib.Path(r).rglob("*.va"))]
also = {"vbic": "vbic_ng", "vdmos": "vdmos_ng", "hicum2": "hicuml2"}
notes = {"bsim4": "BSIM4 was developed by the BSIM Research Group, University of California, Berkeley."}
print("The transistor models in the engine, compiled from Verilog-A by OpenVAF, some with the small corrections in TreeSPICE's tests/build_osdi.sh.\nHICUM/L2 was developed by Michael Schroter.\n")
print("The model files of the processes, fetched when a project uses them, unchanged:\n  SkyWater 130 (sky130_fd_pr): Copyright the SkyWater PDK Authors, Apache License 2.0. https://github.com/google/skywater-pdk-libs-sky130_fd_pr\n  IHP SG13G2: Copyright the IHP PDK Authors, Apache License 2.0. https://github.com/IHP-GmbH/IHP-Open-PDK\n  The license: https://www.apache.org/licenses/LICENSE-2.0\n  Their rule decks and cell netlists are those of OpenROAD-flow-scripts (https://github.com/The-OpenROAD-Project/OpenROAD-flow-scripts, BSD 3-Clause):\n  IHP's and the SkyWater cells' under the Apache License 2.0; SkyWater 130's DRC deck under the GNU General Public License 3,\n  https://www.gnu.org/licenses/gpl-3.0.html")
for n in names:
    f = [f for f in files if f.stem == also.get(n, n)][-1]  # the process's own copy, where it has one
    head, block = [], False
    for l in f.read_text(errors="replace").splitlines():
        t = l.strip()
        if not (block or not t or t.startswith(("//", "/*", "#"))): break
        block = (block or "/*" in t) and "*/" not in t.split("/*")[-1]
        head.append(l.rstrip())
    print("\n" + "=" * 100 + f"\n{n}: {notes.get(n, '')}\n" + "\n".join(k for k, _ in itertools.groupby(head[:120])))
PY
ls -l "$packs"
