#!/usr/bin/env python3
"""
Head-to-head reproducible benchmark: TreeSPICE vs ngspice-47 (KLU)
Runs identical SPICE netlists through both simulators and compares:
  1. Accuracy: 2-stage Miller CMOS op-amp (.op, .ac Bode Aol/UGBW/PM, .tran slew)
  2. Nonlinear transient: 15-stage CMOS ring oscillator (.tran)
  3. Large-scale 2D RC/PDN mesh scaling: 64x64 (4,096 nodes) and 128x128 (16,384 nodes)
  4. RF capability delta: Harmonic Balance (.hb) on a nonlinear amplifier/mixer

Usage:
    python3 examples/tt_um_openvlsi_dsp/bench_treespice_vs_ngspice.py
"""
import json
import math
import os
import re
import shutil
import subprocess
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
TREESPICE = str(REPO / "build" / "acutesim_engine" / "treespice")
NGSPICE = shutil.which("ngspice") or "/opt/homebrew/bin/ngspice"


def run_cmd(cmd, timeout=120):
    t0 = time.perf_counter()
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    dt = time.perf_counter() - t0
    return p.returncode, dt, p.stdout, p.stderr


def parse_meas(text, name):
    # Matches both ngspice ("aol_db = 7.97e+01") and TreeSPICE ("aol_db = 79.7...")
    m = re.search(rf"(?i)\b{re.escape(name)}\s*=\s*([-+]?[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?)", text)
    return float(m.group(1)) if m else None


def opamp_netlist(analysis_block):
    return f"""* 2-Stage Miller-Compensated CMOS Op-Amp (Shared Netlist for TreeSPICE & ngspice-47)
.model nch nmos level=1 vto=0.40 kp=220u lambda=0.04 cbd=2f cbs=2f cgso=0.3n cgdo=0.3n
.model pch pmos level=1 vto=-0.42 kp=95u lambda=0.05 cbd=2f cbs=2f cgso=0.3n cgdo=0.3n

Vdd vdd 0 1.8
Ibias vdd nbias 20u
M6 nbias nbias 0 0 nch W=4u L=0.5u
M5 tail nbias 0 0 nch W=8u L=0.5u
M7 vout nbias 0 0 nch W=16u L=0.5u

M1 d1 vinn tail 0 nch W=16u L=0.5u
M2 d2 vinp tail 0 nch W=16u L=0.5u
M3 d1 d1 vdd vdd pch W=16u L=0.5u
M4 d2 d1 vdd vdd pch W=16u L=0.5u

M8 vout d2 vdd vdd pch W=64u L=0.5u
Rz d2 nmid 1.5k
Cc nmid vout 1.5p
Cload vout 0 2p

{analysis_block}
.end
"""


def make_rc_mesh_netlist(nx, ny, tran=False):
    lines = [f"* {nx}x{ny} 2D Power/Interconnect RC Mesh ({nx*ny} nodes)"]
    lines.append("Vsrc n_0_0 0 PULSE(0 1.8 1n 0.2n 0.2n 20n 50n)" if tran else "Vsrc n_0_0 0 DC 1.8")
    r_idx = 0
    c_idx = 0
    for y in range(ny):
        for x in range(nx):
            u = f"n_{x}_{y}"
            if x + 1 < nx:
                lines.append(f"R{r_idx} {u} n_{x+1}_{y} 10")
                r_idx += 1
            if y + 1 < ny:
                lines.append(f"R{r_idx} {u} n_{x}_{y+1} 10")
                r_idx += 1
            if (x + y) % 4 == 0:
                lines.append(f"C{c_idx} {u} 0 10f")
                c_idx += 1
            if x == nx - 1 and y == ny - 1:
                lines.append(f"Rload {u} 0 1k")
    if tran:
        lines.append(".tran 0.2n 10n")
        lines.append(f".meas tran vcorner FIND v(n_{nx-1}_{ny-1}) AT=8n")
    else:
        lines.append(".op")
        lines.append(f".print op v(n_{nx-1}_{ny-1})")
    lines.append(".end")
    return "\n".join(lines) + "\n"


def make_ring_osc_netlist(stages=15):
    lines = [f"* {stages}-Stage CMOS Inverter Ring Oscillator"]
    lines.append(".model nch nmos level=1 vto=0.40 kp=220u lambda=0.04 cgso=0.4n cgdo=0.4n")
    lines.append(".model pch pmos level=1 vto=-0.42 kp=95u lambda=0.05 cgso=0.4n cgdo=0.4n")
    lines.append("Vdd vdd 0 1.8")
    for k in range(stages):
        nin = f"n{k}"
        nout = f"n{(k + 1) % stages}"
        lines.append(f"Mp{k} {nout} {nin} vdd vdd pch W=4u L=0.18u")
        lines.append(f"Mn{k} {nout} {nin} 0 0 nch W=2u L=0.18u")
        lines.append(f"C{k} {nout} 0 15f")
    lines.append(".ic v(n0)=0")
    lines.append(".tran 20p 20n uic")
    lines.append(".meas tran t1 WHEN v(n0)=0.9 RISE=2")
    lines.append(".meas tran t2 WHEN v(n0)=0.9 RISE=3")
    lines.append(".end")
    return "\n".join(lines) + "\n"


