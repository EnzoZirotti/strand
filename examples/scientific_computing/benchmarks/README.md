# Strand vs Python / NumPy / SciPy Numerical Benchmarks

Head-to-head comparison of AOT-compiled pure-C11 Strand (`-O3`, zero external math libraries) against Python 3.13 + NumPy 2.3.5 + SciPy 1.16.3.

## Measured Results (Windows x64, WinLibs GCC `-O3`)

| Workload | Strand (ms) | NumPy / SciPy (ms) | Speedup (Py / Strand) |
|---|---:|---:|---:|
| Dense Matmul 256×256 (×5) | 12.49 | 4.49 (OpenBLAS) | 0.36× *(345× faster than pure Python: 4,309 ms)* |
| Linear Solve 200×200 (×10) | **15.27** | 31.67 | **2.07× faster** |
| 1D RFFT 65,536 pts (×20) | 39.74 | 13.29 (pocketfft) | 0.33× |
| Adaptive Quadrature (5,000×) | **6.33** | 50.67 (QUADPACK) | **8.00× faster** |
| BFGS Rosenbrock (500 solves) | **1.10** | 3,170.24 (`scipy.optimize`) | **2,888× faster** |

Because Strand compiles mathematical objective/integrand functions directly to native C function pointers, callback-heavy workloads (adaptive quadrature, ODE solvers, BFGS/Nelder-Mead optimization) avoid Python interpreter overhead completely.

## Reproduce
```bash
cd examples/scientific_computing/benchmarks
strandc bench_strand.strand -o bench_strand
python bench_python.py ./bench_strand
```
