#include "strand_num_int.h"
#include "strand_rt.h"

/* ============================================================================
 * Strand Native Linear Algebra Engine (Pure C11 — LU, QR, SVD, Cholesky, Eig)
 * ============================================================================ */

static bool lu_decompose(const double *A, int n, double *LU, int *piv, int *sign_out) {
    memcpy(LU, A, (size_t)n * (size_t)n * sizeof(double));
    for (int i = 0; i < n; i++) piv[i] = i;
    int sign = 1;
    for (int k = 0; k < n; k++) {
        int max_row = k;
        double max_val = fabs(LU[k * n + k]);
        for (int i = k + 1; i < n; i++) {
            double v = fabs(LU[i * n + k]);
            if (v > max_val) { max_val = v; max_row = i; }
        }
        if (max_val < 1e-15) {
            if (sign_out) *sign_out = 0;
            return false;
        }
        if (max_row != k) {
            for (int j = 0; j < n; j++) {
                double t = LU[k * n + j];
                LU[k * n + j] = LU[max_row * n + j];
                LU[max_row * n + j] = t;
            }
            int tp = piv[k]; piv[k] = piv[max_row]; piv[max_row] = tp;
            sign = -sign;
        }
        double diag = LU[k * n + k];
        for (int i = k + 1; i < n; i++) {
            double mult = LU[i * n + k] / diag;
            LU[i * n + k] = mult;
            for (int j = k + 1; j < n; j++) {
                LU[i * n + j] -= mult * LU[k * n + j];
            }
        }
    }
    if (sign_out) *sign_out = sign;
    return true;
}

static void lu_backsub(const double *LU, const int *piv, const double *b, double *x, int n) {
    double *y = (double *)malloc((size_t)n * sizeof(double));
    if (!y) return;
    for (int i = 0; i < n; i++) {
        double sum = b[piv[i]];
        for (int j = 0; j < i; j++) sum -= LU[i * n + j] * y[j];
        y[i] = sum;
    }
    for (int i = n - 1; i >= 0; i--) {
        double sum = y[i];
        for (int j = i + 1; j < n; j++) sum -= LU[i * n + j] * x[j];
        x[i] = sum / LU[i * n + i];
    }
    free(y);
}

bool linalg_solve_raw(const double *A, const double *b, double *x, int n) {
    if (n <= 0) return false;
    double *LU = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    int *piv = (int *)malloc((size_t)n * sizeof(int));
    if (!LU || !piv) { free(LU); free(piv); return false; }
    bool ok = lu_decompose(A, n, LU, piv, NULL);
    if (ok) lu_backsub(LU, piv, b, x, n);
    free(LU);
    free(piv);
    return ok;
}

double strand_linalg_det(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return 0.0;
    int n = (int)a->shape[0];
    double *LU = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    int *piv = (int *)malloc((size_t)n * sizeof(int));
    int sign = 1;
    if (!LU || !piv) { free(LU); free(piv); return 0.0; }
    double det = 0.0;
    if (lu_decompose(a->data, n, LU, piv, &sign)) {
        det = (double)sign;
        for (int i = 0; i < n; i++) det *= LU[i * n + i];
    }
    free(LU);
    free(piv);
    return det;
}

void *strand_linalg_solve(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return nd_alloc_1d(0);
    int n = (int)a->shape[0];
    if (b->shape[0] != n) return nd_alloc_1d(0);

    double *LU = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    int *piv = (int *)malloc((size_t)n * sizeof(int));
    if (!LU || !piv) { free(LU); free(piv); return nd_alloc_1d(0); }
    if (!lu_decompose(a->data, n, LU, piv, NULL)) {
        free(LU); free(piv);
        return nd_alloc_1d(0);
    }

    if (b->ndim == 1) {
        StrandArray *x = nd_alloc_1d(n);
        if (x) lu_backsub(LU, piv, b->data, x->data, n);
        free(LU); free(piv);
        return x;
    }
    if (b->ndim == 2) {
        int m = (int)b->shape[1];
        StrandArray *X = nd_alloc_2d(n, m);
        double *col_b = (double *)malloc((size_t)n * sizeof(double));
        double *col_x = (double *)malloc((size_t)n * sizeof(double));
        if (X && col_b && col_x) {
            for (int j = 0; j < m; j++) {
                for (int i = 0; i < n; i++) col_b[i] = b->data[i * m + j];
                lu_backsub(LU, piv, col_b, col_x, n);
                for (int i = 0; i < n; i++) X->data[i * m + j] = col_x[i];
            }
        }
        free(col_b); free(col_x); free(LU); free(piv);
        return X;
    }
    free(LU); free(piv);
    return nd_alloc_1d(0);
}

