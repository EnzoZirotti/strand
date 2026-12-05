#include "strand_num_int.h"
#include "strand_rt.h"

/* ============================================================================
 * Strand Native Scientific Computing & Statistical Inference (SciPy-style)
 * - FFT / IFFT / RFFT / Convolution (Radix-2 Cooley-Tukey + Bluestein)
 * - Numerical Integration (Trapz, Simpson, Adaptive Gauss-Kronrod G7-K15)
 * - ODE Solvers (RK4, Adaptive Dormand-Prince RK45, Coupled N-D Systems)
 * - Interpolation & Fitting (Linear, Natural Cubic Spline, Polyfit/Polyval)
 * - Optimization & Root Finding (Brentq, Newton, 1D Brent, Nelder-Mead, BFGS)
 * - Distributions (Normal, t, Chi2, F, Binomial, Poisson) & Hypothesis Tests
 * ============================================================================ */

typedef double (*SciFn1)(double);
typedef double (*SciOde1)(double, double);
typedef double (*SciFnNd)(void *);
typedef void *(*SciOdeSys)(double, void *);

/* ============================================================================
 * 1. FFT / IFFT / RFFT / FFTFREQ / CONVOLVE
 * ============================================================================ */

static void fft_radix2(double *re, double *im, int n, int inverse) {
    /* Bit-reversal permutation */
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            double tr = re[i]; re[i] = re[j]; re[j] = tr;
            double ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    double dir = inverse ? 2.0 * M_PI : -2.0 * M_PI;
    for (int len = 2; len <= n; len <<= 1) {
        double ang = dir / (double)len;
        double wlen_r = cos(ang), wlen_i = sin(ang);
        int half = len >> 1;
        for (int i = 0; i < n; i += len) {
            double wr = 1.0, wi = 0.0;
            for (int j = 0; j < half; j++) {
                double ur = re[i + j], ui = im[i + j];
                double vr = re[i + j + half] * wr - im[i + j + half] * wi;
                double vi = re[i + j + half] * wi + im[i + j + half] * wr;
                re[i + j] = ur + vr;
                im[i + j] = ui + vi;
                re[i + j + half] = ur - vr;
                im[i + j + half] = ui - vi;
                double nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }
    if (inverse) {
        double inv_n = 1.0 / (double)n;
        for (int i = 0; i < n; i++) { re[i] *= inv_n; im[i] *= inv_n; }
    }
}

static void fft_general(double *re, double *im, int n, int inverse) {
    if (n <= 1) return;
    if ((n & (n - 1)) == 0) {
        fft_radix2(re, im, n, inverse);
        return;
    }
    /* Bluestein's algorithm for arbitrary N in O(N log N) */
    int m = 1;
    while (m < 2 * n - 1) m <<= 1;
    double *ar = (double *)calloc((size_t)m, sizeof(double));
    double *ai = (double *)calloc((size_t)m, sizeof(double));
    double *br = (double *)calloc((size_t)m, sizeof(double));
    double *bi = (double *)calloc((size_t)m, sizeof(double));
    double *wr = (double *)malloc((size_t)n * sizeof(double));
    double *wi = (double *)malloc((size_t)n * sizeof(double));
    if (!ar || !ai || !br || !bi || !wr || !wi) {
        free(ar); free(ai); free(br); free(bi); free(wr); free(wi);
        return;
    }
    double sign = inverse ? 1.0 : -1.0;
    for (int k = 0; k < n; k++) {
        double ang = sign * M_PI * (double)((int64_t)k * (int64_t)k % (2LL * n)) / (double)n;
        wr[k] = cos(ang);
        wi[k] = sin(ang);
        ar[k] = re[k] * wr[k] - im[k] * wi[k];
        ai[k] = re[k] * wi[k] + im[k] * wr[k];
    }
    br[0] = wr[0]; bi[0] = -wi[0];
    for (int k = 1; k < n; k++) {
        br[k] = br[m - k] = wr[k];
        bi[k] = bi[m - k] = -wi[k];
    }
    fft_radix2(ar, ai, m, 0);
    fft_radix2(br, bi, m, 0);
    for (int k = 0; k < m; k++) {
        double cr = ar[k] * br[k] - ai[k] * bi[k];
        double ci = ar[k] * bi[k] + ai[k] * br[k];
        ar[k] = cr; ai[k] = ci;
    }
    fft_radix2(ar, ai, m, 1);
    double scale = inverse ? (1.0 / (double)n) : 1.0;
    for (int k = 0; k < n; k++) {
        re[k] = (ar[k] * wr[k] - ai[k] * wi[k]) * scale;
        im[k] = (ar[k] * wi[k] + ai[k] * wr[k]) * scale;
    }
    free(ar); free(ai); free(br); free(bi); free(wr); free(wi);
}

void *strand_sci_fft_real(const void *px) {
    const StrandArray *x = nd_check(px);
    if (!x || x->size == 0) return nd_alloc_1d(0);
    int n = (int)x->size;
    StrandArray *re = nd_alloc_1d(n);
    double *im = (double *)calloc((size_t)n, sizeof(double));
    if (re && im) {
        memcpy(re->data, x->data, (size_t)n * sizeof(double));
        fft_general(re->data, im, n, 0);
    }
    free(im);
    return re;
}

void *strand_sci_fft_imag(const void *px) {
    const StrandArray *x = nd_check(px);
    if (!x || x->size == 0) return nd_alloc_1d(0);
    int n = (int)x->size;
    double *re = (double *)malloc((size_t)n * sizeof(double));
    StrandArray *im = nd_alloc_1d(n);
    if (re && im) {
        memcpy(re, x->data, (size_t)n * sizeof(double));
        fft_general(re, im->data, n, 0);
    }
    free(re);
    return im;
}

void *strand_sci_ifft_real(const void *pre, const void *pim) {
    const StrandArray *r = nd_check(pre);
    const StrandArray *im_in = nd_check(pim);
    if (!r || !im_in || r->size == 0 || r->size != im_in->size) return nd_alloc_1d(0);
    int n = (int)r->size;
    StrandArray *re = nd_alloc_1d(n);
    double *im = (double *)malloc((size_t)n * sizeof(double));
    if (re && im) {
        memcpy(re->data, r->data, (size_t)n * sizeof(double));
        memcpy(im, im_in->data, (size_t)n * sizeof(double));
        fft_general(re->data, im, n, 1);
    }
    free(im);
    return re;
}

void *strand_sci_ifft_imag(const void *pre, const void *pim) {
    const StrandArray *r = nd_check(pre);
    const StrandArray *im_in = nd_check(pim);
    if (!r || !im_in || r->size == 0 || r->size != im_in->size) return nd_alloc_1d(0);
    int n = (int)r->size;
    double *re = (double *)malloc((size_t)n * sizeof(double));
    StrandArray *im = nd_alloc_1d(n);
    if (re && im) {
        memcpy(re, r->data, (size_t)n * sizeof(double));
        memcpy(im->data, im_in->data, (size_t)n * sizeof(double));
        fft_general(re, im->data, n, 1);
    }
    free(re);
    return im;
}

void *strand_sci_rfft_mag(const void *px) {
    const StrandArray *x = nd_check(px);
    if (!x || x->size == 0) return nd_alloc_1d(0);
    int n = (int)x->size;
    double *re = (double *)malloc((size_t)n * sizeof(double));
    double *im = (double *)calloc((size_t)n, sizeof(double));
    int out_n = n / 2 + 1;
    StrandArray *mag = nd_alloc_1d(out_n);
    if (re && im && mag) {
        memcpy(re, x->data, (size_t)n * sizeof(double));
        fft_general(re, im, n, 0);
        for (int i = 0; i < out_n; i++) mag->data[i] = hypot(re[i], im[i]);
    }
    free(re); free(im);
    return mag;
}

void *strand_sci_fftfreq(int64_t n, double d) {
    if (n <= 0 || d == 0.0) return nd_alloc_1d(0);
    StrandArray *f = nd_alloc_1d(n);
    if (!f) return NULL;
    double scale = 1.0 / ((double)n * d);
    int64_t pos_end = (n - 1) / 2 + 1;
    for (int64_t i = 0; i < pos_end; i++) f->data[i] = (double)i * scale;
    for (int64_t i = pos_end; i < n; i++) f->data[i] = (double)(i - n) * scale;
    return f;
}

void *strand_sci_convolve(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b || a->size == 0 || b->size == 0) return nd_alloc_1d(0);
    int64_t na = a->size, nb = b->size, nc = na + nb - 1;
    StrandArray *c = nd_alloc_1d(nc);
    if (!c) return NULL;
    for (int64_t i = 0; i < na; i++) {
        double ai = a->data[i];
        for (int64_t j = 0; j < nb; j++) c->data[i + j] += ai * b->data[j];
    }
    return c;
}

/* ============================================================================
 * 2. Numerical Integration (Trapz, Simpson, Adaptive Gauss-Kronrod G7-K15)
 * ============================================================================ */

double strand_sci_trapz(const void *py, const void *px) {
    const StrandArray *y = nd_check(py);
    const StrandArray *x = nd_check(px);
    if (!y || !x || y->size < 2 || x->size != y->size) return 0.0;
    double sum = 0.0;
    for (int64_t i = 0; i < y->size - 1; i++) {
        sum += 0.5 * (y->data[i] + y->data[i + 1]) * (x->data[i + 1] - x->data[i]);
    }
    return sum;
}

double strand_sci_simpson(const void *py, const void *px) {
    const StrandArray *y = nd_check(py);
    const StrandArray *x = nd_check(px);
    if (!y || !x || y->size < 2 || x->size != y->size) return 0.0;
    int64_t n = y->size;
    if (n == 2) return strand_sci_trapz(py, px);
    double sum = 0.0;
    int64_t i = 0;
    for (; i + 2 < n; i += 2) {
        double h0 = x->data[i + 1] - x->data[i];
        double h1 = x->data[i + 2] - x->data[i + 1];
        double hsum = h0 + h1;
        if (fabs(h0) < 1e-15 || fabs(h1) < 1e-15) continue;
        double hprod = h0 * h1;
        double hrat = h0 / h1;
        double c0 = (2.0 - 1.0 / hrat) * hsum / 6.0;
        double c1 = hsum * hsum * hsum / (6.0 * hprod);
        double c2 = (2.0 - hrat) * hsum / 6.0;
        sum += c0 * y->data[i] + c1 * y->data[i + 1] + c2 * y->data[i + 2];
    }
    if (i == n - 2) {
        sum += 0.5 * (y->data[n - 2] + y->data[n - 1]) * (x->data[n - 1] - x->data[n - 2]);
    }
    return sum;
}

static void gk15_eval(SciFn1 f, double a, double b, double *res_k, double *err_out) {
    static const double xgk[8] = {
        0.991455371120812639206854697526329,
        0.949107912342758524526189684047851,
        0.864864423359769072789712788640926,
        0.741531185599394439863864773280788,
        0.586087235467691130294144838258730,
        0.405845151377397166906606412076961,
        0.207784955007898467600689403773245,
        0.0
    };
    static const double wgk[8] = {
        0.022935322010529224963732008058970,
        0.063092092629978553290700663189204,
        0.104790010322250183839876322541518,
        0.140653259715525918745189590510238,
        0.169004726639267902826583426598550,
        0.190350578064785409913256402421014,
        0.204432940075298892414161999234649,
        0.209482141084727828012999174891714
    };
    static const double wg[4] = {
        0.129484966168869693270611432679082,
        0.279705391489276667901467771423780,
        0.381830050505118944950369775488975,
        0.417959183673469387755102040816327
    };
    double c = 0.5 * (a + b), h = 0.5 * (b - a);
    double fc = f(c);
    double rg = wg[3] * fc;
    double rk = wgk[7] * fc;
    for (int j = 0; j < 7; j++) {
        double dx = h * xgk[j];
        double fsum = f(c - dx) + f(c + dx);
        rk += wgk[j] * fsum;
        if (j % 2 == 1) rg += wg[j / 2] * fsum;
    }
    rk *= h; rg *= h;
    *res_k = rk;
    *err_out = fabs(rk - rg);
}

static double quad_rec(SciFn1 f, double a, double b, double tol, int depth) {
    double r = 0.0, e = 0.0;
    gk15_eval(f, a, b, &r, &e);
    if (e <= tol || depth <= 0 || fabs(b - a) < 1e-14) return r;
    double mid = 0.5 * (a + b);
    return quad_rec(f, a, mid, tol * 0.5, depth - 1) +
           quad_rec(f, mid, b, tol * 0.5, depth - 1);
}

double strand_sci_quad(void *fn_ptr, double a, double b) {
    if (!fn_ptr) return 0.0;
    SciFn1 f = (SciFn1)fn_ptr;
    return quad_rec(f, a, b, 1e-10, 14);
}

/* ============================================================================
 * 3. ODE Solvers (RK4, Adaptive Dormand-Prince RK45, Coupled N-D Systems)
 * ============================================================================ */

void *strand_sci_ode_rk4(void *fn_ptr, double y0, double t0, double t1, int64_t steps) {
    if (!fn_ptr || steps < 1) return nd_alloc_2d(0, 2);
    SciOde1 f = (SciOde1)fn_ptr;
    StrandArray *out = nd_alloc_2d(steps + 1, 2);
    if (!out) return NULL;
    double h = (t1 - t0) / (double)steps;
    double t = t0, y = y0;
    out->data[0] = t; out->data[1] = y;
    for (int64_t i = 1; i <= steps; i++) {
        double k1 = f(t, y);
        double k2 = f(t + 0.5 * h, y + 0.5 * h * k1);
        double k3 = f(t + 0.5 * h, y + 0.5 * h * k2);
        double k4 = f(t + h, y + h * k3);
        y += (h / 6.0) * (k1 + 2.0 * k2 + 2.0 * k3 + k4);
        t = (i == steps) ? t1 : (t0 + (double)i * h);
        out->data[i * 2] = t;
        out->data[i * 2 + 1] = y;
    }
    return out;
}

void *strand_sci_ode_rk45(void *fn_ptr, double y0, double t0, double t1, double tol) {
    if (!fn_ptr) return nd_alloc_2d(0, 2);
    if (tol <= 0.0) tol = 1e-7;
    SciOde1 f = (SciOde1)fn_ptr;
    int cap = 256, len = 0;
    double *ts = (double *)malloc((size_t)cap * sizeof(double));
    double *ys = (double *)malloc((size_t)cap * sizeof(double));
    if (!ts || !ys) { free(ts); free(ys); return nd_alloc_2d(0, 2); }
    double t = t0, y = y0;
    double dir = (t1 >= t0) ? 1.0 : -1.0;
    double h = (t1 - t0) / 50.0;
    if (fabs(h) < 1e-12) h = dir * 1e-4;
    ts[len] = t; ys[len] = y; len++;

    for (int iter = 0; iter < 50000 && dir * (t1 - t) > 1e-12; iter++) {
        if (dir * (t + h - t1) > 0.0) h = t1 - t;
        double k1 = f(t, y);
        double k2 = f(t + h / 5.0, y + h * k1 / 5.0);
        double k3 = f(t + h * 3.0 / 10.0, y + h * (3.0 * k1 + 9.0 * k2) / 40.0);
        double k4 = f(t + h * 4.0 / 5.0, y + h * (44.0 * k1 / 45.0 - 56.0 * k2 / 15.0 + 32.0 * k3 / 9.0));
        double k5 = f(t + h * 8.0 / 9.0, y + h * (19372.0 * k1 / 6561.0 - 25360.0 * k2 / 2187.0 + 64448.0 * k3 / 6561.0 - 212.0 * k4 / 729.0));
        double k6 = f(t + h, y + h * (9017.0 * k1 / 3168.0 - 355.0 * k2 / 33.0 + 46732.0 * k3 / 5247.0 + 49.0 * k4 / 176.0 - 5103.0 * k5 / 18656.0));
        double y5 = y + h * (35.0 * k1 / 384.0 + 500.0 * k3 / 1113.0 + 125.0 * k4 / 192.0 - 2187.0 * k5 / 6784.0 + 11.0 * k6 / 84.0);
        double k7 = f(t + h, y5);
        double y4 = y + h * (5179.0 * k1 / 57600.0 + 7571.0 * k3 / 16695.0 + 393.0 * k4 / 640.0 - 92097.0 * k5 / 339200.0 + 187.0 * k6 / 2100.0 + k7 / 40.0);
        double err = fabs(y5 - y4);
        double sc = tol * (1.0 + fabs(y5));
        if (err <= sc || fabs(h) < 1e-12) {
            t += h; y = y5;
            if (len >= cap) {
                cap *= 2;
                ts = (double *)realloc(ts, (size_t)cap * sizeof(double));
                ys = (double *)realloc(ys, (size_t)cap * sizeof(double));
            }
            ts[len] = t; ys[len] = y; len++;
        }
        double fac = (err < 1e-18) ? 2.0 : (0.9 * pow(sc / err, 0.2));
        if (fac < 0.2) fac = 0.2;
        if (fac > 4.0) fac = 4.0;
        h *= fac;
    }
    StrandArray *out = nd_alloc_2d(len, 2);
    if (out) {
        for (int i = 0; i < len; i++) { out->data[i * 2] = ts[i]; out->data[i * 2 + 1] = ys[i]; }
    }
    free(ts); free(ys);
    return out;
}

void *strand_sci_ode_sys_rk4(void *fn_ptr, const void *py0, double t0, double t1, int64_t steps) {
    const StrandArray *y0 = nd_check(py0);
    if (!fn_ptr || !y0 || y0->size == 0 || steps < 1) return nd_alloc_2d(0, 0);
    SciOdeSys f = (SciOdeSys)fn_ptr;
    int64_t d = y0->size;
    StrandArray *out = nd_alloc_2d(steps + 1, d + 1);
    StrandArray *y = nd_clone(y0);
    StrandArray *yt = nd_alloc_1d(d);
    if (!out || !y || !yt) { strand_nd_free(out); strand_nd_free(y); strand_nd_free(yt); return nd_alloc_2d(0, 0); }

    double h = (t1 - t0) / (double)steps;
    double t = t0;
    out->data[0] = t;
    for (int64_t j = 0; j < d; j++) out->data[1 + j] = y->data[j];

    for (int64_t i = 1; i <= steps; i++) {
        StrandArray *k1 = nd_check(f(t, y));
        for (int64_t j = 0; j < d; j++) yt->data[j] = y->data[j] + 0.5 * h * (k1 ? k1->data[j] : 0.0);
        StrandArray *k2 = nd_check(f(t + 0.5 * h, yt));
        for (int64_t j = 0; j < d; j++) yt->data[j] = y->data[j] + 0.5 * h * (k2 ? k2->data[j] : 0.0);
        StrandArray *k3 = nd_check(f(t + 0.5 * h, yt));
        for (int64_t j = 0; j < d; j++) yt->data[j] = y->data[j] + h * (k3 ? k3->data[j] : 0.0);
        StrandArray *k4 = nd_check(f(t + h, yt));
        for (int64_t j = 0; j < d; j++) {
            double dk = ((k1 ? k1->data[j] : 0.0) + 2.0 * (k2 ? k2->data[j] : 0.0) +
                         2.0 * (k3 ? k3->data[j] : 0.0) + (k4 ? k4->data[j] : 0.0)) / 6.0;
            y->data[j] += h * dk;
        }
        strand_nd_free(k1); strand_nd_free(k2); strand_nd_free(k3); strand_nd_free(k4);
        t = (i == steps) ? t1 : (t0 + (double)i * h);
        out->data[i * (d + 1)] = t;
        for (int64_t j = 0; j < d; j++) out->data[i * (d + 1) + 1 + j] = y->data[j];
    }
    strand_nd_free(y);
    strand_nd_free(yt);
    return out;
}

/* ============================================================================
 * 4. Interpolation & Polynomial Fitting (Linear, Natural Cubic Spline, Polyfit)
 * ============================================================================ */

static int64_t find_interval(const double *x, int64_t n, double xv) {
    if (xv <= x[0]) return 0;
    if (xv >= x[n - 1]) return n - 2;
    int64_t lo = 0, hi = n - 2;
    while (lo <= hi) {
        int64_t mid = (lo + hi) / 2;
        if (xv >= x[mid] && xv <= x[mid + 1]) return mid;
        if (xv < x[mid]) hi = mid - 1; else lo = mid + 1;
    }
    return n - 2;
}

void *strand_sci_interp_linear(const void *px, const void *py, const void *pxn) {
    const StrandArray *x = nd_check(px), *y = nd_check(py), *xn = nd_check(pxn);
    if (!x || !y || !xn || x->size < 2 || x->size != y->size) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(xn->size);
    if (!out) return NULL;
    for (int64_t i = 0; i < xn->size; i++) {
        double v = xn->data[i];
        if (v <= x->data[0]) { out->data[i] = y->data[0]; continue; }
        if (v >= x->data[x->size - 1]) { out->data[i] = y->data[y->size - 1]; continue; }
        int64_t k = find_interval(x->data, x->size, v);
        double dx = x->data[k + 1] - x->data[k];
        double t = (dx != 0.0) ? ((v - x->data[k]) / dx) : 0.0;
        out->data[i] = y->data[k] + t * (y->data[k + 1] - y->data[k]);
    }
    return out;
}

void *strand_sci_interp_cubic(const void *px, const void *py, const void *pxn) {
    const StrandArray *x = nd_check(px), *y = nd_check(py), *xn = nd_check(pxn);
    if (!x || !y || !xn || x->size < 2 || x->size != y->size) return nd_alloc_1d(0);
    if (x->size == 2) return strand_sci_interp_linear(px, py, pxn);
    int64_t n = x->size;
    double *h = (double *)malloc((size_t)(n - 1) * sizeof(double));
    double *alpha = (double *)calloc((size_t)n, sizeof(double));
    double *l = (double *)calloc((size_t)n, sizeof(double));
    double *mu = (double *)calloc((size_t)n, sizeof(double));
    double *z = (double *)calloc((size_t)n, sizeof(double));
    double *c = (double *)calloc((size_t)n, sizeof(double));
    double *b = (double *)calloc((size_t)(n - 1), sizeof(double));
    double *d = (double *)calloc((size_t)(n - 1), sizeof(double));
    if (!h || !alpha || !l || !mu || !z || !c || !b || !d) {
        free(h); free(alpha); free(l); free(mu); free(z); free(c); free(b); free(d);
        return nd_alloc_1d(0);
    }
    for (int64_t i = 0; i < n - 1; i++) h[i] = x->data[i + 1] - x->data[i];
    for (int64_t i = 1; i < n - 1; i++) {
        alpha[i] = 3.0 * ((y->data[i + 1] - y->data[i]) / h[i] - (y->data[i] - y->data[i - 1]) / h[i - 1]);
    }
    l[0] = 1.0;
    for (int64_t i = 1; i < n - 1; i++) {
        l[i] = 2.0 * (x->data[i + 1] - x->data[i - 1]) - h[i - 1] * mu[i - 1];
        mu[i] = h[i] / l[i];
        z[i] = (alpha[i] - h[i - 1] * z[i - 1]) / l[i];
    }
    l[n - 1] = 1.0;
    for (int64_t j = n - 2; j >= 0; j--) {
        c[j] = z[j] - mu[j] * c[j + 1];
        b[j] = (y->data[j + 1] - y->data[j]) / h[j] - h[j] * (c[j + 1] + 2.0 * c[j]) / 3.0;
        d[j] = (c[j + 1] - c[j]) / (3.0 * h[j]);
    }

    StrandArray *out = nd_alloc_1d(xn->size);
    if (out) {
        for (int64_t i = 0; i < xn->size; i++) {
            double v = xn->data[i];
            int64_t k = find_interval(x->data, n, v);
            double dx = v - x->data[k];
            out->data[i] = y->data[k] + dx * (b[k] + dx * (c[k] + dx * d[k]));
        }
    }
    free(h); free(alpha); free(l); free(mu); free(z); free(c); free(b); free(d);
    return out;
}

void *strand_sci_polyfit(const void *px, const void *py, int64_t deg) {
    const StrandArray *x = nd_check(px), *y = nd_check(py);
    if (!x || !y || x->size == 0 || x->size != y->size || deg < 0) return nd_alloc_1d(0);
    int m = (int)x->size, cols = (int)deg + 1;
    StrandArray *V = nd_alloc_2d(m, cols);
    if (!V) return NULL;
    for (int i = 0; i < m; i++) {
        double p = 1.0;
        for (int j = cols - 1; j >= 0; j--) {
            V->data[i * cols + j] = p;
            p *= x->data[i];
        }
    }
    void *coeffs = strand_linalg_lstsq(V, py);
    strand_nd_free(V);
    return coeffs;
}

void *strand_sci_polyval(const void *pc, const void *px) {
    const StrandArray *c = nd_check(pc), *x = nd_check(px);
    if (!c || !x || c->size == 0) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc(x->ndim, x->shape);
    if (!out) return NULL;
    for (int64_t i = 0; i < x->size; i++) {
        double xv = x->data[i], acc = 0.0;
        for (int64_t j = 0; j < c->size; j++) acc = acc * xv + c->data[j];
        out->data[i] = acc;
    }
    return out;
}

/* ============================================================================
 * 5. Root Finding & Optimization (Brentq, Newton, 1D Brent, Nelder-Mead, BFGS)
 * ============================================================================ */

double strand_sci_brentq(void *fn_ptr, double a, double b, double tol) {
    if (!fn_ptr) return NAN;
    if (tol <= 0.0) tol = 1e-12;
    SciFn1 f = (SciFn1)fn_ptr;
    double fa = f(a), fb = f(b);
    if (fabs(fa) <= tol) return a;
    if (fabs(fb) <= tol) return b;
    if (fa * fb > 0.0) return NAN;
    double c = a, fc = fa, d = b - a, e = d;
    for (int iter = 0; iter < 200; iter++) {
        if (fb * fc > 0.0) { c = a; fc = fa; d = e = b - a; }
        if (fabs(fc) < fabs(fb)) {
            a = b; b = c; c = a;
            fa = fb; fb = fc; fc = fa;
        }
        double tol1 = 2.0 * DBL_EPSILON * fabs(b) + 0.5 * tol;
        double xm = 0.5 * (c - b);
        if (fabs(xm) <= tol1 || fb == 0.0) return b;
        if (fabs(e) >= tol1 && fabs(fa) > fabs(fb)) {
            double s = fb / fa, p, q;
            if (a == c) { p = 2.0 * xm * s; q = 1.0 - s; }
            else {
                q = fa / fc; double r = fb / fc;
                p = s * (2.0 * xm * q * (q - r) - (b - a) * (r - 1.0));
                q = (q - 1.0) * (r - 1.0) * (s - 1.0);
            }
            if (p > 0.0) q = -q;
            p = fabs(p);
            double min1 = 3.0 * xm * q - fabs(tol1 * q);
            double min2 = fabs(e * q);
            if (2.0 * p < (min1 < min2 ? min1 : min2)) { e = d; d = p / q; }
            else { d = xm; e = d; }
        } else { d = xm; e = d; }
        a = b; fa = fb;
        if (fabs(d) > tol1) b += d;
        else b += (xm >= 0.0 ? tol1 : -tol1);
        fb = f(b);
    }
    return b;
}

double strand_sci_newton(void *fn_ptr, double x0, double tol) {
    if (!fn_ptr) return NAN;
    if (tol <= 0.0) tol = 1e-12;
    SciFn1 f = (SciFn1)fn_ptr;
    double x = x0;
    for (int iter = 0; iter < 200; iter++) {
        double fx = f(x);
        if (fabs(fx) < tol) return x;
        double h = 1e-7 * (1.0 + fabs(x));
        double df = (f(x + h) - f(x - h)) / (2.0 * h);
        if (fabs(df) < 1e-15) break;
        double step = fx / df;
        x -= step;
        if (fabs(step) < tol) return x;
    }
    return x;
}

double strand_sci_minimize_1d(void *fn_ptr, double a, double b, double tol) {
    if (!fn_ptr) return NAN;
    if (tol <= 0.0) tol = 1e-9;
    SciFn1 f = (SciFn1)fn_ptr;
    const double gr = 0.3819660112501051; /* (3 - sqrt(5))/2 */
    double x = a + gr * (b - a), w = x, v = x;
    double fx = f(x), fw = fx, fv = fx;
    double d = 0.0, e = 0.0;
    for (int iter = 0; iter < 300; iter++) {
        double m = 0.5 * (a + b);
        double tol1 = tol * fabs(x) + 1e-12;
        double tol2 = 2.0 * tol1;
        if (fabs(x - m) <= tol2 - 0.5 * (b - a)) return x;
        double p = 0.0, q = 0.0, r = 0.0;
        if (fabs(e) > tol1) {
            r = (x - w) * (fx - fv);
            q = (x - v) * (fx - fw);
            p = (x - v) * q - (x - w) * r;
            q = 2.0 * (q - r);
            if (q > 0.0) p = -p; else q = -q;
            r = e; e = d;
        }
        double u;
        if (fabs(p) < fabs(0.5 * q * r) && p > q * (a - x) && p < q * (b - x)) {
            d = p / q; u = x + d;
            if ((u - a) < tol2 || (b - u) < tol2) d = (x < m) ? tol1 : -tol1;
        } else {
            e = (x < m) ? (b - x) : (a - x);
            d = gr * e;
        }
        u = (fabs(d) >= tol1) ? (x + d) : (x + (d > 0.0 ? tol1 : -tol1));
        double fu = f(u);
        if (fu <= fx) {
            if (u < x) b = x; else a = x;
            v = w; fv = fw; w = x; fw = fx; x = u; fx = fu;
        } else {
            if (u < x) a = u; else b = u;
            if (fu <= fw || w == x) { v = w; fv = fw; w = u; fw = fu; }
            else if (fu <= fv || v == x || v == w) { v = u; fv = fu; }
        }
    }
    return x;
}

void *strand_sci_minimize_nm(void *fn_ptr, const void *px0, double tol, int64_t max_iter) {
    const StrandArray *x0 = nd_check(px0);
    if (!fn_ptr || !x0 || x0->size == 0) return nd_alloc_1d(0);
    if (tol <= 0.0) tol = 1e-8;
    if (max_iter <= 0) max_iter = 2000;
    SciFnNd f = (SciFnNd)fn_ptr;
    int n = (int)x0->size;
    int m = n + 1;

    double *simp = (double *)malloc((size_t)m * (size_t)n * sizeof(double));
    double *fval = (double *)malloc((size_t)m * sizeof(double));
    double *cent = (double *)malloc((size_t)n * sizeof(double));
    StrandArray *probe = nd_alloc_1d(n);
    if (!simp || !fval || !cent || !probe) {
        free(simp); free(fval); free(cent); strand_nd_free(probe);
        return nd_alloc_1d(0);
    }

    for (int i = 0; i < m; i++) {
        memcpy(simp + i * n, x0->data, (size_t)n * sizeof(double));
        if (i > 0) {
            double v = simp[i * n + (i - 1)];
            simp[i * n + (i - 1)] = (fabs(v) > 1e-6) ? (v * 1.05) : 0.00025;
        }
        memcpy(probe->data, simp + i * n, (size_t)n * sizeof(double));
        fval[i] = f(probe);
    }

    int *ord = (int *)malloc((size_t)m * sizeof(int));
    for (int i = 0; i < m; i++) ord[i] = i;

    for (int64_t iter = 0; iter < max_iter; iter++) {
        /* Sort simplex vertices by function value */
        for (int i = 0; i < m - 1; i++) {
            for (int j = i + 1; j < m; j++) {
                if (fval[ord[j]] < fval[ord[i]]) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
            }
        }
        int best = ord[0], worst = ord[m - 1], sec = ord[m - 2];
        double fspan = fabs(fval[worst] - fval[best]);
        double xspan = 0.0;
        for (int i = 1; i < m; i++) {
            for (int j = 0; j < n; j++) {
                double d = fabs(simp[ord[i] * n + j] - simp[best * n + j]);
                if (d > xspan) xspan = d;
            }
        }
        if (fspan < tol && xspan < tol) break;

        for (int j = 0; j < n; j++) cent[j] = 0.0;
        for (int i = 0; i < m - 1; i++)
            for (int j = 0; j < n; j++) cent[j] += simp[ord[i] * n + j];
        for (int j = 0; j < n; j++) cent[j] /= (double)n;

        /* Reflection */
        for (int j = 0; j < n; j++) probe->data[j] = cent[j] + (cent[j] - simp[worst * n + j]);
        double fr = f(probe);
        if (fr < fval[sec] && fr >= fval[best]) {
            memcpy(simp + worst * n, probe->data, (size_t)n * sizeof(double));
            fval[worst] = fr;
            continue;
        }
        if (fr < fval[best]) {
            double *xr = (double *)malloc((size_t)n * sizeof(double));
            memcpy(xr, probe->data, (size_t)n * sizeof(double));
            for (int j = 0; j < n; j++) probe->data[j] = cent[j] + 2.0 * (xr[j] - cent[j]);
            double fe = f(probe);
            if (fe < fr) {
                memcpy(simp + worst * n, probe->data, (size_t)n * sizeof(double));
                fval[worst] = fe;
            } else {
                memcpy(simp + worst * n, xr, (size_t)n * sizeof(double));
                fval[worst] = fr;
            }
            free(xr);
            continue;
        }
        /* Contraction */
        bool inside = (fr >= fval[worst]);
        for (int j = 0; j < n; j++) {
            probe->data[j] = inside ? (cent[j] - 0.5 * (cent[j] - simp[worst * n + j]))
                                    : (cent[j] + 0.5 * (probe->data[j] - cent[j]));
        }
        double fc = f(probe);
        if (fc < (inside ? fval[worst] : fr)) {
            memcpy(simp + worst * n, probe->data, (size_t)n * sizeof(double));
            fval[worst] = fc;
            continue;
        }
        /* Shrink */
        for (int i = 1; i < m; i++) {
            int idx = ord[i];
            for (int j = 0; j < n; j++) {
                simp[idx * n + j] = simp[best * n + j] + 0.5 * (simp[idx * n + j] - simp[best * n + j]);
            }
            memcpy(probe->data, simp + idx * n, (size_t)n * sizeof(double));
            fval[idx] = f(probe);
        }
    }

    int best = ord[0];
    for (int i = 1; i < m; i++) if (fval[ord[i]] < fval[best]) best = ord[i];
    StrandArray *out = nd_alloc_1d(n);
    if (out) memcpy(out->data, simp + best * n, (size_t)n * sizeof(double));
    free(simp); free(fval); free(cent); free(ord); strand_nd_free(probe);
    return out;
}

static void finite_diff_grad(SciFnNd f, StrandArray *x, double *g) {
    int n = (int)x->size;
    for (int i = 0; i < n; i++) {
        double orig = x->data[i];
        double h = 1e-6 * (1.0 + fabs(orig));
        x->data[i] = orig + h;
        double fp = f(x);
        x->data[i] = orig - h;
        double fm = f(x);
        x->data[i] = orig;
        g[i] = (fp - fm) / (2.0 * h);
    }
}

void *strand_sci_minimize_bfgs(void *fn_ptr, const void *px0, double tol, int64_t max_iter) {
    const StrandArray *x0 = nd_check(px0);
    if (!fn_ptr || !x0 || x0->size == 0) return nd_alloc_1d(0);
    if (tol <= 0.0) tol = 1e-7;
    if (max_iter <= 0) max_iter = 500;
    SciFnNd f = (SciFnNd)fn_ptr;
    int n = (int)x0->size;

    StrandArray *x = nd_clone(x0);
    StrandArray *xn = nd_alloc_1d(n);
    double *g = (double *)malloc((size_t)n * sizeof(double));
    double *gn = (double *)malloc((size_t)n * sizeof(double));
    double *p = (double *)malloc((size_t)n * sizeof(double));
    double *s = (double *)malloc((size_t)n * sizeof(double));
    double *y = (double *)malloc((size_t)n * sizeof(double));
    double *Hy = (double *)malloc((size_t)n * sizeof(double));
    double *H = (double *)calloc((size_t)n * (size_t)n, sizeof(double));
    for (int i = 0; i < n; i++) H[i * n + i] = 1.0;

    double fx = f(x);
    finite_diff_grad(f, x, g);

    for (int64_t iter = 0; iter < max_iter; iter++) {
        double gnorm = 0.0;
        for (int i = 0; i < n; i++) gnorm += g[i] * g[i];
        if (sqrt(gnorm) < tol) break;

        /* p = -H * g */
        double dg = 0.0;
        for (int i = 0; i < n; i++) {
            double acc = 0.0;
            for (int j = 0; j < n; j++) acc -= H[i * n + j] * g[j];
            p[i] = acc;
            dg += acc * g[i];
        }
        if (dg >= 0.0) {
            /* Reset H to identity if not a descent direction */
            memset(H, 0, (size_t)n * (size_t)n * sizeof(double));
            for (int i = 0; i < n; i++) { H[i * n + i] = 1.0; p[i] = -g[i]; }
            dg = -gnorm;
        }

        /* Backtracking Armijo line search */
        double alpha = 1.0, fn = fx;
        for (int ls = 0; ls < 40; ls++) {
            for (int i = 0; i < n; i++) xn->data[i] = x->data[i] + alpha * p[i];
            fn = f(xn);
            if (fn <= fx + 1e-4 * alpha * dg) break;
            alpha *= 0.5;
        }

        for (int i = 0; i < n; i++) {
            s[i] = xn->data[i] - x->data[i];
            x->data[i] = xn->data[i];
        }
        fx = fn;
        finite_diff_grad(f, x, gn);
        double ys = 0.0;
        for (int i = 0; i < n; i++) {
            y[i] = gn[i] - g[i];
            ys += y[i] * s[i];
            g[i] = gn[i];
        }
        if (ys > 1e-12) {
            double rho = 1.0 / ys;
            double yHy = 0.0;
            for (int i = 0; i < n; i++) {
                double acc = 0.0;
                for (int j = 0; j < n; j++) acc += H[i * n + j] * y[j];
                Hy[i] = acc;
                yHy += y[i] * acc;
            }
            double coef = (1.0 + rho * yHy) * rho;
            for (int i = 0; i < n; i++) {
                for (int j = 0; j < n; j++) {
                    H[i * n + j] += coef * s[i] * s[j] - rho * (Hy[i] * s[j] + s[i] * Hy[j]);
                }
            }
        }
    }

    strand_nd_free(xn);
    free(g); free(gn); free(p); free(s); free(y); free(Hy); free(H);
    return x;
}

/* ============================================================================
 * 6. Special Functions, Probability Distributions & Hypothesis Tests (stats.*)
 * ============================================================================ */

static double betacf(double a, double b, double x) {
    const int MAXIT = 200;
    const double EPS = 3e-14, FPMIN = 1e-300;
    double qab = a + b, qap = a + 1.0, qam = a - 1.0;
    double c = 1.0, d = 1.0 - qab * x / qap;
    if (fabs(d) < FPMIN) d = FPMIN;
    d = 1.0 / d;
    double h = d;
    for (int m = 1; m <= MAXIT; m++) {
        int m2 = 2 * m;
        double aa = (double)m * (b - (double)m) * x / ((qam + (double)m2) * (a + (double)m2));
        d = 1.0 + aa * d; if (fabs(d) < FPMIN) d = FPMIN;
        c = 1.0 + aa / c; if (fabs(c) < FPMIN) c = FPMIN;
        d = 1.0 / d;
        h *= d * c;
        aa = -(a + (double)m) * (qab + (double)m) * x / ((a + (double)m2) * (qap + (double)m2));
        d = 1.0 + aa * d; if (fabs(d) < FPMIN) d = FPMIN;
        c = 1.0 + aa / c; if (fabs(c) < FPMIN) c = FPMIN;
        d = 1.0 / d;
        double del = d * c;
        h *= del;
        if (fabs(del - 1.0) < EPS) break;
    }
    return h;
}

static double betainc(double a, double b, double x) {
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    double bt = exp(lgamma(a + b) - lgamma(a) - lgamma(b) + a * log(x) + b * log(1.0 - x));
    if (x < (a + 1.0) / (a + b + 2.0)) return bt * betacf(a, b, x) / a;
    return 1.0 - bt * betacf(b, a, 1.0 - x) / b;
}

static double gammainc_p(double a, double x) {
    if (x <= 0.0 || a <= 0.0) return 0.0;
    double gln = lgamma(a);
    if (x < a + 1.0) {
        /* Series representation */
        double ap = a, sum = 1.0 / a, del = sum;
        for (int n = 1; n <= 300; n++) {
            ap += 1.0;
            del *= x / ap;
            sum += del;
            if (fabs(del) < fabs(sum) * 1e-14) break;
        }
        return sum * exp(-x + a * log(x) - gln);
    } else {
        /* Lentz continued fraction for Q(a, x), then P = 1 - Q */
        const double FPMIN = 1e-300;
        double b = x + 1.0 - a, c = 1.0 / FPMIN, d = 1.0 / b, h = d;
        for (int i = 1; i <= 300; i++) {
            double an = -(double)i * ((double)i - a);
            b += 2.0;
            d = an * d + b; if (fabs(d) < FPMIN) d = FPMIN;
            c = b + an / c; if (fabs(c) < FPMIN) c = FPMIN;
            d = 1.0 / d;
            double del = d * c;
            h *= del;
            if (fabs(del - 1.0) < 1e-14) break;
        }
        double q = exp(-x + a * log(x) - gln) * h;
        return 1.0 - q;
    }
}

/* Normal Distribution */
double strand_stats_norm_pdf(double x, double mu, double sd) {
    if (sd <= 0.0) return 0.0;
    double z = (x - mu) / sd;
    return exp(-0.5 * z * z) / (sd * sqrt(2.0 * M_PI));
}

double strand_stats_norm_cdf(double x, double mu, double sd) {
    if (sd <= 0.0) return (x >= mu) ? 1.0 : 0.0;
    return 0.5 * erfc(-(x - mu) / (sd * sqrt(2.0)));
}

/* Acklam rational approximation for standard normal inverse CDF (~1e-9 accuracy) + 1 Halley step (~1e-15) */
double strand_stats_norm_ppf(double p, double mu, double sd) {
    if (p <= 0.0) return -INFINITY;
    if (p >= 1.0) return INFINITY;
    static const double a[6] = {
        -3.969683028665376e+01,  2.209460984245205e+02, -2.759285104469687e+02,
         1.383577518672690e+02, -3.066479806614716e+01,  2.506628277459239e+00
    };
    static const double b[5] = {
        -5.447609879822406e+01,  1.615858368580409e+02, -1.556989798598866e+02,
         6.680131188771972e+01, -1.328068155288572e+01
    };
    static const double c[6] = {
        -7.784894002430293e-03, -3.223964580411365e-01, -2.400758277161838e+00,
        -2.549732539343734e+00,  4.374664141464968e+00,  2.938163982698783e+00
    };
    static const double d[4] = {
         7.784695709041462e-03,  3.224671290700398e-01,
         2.445134137142996e+00,  3.754408661907416e+00
    };
    double plow = 0.02425, phigh = 1.0 - plow, z;
    if (p < plow) {
        double q = sqrt(-2.0 * log(p));
        z = (((((c[0]*q+c[1])*q+c[2])*q+c[3])*q+c[4])*q+c[5]) /
            ((((d[0]*q+d[1])*q+d[2])*q+d[3])*q+1.0);
    } else if (p <= phigh) {
        double q = p - 0.5, r = q * q;
        z = (((((a[0]*r+a[1])*r+a[2])*r+a[3])*r+a[4])*r+a[5])*q /
            (((((b[0]*r+b[1])*r+b[2])*r+b[3])*r+b[4])*r+1.0);
    } else {
        double q = sqrt(-2.0 * log(1.0 - p));
        z = -(((((c[0]*q+c[1])*q+c[2])*q+c[3])*q+c[4])*q+c[5]) /
             ((((d[0]*q+d[1])*q+d[2])*q+d[3])*q+1.0);
    }
    /* Newton refinement to machine precision */
    double e = strand_stats_norm_cdf(z, 0.0, 1.0) - p;
    double pdf = strand_stats_norm_pdf(z, 0.0, 1.0);
    if (pdf > 1e-30) z -= e / pdf;
    return mu + sd * z;
}

/* Student's t Distribution */
double strand_stats_t_pdf(double x, double df) {
    if (df <= 0.0) return 0.0;
    double c = exp(lgamma(0.5 * (df + 1.0)) - lgamma(0.5 * df)) / sqrt(df * M_PI);
    return c * pow(1.0 + x * x / df, -0.5 * (df + 1.0));
}

double strand_stats_t_cdf(double x, double df) {
    if (df <= 0.0) return 0.0;
    double t2 = x * x;
    double ib = betainc(0.5 * df, 0.5, df / (df + t2));
    return (x >= 0.0) ? (1.0 - 0.5 * ib) : (0.5 * ib);
}

double strand_stats_t_ppf(double p, double df) {
    if (p <= 0.0) return -INFINITY;
    if (p >= 1.0) return INFINITY;
    if (df <= 0.0) return NAN;
    double lo = -1.0, hi = 1.0;
    while (strand_stats_t_cdf(lo, df) > p && lo > -1e6) lo *= 2.0;
    while (strand_stats_t_cdf(hi, df) < p && hi < 1e6) hi *= 2.0;
    for (int i = 0; i < 80; i++) {
        double mid = 0.5 * (lo + hi);
        if (strand_stats_t_cdf(mid, df) < p) lo = mid; else hi = mid;
    }
    return 0.5 * (lo + hi);
}

/* Chi-Square Distribution */
double strand_stats_chi2_pdf(double x, double df) {
    if (x <= 0.0 || df <= 0.0) return 0.0;
    double k = 0.5 * df;
    return exp((k - 1.0) * log(x) - 0.5 * x - k * log(2.0) - lgamma(k));
}

double strand_stats_chi2_cdf(double x, double df) {
    if (x <= 0.0 || df <= 0.0) return 0.0;
    return gammainc_p(0.5 * df, 0.5 * x);
}

double strand_stats_chi2_ppf(double p, double df) {
    if (p <= 0.0) return 0.0;
    if (p >= 1.0) return INFINITY;
    if (df <= 0.0) return NAN;
    double lo = 0.0, hi = df + 10.0;
    while (strand_stats_chi2_cdf(hi, df) < p && hi < 1e8) hi *= 2.0;
    for (int i = 0; i < 80; i++) {
        double mid = 0.5 * (lo + hi);
        if (strand_stats_chi2_cdf(mid, df) < p) lo = mid; else hi = mid;
    }
    return 0.5 * (lo + hi);
}

/* F Distribution */
double strand_stats_f_cdf(double x, double d1, double d2) {
    if (x <= 0.0 || d1 <= 0.0 || d2 <= 0.0) return 0.0;
    double v = (d1 * x) / (d1 * x + d2);
    return betainc(0.5 * d1, 0.5 * d2, v);
}

/* Binomial & Poisson */
double strand_stats_binom_pmf(int64_t k, int64_t n, double p) {
    if (k < 0 || k > n || n < 0 || p < 0.0 || p > 1.0) return 0.0;
    if (p == 0.0) return k == 0 ? 1.0 : 0.0;
    if (p == 1.0) return k == n ? 1.0 : 0.0;
    double logp = lgamma((double)n + 1.0) - lgamma((double)k + 1.0) - lgamma((double)(n - k) + 1.0)
                  + (double)k * log(p) + (double)(n - k) * log(1.0 - p);
    return exp(logp);
}

double strand_stats_binom_cdf(int64_t k, int64_t n, double p) {
    if (k < 0) return 0.0;
    if (k >= n) return 1.0;
    double s = 0.0;
    for (int64_t i = 0; i <= k; i++) s += strand_stats_binom_pmf(i, n, p);
    return s > 1.0 ? 1.0 : s;
}

double strand_stats_poisson_pmf(int64_t k, double lam) {
    if (k < 0 || lam < 0.0) return 0.0;
    if (lam == 0.0) return k == 0 ? 1.0 : 0.0;
    return exp((double)k * log(lam) - lam - lgamma((double)k + 1.0));
}

double strand_stats_poisson_cdf(int64_t k, double lam) {
    if (k < 0 || lam < 0.0) return 0.0;
    return 1.0 - gammainc_p((double)(k + 1), lam);
}

/* Helper to populate a result map */
static void map_put_dbl(void *m, const char *k, double v) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%.12g", v);
    strand_map_set(m, k, buf);
}