def main():
    out = {"treespice": TREESPICE, "ngspice": NGSPICE, "benchmarks": {}}
    with tempfile.TemporaryDirectory(prefix="ts_vs_ng_") as td:
        td = Path(td)

        # 1. Op-Amp Open-Loop AC
        ac_cir = td / "opamp_ac.cir"
        ac_cir.write_text(opamp_netlist(
            "Vinp vinp 0 DC 0.9 AC 1\n"
            "Lfb vout vinn 1e6\n"
            "Cac vinn 0 1k\n"
            ".ac dec 40 1 1G\n"
            ".print ac vm(vout)\n"
            ".meas ac aol_mag FIND mag(v(vout)) AT=10\n"
            ".meas ac ugbw WHEN mag(v(vout))=1 FALL=1\n"
        ))
        rc_t, dt_t, so_t, se_t = run_cmd([TREESPICE, "-b", "--cpu", str(ac_cir)])
        rc_n, dt_n, so_n, se_n = run_cmd([NGSPICE, "-b", str(ac_cir)])
        ts_txt, ng_txt = so_t + "\n" + se_t, so_n + "\n" + se_n
        t_mag, n_mag = parse_meas(ts_txt, "aol_mag"), parse_meas(ng_txt, "aol_mag")
        n_ugbw = parse_meas(ng_txt, "ugbw")
        # Fallback: parse .print ac vm(vout) table emitted by ngspice batch mode
        if n_mag is None or n_ugbw is None:
            pts = []
            for line in so_n.splitlines():
                m = re.match(r"^\s*\d+\s+([0-9.eE+-]+)\s+([0-9.eE+-]+)\s*$", line)
                if m:
                    pts.append((float(m.group(1)), float(m.group(2))))
            if pts:
                if n_mag is None:
                    best = min(pts, key=lambda kv: abs(kv[0] - 10.0))
                    n_mag = best[1]
                if n_ugbw is None:
                    for (f0, m0), (f1, m1) in zip(pts, pts[1:]):
                        if m0 >= 1.0 >= m1 and m0 > m1:
                            frac = (math.log10(m0) - 0.0) / (math.log10(m0) - math.log10(m1))
                            n_ugbw = 10.0 ** (math.log10(f0) + frac * (math.log10(f1) - math.log10(f0)))
                            break
        out["benchmarks"]["opamp_ac"] = {
            "treespice": {
                "rc": rc_t, "s": round(dt_t, 4),
                "aol_db": round(20.0 * math.log10(t_mag), 4) if t_mag and t_mag > 0 else None,
                "ugbw_hz": parse_meas(ts_txt, "ugbw"),
            },
            "ngspice": {
                "rc": rc_n, "s": round(dt_n, 4),
                "aol_db": round(20.0 * math.log10(n_mag), 4) if n_mag and n_mag > 0 else None,
                "ugbw_hz": round(n_ugbw, 1) if n_ugbw else None,
            },
        }
        print("[1] Op-Amp AC:", json.dumps(out["benchmarks"]["opamp_ac"]), flush=True)

        # 2. Op-Amp Closed-Loop Unity-Gain Transient
        tr_cir = td / "opamp_tran.cir"
        tr_cir.write_text(opamp_netlist(
            "Vinp vinp 0 PULSE(0.7 1.1 20n 2n 2n 150n 320n)\n"
            "Rfb vout vinn 1m\n"
            ".tran 0.5n 160n\n"
            ".meas tran t_rise TRIG v(vout) VAL=0.74 RISE=1 TARG v(vout) VAL=1.06 RISE=1\n"
            ".meas tran v_final FIND v(vout) AT=150n\n"
        ))
        rc_t, dt_t, so_t, se_t = run_cmd([TREESPICE, "-b", "--cpu", str(tr_cir)])
        rc_n, dt_n, so_n, se_n = run_cmd([NGSPICE, "-b", str(tr_cir)])
        ts_txt, ng_txt = so_t + "\n" + se_t, so_n + "\n" + se_n
        out["benchmarks"]["opamp_tran"] = {
            "treespice": {"rc": rc_t, "s": round(dt_t, 4), "t_rise_s": parse_meas(ts_txt, "t_rise"), "v_final_v": parse_meas(ts_txt, "v_final")},
            "ngspice":   {"rc": rc_n, "s": round(dt_n, 4), "t_rise_s": parse_meas(ng_txt, "t_rise"), "v_final_v": parse_meas(ng_txt, "v_final")},
        }
        print("[2] Op-Amp Tran:", json.dumps(out["benchmarks"]["opamp_tran"]), flush=True)

        # 3. 15-Stage CMOS Ring Oscillator
        ro_cir = td / "ring_osc.cir"
        ro_cir.write_text(make_ring_osc_netlist(15))
        rc_t, dt_t, so_t, se_t = run_cmd([TREESPICE, "-b", "--cpu", str(ro_cir)])
        rc_n, dt_n, so_n, se_n = run_cmd([NGSPICE, "-b", str(ro_cir)])
        ts_txt, ng_txt = so_t + "\n" + se_t, so_n + "\n" + se_n
        t1_t, t2_t = parse_meas(ts_txt, "t1"), parse_meas(ts_txt, "t2")
        t1_n, t2_n = parse_meas(ng_txt, "t1"), parse_meas(ng_txt, "t2")
        out["benchmarks"]["ring_osc_15"] = {
            "treespice": {"rc": rc_t, "s": round(dt_t, 4), "period_ns": round((t2_t - t1_t) * 1e9, 4) if (t1_t and t2_t) else None},
            "ngspice":   {"rc": rc_n, "s": round(dt_n, 4), "period_ns": round((t2_n - t1_n) * 1e9, 4) if (t1_n and t2_n) else None},
        }
        print("[3] Ring Osc 15:", json.dumps(out["benchmarks"]["ring_osc_15"]), flush=True)

        # 4. 2D RC/PDN Mesh Scaling (64x64 and 128x128 transient)
        for n in (64, 128):
            mesh_cir = td / f"rc_mesh_{n}x{n}.cir"
            mesh_cir.write_text(make_rc_mesh_netlist(n, n, tran=True))
            rc_t, dt_t, so_t, se_t = run_cmd([TREESPICE, "-b", "--cpu", str(mesh_cir)])
            rc_n, dt_n, so_n, se_n = run_cmd([NGSPICE, "-b", str(mesh_cir)])
            out["benchmarks"][f"rc_mesh_{n}x{n}_tran"] = {
                "nodes": n * n,
                "treespice": {"rc": rc_t, "s": round(dt_t, 4), "vcorner_v": parse_meas(so_t + se_t, "vcorner")},
                "ngspice":   {"rc": rc_n, "s": round(dt_n, 4), "vcorner_v": parse_meas(so_n + se_n, "vcorner")},
                "speedup_ts_over_ng": round(dt_n / dt_t, 2) if dt_t > 0 else None,
            }
            print(f"[4] RC Mesh {n}x{n}:", json.dumps(out["benchmarks"][f"rc_mesh_{n}x{n}_tran"]), flush=True)

        # 5. Native RF Harmonic Balance (.hb) capability test
        hb_cir = td / "rf_diode_hb.cir"
        hb_cir.write_text(
            "* Nonlinear Diode Harmonic Balance (1 GHz fundamental, 5 harmonics)\n"
            ".model D1 D(IS=1e-14 N=1.05 RS=5 CJO=0.2p)\n"
            "Vrf in 0 SIN(0 0.8 1G)\n"
            "Rs in a 50\n"
            "Dmix a out D1\n"
            "Rl out 0 50\n"
            ".hb 1G 5\n"
            ".end\n"
        )
        rc_t, dt_t, so_t, se_t = run_cmd([TREESPICE, "-b", "--cpu", str(hb_cir)])
        rc_n, dt_n, so_n, se_n = run_cmd([NGSPICE, "-b", str(hb_cir)])
        out["benchmarks"]["rf_harmonic_balance"] = {
            "treespice": {"rc": rc_t, "s": round(dt_t, 4), "supported": rc_t == 0},
            "ngspice":   {"rc": rc_n, "s": round(dt_n, 4), "supported": rc_n == 0 and "unrecognized" not in (so_n + se_n).lower() and "unknown" not in (so_n + se_n).lower()},
        }
        print("[5] RF Harmonic Balance (.hb):", json.dumps(out["benchmarks"]["rf_harmonic_balance"]), flush=True)

    rep_path = Path("/tmp/tt_sky130_openvlsi/treespice_vs_ngspice.json")
    rep_path.parent.mkdir(parents=True, exist_ok=True)
    rep_path.write_text(json.dumps(out, indent=2))
    print(f"Saved report to {rep_path}")


if __name__ == "__main__":
    main()