void *strand_linalg_inv(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return nd_alloc_2d(0, 0);
    void *eye = strand_np_eye(a->shape[0]);
    void *res = strand_linalg_solve(pa, eye);
    strand_nd_free(eye);
    return res;
}

static void *lu_part(const void *pa, int which) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return nd_alloc_2d(0, 0);
    int n = (int)a->shape[0];
    double *LU = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    int *piv = (int *)malloc((size_t)n * sizeof(int));
    if (!LU || !piv) { free(LU); free(piv); return nd_alloc_2d(0, 0); }
    lu_decompose(a->data, n, LU, piv, NULL);
    StrandArray *out = nd_alloc_2d(n, n);
    if (out) {
        if (which == 0) { /* L */
            for (int i = 0; i < n; i++) {
                out->data[i * n + i] = 1.0;
                for (int j = 0; j < i; j++) out->data[i * n + j] = LU[i * n + j];
            }
        } else if (which == 1) { /* U */
            for (int i = 0; i < n; i++) {
                for (int j = i; j < n; j++) out->data[i * n + j] = LU[i * n + j];
            }
        } else { /* P such that P @ A = L @ U */
            for (int i = 0; i < n; i++) out->data[i * n + piv[i]] = 1.0;
        }
    }
    free(LU); free(piv);
    return out;
}

void *strand_linalg_lu_l(const void *pa) { return lu_part(pa, 0); }
void *strand_linalg_lu_u(const void *pa) { return lu_part(pa, 1); }
void *strand_linalg_lu_p(const void *pa) { return lu_part(pa, 2); }

/* ============================================================================
 * Cholesky Decomposition (A = L L^T for SPD matrices)
 * ============================================================================ */

void *strand_linalg_cholesky(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return nd_alloc_2d(0, 0);
    int n = (int)a->shape[0];
    StrandArray *L = nd_alloc_2d(n, n);
    if (!L) return NULL;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j <= i; j++) {
            double sum = a->data[i * n + j];
            for (int k = 0; k < j; k++) sum -= L->data[i * n + k] * L->data[j * n + k];
            if (i == j) {
                if (sum <= 0.0) { strand_nd_free(L); return nd_alloc_2d(0, 0); }
                L->data[i * n + j] = sqrt(sum);
            } else {
                L->data[i * n + j] = sum / L->data[j * n + j];
            }
        }
    }
    return L;
}

/* ============================================================================
 * Householder QR Decomposition (Reduced: Q is m x k, R is k x n, k = min(m,n))
 * ============================================================================ */