/* 1-Sample t-test */
void *strand_stats_ttest_1samp(const void *pa, double popmean) {
    void *res = strand_map_new();
    const StrandArray *a = nd_check(pa);
    if (!a || a->size < 2) return res;
    int64_t n = a->size;
    double mean = strand_nd_mean(pa);
    double ss = 0.0;
    for (int64_t i = 0; i < n; i++) { double d = a->data[i] - mean; ss += d * d; }
    double var = ss / (double)(n - 1);
    double se = sqrt(var / (double)n);
    double diff = mean - popmean;
    double df = (double)(n - 1);
    double t, pval;
    if (se > 1e-15) {
        t = diff / se;
        pval = 2.0 * (1.0 - strand_stats_t_cdf(fabs(t), df));
    } else if (fabs(diff) <= 1e-15) {
        t = 0.0;
        pval = 1.0;
    } else {
        t = diff > 0.0 ? INFINITY : -INFINITY;
        pval = 0.0;
    }
    map_put_dbl(res, "statistic", t);
    map_put_dbl(res, "pvalue", pval);
    map_put_dbl(res, "df", df);
    map_put_dbl(res, "mean", mean);
    return res;
}

/* Welch's 2-Sample Independent t-test */
void *strand_stats_ttest_ind(const void *pa, const void *pb) {
    void *res = strand_map_new();
    const StrandArray *a = nd_check(pa), *b = nd_check(pb);
    if (!a || !b || a->size < 2 || b->size < 2) return res;
    double n1 = (double)a->size, n2 = (double)b->size;
    double m1 = strand_nd_mean(pa), m2 = strand_nd_mean(pb);
    double s1 = 0.0, s2 = 0.0;
    for (int64_t i = 0; i < a->size; i++) { double d = a->data[i] - m1; s1 += d * d; }
    for (int64_t i = 0; i < b->size; i++) { double d = b->data[i] - m2; s2 += d * d; }
    double v1 = s1 / (n1 - 1.0), v2 = s2 / (n2 - 1.0);
    double vn1 = v1 / n1, vn2 = v2 / n2;
    double se = sqrt(vn1 + vn2);
    double diff = m1 - m2;
    double t, df, pval;
    if (se > 1e-15) {
        t = diff / se;
        df = (vn1 + vn2) * (vn1 + vn2) / ((vn1 * vn1) / (n1 - 1.0) + (vn2 * vn2) / (n2 - 1.0));
        pval = 2.0 * (1.0 - strand_stats_t_cdf(fabs(t), df));
    } else if (fabs(diff) <= 1e-15) {
        t = 0.0; df = n1 + n2 - 2.0; pval = 1.0;
    } else {
        t = diff > 0.0 ? INFINITY : -INFINITY; df = n1 + n2 - 2.0; pval = 0.0;
    }
    map_put_dbl(res, "statistic", t);
    map_put_dbl(res, "pvalue", pval);
    map_put_dbl(res, "df", df);
    return res;
}

