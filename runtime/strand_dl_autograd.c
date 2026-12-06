/* Pure-C11 Autograd Tensor & Dynamic Computational Graph Engine for Strand */
#include "strand_dl_int.h"

#ifdef STRAND_CUDA
extern int strand_gpu_dl_gemm(const double *A, const double *B, double *C,
                              int M, int K, int N, int transA, int transB, int accum);
#endif

/* ============================================================================
 * Global RNG, GPU toggle & Dynamic Autograd Tape
 * ============================================================================ */

static uint64_t dl_rng_state = 0x9E3779B97F4A7C15ULL;
static bool dl_gpu_enabled = false;
static bool dl_no_grad_mode = false;

static StrandTensor **dl_tape = NULL;
static int32_t dl_tape_len = 0;
static int32_t dl_tape_cap = 0;

void strand_nn_seed(int64_t seed) {
    dl_rng_state = (seed == 0) ? 0x9E3779B97F4A7C15ULL : (uint64_t)seed;
}

uint64_t dl_rng_next(void) {
    uint64_t x = dl_rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    dl_rng_state = x;
    return x * 2685821657736338717ULL;
}

double dl_rng_uniform(void) {
    return (double)(dl_rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

double dl_rng_normal(void) {
    double u1 = dl_rng_uniform();
    double u2 = dl_rng_uniform();
    if (u1 < 1e-15) u1 = 1e-15;
    return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

bool strand_nn_gpu_available(void) {
#ifdef STRAND_CUDA
    return strand_gpu_cores() > 0;
#else
    return false;
#endif
}

bool strand_nn_use_gpu(bool enable) {
    if (enable && strand_nn_gpu_available()) {
        dl_gpu_enabled = true;
        return true;
    }
    dl_gpu_enabled = false;
    return false;
}

char *strand_nn_device(void) {
    char buf[96];
#ifdef STRAND_CUDA
    if (dl_gpu_enabled && strand_gpu_cores() > 0) {
        snprintf(buf, sizeof(buf), "cuda(%lld cores)", (long long)strand_gpu_cores());
    } else {
        snprintf(buf, sizeof(buf), "cpu");
    }
#else
    snprintf(buf, sizeof(buf), "cpu");
#endif
    size_t len = strlen(buf);
    char *out = (char *)strand_data_new((int64_t)(len + 1), 1);
    if (out) { memcpy(out, buf, len + 1); strand_data_set_len(out, (int64_t)len); }
    return out;
}

void strand_nn_set_grad_enabled(bool enabled) {
    dl_no_grad_mode = !enabled;
}

/* ============================================================================
 * High-Performance Cache-Blocked CPU GEMM + CUDA GPU Offload
 * ============================================================================ */

void dl_gemm(const double *A, const double *B, double *C,
             int M, int K, int N, bool transA, bool transB, bool accum) {
    if (M <= 0 || K <= 0 || N <= 0) return;
#ifdef STRAND_CUDA
    if (dl_gpu_enabled && (int64_t)M * K * N >= 65536) {
        if (strand_gpu_dl_gemm(A, B, C, M, K, N, transA ? 1 : 0, transB ? 1 : 0, accum ? 1 : 0)) {
            return;
        }
    }
#endif
    if (!accum) {
        memset(C, 0, (size_t)M * (size_t)N * sizeof(double));
    }
    const int BS = 64;
    if (!transA && !transB) {
        for (int ii = 0; ii < M; ii += BS) {
            int imax = (ii + BS < M) ? ii + BS : M;
            for (int kk = 0; kk < K; kk += BS) {
                int kmax = (kk + BS < K) ? kk + BS : K;
                for (int i = ii; i < imax; i++) {
                    double *ci = C + (int64_t)i * N;
                    const double *ai = A + (int64_t)i * K;
                    for (int k = kk; k < kmax; k++) {
                        double aik = ai[k];
                        const double *bk = B + (int64_t)k * N;
                        for (int j = 0; j < N; j++) ci[j] += aik * bk[j];
                    }
                }
            }
        }
    } else if (transA && !transB) {
        /* A is (K, M), B is (K, N) */
        for (int k = 0; k < K; k++) {
            const double *ak = A + (int64_t)k * M;
            const double *bk = B + (int64_t)k * N;
            for (int i = 0; i < M; i++) {
                double aik = ak[i];
                double *ci = C + (int64_t)i * N;
                for (int j = 0; j < N; j++) ci[j] += aik * bk[j];
            }
        }
    } else if (!transA && transB) {
        /* A is (M, K), B is (N, K) */
        for (int i = 0; i < M; i++) {
            const double *ai = A + (int64_t)i * K;
            double *ci = C + (int64_t)i * N;
            for (int j = 0; j < N; j++) {
                const double *bj = B + (int64_t)j * K;
                double s = 0.0;
                for (int k = 0; k < K; k++) s += ai[k] * bj[k];
                ci[j] += s;
            }
        }
    } else {
        /* A is (K, M), B is (N, K) */
        for (int i = 0; i < M; i++) {
            double *ci = C + (int64_t)i * N;
            for (int j = 0; j < N; j++) {
                const double *bj = B + (int64_t)j * K;
                double s = 0.0;
                for (int k = 0; k < K; k++) s += A[(int64_t)k * M + i] * bj[k];
                ci[j] += s;
            }
        }
    }
}

/* ============================================================================
 * Tape Management & Tensor Allocation
 * ============================================================================ */

static void dl_tape_register(StrandTensor *t) {
    if (!t || t->is_param || t->on_tape) return;
    if (dl_tape_len >= dl_tape_cap) {
        int32_t ncap = dl_tape_cap ? dl_tape_cap * 2 : 256;
        StrandTensor **nt = (StrandTensor **)realloc(dl_tape, (size_t)ncap * sizeof(StrandTensor *));
        if (!nt) return;
        dl_tape = nt;
        dl_tape_cap = ncap;
    }
    t->tape_idx = dl_tape_len;
    t->on_tape = true;
    dl_tape[dl_tape_len++] = t;
}

static void dl_tape_unregister(StrandTensor *t) {
    if (!t || !t->on_tape) return;
    int32_t idx = t->tape_idx;
    if (idx >= 0 && idx < dl_tape_len && dl_tape[idx] == t) {
        StrandTensor *last = dl_tape[dl_tape_len - 1];
        dl_tape[idx] = last;
        if (last) last->tape_idx = idx;
        dl_tape_len--;
    }
    t->on_tape = false;
    t->tape_idx = -1;
}

static void compute_t_strides(StrandTensor *t) {
    int64_t st = 1;
    for (int i = t->ndim - 1; i >= 0; i--) {
        t->strides[i] = st;
        st *= t->shape[i];
    }
}

StrandTensor *dl_tensor_alloc(int32_t ndim, const int64_t *shape, bool req_grad, bool is_param) {
    if (ndim < 1) ndim = 1;
    if (ndim > STRAND_TENSOR_MAX_DIMS) ndim = STRAND_TENSOR_MAX_DIMS;
    StrandTensor *t = (StrandTensor *)calloc(1, sizeof(StrandTensor));
    if (!t) return NULL;
    t->magic = STRAND_TENSOR_MAGIC;
    t->ndim = ndim;
    int64_t sz = 1;
    for (int i = 0; i < ndim; i++) {
        t->shape[i] = shape[i] >= 0 ? shape[i] : 0;
        sz *= t->shape[i];
    }
    t->size = sz;
    compute_t_strides(t);
    t->data = (double *)calloc((size_t)(sz > 0 ? sz : 1), sizeof(double));
    t->requires_grad = req_grad && !dl_no_grad_mode;
    if (is_param) t->requires_grad = req_grad;
    t->is_param = is_param;
    t->tape_idx = -1;
    if (t->requires_grad) {
        t->grad = (double *)calloc((size_t)(sz > 0 ? sz : 1), sizeof(double));
    }
    if (!is_param) dl_tape_register(t);
    return t;
}

StrandTensor *dl_tensor_alloc_1d(int64_t n, bool req_grad, bool is_param) {
    int64_t sh[1] = { n };
    return dl_tensor_alloc(1, sh, req_grad, is_param);
}

StrandTensor *dl_tensor_alloc_2d(int64_t r, int64_t c, bool req_grad, bool is_param) {
    int64_t sh[2] = { r, c };
    return dl_tensor_alloc(2, sh, req_grad, is_param);
}

StrandTensor *dl_tensor_alloc_3d(int64_t d0, int64_t d1, int64_t d2, bool req_grad, bool is_param) {
    int64_t sh[3] = { d0, d1, d2 };
    return dl_tensor_alloc(3, sh, req_grad, is_param);
}

StrandTensor *dl_tensor_alloc_4d(int64_t d0, int64_t d1, int64_t d2, int64_t d3, bool req_grad, bool is_param) {
    int64_t sh[4] = { d0, d1, d2, d3 };
    return dl_tensor_alloc(4, sh, req_grad, is_param);
}

void dl_tensor_add_parent(StrandTensor *out, StrandTensor *parent) {
    if (!out || !parent) return;
    if (out->n_parents < STRAND_TENSOR_MAX_PARENTS) {
        out->parents[out->n_parents++] = parent;
    }
}

void dl_tensor_ensure_grad(StrandTensor *t) {
    if (!t) return;
    if (!t->grad) {
        t->grad = (double *)calloc((size_t)(t->size > 0 ? t->size : 1), sizeof(double));
    }
}

void dl_tensor_free_internal(StrandTensor *t) {
    if (!t || t->magic != STRAND_TENSOR_MAGIC) return;
    dl_tape_unregister(t);
    if (t->aux_buf) {
        if (t->aux_free) t->aux_free(t->aux_buf);
        else free(t->aux_buf);
    }
    free(t->data);
    free(t->grad);
    t->magic = 0;
    free(t);
}

void strand_tensor_free(void *p) {
    StrandTensor *t = tensor_check(p);
    if (!t) return;
    dl_tensor_free_internal(t);
}

void strand_nn_clear_graph(void) {
    /* Free all intermediate (non-parameter) graph tensors */
    while (dl_tape_len > 0) {
        StrandTensor *t = dl_tape[dl_tape_len - 1];
        dl_tape_len--;
        if (t && t->magic == STRAND_TENSOR_MAGIC) {
            t->on_tape = false;
            t->tape_idx = -1;
            if (t->aux_buf) {
                if (t->aux_free) t->aux_free(t->aux_buf);
                else free(t->aux_buf);
            }
            free(t->data);
            free(t->grad);
            t->magic = 0;
            free(t);
        }
    }
}

/* ============================================================================
 * Public Tensor Constructors & Conversions
 * ============================================================================ */

void *strand_nn_tensor(const char *spec, bool req_grad) {
    StrandArray *a = (StrandArray *)strand_np_array(spec);
    if (!a) return dl_tensor_alloc_1d(0, req_grad, true);
    int32_t nd = a->ndim > STRAND_TENSOR_MAX_DIMS ? STRAND_TENSOR_MAX_DIMS : a->ndim;
    /* Leaf user tensors created explicitly via neural.tensor/zeros/ones/randn are pinned (is_param=true)
     * so neural.clear_graph() never destroys user input/label/weight tensors! */
    StrandTensor *t = dl_tensor_alloc(nd, a->shape, req_grad, true);
    if (t && a->size > 0) memcpy(t->data, a->data, (size_t)a->size * sizeof(double));
    strand_nd_free(a);
    return t;
}

void *strand_nn_from_ndarray(const void *pa, bool req_grad) {
    const StrandArray *a = nd_check(pa);
    if (!a) return dl_tensor_alloc_1d(0, req_grad, true);
    int32_t nd = a->ndim > STRAND_TENSOR_MAX_DIMS ? STRAND_TENSOR_MAX_DIMS : a->ndim;
    StrandTensor *t = dl_tensor_alloc(nd, a->shape, req_grad, true);
    if (t && a->size > 0) memcpy(t->data, a->data, (size_t)a->size * sizeof(double));
    return t;
}

void *strand_nn_zeros(const char *shape_spec, bool req_grad) {
    int64_t dims[STRAND_TENSOR_MAX_DIMS];
    int nd = nd_parse_shape(shape_spec, dims, STRAND_TENSOR_MAX_DIMS);
    if (nd <= 0) return dl_tensor_alloc_1d(0, req_grad, true);
    return dl_tensor_alloc(nd, dims, req_grad, true);
}

void *strand_nn_ones(const char *shape_spec, bool req_grad) {
    StrandTensor *t = (StrandTensor *)strand_nn_zeros(shape_spec, req_grad);
    if (t) for (int64_t i = 0; i < t->size; i++) t->data[i] = 1.0;
    return t;
}

void *strand_nn_randn(const char *shape_spec, double scale, bool req_grad) {
    StrandTensor *t = (StrandTensor *)strand_nn_zeros(shape_spec, req_grad);
    if (t) for (int64_t i = 0; i < t->size; i++) t->data[i] = dl_rng_normal() * scale;
    return t;
}

void *strand_nn_rand(const char *shape_spec, bool req_grad) {
    StrandTensor *t = (StrandTensor *)strand_nn_zeros(shape_spec, req_grad);
    if (t) for (int64_t i = 0; i < t->size; i++) t->data[i] = dl_rng_uniform();
    return t;
}

void *strand_tensor_detach(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    if (!t) return dl_tensor_alloc_1d(0, false, true);
    StrandTensor *out = dl_tensor_alloc(t->ndim, t->shape, false, true);
    if (out && t->size > 0) memcpy(out->data, t->data, (size_t)t->size * sizeof(double));
    return out;
}

void *strand_tensor_to_ndarray(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    if (!t) return nd_alloc_1d(0);
    StrandArray *a = nd_alloc(t->ndim, t->shape);
    if (a && t->size > 0) memcpy(a->data, t->data, (size_t)t->size * sizeof(double));
    return a;
}

void *strand_tensor_grad(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    if (!t) return nd_alloc_1d(0);
    StrandArray *a = nd_alloc(t->ndim, t->shape);
    if (a && t->grad && t->size > 0) memcpy(a->data, t->grad, (size_t)t->size * sizeof(double));
    return a;
}

void strand_tensor_zero_grad(void *pt) {
    StrandTensor *t = tensor_check(pt);
    if (t && t->grad && t->size > 0) memset(t->grad, 0, (size_t)t->size * sizeof(double));
}

double strand_tensor_item(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    return (t && t->size > 0) ? t->data[0] : 0.0;
}

int64_t strand_tensor_ndim(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    return t ? t->ndim : 0;
}

int64_t strand_tensor_size(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    return t ? t->size : 0;
}

int64_t strand_tensor_len(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    return (t && t->ndim > 0) ? t->shape[0] : 0;
}

char *strand_tensor_shape(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    char buf[128] = "";
    if (t) {
        size_t pos = 0;
        for (int i = 0; i < t->ndim; i++) {
            pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, i ? ",%lld" : "%lld", (long long)t->shape[i]);
        }
    }
    size_t len = strlen(buf);
    char *out = (char *)strand_data_new((int64_t)(len + 1), 1);
    if (out) { memcpy(out, buf, len + 1); strand_data_set_len(out, (int64_t)len); }
    return out;
}

double strand_tensor_get(const void *pt, int64_t idx) {
    const StrandTensor *t = tensor_check(pt);
    if (!t || t->size == 0) return 0.0;
    if (idx < 0) idx += t->size;
    if (idx < 0 || idx >= t->size) return 0.0;
    return t->data[idx];
}

double strand_tensor_get2(const void *pt, int64_t r, int64_t c) {
    const StrandTensor *t = tensor_check(pt);
    if (!t || t->ndim < 2) return 0.0;
    if (r < 0) r += t->shape[0];
    if (c < 0) c += t->shape[1];
    if (r < 0 || r >= t->shape[0] || c < 0 || c >= t->shape[1]) return 0.0;
    return t->data[r * t->strides[0] + c * t->strides[1]];
}

void strand_tensor_set(void *pt, int64_t idx, double v) {
    StrandTensor *t = tensor_check(pt);
    if (!t || t->size == 0) return;
    if (idx < 0) idx += t->size;
    if (idx >= 0 && idx < t->size) t->data[idx] = v;
}

void strand_tensor_set2(void *pt, int64_t r, int64_t c, double v) {
    StrandTensor *t = tensor_check(pt);
    if (!t || t->ndim < 2) return;
    if (r < 0) r += t->shape[0];
    if (c < 0) c += t->shape[1];
    if (r >= 0 && r < t->shape[0] && c >= 0 && c < t->shape[1]) {
        t->data[r * t->strides[0] + c * t->strides[1]] = v;
    }
}

char *strand_tensor_text(const void *pt) {
    const StrandTensor *t = tensor_check(pt);
    if (!t) return (char *)strand_data_new(1, 1);
    StrandArray *a = (StrandArray *)strand_tensor_to_ndarray(pt);
    char *s = strand_nd_text(a);
    strand_nd_free(a);
    return s;
}

void strand_tensor_print(const void *pt) {
    char *s = strand_tensor_text(pt);
    if (s) {
        printf("%s\n", s);
        strand_data_free(s);
    }
}

/* ============================================================================
 * Broadcasting Helpers & Binary Elementwise Autograd Ops
 * ============================================================================ */

static bool broadcast_t_shape(const StrandTensor *a, const StrandTensor *b,
                              int32_t *out_ndim, int64_t *out_shape) {
    int32_t nd = a->ndim > b->ndim ? a->ndim : b->ndim;
    if (nd > STRAND_TENSOR_MAX_DIMS) return false;
    for (int i = 0; i < nd; i++) {
        int ia = a->ndim - 1 - i;
        int ib = b->ndim - 1 - i;
        int64_t da = ia >= 0 ? a->shape[ia] : 1;
        int64_t db = ib >= 0 ? b->shape[ib] : 1;
        if (da != db && da != 1 && db != 1) return false;
        out_shape[nd - 1 - i] = da > db ? da : db;
    }
    *out_ndim = nd;
    return true;
}

static void broadcast_strides(const StrandTensor *t, int32_t out_ndim, int64_t *bstrides) {
    int off = out_ndim - t->ndim;
    for (int i = 0; i < out_ndim; i++) {
        if (i < off) bstrides[i] = 0;
        else {
            int j = i - off;
            bstrides[i] = (t->shape[j] == 1) ? 0 : t->strides[j];
        }
    }
}

static void *tensor_binop(const void *pa, const void *pb, TensorOp op) {
    StrandTensor *a = tensor_check(pa), *b = tensor_check(pb);
    if (!a || !b) return dl_tensor_alloc_1d(0, false, false);
    int32_t nd = 0;
    int64_t sh[STRAND_TENSOR_MAX_DIMS];
    if (!broadcast_t_shape(a, b, &nd, sh)) return dl_tensor_alloc_1d(0, false, false);
    bool req = (a->requires_grad || b->requires_grad) && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc(nd, sh, req, false);
    if (!out) return NULL;
    int64_t sa[STRAND_TENSOR_MAX_DIMS], sb[STRAND_TENSOR_MAX_DIMS];
    broadcast_strides(a, nd, sa);
    broadcast_strides(b, nd, sb);
    for (int64_t idx = 0; idx < out->size; idx++) {
        int64_t rem = idx, ia = 0, ib = 0;
        for (int d = 0; d < nd; d++) {
            int64_t coord = rem / out->strides[d];
            rem %= out->strides[d];
            ia += coord * sa[d];
            ib += coord * sb[d];
        }
        double va = a->data[ia], vb = b->data[ib];
        if (op == TOP_ADD) out->data[idx] = va + vb;
        else if (op == TOP_SUB) out->data[idx] = va - vb;
        else if (op == TOP_MUL) out->data[idx] = va * vb;
        else out->data[idx] = va / vb;
    }
    if (req) {
        out->op = op;
        dl_tensor_add_parent(out, a);
        dl_tensor_add_parent(out, b);
    }
    return out;
}

void *strand_tensor_add(const void *a, const void *b) { return tensor_binop(a, b, TOP_ADD); }
void *strand_tensor_sub(const void *a, const void *b) { return tensor_binop(a, b, TOP_SUB); }
void *strand_tensor_mul(const void *a, const void *b) { return tensor_binop(a, b, TOP_MUL); }
void *strand_tensor_div(const void *a, const void *b) { return tensor_binop(a, b, TOP_DIV); }

static void *tensor_scalar_op(const void *pa, double s, TensorOp op) {
    StrandTensor *a = tensor_check(pa);
    if (!a) return dl_tensor_alloc_1d(0, false, false);
    bool req = a->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc(a->ndim, a->shape, req, false);
    if (!out) return NULL;
    for (int64_t i = 0; i < a->size; i++) {
        double v = a->data[i];
        if (op == TOP_ADD_S) out->data[i] = v + s;
        else if (op == TOP_SUB_S) out->data[i] = v - s;
        else if (op == TOP_RSUB_S) out->data[i] = s - v;
        else if (op == TOP_MUL_S) out->data[i] = v * s;
        else if (op == TOP_DIV_S) out->data[i] = v / s;
        else if (op == TOP_RDIV_S) out->data[i] = s / v;
        else if (op == TOP_NEG) out->data[i] = -v;
    }
    if (req) {
        out->op = op;
        out->aux_d[0] = s;
        dl_tensor_add_parent(out, a);
    }
    return out;
}

void *strand_tensor_add_s(const void *a, double s) { return tensor_scalar_op(a, s, TOP_ADD_S); }
void *strand_tensor_sub_s(const void *a, double s) { return tensor_scalar_op(a, s, TOP_SUB_S); }
void *strand_tensor_rsub_s(double s, const void *a) { return tensor_scalar_op(a, s, TOP_RSUB_S); }
void *strand_tensor_mul_s(const void *a, double s) { return tensor_scalar_op(a, s, TOP_MUL_S); }
void *strand_tensor_div_s(const void *a, double s) { return tensor_scalar_op(a, s, TOP_DIV_S); }
void *strand_tensor_rdiv_s(double s, const void *a) { return tensor_scalar_op(a, s, TOP_RDIV_S); }
void *strand_tensor_neg(const void *a) { return tensor_scalar_op(a, 0.0, TOP_NEG); }

/* ============================================================================
 * MatMul, Transpose, Reshape, Reductions
 * ============================================================================ */

void *strand_tensor_matmul(const void *pa, const void *pb) {
    StrandTensor *a = tensor_check(pa), *b = tensor_check(pb);
    if (!a || !b) return dl_tensor_alloc_2d(0, 0, false, false);
    bool req = (a->requires_grad || b->requires_grad) && !dl_no_grad_mode;

    if (a->ndim == 2 && b->ndim == 2 && a->shape[1] == b->shape[0]) {
        int M = (int)a->shape[0], K = (int)a->shape[1], N = (int)b->shape[1];
        StrandTensor *out = dl_tensor_alloc_2d(M, N, req, false);
        dl_gemm(a->data, b->data, out->data, M, K, N, false, false, false);
        if (req) { out->op = TOP_MATMUL; dl_tensor_add_parent(out, a); dl_tensor_add_parent(out, b); }
        return out;
    }
    if (a->ndim == 3 && b->ndim == 2 && a->shape[2] == b->shape[0]) {
        int B = (int)a->shape[0], T = (int)a->shape[1], K = (int)a->shape[2], N = (int)b->shape[1];
        StrandTensor *out = dl_tensor_alloc_3d(B, T, N, req, false);
        dl_gemm(a->data, b->data, out->data, B * T, K, N, false, false, false);
        if (req) { out->op = TOP_MATMUL; dl_tensor_add_parent(out, a); dl_tensor_add_parent(out, b); }
        return out;
    }
    if (a->ndim == 3 && b->ndim == 3 && a->shape[0] == b->shape[0] && a->shape[2] == b->shape[1]) {
        int B = (int)a->shape[0], M = (int)a->shape[1], K = (int)a->shape[2], N = (int)b->shape[2];
        StrandTensor *out = dl_tensor_alloc_3d(B, M, N, req, false);
        for (int bi = 0; bi < B; bi++) {
            dl_gemm(a->data + (int64_t)bi * M * K, b->data + (int64_t)bi * K * N,
                    out->data + (int64_t)bi * M * N, M, K, N, false, false, false);
        }
        if (req) { out->op = TOP_MATMUL; dl_tensor_add_parent(out, a); dl_tensor_add_parent(out, b); }
        return out;
    }
    return dl_tensor_alloc_2d(0, 0, false, false);
}

void *strand_tensor_transpose(const void *pa) {
    StrandTensor *a = tensor_check(pa);
    if (!a) return dl_tensor_alloc_1d(0, false, false);
    bool req = a->requires_grad && !dl_no_grad_mode;
    if (a->ndim == 2) {
        int64_t R = a->shape[0], C = a->shape[1];
        StrandTensor *out = dl_tensor_alloc_2d(C, R, req, false);
        for (int64_t r = 0; r < R; r++)
            for (int64_t c = 0; c < C; c++)
                out->data[c * R + r] = a->data[r * C + c];
        if (req) { out->op = TOP_TRANSPOSE; dl_tensor_add_parent(out, a); }
        return out;
    }
    if (a->ndim == 3) {
        int64_t B = a->shape[0], R = a->shape[1], C = a->shape[2];
        StrandTensor *out = dl_tensor_alloc_3d(B, C, R, req, false);
        for (int64_t b = 0; b < B; b++)
            for (int64_t r = 0; r < R; r++)
                for (int64_t c = 0; c < C; c++)
                    out->data[(b * C + c) * R + r] = a->data[(b * R + r) * C + c];
        if (req) { out->op = TOP_TRANSPOSE; dl_tensor_add_parent(out, a); }
        return out;
    }
    StrandTensor *out = dl_tensor_alloc(a->ndim, a->shape, req, false);
    memcpy(out->data, a->data, (size_t)a->size * sizeof(double));
    if (req) { out->op = TOP_RESHAPE; dl_tensor_add_parent(out, a); }
    return out;
}

void *strand_tensor_reshape(const void *pa, const char *shape_spec) {
    StrandTensor *a = tensor_check(pa);
    if (!a) return dl_tensor_alloc_1d(0, false, false);
    int64_t dims[STRAND_TENSOR_MAX_DIMS];
    int nd = nd_parse_shape(shape_spec, dims, STRAND_TENSOR_MAX_DIMS);
    if (nd <= 0) return dl_tensor_alloc_1d(0, false, false);
    int neg_idx = -1;
    int64_t prod = 1;
    for (int i = 0; i < nd; i++) {
        if (dims[i] < 0) neg_idx = i;
        else prod *= dims[i];
    }
    if (neg_idx >= 0 && prod > 0) dims[neg_idx] = a->size / prod;
    int64_t total = 1;
    for (int i = 0; i < nd; i++) total *= dims[i];
    if (total != a->size) return dl_tensor_alloc_1d(0, false, false);
    bool req = a->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc(nd, dims, req, false);
    memcpy(out->data, a->data, (size_t)a->size * sizeof(double));
    if (req) { out->op = TOP_RESHAPE; dl_tensor_add_parent(out, a); }
    return out;
}

void *strand_tensor_sum(const void *pa) {
    StrandTensor *a = tensor_check(pa);
    if (!a) return dl_tensor_alloc_1d(1, false, false);
    bool req = a->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc_1d(1, req, false);
    double s = 0.0;
    for (int64_t i = 0; i < a->size; i++) s += a->data[i];
    out->data[0] = s;
    if (req) { out->op = TOP_SUM; dl_tensor_add_parent(out, a); }
    return out;
}

void *strand_tensor_mean(const void *pa) {
    StrandTensor *a = tensor_check(pa);
    if (!a) return dl_tensor_alloc_1d(1, false, false);
    bool req = a->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc_1d(1, req, false);
    double s = 0.0;
    for (int64_t i = 0; i < a->size; i++) s += a->data[i];
    out->data[0] = a->size > 0 ? s / (double)a->size : 0.0;
    if (req) { out->op = TOP_MEAN; dl_tensor_add_parent(out, a); }
    return out;
}

static void *tensor_reduce_axis(const void *pa, int64_t axis, bool is_mean) {
    StrandTensor *a = tensor_check(pa);
    if (!a) return dl_tensor_alloc_1d(1, false, false);
    if (axis < 0) axis += a->ndim;
    if (axis < 0 || axis >= a->ndim) return is_mean ? strand_tensor_mean(pa) : strand_tensor_sum(pa);
    if (a->ndim == 1) return is_mean ? strand_tensor_mean(pa) : strand_tensor_sum(pa);

    int64_t out_shape[STRAND_TENSOR_MAX_DIMS];
    int32_t on = 0;
    for (int i = 0; i < a->ndim; i++) if (i != axis) out_shape[on++] = a->shape[i];
    bool req = a->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc(on, out_shape, req, false);

    int64_t outer = 1, ax = a->shape[axis], inner = 1;
    for (int i = 0; i < axis; i++) outer *= a->shape[i];
    for (int i = (int)axis + 1; i < a->ndim; i++) inner *= a->shape[i];
    for (int64_t o = 0; o < outer; o++) {
        for (int64_t k = 0; k < ax; k++) {
            const double *src = a->data + (o * ax + k) * inner;
            double *dst = out->data + o * inner;
            for (int64_t j = 0; j < inner; j++) dst[j] += src[j];
        }
    }
    if (is_mean && ax > 0) {
        double inv = 1.0 / (double)ax;
        for (int64_t i = 0; i < out->size; i++) out->data[i] *= inv;
    }
    if (req) {
        out->op = is_mean ? TOP_MEAN_AXIS : TOP_SUM_AXIS;
        out->aux_i[0] = axis;
        out->aux_i[1] = outer;
        out->aux_i[2] = ax;
        out->aux_i[3] = inner;
        dl_tensor_add_parent(out, a);
    }
    return out;
}

void *strand_tensor_sum_axis(const void *a, int64_t axis) { return tensor_reduce_axis(a, axis, false); }
void *strand_tensor_mean_axis(const void *a, int64_t axis) { return tensor_reduce_axis(a, axis, true); }

/* ============================================================================
 * Differentiable Unary Math & Activations
 * ============================================================================ */

static void *tensor_unary(const void *pa, TensorOp op, double p) {
    StrandTensor *a = tensor_check(pa);
    if (!a) return dl_tensor_alloc_1d(0, false, false);
    bool req = a->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc(a->ndim, a->shape, req, false);
    const double kSqrt2OverPi = 0.7978845608028654;
    for (int64_t i = 0; i < a->size; i++) {
        double x = a->data[i];
        switch (op) {
            case TOP_POW: out->data[i] = pow(x, p); break;
            case TOP_EXP: out->data[i] = exp(x > 80.0 ? 80.0 : (x < -80.0 ? -80.0 : x)); break;
            case TOP_LOG: out->data[i] = log(x > 1e-15 ? x : 1e-15); break;
            case TOP_SQRT: out->data[i] = sqrt(x > 0.0 ? x : 0.0); break;
            case TOP_ABS: out->data[i] = fabs(x); break;
            case TOP_RELU: out->data[i] = x > 0.0 ? x : 0.0; break;
            case TOP_LEAKY_RELU: out->data[i] = x > 0.0 ? x : p * x; break;
            case TOP_SIGMOID: {
                double c = x > 40.0 ? 40.0 : (x < -40.0 ? -40.0 : x);
                out->data[i] = 1.0 / (1.0 + exp(-c));
                break;
            }
            case TOP_TANH: out->data[i] = tanh(x); break;
            case TOP_GELU: {
                double u = kSqrt2OverPi * (x + 0.044715 * x * x * x);
                out->data[i] = 0.5 * x * (1.0 + tanh(u));
                break;
            }
            case TOP_SILU: {
                double c = x > 40.0 ? 40.0 : (x < -40.0 ? -40.0 : x);
                out->data[i] = x / (1.0 + exp(-c));
                break;
            }
            default: out->data[i] = x; break;
        }
    }
    if (req) {
        out->op = op;
        out->aux_d[0] = p;
        dl_tensor_add_parent(out, a);
    }
    return out;
}

void *strand_tensor_pow(const void *a, double p) { return tensor_unary(a, TOP_POW, p); }
void *strand_tensor_exp(const void *a) { return tensor_unary(a, TOP_EXP, 0.0); }
void *strand_tensor_log(const void *a) { return tensor_unary(a, TOP_LOG, 0.0); }
void *strand_tensor_sqrt(const void *a) { return tensor_unary(a, TOP_SQRT, 0.0); }
void *strand_tensor_abs(const void *a) { return tensor_unary(a, TOP_ABS, 0.0); }
void *strand_tensor_relu(const void *a) { return tensor_unary(a, TOP_RELU, 0.0); }
void *strand_tensor_leaky_relu(const void *a, double alpha) { return tensor_unary(a, TOP_LEAKY_RELU, alpha); }
void *strand_tensor_sigmoid(const void *a) { return tensor_unary(a, TOP_SIGMOID, 0.0); }
void *strand_tensor_tanh(const void *a) { return tensor_unary(a, TOP_TANH, 0.0); }
void *strand_tensor_gelu(const void *a) { return tensor_unary(a, TOP_GELU, 0.0); }
void *strand_tensor_silu(const void *a) { return tensor_unary(a, TOP_SILU, 0.0); }

static void *tensor_softmax_impl(const void *pa, bool is_log) {
    StrandTensor *a = tensor_check(pa);
    if (!a || a->size == 0) return dl_tensor_alloc_1d(0, false, false);
    bool req = a->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc(a->ndim, a->shape, req, false);
    int64_t C = a->shape[a->ndim - 1];
    int64_t rows = C > 0 ? a->size / C : 0;
    for (int64_t r = 0; r < rows; r++) {
        const double *src = a->data + r * C;
        double *dst = out->data + r * C;
        double mx = src[0];
        for (int64_t j = 1; j < C; j++) if (src[j] > mx) mx = src[j];
        double esum = 0.0;
        for (int64_t j = 0; j < C; j++) {
            double e = exp(src[j] - mx);
            dst[j] = e;
            esum += e;
        }
        if (is_log) {
            double lse = log(esum > 1e-300 ? esum : 1e-300);
            for (int64_t j = 0; j < C; j++) dst[j] = (src[j] - mx) - lse;
        } else {
            double inv = 1.0 / (esum > 1e-300 ? esum : 1e-300);
            for (int64_t j = 0; j < C; j++) dst[j] *= inv;
        }
    }
    if (req) {
        out->op = is_log ? TOP_LOG_SOFTMAX : TOP_SOFTMAX;
        out->aux_i[0] = rows;
        out->aux_i[1] = C;
        dl_tensor_add_parent(out, a);
    }
    return out;
}

void *strand_tensor_softmax(const void *a) { return tensor_softmax_impl(a, false); }
void *strand_tensor_log_softmax(const void *a) { return tensor_softmax_impl(a, true); }

/* ============================================================================
 * Differentiable Loss Functions
 * ============================================================================ */

void *strand_nn_mse_loss(const void *pp, const void *pt) {
    StrandTensor *p = tensor_check(pp), *t = tensor_check(pt);
    if (!p || !t || p->size != t->size || p->size == 0) return dl_tensor_alloc_1d(1, false, false);
    bool req = (p->requires_grad || t->requires_grad) && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc_1d(1, req, false);
    double s = 0.0;
    for (int64_t i = 0; i < p->size; i++) {
        double d = p->data[i] - t->data[i];
        s += d * d;
    }
    out->data[0] = s / (double)p->size;
    if (req) { out->op = TOP_MSE; dl_tensor_add_parent(out, p); dl_tensor_add_parent(out, t); }
    return out;
}

void *strand_nn_mae_loss(const void *pp, const void *pt) {
    StrandTensor *p = tensor_check(pp), *t = tensor_check(pt);
    if (!p || !t || p->size != t->size || p->size == 0) return dl_tensor_alloc_1d(1, false, false);
    bool req = (p->requires_grad || t->requires_grad) && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc_1d(1, req, false);
    double s = 0.0;
    for (int64_t i = 0; i < p->size; i++) s += fabs(p->data[i] - t->data[i]);
    out->data[0] = s / (double)p->size;
    if (req) { out->op = TOP_MAE; dl_tensor_add_parent(out, p); dl_tensor_add_parent(out, t); }
    return out;
}

void *strand_nn_bce_loss(const void *pp, const void *pt) {
    StrandTensor *p = tensor_check(pp), *t = tensor_check(pt);
    if (!p || !t || p->size != t->size || p->size == 0) return dl_tensor_alloc_1d(1, false, false);
    bool req = p->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc_1d(1, req, false);
    double s = 0.0;
    const double eps = 1e-7;
    for (int64_t i = 0; i < p->size; i++) {
        double pr = p->data[i];
        if (pr < eps) pr = eps;
        if (pr > 1.0 - eps) pr = 1.0 - eps;
        double y = t->data[i];
        s -= y * log(pr) + (1.0 - y) * log(1.0 - pr);
    }
    out->data[0] = s / (double)p->size;
    if (req) { out->op = TOP_BCE; dl_tensor_add_parent(out, p); dl_tensor_add_parent(out, t); }
    return out;
}

void *strand_nn_cross_entropy(const void *plogits, const void *ptargets) {
    StrandTensor *lg = tensor_check(plogits), *tg = tensor_check(ptargets);
    if (!lg || !tg || lg->ndim < 2) return dl_tensor_alloc_1d(1, false, false);
    int64_t C = lg->shape[lg->ndim - 1];
    int64_t N = C > 0 ? lg->size / C : 0;
    if (N <= 0 || C <= 0) return dl_tensor_alloc_1d(1, false, false);
    bool one_hot = (tg->size == N * C);
    if (!one_hot && tg->size != N) return dl_tensor_alloc_1d(1, false, false);

    bool req = lg->requires_grad && !dl_no_grad_mode;
    StrandTensor *out = dl_tensor_alloc_1d(1, req, false);
    double *probs = (double *)malloc((size_t)(N * C) * sizeof(double));
    double loss = 0.0;
    for (int64_t i = 0; i < N; i++) {
        const double *row = lg->data + i * C;
        double *pr = probs + i * C;
        double mx = row[0];
        for (int64_t c = 1; c < C; c++) if (row[c] > mx) mx = row[c];
        double esum = 0.0;
        for (int64_t c = 0; c < C; c++) { pr[c] = exp(row[c] - mx); esum += pr[c]; }
        double lse = mx + log(esum > 1e-300 ? esum : 1e-300);
        for (int64_t c = 0; c < C; c++) pr[c] /= esum;
        if (one_hot) {
            for (int64_t c = 0; c < C; c++) {
                double tc = tg->data[i * C + c];
                if (tc != 0.0) loss -= tc * (row[c] - lse);
            }
        } else {
            int64_t cls = (int64_t)llround(tg->data[i]);
            if (cls >= 0 && cls < C) loss -= (row[cls] - lse);
        }
    }
    out->data[0] = loss / (double)N;
    if (req) {
        out->op = TOP_CROSS_ENTROPY;
        out->aux_i[0] = N;
        out->aux_i[1] = C;
        out->aux_i[2] = one_hot ? 1 : 0;
        out->aux_buf = probs;
        dl_tensor_add_parent(out, lg);
        dl_tensor_add_parent(out, tg);
    } else {
        free(probs);
    }
    return out;
}

/* ============================================================================
 * Reverse-Mode Automatic Differentiation (Topological Sort + Backprop)
 * ============================================================================ */

static void topo_dfs(StrandTensor *t, int32_t mark, StrandTensor ***list, int32_t *len, int32_t *cap) {
    if (!t || t->magic != STRAND_TENSOR_MAGIC || t->visit_mark == mark) return;
    t->visit_mark = mark;
    for (int32_t i = 0; i < t->n_parents; i++) {
        topo_dfs(t->parents[i], mark, list, len, cap);
    }
    if (*len >= *cap) {
        int32_t nc = *cap ? *cap * 2 : 128;
        StrandTensor **nl = (StrandTensor **)realloc(*list, (size_t)nc * sizeof(StrandTensor *));
        if (!nl) return;
        *list = nl; *cap = nc;
    }
    (*list)[(*len)++] = t;
}

static void backward_step(StrandTensor *out) {
    if (!out || !out->grad || out->op == TOP_LEAF) return;
    if (out->op == TOP_CUSTOM) {
        if (out->custom_bw) out->custom_bw(out);
        return;
    }

    StrandTensor *a = out->n_parents > 0 ? out->parents[0] : NULL;
    StrandTensor *b = out->n_parents > 1 ? out->parents[1] : NULL;

    switch (out->op) {
        case TOP_ADD:
        case TOP_SUB:
        case TOP_MUL:
        case TOP_DIV: {
            if (!a || !b) break;
            if (a->requires_grad) dl_tensor_ensure_grad(a);
            if (b->requires_grad) dl_tensor_ensure_grad(b);
            int32_t nd = out->ndim;
            int64_t sa[STRAND_TENSOR_MAX_DIMS], sb[STRAND_TENSOR_MAX_DIMS];
            broadcast_strides(a, nd, sa);
            broadcast_strides(b, nd, sb);
            for (int64_t idx = 0; idx < out->size; idx++) {
                double g = out->grad[idx];
                if (g == 0.0) continue;
                int64_t rem = idx, ia = 0, ib = 0;
                for (int d = 0; d < nd; d++) {
                    int64_t coord = rem / out->strides[d];
                    rem %= out->strides[d];
                    ia += coord * sa[d];
                    ib += coord * sb[d];
                }
                if (out->op == TOP_ADD) {
                    if (a->requires_grad) a->grad[ia] += g;
                    if (b->requires_grad) b->grad[ib] += g;
                } else if (out->op == TOP_SUB) {
                    if (a->requires_grad) a->grad[ia] += g;
                    if (b->requires_grad) b->grad[ib] -= g;
                } else if (out->op == TOP_MUL) {
                    if (a->requires_grad) a->grad[ia] += g * b->data[ib];
                    if (b->requires_grad) b->grad[ib] += g * a->data[ia];
                } else {
                    double vb = b->data[ib];
                    if (a->requires_grad) a->grad[ia] += g / vb;
                    if (b->requires_grad) b->grad[ib] -= g * a->data[ia] / (vb * vb);
                }
            }
            break;
        }
        case TOP_ADD_S:
        case TOP_SUB_S:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) a->grad[i] += out->grad[i];
            }
            break;
        case TOP_RSUB_S:
        case TOP_NEG:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) a->grad[i] -= out->grad[i];
            }
            break;
        case TOP_MUL_S:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                double s = out->aux_d[0];
                for (int64_t i = 0; i < a->size; i++) a->grad[i] += out->grad[i] * s;
            }
            break;
        case TOP_DIV_S:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                double inv = 1.0 / out->aux_d[0];
                for (int64_t i = 0; i < a->size; i++) a->grad[i] += out->grad[i] * inv;
            }
            break;
        case TOP_RDIV_S:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                double s = out->aux_d[0];
                for (int64_t i = 0; i < a->size; i++) {
                    double v = a->data[i];
                    a->grad[i] -= out->grad[i] * s / (v * v);
                }
            }
            break;
        case TOP_MATMUL:
            if (!a || !b) break;
            if (a->ndim == 2 && b->ndim == 2) {
                int M = (int)a->shape[0], K = (int)a->shape[1], N = (int)b->shape[1];
                if (a->requires_grad) {
                    dl_tensor_ensure_grad(a);
                    dl_gemm(out->grad, b->data, a->grad, M, N, K, false, true, true);
                }
                if (b->requires_grad) {
                    dl_tensor_ensure_grad(b);
                    dl_gemm(a->data, out->grad, b->grad, K, M, N, true, false, true);
                }
            } else if (a->ndim == 3 && b->ndim == 2) {
                int M = (int)(a->shape[0] * a->shape[1]), K = (int)a->shape[2], N = (int)b->shape[1];
                if (a->requires_grad) {
                    dl_tensor_ensure_grad(a);
                    dl_gemm(out->grad, b->data, a->grad, M, N, K, false, true, true);
                }
                if (b->requires_grad) {
                    dl_tensor_ensure_grad(b);
                    dl_gemm(a->data, out->grad, b->grad, K, M, N, true, false, true);
                }
            } else if (a->ndim == 3 && b->ndim == 3) {
                int B = (int)a->shape[0], M = (int)a->shape[1], K = (int)a->shape[2], N = (int)b->shape[2];
                if (a->requires_grad) dl_tensor_ensure_grad(a);
                if (b->requires_grad) dl_tensor_ensure_grad(b);
                for (int bi = 0; bi < B; bi++) {
                    const double *g = out->grad + (int64_t)bi * M * N;
                    if (a->requires_grad) {
                        dl_gemm(g, b->data + (int64_t)bi * K * N, a->grad + (int64_t)bi * M * K,
                                M, N, K, false, true, true);
                    }
                    if (b->requires_grad) {
                        dl_gemm(a->data + (int64_t)bi * M * K, g, b->grad + (int64_t)bi * K * N,
                                K, M, N, true, false, true);
                    }
                }
            }
            break;
        case TOP_TRANSPOSE:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                if (a->ndim == 2) {
                    int64_t R = a->shape[0], C = a->shape[1];
                    for (int64_t r = 0; r < R; r++)
                        for (int64_t c = 0; c < C; c++)
                            a->grad[r * C + c] += out->grad[c * R + r];
                } else if (a->ndim == 3) {
                    int64_t B = a->shape[0], R = a->shape[1], C = a->shape[2];
                    for (int64_t bi = 0; bi < B; bi++)
                        for (int64_t r = 0; r < R; r++)
                            for (int64_t c = 0; c < C; c++)
                                a->grad[(bi * R + r) * C + c] += out->grad[(bi * C + c) * R + r];
                }
            }
            break;
        case TOP_RESHAPE:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) a->grad[i] += out->grad[i];
            }
            break;
        case TOP_SUM:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                double g = out->grad[0];
                for (int64_t i = 0; i < a->size; i++) a->grad[i] += g;
            }
            break;
        case TOP_MEAN:
            if (a && a->requires_grad && a->size > 0) {
                dl_tensor_ensure_grad(a);
                double g = out->grad[0] / (double)a->size;
                for (int64_t i = 0; i < a->size; i++) a->grad[i] += g;
            }
            break;
        case TOP_SUM_AXIS:
        case TOP_MEAN_AXIS:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                int64_t outer = out->aux_i[1], ax = out->aux_i[2], inner = out->aux_i[3];
                double scale = (out->op == TOP_MEAN_AXIS && ax > 0) ? (1.0 / (double)ax) : 1.0;
                for (int64_t o = 0; o < outer; o++) {
                    const double *og = out->grad + o * inner;
                    for (int64_t k = 0; k < ax; k++) {
                        double *ag = a->grad + (o * ax + k) * inner;
                        for (int64_t j = 0; j < inner; j++) ag[j] += og[j] * scale;
                    }
                }
            }
            break;
        case TOP_POW:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                double p = out->aux_d[0];
                for (int64_t i = 0; i < a->size; i++)
                    a->grad[i] += out->grad[i] * p * pow(a->data[i], p - 1.0);
            }
            break;
        case TOP_EXP:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) a->grad[i] += out->grad[i] * out->data[i];
            }
            break;
        case TOP_LOG:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) {
                    double x = a->data[i] > 1e-15 ? a->data[i] : 1e-15;
                    a->grad[i] += out->grad[i] / x;
                }
            }
            break;
        case TOP_SQRT:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) {
                    double y = out->data[i] > 1e-15 ? out->data[i] : 1e-15;
                    a->grad[i] += out->grad[i] / (2.0 * y);
                }
            }
            break;
        case TOP_ABS:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) {
                    double x = a->data[i];
                    a->grad[i] += out->grad[i] * (x > 0.0 ? 1.0 : (x < 0.0 ? -1.0 : 0.0));
                }
            }
            break;
        case TOP_RELU:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++)
                    if (a->data[i] > 0.0) a->grad[i] += out->grad[i];
            }
            break;
        case TOP_LEAKY_RELU:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                double al = out->aux_d[0];
                for (int64_t i = 0; i < a->size; i++)
                    a->grad[i] += out->grad[i] * (a->data[i] > 0.0 ? 1.0 : al);
            }
            break;
        case TOP_SIGMOID:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) {
                    double y = out->data[i];
                    a->grad[i] += out->grad[i] * y * (1.0 - y);
                }
            }
            break;
        case TOP_TANH:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) {
                    double y = out->data[i];
                    a->grad[i] += out->grad[i] * (1.0 - y * y);
                }
            }
            break;
        case TOP_GELU:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                const double k = 0.7978845608028654;
                for (int64_t i = 0; i < a->size; i++) {
                    double x = a->data[i];
                    double u = k * (x + 0.044715 * x * x * x);
                    double th = tanh(u);
                    double sech2 = 1.0 - th * th;
                    double du = k * (1.0 + 3.0 * 0.044715 * x * x);
                    double dgelu = 0.5 * (1.0 + th) + 0.5 * x * sech2 * du;
                    a->grad[i] += out->grad[i] * dgelu;
                }
            }
            break;
        case TOP_SILU:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                for (int64_t i = 0; i < a->size; i++) {
                    double x = a->data[i];
                    double c = x > 40.0 ? 40.0 : (x < -40.0 ? -40.0 : x);
                    double sig = 1.0 / (1.0 + exp(-c));
                    a->grad[i] += out->grad[i] * (sig + x * sig * (1.0 - sig));
                }
            }
            break;
        case TOP_SOFTMAX:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                int64_t rows = out->aux_i[0], C = out->aux_i[1];
                for (int64_t r = 0; r < rows; r++) {
                    const double *y = out->data + r * C;
                    const double *g = out->grad + r * C;
                    double *ag = a->grad + r * C;
                    double dot = 0.0;
                    for (int64_t j = 0; j < C; j++) dot += g[j] * y[j];
                    for (int64_t j = 0; j < C; j++) ag[j] += y[j] * (g[j] - dot);
                }
            }
            break;
        case TOP_LOG_SOFTMAX:
            if (a && a->requires_grad) {
                dl_tensor_ensure_grad(a);
                int64_t rows = out->aux_i[0], C = out->aux_i[1];
                for (int64_t r = 0; r < rows; r++) {
                    const double *y = out->data + r * C;
                    const double *g = out->grad + r * C;
                    double *ag = a->grad + r * C;
                    double gsum = 0.0;
                    for (int64_t j = 0; j < C; j++) gsum += g[j];
                    for (int64_t j = 0; j < C; j++) ag[j] += g[j] - exp(y[j]) * gsum;
                }
            }
            break;
        case TOP_MSE:
            if (a && b && a->size > 0) {
                double sc = 2.0 * out->grad[0] / (double)a->size;
                if (a->requires_grad) {
                    dl_tensor_ensure_grad(a);
                    for (int64_t i = 0; i < a->size; i++) a->grad[i] += sc * (a->data[i] - b->data[i]);
                }
                if (b->requires_grad) {
                    dl_tensor_ensure_grad(b);
                    for (int64_t i = 0; i < b->size; i++) b->grad[i] -= sc * (a->data[i] - b->data[i]);
                }
            }
            break;
        case TOP_MAE:
            if (a && b && a->size > 0) {
                double sc = out->grad[0] / (double)a->size;
                if (a->requires_grad) {
                    dl_tensor_ensure_grad(a);
                    for (int64_t i = 0; i < a->size; i++) {
                        double d = a->data[i] - b->data[i];
                        a->grad[i] += sc * (d > 0.0 ? 1.0 : (d < 0.0 ? -1.0 : 0.0));
                    }
                }
            }
            break;
        case TOP_BCE:
            if (a && b && a->requires_grad && a->size > 0) {
                dl_tensor_ensure_grad(a);
                double sc = out->grad[0] / (double)a->size;
                const double eps = 1e-7;
                for (int64_t i = 0; i < a->size; i++) {
                    double pr = a->data[i];
                    if (pr < eps) pr = eps;
                    if (pr > 1.0 - eps) pr = 1.0 - eps;
                    double y = b->data[i];
                    a->grad[i] += sc * (-(y / pr) + (1.0 - y) / (1.0 - pr));
                }
            }
            break;
        case TOP_CROSS_ENTROPY:
            if (a && b && a->requires_grad && out->aux_buf) {
                dl_tensor_ensure_grad(a);
                int64_t N = out->aux_i[0], C = out->aux_i[1], one_hot = out->aux_i[2];
                const double *probs = (const double *)out->aux_buf;
                double sc = out->grad[0] / (double)N;
                for (int64_t i = 0; i < N; i++) {
                    int64_t cls = one_hot ? -1 : (int64_t)llround(b->data[i]);
                    for (int64_t c = 0; c < C; c++) {
                        double t = one_hot ? b->data[i * C + c] : (c == cls ? 1.0 : 0.0);
                        a->grad[i * C + c] += sc * (probs[i * C + c] - t);
                    }
                }
            }
            break;
        default:
            break;
    }
}

static int32_t dl_visit_epoch = 1;

void strand_tensor_backward(void *ploss) {
    StrandTensor *loss = tensor_check(ploss);
    if (!loss) return;
    dl_tensor_ensure_grad(loss);
    for (int64_t i = 0; i < loss->size; i++) loss->grad[i] = 1.0;

    StrandTensor **order = NULL;
    int32_t len = 0, cap = 0;
    dl_visit_epoch++;
    if (dl_visit_epoch <= 0) dl_visit_epoch = 1;
    topo_dfs(loss, dl_visit_epoch, &order, &len, &cap);
    for (int32_t i = len - 1; i >= 0; i--) {
        backward_step(order[i]);
    }
    free(order);
}