static bool qr_decompose(const double *A, int m, int n, double *Q_out, double *R_out) {
    int k = m < n ? m : n;
    double *R = (double *)malloc((size_t)m * (size_t)n * sizeof(double));
    double *Q = (double *)calloc((size_t)m * (size_t)m, sizeof(double));
    double *v = (double *)malloc((size_t)m * sizeof(double));
    if (!R || !Q || !v) { free(R); free(Q); free(v); return false; }
    memcpy(R, A, (size_t)m * (size_t)n * sizeof(double));
    for (int i = 0; i < m; i++) Q[i * m + i] = 1.0;

    for (int j = 0; j < k; j++) {
        double norm2 = 0.0;
        for (int i = j; i < m; i++) { double r = R[i * n + j]; norm2 += r * r; }
        double norm = sqrt(norm2);
        if (norm < 1e-15) continue;
        double sign = (R[j * n + j] >= 0.0) ? 1.0 : -1.0;
        double alpha = -sign * norm;
        v[j] = R[j * n + j] - alpha;
        for (int i = j + 1; i < m; i++) v[i] = R[i * n + j];
        double vnorm2 = 0.0;
        for (int i = j; i < m; i++) vnorm2 += v[i] * v[i];
        if (vnorm2 < 1e-30) continue;
        double beta = 2.0 / vnorm2;

        /* Apply reflector to R[:, j..n-1] */
        for (int col = j; col < n; col++) {
            double dot = 0.0;
            for (int i = j; i < m; i++) dot += v[i] * R[i * n + col];
            for (int i = j; i < m; i++) R[i * n + col] -= beta * dot * v[i];
        }
        /* Apply reflector to Q on the right: Q = Q * H */
        for (int row = 0; row < m; row++) {
            double dot = 0.0;
            for (int i = j; i < m; i++) dot += Q[row * m + i] * v[i];
            for (int i = j; i < m; i++) Q[row * m + i] -= beta * dot * v[i];
        }
    }

    /* Enforce non-negative diagonal on R for canonical sign */
    for (int j = 0; j < k; j++) {
        if (R[j * n + j] < 0.0) {
            for (int col = j; col < n; col++) R[j * n + col] = -R[j * n + col];
            for (int row = 0; row < m; row++) Q[row * m + j] = -Q[row * m + j];
        }
    }

    if (Q_out) {
        for (int i = 0; i < m; i++)
            for (int j = 0; j < k; j++) Q_out[i * k + j] = Q[i * m + j];
    }
    if (R_out) {
        for (int i = 0; i < k; i++)
            for (int j = 0; j < n; j++) R_out[i * n + j] = (i > j) ? 0.0 : R[i * n + j];
    }
    free(R); free(Q); free(v);
    return true;
}

void *strand_linalg_qr_q(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return nd_alloc_2d(0, 0);
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    StrandArray *Q = nd_alloc_2d(m, k);
    if (Q) qr_decompose(a->data, m, n, Q->data, NULL);
    return Q;
}

void *strand_linalg_qr_r(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return nd_alloc_2d(0, 0);
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    StrandArray *R = nd_alloc_2d(k, n);
    if (R) qr_decompose(a->data, m, n, NULL, R->data);
    return R;
}

/* ============================================================================
 * One-Sided Jacobi Thin SVD (Arbitrary m x n -> U(m,k), S(k), Vt(k,n))
 * ============================================================================ */