/* Paired-Sample t-test */
void *strand_stats_ttest_rel(const void *pa, const void *pb) {
    void *diff = strand_nd_sub(pa, pb);
    void *res = strand_stats_ttest_1samp(diff, 0.0);
    strand_nd_free(diff);
    return res;
}

/* Chi-Square Goodness-of-Fit */
void *strand_stats_chisquare(const void *pobs, const void *pexp) {
    void *res = strand_map_new();
    const StrandArray *obs = nd_check(pobs), *exp_a = nd_check(pexp);
    if (!obs || !exp_a || obs->size < 2 || obs->size != exp_a->size) return res;
    double stat = 0.0;
    for (int64_t i = 0; i < obs->size; i++) {
        double e = exp_a->data[i];
        if (e > 0.0) { double d = obs->data[i] - e; stat += (d * d) / e; }
    }
    double df = (double)(obs->size - 1);
    double pval = 1.0 - strand_stats_chi2_cdf(stat, df);
    map_put_dbl(res, "statistic", stat);
    map_put_dbl(res, "pvalue", pval);
    map_put_dbl(res, "df", df);
    return res;
}

/* Chi-Square Contingency Table Independence Test */
void *strand_stats_chi2_contingency(const void *pmat) {
    void *res = strand_map_new();
    const StrandArray *m = nd_check(pmat);
    if (!m || m->ndim != 2 || m->shape[0] < 2 || m->shape[1] < 2) return res;
    int64_t R = m->shape[0], C = m->shape[1];
    double *rsum = (double *)calloc((size_t)R, sizeof(double));
    double *csum = (double *)calloc((size_t)C, sizeof(double));
    double total = 0.0;
    for (int64_t i = 0; i < R; i++) {
        for (int64_t j = 0; j < C; j++) {
            double v = m->data[i * C + j];
            rsum[i] += v; csum[j] += v; total += v;
        }
    }
    double stat = 0.0;
    for (int64_t i = 0; i < R; i++) {
        for (int64_t j = 0; j < C; j++) {
            double e = (total > 0.0) ? (rsum[i] * csum[j] / total) : 0.0;
            if (e > 0.0) { double d = m->data[i * C + j] - e; stat += (d * d) / e; }
        }
    }
    free(rsum); free(csum);
    double df = (double)((R - 1) * (C - 1));
    double pval = 1.0 - strand_stats_chi2_cdf(stat, df);
    map_put_dbl(res, "statistic", stat);
    map_put_dbl(res, "pvalue", pval);
    map_put_dbl(res, "df", df);
    return res;
}

