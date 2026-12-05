"""Side-by-side numerical benchmark: Compiled Strand (C11 -O3) vs Python / NumPy / SciPy.

Usage:
    strandc bench_strand.strand -o bench_strand.exe
    python bench_python.py ./bench_strand.exe
"""

import math
import subprocess
import sys
import time
import numpy as np
from scipy import integrate, optimize


def bench_python():
    rng = np.random.default_rng(42)
    results = {}

    # 1. Dense Matrix Multiply 256x256 (x5)
    a = rng.standard_normal((256, 256))
    b = rng.standard_normal((256, 256))
    t0 = time.perf_counter()
    acc = 0.0
    for _ in range(5):
        c = a @ b
        acc += c[0, 0]
    results["MATMUL_256_X5_MS"] = (time.perf_counter() - t0) * 1000.0

    # Pure Python 1x 256x256 matmul for reference (extrapolated x5)
    al = a.tolist()
    bl = b.tolist()
    bt = list(zip(*bl))
    t0 = time.perf_counter()
    _ = [[sum(x * y for x, y in zip(row, col)) for col in bt] for row in al]
    results["PURE_PY_MATMUL_256_X5_MS"] = (time.perf_counter() - t0) * 1000.0 * 5.0

    # 2. Linear Solve 200x200 (x10)
    m = rng.standard_normal((200, 200)) + np.eye(200) * 15.0
    rhs = rng.standard_normal(200)
    t0 = time.perf_counter()
    for _ in range(10):
        x = np.linalg.solve(m, rhs)
        acc += x[0]
    results["SOLVE_200_X10_MS"] = (time.perf_counter() - t0) * 1000.0

    # 3. 1D FFT 65,536 points (x20)
    sig = np.sin(np.linspace(0.0, 100.0, 65536))
    t0 = time.perf_counter()
    for _ in range(20):
        mag = np.abs(np.fft.rfft(sig))
        acc += mag[10]
    results["FFT_65536_X20_MS"] = (time.perf_counter() - t0) * 1000.0

    # 4. Adaptive Quadrature (5,000 integrals with Python callback -> SciPy QUADPACK)
    def integ_fn(x):
        return math.exp(-x * x) * math.cos(5.0 * x)

    t0 = time.perf_counter()
    for _ in range(5000):
        val, _ = integrate.quad(integ_fn, 0.0, 3.0)
        acc += val
    results["QUAD_5000_MS"] = (time.perf_counter() - t0) * 1000.0

    # 5. BFGS 2D Rosenbrock Optimization (500 full solves via SciPy minimize)
    def rosenbrock(v):
        a_ = 1.0 - v[0]
        b_ = v[1] - v[0] * v[0]
        return a_ * a_ + 100.0 * b_ * b_

    x0 = np.array([-1.2, 1.0])
    t0 = time.perf_counter()
    for _ in range(500):
        res = optimize.minimize(rosenbrock, x0, method="BFGS", tol=1e-8)
        acc += res.x[0]
    results["BFGS_500_MS"] = (time.perf_counter() - t0) * 1000.0

    return results


def bench_strand(exe_path):
    out = subprocess.check_output([exe_path], text=True)
    res = {}
    for line in out.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            res[k.strip()] = float(v.strip())
    return res


def main():
    py = bench_python()
    if len(sys.argv) > 1:
        st = bench_strand(sys.argv[1])
        print(f"{'Workload':<28} {'Strand (ms)':>12} {'NumPy/SciPy (ms)':>17} {'Ratio (Py/Strand)':>18}")
        print("-" * 78)
        for key, label in [
            ("MATMUL_256_X5_MS", "Matmul 256x256 (x5)"),
            ("SOLVE_200_X10_MS", "Linear Solve 200x200 (x10)"),
            ("FFT_65536_X20_MS", "1D RFFT 65,536 pts (x20)"),
            ("QUAD_5000_MS", "Adaptive Quad (5,000x)"),
            ("BFGS_500_MS", "BFGS Rosenbrock (500x)"),
        ]:
            s_ms = st[key]
            p_ms = py[key]
            ratio = p_ms / s_ms if s_ms > 0 else 0.0
            print(f"{label:<28} {s_ms:>12.2f} {p_ms:>17.2f} {ratio:>17.2f}x")
        print(f"\nPure Python Matmul 256x256 (x5): {py['PURE_PY_MATMUL_256_X5_MS']:.2f} ms "
              f"({py['PURE_PY_MATMUL_256_X5_MS'] / st['MATMUL_256_X5_MS']:.1f}x slower than Strand)")
    else:
        for k, v in py.items():
            print(f"{k}={v:.2f}")


if __name__ == "__main__":
    main()
