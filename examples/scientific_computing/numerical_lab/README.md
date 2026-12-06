# Strand Scientific Computing Lab (`examples/scientific_computing/numerical_lab`)

End-to-end pure-C11 numerical & scientific computing showcase covering:
- **N-D Arrays (`array.*` / `array`)**: creation, broadcasting (`(3,4)+(4,)`, `(3,1)+(1,4)`), N-D slicing (`0:2, 1:4`, `::-1`), boolean masking, elementwise math, and axis-wise reductions.
- **Linear Algebra (`linalg.*`)**: `solve`, `inv`, `det`, `cholesky`, `LU`, Householder `QR`, One-Sided Jacobi `SVD` (tall & wide), `rank`, symmetric `eigh`, and general Hessenberg QR `eig_real`.
- **Signal Processing (`numerics.*`)**: Radix-2 & arbitrary-length Bluestein `FFT`/`IFFT`/`RFFT`, and `convolve`.
- **Calculus, ODEs, Interpolation & Optimization (`numerics.*`)**: `trapz`, `simpson`, adaptive Gauss-Kronrod `quad`, `ode_rk4`, adaptive Dormand-Prince `ode_rk45`, coupled Lotka-Volterra `ode_sys_rk4`, natural cubic spline `interp_cubic`, `polyfit`/`polyval`, `brentq`, `newton`, `minimize_1d`, Nelder-Mead, and Quasi-Newton BFGS on the Rosenbrock function.
- **Statistical Inference (`stats.*`)**: Normal, Student-t, Chi-square, F, Binomial, Poisson distributions + 1-sample / Welch 2-sample / paired t-tests, Chi-square goodness-of-fit & contingency, One-way ANOVA, Pearson r, Spearman rho, and Mann-Whitney U.

## Run
```bash
cd examples/scientific_computing/numerical_lab
strandc main.strand -o numerical_lab
./numerical_lab
```