/* One-Way ANOVA (arbitrary K groups via 1D values + 1D group IDs) */
void *strand_stats_anova(const void *pvals, const void *pgroups) {
    void *res = strand_map_new();
    const StrandArray *vals = nd_check(pvals), *grps = nd_check(pgroups);
    if (!vals || !grps || vals->size < 3 || vals->size != grps->size) return res;
    int64_t n = vals->size;

    /* Discover unique group labels */
    double gids[256];
    double gsum[256] = {0};
    int64_t gcnt[256] = {0};
    int k = 0;
    double grand_sum = 0.0;
    for (int64_t i = 0; i < n; i++) {
        double g = grps->data[i], v = vals->data[i];
        grand_sum += v;
        int idx = -1;
        for (int j = 0; j < k; j++) if (fabs(gids[j] - g) < 1e-9) { idx = j; break; }
        if (idx < 0 && k < 256) { idx = k++; gids[idx] = g; }
        if (idx >= 0) { gsum[idx] += v; gcnt[idx]++; }
    }
    if (k < 2 || n <= k) return res;
    double grand_mean = grand_sum / (double)n;
    double ss_between = 0.0, ss_within = 0.0;
    for (int j = 0; j < k; j++) {
        double gm = gsum[j] / (double)gcnt[j];
        ss_between += (double)gcnt[j] * (gm - grand_mean) * (gm - grand_mean);
    }
    for (int64_t i = 0; i < n; i++) {
        double g = grps->data[i], v = vals->data[i];
        for (int j = 0; j < k; j++) {
            if (fabs(gids[j] - g) < 1e-9) {
                double gm = gsum[j] / (double)gcnt[j];
                ss_within += (v - gm) * (v - gm);
                break;
            }
        }
    }
    double df1 = (double)(k - 1), df2 = (double)(n - k);
    double ms_b = ss_between / df1, ms_w = ss_within / df2;
    double fstat = (ms_w > 0.0) ? (ms_b / ms_w) : 0.0;
    double pval = 1.0 - strand_stats_f_cdf(fstat, df1, df2);
    map_put_dbl(res, "statistic", fstat);
    map_put_dbl(res, "pvalue", pval);
    map_put_dbl(res, "df_between", df1);
    map_put_dbl(res, "df_within", df2);
    return res;
}

