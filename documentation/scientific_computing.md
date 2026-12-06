# Scientific & Numerical Computing in Strand (`np`, `linalg`, `sci`, `stats`)

Strand provides a zero-dependency, AOT-compiled C11 scientific computing stack covering N-D arrays (`array` + `array.*`), dense linear algebra (`linalg.*`), signal processing / quadrature / ODEs / interpolation / optimization (`numerics.*`), and probability distributions + statistical hypothesis tests (`stats.*`).

---

## 1. N-D Arrays (`array.*` & `array`)

### Creation
- `array.new(spec)` — parses `'1, 2, 3'` (1D), `'1, 2; 3, 4'` (2D), or nested JSON `'[[[1,2],[3,4]],[[5,6],[7,8]]]'` (up to 8D).
- `array.zeros(shape)`, `array.ones(shape)`, `array.full(shape, val)` — e.g. `array.zeros('3,4,2')`.
- `array.range(start, stop, step)`, `array.linspace(start, stop, num)`, `array.logspace(start, stop, num)`.
- `array.eye(n)`, `array.diag(arr)`.
- `array.seed(s)`, `array.rand(shape)`, `array.randn(shape)`, `array.uniform(lo, hi, shape)`.
- `array.from_table(tbl, cols_csv)` — extracts selected numeric columns (or all columns when `cols_csv` is `''`) from a `table`.

### Indexing, Slicing, Shape & Combining
- `a[i]`, `a[r, c]`, `a[i] = val`, `a[r, c] = val` (supports negative indices).
- `a.at3(i, j, k)`, `a.set3(i, j, k, val)`, `a.at_nd('i,j,k,l')`, `a.set_nd('i,j,k,l', val)`.
- `a.slice(spec)` — N-D slicing with negative indices, steps, and single-index axis squeezing (`'0:2, 1:4'`, `'::-1'`, `'1, :'`).
- `a.mask(cond)` — boolean indexing where `cond[i] != 0`.
- `a.reshape(shape)` (supports `-1`), `a.flatten()`, `a.squeeze()`, `a.unsqueeze(axis)`, `a.transpose()`, `a.permute(axes_csv)`, `a.copy()`.
- `array.concat(a, b, axis)`, `array.stack(a, b, axis)`, `array.vstack(a, b)`, `array.hstack(a, b)`, `array.where(cond, x, y)`.
- `a.ndim()`, `a.size()`, `a.len()`, `a.dim(axis)`, `a.rows()`, `a.cols()`, `a.shape()`, `a.to_list()`, `a.to_table(headers_csv)`, `a.json()`, `a.free()`.

### Operators, Broadcasting, Elementwise Math & Reductions
- Operators `+`, `-`, `*`, `/` support full trailing-dimension broadcasting between `array` and `array` (e.g. `(3,1) + (1,4) -> (3,4)`), as well as array–scalar and scalar–array operations (`2.0 * a + 1.0`, `1.0 / a`, `-a`).
- Comparisons & elementwise: `a.gt(b)`, `a.ge(b)`, `a.lt(b)`, `a.le(b)`, `a.eq_arr(b)`, `a.gt_s(s)`, `a.lt_s(s)`, `a.maximum(b)`, `a.minimum(b)`, `a.abs()`, `a.sqrt()`, `a.exp()`, `a.log()`, `a.log10()`, `a.sin()`, `a.cos()`, `a.tan()`, `a.floor()`, `a.ceil()`, `a.round()`, `a.pow(p)`, `a.clip(lo, hi)`.
- Global reductions: `a.sum()`, `a.prod()`, `a.mean()`, `a.min()`, `a.max()`, `a.var()`, `a.std()`, `a.median()`, `a.quantile(q)`, `a.argmin()`, `a.argmax()`, `a.any()`, `a.all()`, `a.sort()`, `a.cumsum()`, `a.cumprod()`, `a.norm()`, `a.trace()`.
- Axis reductions: `a.sum_axis(ax)`, `a.mean_axis(ax)`, `a.min_axis(ax)`, `a.max_axis(ax)`, `a.var_axis(ax)`, `a.std_axis(ax)`, `a.argmin_axis(ax)`, `a.argmax_axis(ax)`.
- Products: `a.dot(b)`, `a.matmul(b)` (cache-blocked 2D×2D, matvec, vecmat), `array.outer(a, b)`.

---

## 2. Linear Algebra (`linalg.*`)

