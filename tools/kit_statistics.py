#!/usr/bin/env python3
"""The Monte Carlo sections of the kits' model files, on two transistors alike: python3 tools/kit_statistics.py <treespice> <folder of .osdi> [<packs>]
What a whole chip has in common moves both by the same, what each has of its own parts them, and a larger transistor by less. The models are those web/core/models/build.sh packs."""
import concurrent.futures
import os
import re
import statistics
import subprocess
import sys
import tempfile
import zipfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
engine, osdi = map(os.path.abspath, sys.argv[1:3])
packs = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else os.path.join(root, "web/engine/packs")
KITS = {"ihp-sg13g2": ("sg13g2.lib", "psp103.osdi r3_cmc.osdi", "sg13_lv_nmos w={w}u l={l}u ng=1 mm_ok={{mc_mismatch}}", 0.13), "sky130hd": ("sky130.lib", "bsim4.osdi", "sky130_fd_pr__nfet_01v8 w={w} l={l} nf=1", 0.15)}
bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(f"  [{'PASS' if ok else 'FAIL'}] {what}")


with tempfile.TemporaryDirectory() as work:
    def currents(kit, section, seed, w, l):
        lib, models, device, _ = KITS[kit]
        deck = f"{work}/{kit}_{section}_{seed}_{w}.cir"
        x = device.format(w=w, l=l)
        with open(deck, "w") as f:
            f.write("* two alike\n" + "".join(f".osdi {osdi}/{m}\n" for m in models.split()) + f'.options seed={seed}\n.lib "{work}/{kit}/{lib}" {section}\nVD d 0 1.2\nVG g 0 0.8\nV1 d a 0\nV2 d b 0\nX1 a g 0 0 {x}\nX2 b g 0 0 {x}\n.op\n.print op i(V1) i(V2)\n.end\n')
        said = subprocess.run([engine, deck, "--cpu"], capture_output=True, text=True, timeout=60)
        row = re.search(r"^0\t(.*)$", said.stdout, re.M)
        if not row:
            sys.exit(f"{kit} {section}: {(said.stdout + said.stderr)[-500:]}")
        return [float(v) for v in row[1].split()]

    def spread(kit, section, w=1, l=None, samples=60):  # of one, and between the two, in %
        with concurrent.futures.ThreadPoolExecutor(6) as pool:
            got = list(pool.map(lambda seed: currents(kit, section, seed, w, l or KITS[kit][3]), range(1, samples + 1)))
        mean = statistics.mean(a for a, _ in got)
        return mean, 100 * statistics.pstdev(a for a, _ in got) / mean, 100 * statistics.pstdev(2 * (a - b) / (a + b) for a, b in got)

    for kit, (lib, *_) in KITS.items():
        os.makedirs(f"{work}/{kit}")
        zipfile.ZipFile(f"{packs}/{kit}.zip").extractall(f"{work}/{kit}/models")
        with open(f"{root}/kits/{kit}/models/{lib}") as f, open(f"{work}/{kit}/{lib}", "w") as out:
            out.write(f.read().replace("$MODELS", f"{work}/{kit}/models").replace("$OSDI", osdi))
        has = re.findall(r"^\.lib (mc\w*)$", open(f"{work}/{kit}/{lib}").read(), re.M)
        typical = spread(kit, "tt", samples=2)
        check(typical[1] == typical[2] == 0, f"{kit}: no spread in its typical section")
        for section in has:
            mean, one, two = spread(kit, section)
            common, own = section != "mc_mismatch", section != "mc_process"
            check(abs(mean / typical[0] - 1) < 0.1 and (one > 1) and ((two > 1) if own else two < 1e-6) and (not (common and own) or one > two), f"{kit} {section}: {one:.1f} % over chips, {two:.1f} % between two alike")
        _, _, small = spread(kit, "mc_mismatch")
        _, _, large = spread(kit, "mc_mismatch", 4, 4 * KITS[kit][3])
        check(2 < small / large < 8, f"{kit}: 16 times the area matches {small / large:.1f} times better")
print("PASSED" if not bad else f"FAILED: {bad}")
sys.exit(bool(bad))