static bool svd_tall_jacobi(const double *A, int m, int n, double *U, double *S, double *Vt) {
    /* m >= n; compute B = A * V with orthogonal columns */
    double *B = (double *)malloc((size_t)m * (size_t)n * sizeof(double));
    double *V = (double *)calloc((size_t)n * (size_t)n, sizeof(double));
    if (!B || !V) { free(B); free(V); return false; }
    memcpy(B, A, (size_t)m * (size_t)n * sizeof(double));
    for (int i = 0; i < n; i++) V[i * n + i] = 1.0;

    for (int sweep = 0; sweep < 60; sweep++) {
        int rotated = 0;
        for (int p = 0; p < n - 1; p++) {
            for (int q = p + 1; q < n; q++) {
                double app = 0.0, aqq = 0.0, apq = 0.0;
                for (int i = 0; i < m; i++) {
                    double bp = B[i * n + p], bq = B[i * n + q];
                    app += bp * bp;
                    aqq += bq * bq;
                    apq += bp * bq;
                }
                if (fabs(apq) <= 1e-14 * sqrt(app * aqq)) continue;
                rotated = 1;
                double tau = (aqq - app) / (2.0 * apq);
                double t = (tau >= 0.0) ? (1.0 / (tau + sqrt(1.0 + tau * tau)))
                                        : (-1.0 / (-tau + sqrt(1.0 + tau * tau)));
                double c = 1.0 / sqrt(1.0 + t * t);
                double s = t * c;
                for (int i = 0; i < m; i++) {
                    double bp = B[i * n + p], bq = B[i * n + q];
                    B[i * n + p] = c * bp - s * bq;
                    B[i * n + q] = s * bp + c * bq;
                }
                for (int i = 0; i < n; i++) {
                    double vp = V[i * n + p], vq = V[i * n + q];
                    V[i * n + p] = c * vp - s * vq;
                    V[i * n + q] = s * vp + c * vq;
                }
            }
        }
        if (!rotated) break;
    }

    int *order = (int *)malloc((size_t)n * sizeof(int));
    double *norms = (double *)malloc((size_t)n * sizeof(double));
    if (!order || !norms) { free(B); free(V); free(order); free(norms); return false; }
    for (int j = 0; j < n; j++) {
        double ss = 0.0;
        for (int i = 0; i < m; i++) ss += B[i * n + j] * B[i * n + j];
        norms[j] = sqrt(ss);
        order[j] = j;
    }
    /* Sort singular values descending */
    for (int i = 0; i < n - 1; i++) {
        int best = i;
        for (int j = i + 1; j < n; j++) {
            if (norms[order[j]] > norms[order[best]]) best = j;
        }
        if (best != i) { int t = order[i]; order[i] = order[best]; order[best] = t; }
    }

    for (int j = 0; j < n; j++) {
        int col = order[j];
        double sig = norms[col];
        if (S) S[j] = sig;
        if (Vt) {
            for (int i = 0; i < n; i++) Vt[j * n + i] = V[i * n + col];
        }
        if (U) {
            if (sig > 1e-14) {
                for (int i = 0; i < m; i++) U[i * n + j] = B[i * n + col] / sig;
            } else {
                /* Complete orthonormal vector via Gram-Schmidt against previous columns */
                for (int i = 0; i < m; i++) U[i * n + j] = 0.0;
                for (int basis = 0; basis < m; basis++) {
                    for (int i = 0; i < m; i++) U[i * n + j] = (i == basis) ? 1.0 : 0.0;
                    for (int prev = 0; prev < j; prev++) {
                        double dot = 0.0;
                        for (int i = 0; i < m; i++) dot += U[i * n + prev] * U[i * n + j];
                        for (int i = 0; i < m; i++) U[i * n + j] -= dot * U[i * n + prev];
                    }
                    double nn = 0.0;
                    for (int i = 0; i < m; i++) nn += U[i * n + j] * U[i * n + j];
                    nn = sqrt(nn);
                    if (nn > 1e-6) {
                        for (int i = 0; i < m; i++) U[i * n + j] /= nn;
                        break;
                    }
                }
            }
        }
    }

    free(B); free(V); free(order); free(norms);
    return true;
}

bool linalg_svd_raw(const double *A, int m, int n, double *U, double *S, double *Vt) {
    if (m <= 0 || n <= 0) return false;
    if (m >= n) return svd_tall_jacobi(A, m, n, U, S, Vt);
    /* Wide matrix (m < n): run SVD on A^T (n x m) */
    double *At = (double *)malloc((size_t)n * (size_t)m * sizeof(double));
    double *Ut = (double *)malloc((size_t)n * (size_t)m * sizeof(double));
    double *Vtt = (double *)malloc((size_t)m * (size_t)m * sizeof(double));
    if (!At || !Ut || !Vtt) { free(At); free(Ut); free(Vtt); return false; }
    for (int i = 0; i < m; i++)
        for (int j = 0; j < n; j++) At[j * m + i] = A[i * n + j];
    bool ok = svd_tall_jacobi(At, n, m, Ut, S, Vtt);
    if (ok) {
        if (U) {
            for (int i = 0; i < m; i++)
                for (int j = 0; j < m; j++) U[i * m + j] = Vtt[j * m + i];
        }
        if (Vt) {
            for (int i = 0; i < m; i++)
                for (int j = 0; j < n; j++) Vt[i * n + j] = Ut[j * m + i];
        }
    }
    free(At); free(Ut); free(Vtt);
    return ok;
}

void *strand_linalg_svd_u(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return nd_alloc_2d(0, 0);
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    StrandArray *U = nd_alloc_2d(m, k);
    if (U) linalg_svd_raw(a->data, m, n, U->data, NULL, NULL);
    return U;
}

void *strand_linalg_svd_s(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return nd_alloc_1d(0);
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    StrandArray *S = nd_alloc_1d(k);
    if (S) linalg_svd_raw(a->data, m, n, NULL, S->data, NULL);
    return S;
}

void *strand_linalg_svd_vt(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return nd_alloc_2d(0, 0);
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    StrandArray *Vt = nd_alloc_2d(k, n);
    if (Vt) linalg_svd_raw(a->data, m, n, NULL, NULL, Vt->data);
    return Vt;
}

