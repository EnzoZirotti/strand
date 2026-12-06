# Strand Native Numerical Benchmarks

Standalone AOT-compiled pure-C11 numerical benchmark suite (`-O3`, zero external math libraries).

## Reference Timings (Windows x64, WinLibs GCC `-O3`)

| Workload | Strand (ms) |
|---|---:|
| Dense Matmul 256×256 (×5) | 12.49 |
| Linear Solve 200×200 (×10) | 15.27 |
| 1D RFFT 65,536 pts (×20) | 39.74 |
| Adaptive Quadrature (5,000×) | 6.33 |
| BFGS Rosenbrock (500 solves) | 1.10 |

Because Strand compiles mathematical objective and integrand functions directly to native C function pointers, callback-heavy workloads (adaptive quadrature, ODE solvers, BFGS/Nelder-Mead optimization) execute at full native speed.

## Reproduce
```bash
cd examples/scientific_computing/benchmarks
strandc bench_strand.strand -o bench_strand
./bench_strand
```