/* Pearson Correlation & Two-Sided p-value */
void *strand_stats_pearsonr(const void *px, const void *py) {
    void *res = strand_map_new();
    const StrandArray *x = nd_check(px), *y = nd_check(py);
    if (!x || !y || x->size < 3 || x->size != y->size) return res;
    int64_t n = x->size;
    double mx = strand_nd_mean(px), my = strand_nd_mean(py);
    double sxy = 0.0, sxx = 0.0, syy = 0.0;
    for (int64_t i = 0; i < n; i++) {
        double dx = x->data[i] - mx, dy = y->data[i] - my;
        sxy += dx * dy; sxx += dx * dx; syy += dy * dy;
    }
    double r = (sxx > 0.0 && syy > 0.0) ? (sxy / sqrt(sxx * syy)) : 0.0;
    if (r > 1.0) r = 1.0;
    if (r < -1.0) r = -1.0;
    double df = (double)(n - 2);
    double t = (fabs(r) >= 1.0 - 1e-15) ? (r >= 0.0 ? 1e9 : -1e9) : (r * sqrt(df / (1.0 - r * r)));
    double pval = 2.0 * (1.0 - strand_stats_t_cdf(fabs(t), df));
    map_put_dbl(res, "r", r);
    map_put_dbl(res, "statistic", r);
    map_put_dbl(res, "pvalue", pval);
    return res;
}