void *strand_linalg_pinv(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return nd_alloc_2d(0, 0);
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    double *U = (double *)malloc((size_t)m * (size_t)k * sizeof(double));
    double *S = (double *)malloc((size_t)k * sizeof(double));
    double *Vt = (double *)malloc((size_t)k * (size_t)n * sizeof(double));
    if (!U || !S || !Vt) { free(U); free(S); free(Vt); return nd_alloc_2d(0, 0); }
    linalg_svd_raw(a->data, m, n, U, S, Vt);
    double smax = (k > 0) ? S[0] : 0.0;
    double tol = 1e-12 * (double)(m > n ? m : n) * smax;
    StrandArray *P = nd_alloc_2d(n, m);
    if (P) {
        /* P = V * S^+ * U^T */
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < m; j++) {
                double sum = 0.0;
                for (int r = 0; r < k; r++) {
                    if (S[r] > tol) sum += (Vt[r * n + i] / S[r]) * U[j * k + r];
                }
                P->data[i * m + j] = sum;
            }
        }
    }
    free(U); free(S); free(Vt);
    return P;
}

void *strand_linalg_lstsq(const void *pa, const void *pb) {
    void *pinv = strand_linalg_pinv(pa);
    void *res = strand_nd_matmul(pinv, pb);
    strand_nd_free(pinv);
    return res;
}

int64_t strand_linalg_rank(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return 0;
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    double *S = (double *)malloc((size_t)k * sizeof(double));
    if (!S) return 0;
    linalg_svd_raw(a->data, m, n, NULL, S, NULL);
    double tol = 1e-12 * (double)(m > n ? m : n) * (k > 0 ? S[0] : 0.0);
    int64_t r = 0;
    for (int i = 0; i < k; i++) if (S[i] > tol) r++;
    free(S);
    return r;
}

double strand_linalg_cond(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->size == 0) return 0.0;
    int m = (int)a->shape[0], n = (int)a->shape[1], k = m < n ? m : n;
    double *S = (double *)malloc((size_t)k * sizeof(double));
    if (!S) return 0.0;
    linalg_svd_raw(a->data, m, n, NULL, S, NULL);
    double smin = S[k - 1], smax = S[0];
    free(S);
    return (smin > 1e-15) ? (smax / smin) : INFINITY;
}

/* ============================================================================
 * Symmetric Eigenvalue Decomposition (Cyclic Jacobi) & General Hessenberg QR
 * ============================================================================ */

static bool jacobi_eigh(const double *A, int n, double *evals, double *evecs) {
    double *M = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    double *V = (double *)calloc((size_t)n * (size_t)n, sizeof(double));
    if (!M || !V) { free(M); free(V); return false; }
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) M[i * n + j] = 0.5 * (A[i * n + j] + A[j * n + i]);
        V[i * n + i] = 1.0;
    }

    for (int sweep = 0; sweep < 100; sweep++) {
        double off = 0.0;
        for (int i = 0; i < n - 1; i++)
            for (int j = i + 1; j < n; j++) off += M[i * n + j] * M[i * n + j];
        if (sqrt(off) < 1e-14) break;

        for (int p = 0; p < n - 1; p++) {
            for (int q = p + 1; q < n; q++) {
                double mpq = M[p * n + q];
                if (fabs(mpq) < 1e-15) continue;
                double mpp = M[p * n + p], mqq = M[q * n + q];
                double tau = (mqq - mpp) / (2.0 * mpq);
                double t = (tau >= 0.0) ? (1.0 / (tau + sqrt(1.0 + tau * tau)))
                                        : (-1.0 / (-tau + sqrt(1.0 + tau * tau)));
                double c = 1.0 / sqrt(1.0 + t * t);
                double s = t * c;

                M[p * n + p] = mpp - t * mpq;
                M[q * n + q] = mqq + t * mpq;
                M[p * n + q] = M[q * n + p] = 0.0;
                for (int r = 0; r < n; r++) {
                    if (r == p || r == q) continue;
                    double mrp = M[r * n + p], mrq = M[r * n + q];
                    M[r * n + p] = M[p * n + r] = c * mrp - s * mrq;
                    M[r * n + q] = M[q * n + r] = s * mrp + c * mrq;
                }
                for (int r = 0; r < n; r++) {
                    double vrp = V[r * n + p], vrq = V[r * n + q];
                    V[r * n + p] = c * vrp - s * vrq;
                    V[r * n + q] = s * vrp + c * vrq;
                }
            }
        }
    }

    int *order = (int *)malloc((size_t)n * sizeof(int));
    for (int i = 0; i < n; i++) order[i] = i;
    /* Sort ascending (matching numpy.linalg.eigh) */
    for (int i = 0; i < n - 1; i++) {
        int best = i;
        for (int j = i + 1; j < n; j++) {
            if (M[order[j] * n + order[j]] < M[order[best] * n + order[best]]) best = j;
        }
        if (best != i) { int t = order[i]; order[i] = order[best]; order[best] = t; }
    }
    if (evals) {
        for (int i = 0; i < n; i++) evals[i] = M[order[i] * n + order[i]];
    }
    if (evecs) {
        for (int i = 0; i < n; i++)
            for (int j = 0; j < n; j++) evecs[i * n + j] = V[i * n + order[j]];
    }
    free(M); free(V); free(order);
    return true;
}

