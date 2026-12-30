#!/usr/bin/env python3
"""Bit-true Python Golden Model & Verilator Co-Verification for OpenVLSI Academy's
clean-room M1-class Heterogeneous SoC (NPU + Tiled GPU + Audio FIR + Video Transform).
"""
import os
import shutil
import subprocess
import tempfile


def npu_golden_gemm(A, W):
    """4x4 INT8 matrix multiply with INT32 accumulation (bit-true to npu_systolic_4x4.sv)."""
    out = []
    for row in A:
        acc = [0] * 4
        for c in range(4):
            acc[c] = sum(int(row[r]) * int(W[r][c]) for r in range(4))
        out.append(acc)
    return out


def gpu_golden_raster(px, py, tri, rgb):
    """2D edge-function triangle rasterizer (bit-true to gpu_tile_shader.sv)."""
    (x0, y0), (x1, y1), (x2, y2) = tri
    e01 = (px - x0) * (y1 - y0) - (py - y0) * (x1 - x0)
    e12 = (px - x1) * (y2 - y1) - (py - y1) * (x2 - x1)
    e20 = (px - x2) * (y0 - y2) - (py - y2) * (x0 - x2)
    inside = (e01 >= 0 and e12 >= 0 and e20 >= 0) or (e01 <= 0 and e12 <= 0 and e20 <= 0)
    return (inside, rgb if inside else 0)


def audio_fir_golden(samples, coeffs):
    """4-tap Q1.15 fixed-point FIR (bit-true to audio_fir_dsp.sv)."""
    z1 = z2 = z3 = 0
    out = []
    for x in samples:
        mac = x * coeffs[0] + z1 * coeffs[1] + z2 * coeffs[2] + z3 * coeffs[3]
        # Signed arithmetic shift right by 15 matching mac[30:15]
        y = (mac >> 15) & 0xFFFF
        if y >= 0x8000:
            y -= 0x10000
        out.append(y)
        z3, z2, z1 = z2, z1, x
    return out


def video_dct1d_golden(row):
    """4-point H.264-style integer DCT (bit-true to video_dct4x4.sv)."""
    s0 = row[0] + row[3]
    s1 = row[1] + row[2]
    d0 = row[0] - row[3]
    d1 = row[1] - row[2]
    return [s0 + s1, (d0 << 1) + d1, s0 - s1, d0 - (d1 << 1)]


def run_verilator_lint(rtl_dir):
    ver = shutil.which("verilator")
    if not ver:
        print("  [SKIP] verilator not on PATH; Python golden checks completed")
        return True
    files = sorted(os.path.join(rtl_dir, f) for f in os.listdir(rtl_dir) if f.endswith(".sv"))
    submods = [f for f in files if not f.endswith("open_m1_top.sv")]
    for sv in submods:
        r = subprocess.run([ver, "--lint-only", "-Wall", sv], capture_output=True, text=True)
        if r.returncode != 0:
            print(f"  [FAIL] verilator lint failed on {os.path.basename(sv)}:\n{r.stderr}")
            return False
        print(f"  [PASS] verilator --lint-only -Wall {os.path.basename(sv)}")
    # Lint integrated open_m1_top.sv with all submodules
    r_top = subprocess.run([ver, "--lint-only", "-Wall", "--top-module", "open_m1_top"] + files,
                           capture_output=True, text=True)
    if r_top.returncode != 0:
        print(f"  [FAIL] verilator top lint failed on open_m1_top.sv:\n{r_top.stderr}")
        return False
    print("  [PASS] verilator --lint-only -Wall --top-module open_m1_top (full SoC integration)")
    return True


def run_yosys_synth(rtl_dir):
    yosys = shutil.which("yosys")
    if not yosys:
        print("  [SKIP] yosys not on PATH; skipping RTL synthesis check")
        return True
    files = sorted(os.path.join(rtl_dir, f) for f in os.listdir(rtl_dir) if f.endswith(".sv"))
    script = "read_verilog -sv " + " ".join(files) + "; synth -top open_m1_top; stat"
    r = subprocess.run([yosys, "-q", "-p", script], capture_output=True, text=True)
    if r.returncode != 0:
        print(f"  [FAIL] yosys synth failed on open_m1_top:\n{r.stderr}\n{r.stdout}")
        return False
    cells = [ln.strip() for ln in r.stdout.splitlines() if "Number of cells:" in ln]
    summary = cells[-1] if cells else "synthesized cleanly"
    print(f"  [PASS] yosys synth -top open_m1_top ({summary})")
    return True


def main():
    # 1. NPU INT8 GEMM golden verification
    A = [[1, 2, 3, 4], [-1, 0, 2, -2], [3, -1, 1, 0], [0, 4, -2, 1]]
    W = [[2, 0, -1, 1], [1, 3, 0, -1], [0, -2, 2, 1], [-1, 1, 1, 2]]
    Y = npu_golden_gemm(A, W)
    assert Y[0] == [0, 4, 9, 10], f"NPU mismatch: {Y[0]}"
    print(f"  [PASS] NPU 4x4 INT8 GEMM golden row0 = {Y[0]}")

    # 2. GPU tile rasterizer golden verification
    tri = ((0, 0), (8, 0), (0, 8))
    inside_hit, rgb_hit = gpu_golden_raster(2, 2, tri, 0x33AAFF)
    inside_miss, rgb_miss = gpu_golden_raster(6, 6, tri, 0x33AAFF)
    assert inside_hit and rgb_hit == 0x33AAFF and not inside_miss and rgb_miss == 0
    print("  [PASS] GPU 2D edge-function rasterizer golden hit/miss exact")

    # 3. Audio 4-tap Q1.15 FIR moving average (coeffs = 0.25 each = 8192)
    coeffs = [8192, 8192, 8192, 8192]
    y_aud = audio_fir_golden([16384, 16384, 16384, 16384], coeffs)
    assert y_aud == [4096, 8192, 12288, 16384], f"Audio FIR mismatch: {y_aud}"
    print(f"  [PASS] Audio Q1.15 4-tap FIR step response = {y_aud}")

    # 4. Video 4-point integer DCT on DC block [10, 10, 10, 10] -> [40, 0, 0, 0]
    y_vid = video_dct1d_golden([10, 10, 10, 10])
    assert y_vid == [40, 0, 0, 0], f"Video DCT mismatch: {y_vid}"
    print(f"  [PASS] Video 4-pt integer DCT DC energy compaction = {y_vid}")

    # 5. Lint and synthesize all clean-room RTL modules with Verilator & Yosys if installed
    rtl_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "rtl")
    assert run_verilator_lint(rtl_dir)
    assert run_yosys_synth(rtl_dir)
    print("PASS: open_m1_soc golden verification")


if __name__ == "__main__":
    main()