typedef struct { double val; int64_t idx; } ValIdx;
static int cmp_validx(const void *a, const void *b) {
    double x = ((const ValIdx *)a)->val, y = ((const ValIdx *)b)->val;
    return (x > y) - (x < y);
}

static void compute_ranks(const double *arr, int64_t n, double *ranks) {
    ValIdx *vi = (ValIdx *)malloc((size_t)n * sizeof(ValIdx));
    for (int64_t i = 0; i < n; i++) { vi[i].val = arr[i]; vi[i].idx = i; }
    qsort(vi, (size_t)n, sizeof(ValIdx), cmp_validx);
    int64_t i = 0;
    while (i < n) {
        int64_t j = i;
        while (j + 1 < n && vi[j + 1].val == vi[i].val) j++;
        double avg_rank = 0.5 * (double)(i + j) + 1.0;
        for (int64_t k = i; k <= j; k++) ranks[vi[k].idx] = avg_rank;
        i = j + 1;
    }
    free(vi);
}

void *strand_stats_spearmanr(const void *px, const void *py) {
    const StrandArray *x = nd_check(px), *y = nd_check(py);
    if (!x || !y || x->size < 3 || x->size != y->size) return strand_map_new();
    StrandArray *rx = nd_alloc_1d(x->size), *ry = nd_alloc_1d(y->size);
    compute_ranks(x->data, x->size, rx->data);
    compute_ranks(y->data, y->size, ry->data);
    void *res = strand_stats_pearsonr(rx, ry);
    double rho = strand_map_num(res, "r");
    map_put_dbl(res, "rho", rho);
    strand_nd_free(rx); strand_nd_free(ry);
    return res;
}