void *strand_linalg_eigvals(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return nd_alloc_1d(0);
    int n = (int)a->shape[0];
    StrandArray *w = nd_alloc_1d(n);
    if (w) jacobi_eigh(a->data, n, w->data, NULL);
    return w;
}

void *strand_linalg_eigvecs(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return nd_alloc_2d(0, 0);
    int n = (int)a->shape[0];
    StrandArray *V = nd_alloc_2d(n, n);
    if (V) jacobi_eigh(a->data, n, NULL, V->data);
    return V;
}

/* General real matrix eigenvalues via Householder Hessenberg + Shifted QR iteration */
void *strand_linalg_eig_real(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2 || a->shape[0] != a->shape[1] || a->shape[0] == 0) return nd_alloc_1d(0);
    int n = (int)a->shape[0];
    double *H = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    double *Q = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    double *R = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    double *T = (double *)malloc((size_t)n * (size_t)n * sizeof(double));
    if (!H || !Q || !R || !T) { free(H); free(Q); free(R); free(T); return nd_alloc_1d(0); }
    memcpy(H, a->data, (size_t)n * (size_t)n * sizeof(double));

    /* Reduce to upper Hessenberg via Householder reflections */
    double *v = (double *)malloc((size_t)n * sizeof(double));
    for (int k = 0; k < n - 2; k++) {
        double norm2 = 0.0;
        for (int i = k + 1; i < n; i++) norm2 += H[i * n + k] * H[i * n + k];
        double norm = sqrt(norm2);
        if (norm < 1e-15) continue;
        double sign = (H[(k + 1) * n + k] >= 0.0) ? 1.0 : -1.0;
        v[k + 1] = H[(k + 1) * n + k] + sign * norm;
        for (int i = k + 2; i < n; i++) v[i] = H[i * n + k];
        double vn2 = 0.0;
        for (int i = k + 1; i < n; i++) vn2 += v[i] * v[i];
        if (vn2 < 1e-30) continue;
        double beta = 2.0 / vn2;
        for (int j = k; j < n; j++) {
            double dot = 0.0;
            for (int i = k + 1; i < n; i++) dot += v[i] * H[i * n + j];
            for (int i = k + 1; i < n; i++) H[i * n + j] -= beta * dot * v[i];
        }
        for (int i = 0; i < n; i++) {
            double dot = 0.0;
            for (int j = k + 1; j < n; j++) dot += H[i * n + j] * v[j];
            for (int j = k + 1; j < n; j++) H[i * n + j] -= beta * dot * v[j];
        }
    }
    free(v);

    /* Shifted QR iteration with Wilkinson shift & deflation */
    StrandArray *out = nd_alloc_1d(n);
    int m = n;
    int iter = 0;
    while (m > 0 && iter < 400 * n) {
        iter++;
        if (m == 1) { out->data[0] = H[0]; break; }
        if (fabs(H[(m - 1) * n + (m - 2)]) <= 1e-12 * (fabs(H[(m - 2) * n + (m - 2)]) + fabs(H[(m - 1) * n + (m - 1)]) + 1e-15)) {
            out->data[m - 1] = H[(m - 1) * n + (m - 1)];
            m--;
            continue;
        }
        /* Wilkinson shift on trailing 2x2 */
        double a11 = H[(m - 2) * n + (m - 2)], a12 = H[(m - 2) * n + (m - 1)];
        double a21 = H[(m - 1) * n + (m - 2)], a22 = H[(m - 1) * n + (m - 1)];
        double tr = a11 + a22;
        double det2 = a11 * a22 - a12 * a21;
        double disc = tr * tr - 4.0 * det2;
        double mu = a22;
        if (disc >= 0.0) {
            double r1 = 0.5 * (tr + sqrt(disc));
            double r2 = 0.5 * (tr - sqrt(disc));
            mu = (fabs(r1 - a22) < fabs(r2 - a22)) ? r1 : r2;
        } else if (m == 2) {
            /* Complex conjugate pair: return real parts */
            out->data[0] = 0.5 * tr;
            out->data[1] = 0.5 * tr;
            break;
        }

        /* Extract m x m submatrix shifted by mu * I */
        for (int i = 0; i < m; i++)
            for (int j = 0; j < m; j++)
                T[i * m + j] = H[i * n + j] - ((i == j) ? mu : 0.0);
        qr_decompose(T, m, m, Q, R);
        /* H = R * Q + mu * I */
        for (int i = 0; i < m; i++) {
            for (int j = 0; j < m; j++) {
                double s = (i == j) ? mu : 0.0;
                for (int kk = i; kk < m; kk++) s += R[i * m + kk] * Q[kk * m + j];
                H[i * n + j] = s;
            }
        }
    }
    /* Capture any remaining diagonal if iter exhausted */
    if (m > 1 && iter >= 400 * n) {
        for (int i = 0; i < m; i++) out->data[i] = H[i * n + i];
    }
    free(H); free(Q); free(R); free(T);
    return out;
}