- Systems & Inverses: `linalg.solve(A, b)`, `linalg.inv(A)`, `linalg.pinv(A)`, `linalg.lstsq(A, b)`.
- Scalar Properties: `linalg.det(A)`, `linalg.rank(A)`, `linalg.cond(A)`, `linalg.trace(A)`, `linalg.norm(A, 'fro'|'2'|'1'|'inf')`.
- Decompositions:
  - Cholesky (`A = L L^T`): `linalg.cholesky(A)`
  - Partial-Pivoting LU (`P A = L U`): `linalg.lu_l(A)`, `linalg.lu_u(A)`, `linalg.lu_p(A)`
  - Reduced Householder QR (`A = Q R`): `linalg.qr_q(A)`, `linalg.qr_r(A)`
  - Thin One-Sided Jacobi SVD (`A = U diag(S) Vt`): `linalg.svd_u(A)`, `linalg.svd_s(A)`, `linalg.svd_vt(A)`
  - Symmetric Eigendecomposition (`A = V diag(w) V^T`): `linalg.eigvals(A)`, `linalg.eigvecs(A)`
  - General Real Eigenvalues (Upper Hessenberg + Shifted QR): `linalg.eig_real(A)`

---

## 3. Signal Processing, Integration, ODEs, Interpolation & Optimization (`numerics.*`)

- **FFT & Convolution**: `numerics.fft_real(x)`, `numerics.fft_imag(x)`, `numerics.ifft_real(re, im)`, `numerics.ifft_imag(re, im)`, `numerics.rfft_mag(x)`, `numerics.fftfreq(n, d)`, `numerics.convolve(a, b)` (Radix-2 Cooley-Tukey + Bluestein `O(N log N)` for arbitrary lengths).
- **Integration**: `numerics.trapz(y, x)`, `numerics.simpson(y, x)`, `numerics.quad(fn_f1, a, b)` (adaptive Gauss-Kronrod G7-K15).
- **ODE Solvers**:
  - `numerics.ode_rk4(fn_ode1, y0, t0, t1, steps)` -> `(steps+1, 2)` `[t, y]`
  - `numerics.ode_rk45(fn_ode1, y0, t0, t1, tol)` -> adaptive Dormand-Prince RK45
  - `numerics.ode_sys_rk4(fn_ode_sys, y0_arr, t0, t1, steps)` -> coupled N-D system `[t, y0, y1, ...]`
- **Interpolation & Fitting**: `numerics.interp_linear(x, y, x_new)`, `numerics.interp_cubic(x, y, x_new)` (natural cubic spline), `numerics.polyfit(x, y, deg)`, `numerics.polyval(coeffs, x_new)`.
- **Root Finding & Optimization**:
  - `numerics.brentq(fn_f1, a, b, tol)`, `numerics.newton(fn_f1, x0, tol)`
  - `numerics.minimize_1d(fn_f1, a, b, tol)` (Brent bounded 1D)
  - `numerics.minimize_nm(fn_fnd, x0, tol, max_iter)` (Nelder-Mead simplex)
  - `numerics.minimize_bfgs(fn_fnd, x0, tol, max_iter)` (Quasi-Newton BFGS)

---

## 4. Probability Distributions & Statistical Tests (`stats.*`)

- **Distributions**:
  - Normal: `stats.norm_pdf(x, mu, sd)`, `stats.norm_cdf(x, mu, sd)`, `stats.norm_ppf(p, mu, sd)`
  - Student-t: `stats.t_pdf(x, df)`, `stats.t_cdf(x, df)`, `stats.t_ppf(p, df)`
  - Chi-square: `stats.chi2_pdf(x, df)`, `stats.chi2_cdf(x, df)`, `stats.chi2_ppf(p, df)`
  - F-distribution: `stats.f_cdf(x, d1, d2)`
  - Binomial: `stats.binom_pmf(k, n, p)`, `stats.binom_cdf(k, n, p)`
  - Poisson: `stats.poisson_pmf(k, lam)`, `stats.poisson_cdf(k, lam)`
- **Hypothesis Tests** (each returns a `map` with `statistic`, `pvalue`, `df`, etc.):
  - `stats.ttest_1samp(sample, popmean)`
  - `stats.ttest_ind(a, b)` (Welch's two-sample t-test)
  - `stats.ttest_rel(a, b)` (Paired t-test)
  - `stats.chisquare(observed, expected)`
  - `stats.chi2_contingency(matrix_2d)`
  - `stats.anova(values_1d, group_ids_1d)` (One-way ANOVA for arbitrary unequal groups)
  - `stats.pearsonr(x, y)`, `stats.spearmanr(x, y)`, `stats.mannwhitneyu(a, b)`

---

## Runnable Examples & Benchmarks

- **Scientific Computing Lab**: [`examples/scientific_computing/numerical_lab/`](../examples/scientific_computing/numerical_lab/README.md)
- **Strand Native Numerical Benchmarks**: [`examples/scientific_computing/benchmarks/`](../examples/scientific_computing/benchmarks/README.md)