void *strand_stats_mannwhitneyu(const void *pa, const void *pb) {
    void *res = strand_map_new();
    const StrandArray *a = nd_check(pa), *b = nd_check(pb);
    if (!a || !b || a->size == 0 || b->size == 0) return res;
    int64_t n1 = a->size, n2 = b->size, n = n1 + n2;
    double *comb = (double *)malloc((size_t)n * sizeof(double));
    double *ranks = (double *)malloc((size_t)n * sizeof(double));
    memcpy(comb, a->data, (size_t)n1 * sizeof(double));
    memcpy(comb + n1, b->data, (size_t)n2 * sizeof(double));
    compute_ranks(comb, n, ranks);
    double r1 = 0.0;
    for (int64_t i = 0; i < n1; i++) r1 += ranks[i];
    double u1 = r1 - (double)n1 * (double)(n1 + 1) / 2.0;
    double mu = 0.5 * (double)n1 * (double)n2;
    double sd = sqrt((double)n1 * (double)n2 * (double)(n + 1) / 12.0);
    double z = (sd > 0.0) ? ((u1 - mu) / sd) : 0.0;
    double pval = 2.0 * (1.0 - strand_stats_norm_cdf(fabs(z), 0.0, 1.0));
    map_put_dbl(res, "statistic", u1);
    map_put_dbl(res, "z", z);
    map_put_dbl(res, "pvalue", pval);
    free(comb); free(ranks);
    return res;
}