/* ============================================================================
 * Norms & Trace
 * ============================================================================ */

double strand_linalg_trace(const void *pa) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->ndim != 2) return 0.0;
    int64_t k = a->shape[0] < a->shape[1] ? a->shape[0] : a->shape[1];
    double s = 0.0;
    for (int64_t i = 0; i < k; i++) s += a->data[i * a->shape[1] + i];
    return s;
}

double strand_linalg_norm(const void *pa, const char *kind) {
    const StrandArray *a = nd_check(pa);
    if (!a || a->size == 0) return 0.0;
    if (!kind || !*kind || strcmp(kind, "2") == 0 || strcmp(kind, "fro") == 0) {
        double ss = 0.0;
        for (int64_t i = 0; i < a->size; i++) ss += a->data[i] * a->data[i];
        return sqrt(ss);
    }
    if (strcmp(kind, "1") == 0) {
        if (a->ndim == 1) {
            double s = 0.0;
            for (int64_t i = 0; i < a->size; i++) s += fabs(a->data[i]);
            return s;
        }
        int64_t r = a->shape[0], c = a->shape[1];
        double best = 0.0;
        for (int64_t j = 0; j < c; j++) {
            double col = 0.0;
            for (int64_t i = 0; i < r; i++) col += fabs(a->data[i * c + j]);
            if (col > best) best = col;
        }
        return best;
    }
    if (strcmp(kind, "inf") == 0) {
        if (a->ndim == 1) {
            double best = 0.0;
            for (int64_t i = 0; i < a->size; i++) {
                double v = fabs(a->data[i]);
                if (v > best) best = v;
            }
            return best;
        }
        int64_t r = a->shape[0], c = a->shape[1];
        double best = 0.0;
        for (int64_t i = 0; i < r; i++) {
            double row = 0.0;
            for (int64_t j = 0; j < c; j++) row += fabs(a->data[i * c + j]);
            if (row > best) best = row;
        }
        return best;
    }
    double ss = 0.0;
    for (int64_t i = 0; i < a->size; i++) ss += a->data[i] * a->data[i];
    return sqrt(ss);
}
