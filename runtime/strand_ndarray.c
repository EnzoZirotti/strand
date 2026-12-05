#include "strand_num_int.h"
#include "strand_rt.h"
#include <ctype.h>

/* ============================================================================
 * Strand Native N-D Array / Tensor Engine (Pure C11, NumPy-style)
 * ============================================================================ */

static uint64_t g_nd_rng_state = 0x9E3779B97F4A7C15ULL;

static uint64_t nd_xorshift64(void) {
    uint64_t x = g_nd_rng_state;
    if (x == 0) x = 0x9E3779B97F4A7C15ULL;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    g_nd_rng_state = x;
    return x;
}

static double nd_rand_u01(void) {
    return (double)(nd_xorshift64() >> 11) * (1.0 / 9007199254740992.0);
}

static double nd_rand_gauss(void) {
    double u1 = nd_rand_u01();
    double u2 = nd_rand_u01();
    if (u1 < 1e-15) u1 = 1e-15;
    return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

void strand_np_seed(int64_t seed) {
    g_nd_rng_state = (seed == 0) ? 0x9E3779B97F4A7C15ULL : (uint64_t)seed;
}

void nd_compute_strides(int32_t ndim, const int64_t *shape, int64_t *strides) {
    int64_t s = 1;
    for (int32_t i = ndim - 1; i >= 0; i--) {
        strides[i] = s;
        s *= (shape[i] > 0 ? shape[i] : 1);
    }
}

StrandArray *nd_alloc(int32_t ndim, const int64_t *shape) {
    if (ndim < 1) ndim = 1;
    if (ndim > STRAND_ND_MAX_DIMS) ndim = STRAND_ND_MAX_DIMS;
    StrandArray *a = (StrandArray *)calloc(1, sizeof(StrandArray));
    if (!a) return NULL;
    a->magic = STRAND_ND_MAGIC;
    a->ndim = ndim;
    int64_t total = 1;
    for (int32_t i = 0; i < ndim; i++) {
        int64_t d = shape[i] < 0 ? 0 : shape[i];
        a->shape[i] = d;
        total *= d;
    }
    nd_compute_strides(ndim, a->shape, a->strides);
    a->size = total;
    size_t alloc_n = (size_t)(total > 0 ? total : 1);
    a->data = (double *)calloc(alloc_n, sizeof(double));
    if (!a->data) { free(a); return NULL; }
    return a;
}

StrandArray *nd_alloc_1d(int64_t n) {
    int64_t sh[1] = { n < 0 ? 0 : n };
    return nd_alloc(1, sh);
}

StrandArray *nd_alloc_2d(int64_t rows, int64_t cols) {
    int64_t sh[2] = { rows < 0 ? 0 : rows, cols < 0 ? 0 : cols };
    return nd_alloc(2, sh);
}

StrandArray *nd_clone(const StrandArray *a) {
    if (!a) return nd_alloc_1d(0);
    StrandArray *c = nd_alloc(a->ndim, a->shape);
    if (!c) return NULL;
    if (a->size > 0) memcpy(c->data, a->data, (size_t)a->size * sizeof(double));
    return c;
}

int nd_parse_shape(const char *spec, int64_t *dims, int max_dims) {
    if (!spec || !*spec) return 0;
    int n = 0;
    const char *p = spec;
    while (*p && n < max_dims) {
        while (*p && (*p == ' ' || *p == ',' || *p == 'x' || *p == 'X' || *p == '(' || *p == ')' || *p == '[' || *p == ']')) p++;
        if (!*p) break;
        char *end = NULL;
        long long v = strtoll(p, &end, 10);
        if (end == p) { p++; continue; }
        dims[n++] = (int64_t)v;
        p = end;
    }
    return n;
}

bool nd_broadcast_shape(const StrandArray *a, const StrandArray *b,
                        int32_t *out_ndim, int64_t *out_shape) {
    if (!a || !b) return false;
    int32_t nd = a->ndim > b->ndim ? a->ndim : b->ndim;
    if (nd > STRAND_ND_MAX_DIMS) return false;
    for (int32_t i = 0; i < nd; i++) {
        int32_t ai = i - (nd - a->ndim);
        int32_t bi = i - (nd - b->ndim);
        int64_t da = (ai >= 0) ? a->shape[ai] : 1;
        int64_t db = (bi >= 0) ? b->shape[bi] : 1;
        if (da != db && da != 1 && db != 1) return false;
        out_shape[i] = da > db ? da : db;
    }
    *out_ndim = nd;
    return true;
}

/* ============================================================================
 * Array Creation
 * ============================================================================ */

void *strand_np_zeros(const char *shape_spec) {
    int64_t dims[STRAND_ND_MAX_DIMS];
    int nd = nd_parse_shape(shape_spec, dims, STRAND_ND_MAX_DIMS);
    if (nd <= 0) return nd_alloc_1d(0);
    return nd_alloc(nd, dims);
}

void *strand_np_ones(const char *shape_spec) {
    StrandArray *a = (StrandArray *)strand_np_zeros(shape_spec);
    if (a) {
        for (int64_t i = 0; i < a->size; i++) a->data[i] = 1.0;
    }
    return a;
}

void *strand_np_full(const char *shape_spec, double val) {
    StrandArray *a = (StrandArray *)strand_np_zeros(shape_spec);
    if (a) {
        for (int64_t i = 0; i < a->size; i++) a->data[i] = val;
    }
    return a;
}

void *strand_np_arange(double start, double stop, double step) {
    if (step == 0.0) return nd_alloc_1d(0);
    if ((step > 0 && start >= stop) || (step < 0 && start <= stop)) return nd_alloc_1d(0);
    int64_t n = (int64_t)ceil((stop - start) / step);
    if (n < 0) n = 0;
    if (n > 50000000) n = 50000000;
    StrandArray *a = nd_alloc_1d(n);
    if (!a) return NULL;
    for (int64_t i = 0; i < n; i++) a->data[i] = start + (double)i * step;
    return a;
}

void *strand_np_linspace(double start, double stop, int64_t num) {
    if (num <= 0) return nd_alloc_1d(0);
    StrandArray *a = nd_alloc_1d(num);
    if (!a) return NULL;
    if (num == 1) {
        a->data[0] = start;
        return a;
    }
    double step = (stop - start) / (double)(num - 1);
    for (int64_t i = 0; i < num; i++) {
        a->data[i] = (i == num - 1) ? stop : (start + (double)i * step);
    }
    return a;
}

void *strand_np_logspace(double start, double stop, int64_t num) {
    StrandArray *a = (StrandArray *)strand_np_linspace(start, stop, num);
    if (a) {
        for (int64_t i = 0; i < a->size; i++) a->data[i] = pow(10.0, a->data[i]);
    }
    return a;
}

void *strand_np_eye(int64_t n) {
    if (n < 0) n = 0;
    StrandArray *a = nd_alloc_2d(n, n);
    if (a) {
        for (int64_t i = 0; i < n; i++) a->data[i * n + i] = 1.0;
    }
    return a;
}

void *strand_np_diag(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    if (a->ndim == 1) {
        int64_t n = a->shape[0];
        StrandArray *m = nd_alloc_2d(n, n);
        if (m) {
            for (int64_t i = 0; i < n; i++) m->data[i * n + i] = a->data[i];
        }
        return m;
    }
    if (a->ndim == 2) {
        int64_t k = a->shape[0] < a->shape[1] ? a->shape[0] : a->shape[1];
        StrandArray *v = nd_alloc_1d(k);
        if (v) {
            for (int64_t i = 0; i < k; i++) v->data[i] = a->data[i * a->shape[1] + i];
        }
        return v;
    }
    return nd_alloc_1d(0);
}

void *strand_np_rand(const char *shape_spec) {
    StrandArray *a = (StrandArray *)strand_np_zeros(shape_spec);
    if (a) {
        for (int64_t i = 0; i < a->size; i++) a->data[i] = nd_rand_u01();
    }
    return a;
}

void *strand_np_randn(const char *shape_spec) {
    StrandArray *a = (StrandArray *)strand_np_zeros(shape_spec);
    if (a) {
        for (int64_t i = 0; i < a->size; i++) a->data[i] = nd_rand_gauss();
    }
    return a;
}

void *strand_np_uniform(double lo, double hi, const char *shape_spec) {
    StrandArray *a = (StrandArray *)strand_np_zeros(shape_spec);
    if (a) {
        double span = hi - lo;
        for (int64_t i = 0; i < a->size; i++) a->data[i] = lo + span * nd_rand_u01();
    }
    return a;
}

/* Recursive bracketed JSON/nested array parser for np.array('[[1,2],[3,4]]') */
typedef struct {
    double *vals;
    int64_t len;
    int64_t cap;
    int64_t shape[STRAND_ND_MAX_DIMS];
    int max_depth;
} NdParseCtx;

static void ndp_push(NdParseCtx *ctx, double v) {
    if (ctx->len >= ctx->cap) {
        int64_t ncap = ctx->cap ? ctx->cap * 2 : 64;
        double *nv = (double *)realloc(ctx->vals, (size_t)ncap * sizeof(double));
        if (!nv) return;
        ctx->vals = nv;
        ctx->cap = ncap;
    }
    ctx->vals[ctx->len++] = v;
}

static void ndp_skip_ws(const char **pp) {
    while (**pp && (isspace((unsigned char)**pp) || **pp == ',')) (*pp)++;
}

static bool ndp_parse_bracket(const char **pp, int depth, NdParseCtx *ctx) {
    if (depth >= STRAND_ND_MAX_DIMS) return false;
    ndp_skip_ws(pp);
    if (**pp != '[') return false;
    (*pp)++;
    if (depth + 1 > ctx->max_depth) ctx->max_depth = depth + 1;
    int64_t count = 0;
    for (;;) {
        ndp_skip_ws(pp);
        if (!**pp) return false;
        if (**pp == ']') { (*pp)++; break; }
        if (**pp == '[') {
            if (!ndp_parse_bracket(pp, depth + 1, ctx)) return false;
            count++;
        } else {
            char *end = NULL;
            double v = strtod(*pp, &end);
            if (end == *pp) return false;
            ndp_push(ctx, v);
            *pp = end;
            count++;
        }
        ndp_skip_ws(pp);
        if (**pp == ']') { (*pp)++; break; }
    }
    if (ctx->shape[depth] == 0) ctx->shape[depth] = count;
    return true;
}

void *strand_np_array(const char *spec) {
    if (!spec) return nd_alloc_1d(0);
    const char *p = spec;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p) return nd_alloc_1d(0);

    if (*p == '[') {
        NdParseCtx ctx;
        memset(&ctx, 0, sizeof(ctx));
        if (!ndp_parse_bracket(&p, 0, &ctx) || ctx.max_depth == 0) {
            free(ctx.vals);
            return nd_alloc_1d(0);
        }
        StrandArray *a = nd_alloc(ctx.max_depth, ctx.shape);
        if (a) {
            int64_t copy_n = ctx.len < a->size ? ctx.len : a->size;
            if (copy_n > 0) memcpy(a->data, ctx.vals, (size_t)copy_n * sizeof(double));
        }
        free(ctx.vals);
        return a;
    }

    /* Check for ';' row separator -> 2D matrix */
    if (strchr(p, ';') != NULL) {
        double *vals = NULL;
        int64_t len = 0, cap = 0;
        int64_t rows = 0, cols = 0;
        const char *q = p;
        while (*q) {
            int64_t rcols = 0;
            while (*q && *q != ';') {
                while (*q && (isspace((unsigned char)*q) || *q == ',')) q++;
                if (!*q || *q == ';') break;
                char *end = NULL;
                double v = strtod(q, &end);
                if (end == q) { q++; continue; }
                if (len >= cap) {
                    int64_t ncap = cap ? cap * 2 : 64;
                    double *nv = (double *)realloc(vals, (size_t)ncap * sizeof(double));
                    if (!nv) { free(vals); return nd_alloc_1d(0); }
                    vals = nv; cap = ncap;
                }
                vals[len++] = v;
                rcols++;
                q = end;
            }
            if (rcols > 0) {
                rows++;
                if (cols == 0) cols = rcols;
            }
            if (*q == ';') q++;
        }
        StrandArray *a = nd_alloc_2d(rows, cols);
        if (a) {
            int64_t copy_n = len < a->size ? len : a->size;
            if (copy_n > 0) memcpy(a->data, vals, (size_t)copy_n * sizeof(double));
        }
        free(vals);
        return a;
    }

    /* Flat 1D list of numbers */
    double *vals = NULL;
    int64_t len = 0, cap = 0;
    const char *q = p;
    while (*q) {
        while (*q && (isspace((unsigned char)*q) || *q == ',')) q++;
        if (!*q) break;
        char *end = NULL;
        double v = strtod(q, &end);
        if (end == q) { q++; continue; }
        if (len >= cap) {
            int64_t ncap = cap ? cap * 2 : 64;
            double *nv = (double *)realloc(vals, (size_t)ncap * sizeof(double));
            if (!nv) { free(vals); return nd_alloc_1d(0); }
            vals = nv; cap = ncap;
        }
        vals[len++] = v;
        q = end;
    }
    StrandArray *a = nd_alloc_1d(len);
    if (a && len > 0) memcpy(a->data, vals, (size_t)len * sizeof(double));
    free(vals);
    return a;
}

void *strand_np_from_table(const void *table, const char *cols_csv) {
    if (!table) return nd_alloc_2d(0, 0);
    int64_t nrows = strand_csv_rows(table);
    int64_t ncols = strand_csv_cols(table);
    if (nrows <= 1 || ncols <= 0) return nd_alloc_2d(0, 0);

    int64_t sel[256];
    int nsel = 0;
    if (cols_csv && *cols_csv) {
        const char *p = cols_csv;
        while (*p && nsel < 256) {
            while (*p && (*p == ' ' || *p == ',')) p++;
            if (!*p) break;
            const char *s = p;
            while (*p && *p != ',') p++;
            const char *e = p;
            while (e > s && isspace((unsigned char)e[-1])) e--;
            size_t len = (size_t)(e - s);
            if (len > 0 && len < 256) {
                char name[256];
                memcpy(name, s, len);
                name[len] = '\0';
                int64_t ci = strand_csv_header(table, name);
                if (ci >= 0) sel[nsel++] = ci;
            }
        }
    } else {
        for (int64_t c = 0; c < ncols && nsel < 256; c++) sel[nsel++] = c;
    }
    if (nsel == 0) return nd_alloc_2d(0, 0);

    int64_t data_rows = nrows - 1;
    StrandArray *a = nd_alloc_2d(data_rows, nsel);
    if (!a) return NULL;
    for (int64_t r = 0; r < data_rows; r++) {
        for (int j = 0; j < nsel; j++) {
            a->data[r * nsel + j] = strand_csv_num(table, r + 1, sel[j]);
        }
    }
    return a;
}

void strand_nd_free(void *p) {
    StrandArray *a = nd_check(p);
    if (!a) return;
    a->magic = 0;
    free(a->data);
    free(a);
}

/* ============================================================================
 * Inspection, Indexing & Formatting
 * ============================================================================ */

int64_t strand_nd_ndim(const void *p) {
    const StrandArray *a = nd_check(p);
    return a ? (int64_t)a->ndim : 0;
}

int64_t strand_nd_size(const void *p) {
    const StrandArray *a = nd_check(p);
    return a ? a->size : 0;
}

int64_t strand_nd_len(const void *p) {
    const StrandArray *a = nd_check(p);
    return (a && a->ndim > 0) ? a->shape[0] : 0;
}

int64_t strand_nd_dim(const void *p, int64_t axis) {
    const StrandArray *a = nd_check(p);
    if (!a) return 0;
    if (axis < 0) axis += a->ndim;
    if (axis < 0 || axis >= a->ndim) return 0;
    return a->shape[axis];
}

int64_t strand_nd_rows(const void *p) {
    const StrandArray *a = nd_check(p);
    return (a && a->ndim >= 1) ? a->shape[0] : 0;
}

int64_t strand_nd_cols(const void *p) {
    const StrandArray *a = nd_check(p);
    return (a && a->ndim >= 2) ? a->shape[1] : 0;
}

static char *nd_strdup_data(const char *s) {
    size_t n = strlen(s);
    char *out = (char *)strand_data_new((int64_t)(n + 1), 1);
    if (!out) return NULL;
    memcpy(out, s, n + 1);
    strand_data_set_len(out, (int64_t)n);
    return out;
}

char *strand_nd_shape_str(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_strdup_data("");
    char buf[256];
    size_t pos = 0;
    for (int32_t i = 0; i < a->ndim; i++) {
        pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, "%s%lld",
                                i ? "," : "", (long long)a->shape[i]);
    }
    return nd_strdup_data(buf);
}

double strand_nd_get(const void *p, int64_t idx) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 0.0;
    if (idx < 0) idx += a->size;
    if (idx < 0 || idx >= a->size) return 0.0;
    return a->data[idx];
}

double strand_nd_at2(const void *p, int64_t r, int64_t c) {
    const StrandArray *a = nd_check(p);
    if (!a || a->ndim < 2) return 0.0;
    if (r < 0) r += a->shape[0];
    if (c < 0) c += a->shape[1];
    if (r < 0 || r >= a->shape[0] || c < 0 || c >= a->shape[1]) return 0.0;
    return a->data[r * a->strides[0] + c * a->strides[1]];
}

double strand_nd_at3(const void *p, int64_t i, int64_t j, int64_t k) {
    const StrandArray *a = nd_check(p);
    if (!a || a->ndim < 3) return 0.0;
    if (i < 0) i += a->shape[0];
    if (j < 0) j += a->shape[1];
    if (k < 0) k += a->shape[2];
    if (i < 0 || i >= a->shape[0] || j < 0 || j >= a->shape[1] || k < 0 || k >= a->shape[2]) return 0.0;
    return a->data[i * a->strides[0] + j * a->strides[1] + k * a->strides[2]];
}

double strand_nd_at_nd(const void *p, const char *idx_csv) {
    const StrandArray *a = nd_check(p);
    if (!a) return 0.0;
    int64_t idxs[STRAND_ND_MAX_DIMS];
    int n = nd_parse_shape(idx_csv, idxs, STRAND_ND_MAX_DIMS);
    if (n != a->ndim) return 0.0;
    int64_t off = 0;
    for (int i = 0; i < n; i++) {
        int64_t idx = idxs[i];
        if (idx < 0) idx += a->shape[i];
        if (idx < 0 || idx >= a->shape[i]) return 0.0;
        off += idx * a->strides[i];
    }
    return a->data[off];
}

void strand_nd_set(void *p, int64_t idx, double val) {
    StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return;
    if (idx < 0) idx += a->size;
    if (idx < 0 || idx >= a->size) return;
    a->data[idx] = val;
}

void strand_nd_set2(void *p, int64_t r, int64_t c, double val) {
    StrandArray *a = nd_check(p);
    if (!a || a->ndim < 2) return;
    if (r < 0) r += a->shape[0];
    if (c < 0) c += a->shape[1];
    if (r < 0 || r >= a->shape[0] || c < 0 || c >= a->shape[1]) return;
    a->data[r * a->strides[0] + c * a->strides[1]] = val;
}

void strand_nd_set3(void *p, int64_t i, int64_t j, int64_t k, double val) {
    StrandArray *a = nd_check(p);
    if (!a || a->ndim < 3) return;
    if (i < 0) i += a->shape[0];
    if (j < 0) j += a->shape[1];
    if (k < 0) k += a->shape[2];
    if (i < 0 || i >= a->shape[0] || j < 0 || j >= a->shape[1] || k < 0 || k >= a->shape[2]) return;
    a->data[i * a->strides[0] + j * a->strides[1] + k * a->strides[2]] = val;
}

void strand_nd_set_nd(void *p, const char *idx_csv, double val) {
    StrandArray *a = nd_check(p);
    if (!a) return;
    int64_t idxs[STRAND_ND_MAX_DIMS];
    int n = nd_parse_shape(idx_csv, idxs, STRAND_ND_MAX_DIMS);
    if (n != a->ndim) return;
    int64_t off = 0;
    for (int i = 0; i < n; i++) {
        int64_t idx = idxs[i];
        if (idx < 0) idx += a->shape[i];
        if (idx < 0 || idx >= a->shape[i]) return;
        off += idx * a->strides[i];
    }
    a->data[off] = val;
}

/* Dynamic text builder for JSON / printing */
typedef struct { char *buf; size_t len, cap; } NdStrBuf;
static void nsb_add(NdStrBuf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 256;
        while (ncap < b->len + n + 1) ncap *= 2;
        char *nb = (char *)realloc(b->buf, ncap);
        if (!nb) return;
        b->buf = nb; b->cap = ncap;
    }
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = '\0';
}
static void nsb_str(NdStrBuf *b, const char *s) { nsb_add(b, s, strlen(s)); }

static void nd_fmt_rec(const StrandArray *a, int32_t dim, int64_t off, NdStrBuf *b, bool json) {
    nsb_str(b, "[");
    int64_t n = a->shape[dim];
    for (int64_t i = 0; i < n; i++) {
        if (i > 0) nsb_str(b, (dim == a->ndim - 1) ? ", " : (json ? ", " : ",\n "));
        if (!json && n > 20 && i == 6) {
            nsb_str(b, "...");
            i = n - 4;
            continue;
        }
        int64_t child = off + i * a->strides[dim];
        if (dim == a->ndim - 1) {
            char tmp[64];
            double v = a->data[child];
            if (fabs(v) < 1e-15) v = 0.0;
            if (json && (isnan(v) || isinf(v))) snprintf(tmp, sizeof(tmp), "null");
            else snprintf(tmp, sizeof(tmp), "%.10g", v);
            nsb_str(b, tmp);
        } else {
            nd_fmt_rec(a, dim + 1, child, b, json);
        }
    }
    nsb_str(b, "]");
}

char *strand_nd_json(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_strdup_data("[]");
    NdStrBuf b = {0};
    nd_fmt_rec(a, 0, 0, &b, true);
    char *out = nd_strdup_data(b.buf ? b.buf : "[]");
    free(b.buf);
    return out;
}

char *strand_nd_text(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_strdup_data("[]");
    NdStrBuf b = {0};
    nd_fmt_rec(a, 0, 0, &b, false);
    char *out = nd_strdup_data(b.buf ? b.buf : "[]");
    free(b.buf);
    return out;
}

void strand_nd_print(const void *p) {
    char *s = strand_nd_text(p);
    if (s) {
        printf("%s\n", s);
        strand_data_free(s);
    }
}

void *strand_nd_to_list(const void *p) {
    const StrandArray *a = nd_check(p);
    void *lst = strand_list_new();
    if (!a || !lst) return lst;
    for (int64_t i = 0; i < a->size; i++) strand_list_push_f64(lst, a->data[i]);
    return lst;
}

void *strand_nd_to_table(const void *p, const char *headers_csv) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return strand_table_parse("", 0, ',');
    int64_t rows = (a->ndim == 1) ? a->shape[0] : a->shape[0];
    int64_t cols = (a->ndim == 1) ? 1 : a->size / (rows > 0 ? rows : 1);
    NdStrBuf b = {0};
    if (headers_csv && *headers_csv) {
        nsb_str(&b, headers_csv);
    } else {
        for (int64_t c = 0; c < cols; c++) {
            char h[32];
            snprintf(h, sizeof(h), "%sc%lld", c ? "," : "", (long long)c);
            nsb_str(&b, h);
        }
    }
    nsb_str(&b, "\n");
    for (int64_t r = 0; r < rows; r++) {
        for (int64_t c = 0; c < cols; c++) {
            char cell[64];
            double v = a->data[r * cols + c];
            if (fabs(v) < 1e-15) v = 0.0;
            snprintf(cell, sizeof(cell), "%s%.10g", c ? "," : "", v);
            nsb_str(&b, cell);
        }
        nsb_str(&b, "\n");
    }
    void *tbl = strand_table_parse(b.buf, (int64_t)b.len, ',');
    free(b.buf);
    return tbl;
}

/* ============================================================================
 * Shape Manipulation, Slicing, Masking & Combining
 * ============================================================================ */

void *strand_nd_copy(const void *p) { return nd_clone(nd_check(p)); }

void *strand_nd_flatten(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(a->size);
    if (out && a->size > 0) memcpy(out->data, a->data, (size_t)a->size * sizeof(double));
    return out;
}

void *strand_nd_reshape(const void *p, const char *shape_spec) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    int64_t dims[STRAND_ND_MAX_DIMS];
    int nd = nd_parse_shape(shape_spec, dims, STRAND_ND_MAX_DIMS);
    if (nd <= 0) return nd_clone(a);
    int neg_idx = -1;
    int64_t known = 1;
    for (int i = 0; i < nd; i++) {
        if (dims[i] < 0) {
            if (neg_idx >= 0) return nd_clone(a);
            neg_idx = i;
        } else {
            known *= dims[i];
        }
    }
    if (neg_idx >= 0) {
        if (known <= 0 || a->size % known != 0) return nd_clone(a);
        dims[neg_idx] = a->size / known;
    } else if (known != a->size) {
        return nd_clone(a);
    }
    StrandArray *out = nd_alloc(nd, dims);
    if (out && a->size > 0) memcpy(out->data, a->data, (size_t)a->size * sizeof(double));
    return out;
}

void *strand_nd_squeeze(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    int64_t dims[STRAND_ND_MAX_DIMS];
    int nd = 0;
    for (int i = 0; i < a->ndim; i++) {
        if (a->shape[i] != 1) dims[nd++] = a->shape[i];
    }
    if (nd == 0) { dims[0] = a->size; nd = 1; }
    StrandArray *out = nd_alloc(nd, dims);
    if (out && a->size > 0) memcpy(out->data, a->data, (size_t)a->size * sizeof(double));
    return out;
}

void *strand_nd_unsqueeze(const void *p, int64_t axis) {
    const StrandArray *a = nd_check(p);
    if (!a || a->ndim >= STRAND_ND_MAX_DIMS) return nd_clone(a);
    if (axis < 0) axis += a->ndim + 1;
    if (axis < 0) axis = 0;
    if (axis > a->ndim) axis = a->ndim;
    int64_t dims[STRAND_ND_MAX_DIMS];
    int k = 0;
    for (int i = 0; i <= a->ndim; i++) {
        if (i == axis) dims[i] = 1;
        else dims[i] = a->shape[k++];
    }
    StrandArray *out = nd_alloc(a->ndim + 1, dims);
    if (out && a->size > 0) memcpy(out->data, a->data, (size_t)a->size * sizeof(double));
    return out;
}

void *strand_nd_permute(const void *p, const char *axes_csv) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    int64_t axes[STRAND_ND_MAX_DIMS];
    int n = nd_parse_shape(axes_csv, axes, STRAND_ND_MAX_DIMS);
    if (n != a->ndim) return nd_clone(a);
    int seen[STRAND_ND_MAX_DIMS] = {0};
    int64_t out_shape[STRAND_ND_MAX_DIMS];
    for (int i = 0; i < n; i++) {
        if (axes[i] < 0) axes[i] += n;
        if (axes[i] < 0 || axes[i] >= n || seen[axes[i]]) return nd_clone(a);
        seen[axes[i]] = 1;
        out_shape[i] = a->shape[axes[i]];
    }
    StrandArray *out = nd_alloc(n, out_shape);
    if (!out) return NULL;
    int64_t coords[STRAND_ND_MAX_DIMS] = {0};
    for (int64_t flat = 0; flat < out->size; flat++) {
        int64_t src_off = 0;
        for (int d = 0; d < n; d++) src_off += coords[d] * a->strides[axes[d]];
        out->data[flat] = a->data[src_off];
        for (int d = n - 1; d >= 0; d--) {
            coords[d]++;
            if (coords[d] < out->shape[d]) break;
            coords[d] = 0;
        }
    }
    return out;
}

void *strand_nd_transpose(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    if (a->ndim <= 1) return nd_clone(a);
    if (a->ndim == 2) {
        int64_t r = a->shape[0], c = a->shape[1];
        StrandArray *out = nd_alloc_2d(c, r);
        if (!out) return NULL;
        for (int64_t i = 0; i < r; i++) {
            for (int64_t j = 0; j < c; j++) {
                out->data[j * r + i] = a->data[i * c + j];
            }
        }
        return out;
    }
    char spec[64];
    size_t pos = 0;
    for (int i = a->ndim - 1; i >= 0; i--) {
        pos += (size_t)snprintf(spec + pos, sizeof(spec) - pos, "%s%d", (i < a->ndim - 1) ? "," : "", i);
    }
    return strand_nd_permute(p, spec);
}

/* Full NumPy-style N-D slicing: e.g. "0:3, 1:4", ":, ::-1", "1, 2:5" */
typedef struct {
    int64_t start;
    int64_t step;
    int64_t count;
    bool squeeze;
} AxisSlice;

static bool parse_axis_slice(const char *tok, int64_t dim, AxisSlice *sl) {
    while (*tok && isspace((unsigned char)*tok)) tok++;
    char buf[128];
    size_t len = strlen(tok);
    while (len > 0 && isspace((unsigned char)tok[len - 1])) len--;
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    memcpy(buf, tok, len);
    buf[len] = '\0';

    if (len == 0 || (len == 1 && buf[0] == ':')) {
        sl->start = 0; sl->step = 1; sl->count = dim; sl->squeeze = false;
        return true;
    }
    char *c1 = strchr(buf, ':');
    if (!c1) {
        int64_t idx = (int64_t)strtoll(buf, NULL, 10);
        if (idx < 0) idx += dim;
        if (idx < 0 || idx >= dim) { sl->start = 0; sl->step = 1; sl->count = 0; sl->squeeze = true; return true; }
        sl->start = idx; sl->step = 1; sl->count = 1; sl->squeeze = true;
        return true;
    }
    *c1 = '\0';
    char *p2 = c1 + 1;
    char *c2 = strchr(p2, ':');
    char *p3 = NULL;
    if (c2) { *c2 = '\0'; p3 = c2 + 1; }

    int64_t step = (p3 && *p3) ? (int64_t)strtoll(p3, NULL, 10) : 1;
    if (step == 0) step = 1;
    bool has_start = (buf[0] != '\0');
    bool has_stop = (p2[0] != '\0');

    int64_t start, stop;
    if (step > 0) {
        start = has_start ? (int64_t)strtoll(buf, NULL, 10) : 0;
        stop  = has_stop  ? (int64_t)strtoll(p2, NULL, 10)  : dim;
        if (start < 0) start += dim;
        if (stop < 0)  stop += dim;
        if (start < 0) start = 0;
        if (start > dim) start = dim;
        if (stop < 0) stop = 0;
        if (stop > dim) stop = dim;
        sl->start = start;
        sl->step = step;
        sl->count = (stop > start) ? ((stop - start + step - 1) / step) : 0;
    } else {
        start = has_start ? (int64_t)strtoll(buf, NULL, 10) : (dim - 1);
        stop  = has_stop  ? (int64_t)strtoll(p2, NULL, 10)  : -1;
        if (has_start && start < 0) start += dim;
        if (has_stop && stop < 0) stop += dim;
        if (start >= dim) start = dim - 1;
        if (start < -1) start = -1;
        if (stop < -1) stop = -1;
        if (stop >= dim) stop = dim - 1;
        sl->start = start;
        sl->step = step;
        sl->count = (start > stop) ? ((start - stop - step - 1) / (-step)) : 0;
    }
    sl->squeeze = false;
    return true;
}

void *strand_nd_slice(const void *p, const char *spec) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    AxisSlice sl[STRAND_ND_MAX_DIMS];
    for (int i = 0; i < a->ndim; i++) {
        sl[i].start = 0; sl[i].step = 1; sl[i].count = a->shape[i]; sl[i].squeeze = false;
    }
    if (spec && *spec) {
        char copy[512];
        strncpy(copy, spec, sizeof(copy) - 1);
        copy[sizeof(copy) - 1] = '\0';
        char *cur = copy;
        int ax = 0;
        while (cur && ax < a->ndim) {
            char *comma = strchr(cur, ',');
            if (comma) *comma = '\0';
            parse_axis_slice(cur, a->shape[ax], &sl[ax]);
            ax++;
            cur = comma ? comma + 1 : NULL;
        }
    }
    int64_t out_shape[STRAND_ND_MAX_DIMS];
    int out_nd = 0;
    int64_t total = 1;
    for (int i = 0; i < a->ndim; i++) {
        total *= sl[i].count;
        if (!sl[i].squeeze) out_shape[out_nd++] = sl[i].count;
    }
    if (out_nd == 0) { out_shape[0] = total; out_nd = 1; }
    StrandArray *out = nd_alloc(out_nd, out_shape);
    if (!out || total == 0) return out;

    int64_t idx[STRAND_ND_MAX_DIMS] = {0};
    for (int64_t flat = 0; flat < total; flat++) {
        int64_t src_off = 0;
        for (int d = 0; d < a->ndim; d++) {
            int64_t sidx = sl[d].start + idx[d] * sl[d].step;
            src_off += sidx * a->strides[d];
        }
        out->data[flat] = a->data[src_off];
        for (int d = a->ndim - 1; d >= 0; d--) {
            idx[d]++;
            if (idx[d] < sl[d].count) break;
            idx[d] = 0;
        }
    }
    return out;
}

void *strand_nd_mask(const void *p, const void *cond_p) {
    const StrandArray *a = nd_check(p);
    const StrandArray *c = nd_check(cond_p);
    if (!a || !c) return nd_alloc_1d(0);
    int64_t n = a->size < c->size ? a->size : c->size;
    int64_t cnt = 0;
    for (int64_t i = 0; i < n; i++) if (c->data[i] != 0.0) cnt++;
    StrandArray *out = nd_alloc_1d(cnt);
    if (!out) return NULL;
    int64_t k = 0;
    for (int64_t i = 0; i < n; i++) if (c->data[i] != 0.0) out->data[k++] = a->data[i];
    return out;
}

void *strand_np_concat(const void *pa, const void *pb, int64_t axis) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b || a->ndim != b->ndim) return nd_alloc_1d(0);
    if (axis < 0) axis += a->ndim;
    if (axis < 0 || axis >= a->ndim) return nd_alloc_1d(0);
    int64_t out_shape[STRAND_ND_MAX_DIMS];
    for (int i = 0; i < a->ndim; i++) {
        if (i == axis) out_shape[i] = a->shape[i] + b->shape[i];
        else {
            if (a->shape[i] != b->shape[i]) return nd_alloc_1d(0);
            out_shape[i] = a->shape[i];
        }
    }
    StrandArray *out = nd_alloc(a->ndim, out_shape);
    if (!out) return NULL;
    int64_t outer = 1, inner = 1;
    for (int i = 0; i < axis; i++) outer *= a->shape[i];
    for (int i = axis + 1; i < a->ndim; i++) inner *= a->shape[i];
    int64_t ca = a->shape[axis] * inner;
    int64_t cb = b->shape[axis] * inner;
    for (int64_t o = 0; o < outer; o++) {
        memcpy(out->data + o * (ca + cb), a->data + o * ca, (size_t)ca * sizeof(double));
        memcpy(out->data + o * (ca + cb) + ca, b->data + o * cb, (size_t)cb * sizeof(double));
    }
    return out;
}

void *strand_np_stack(const void *pa, const void *pb, int64_t axis) {
    void *ua = strand_nd_unsqueeze(pa, axis);
    void *ub = strand_nd_unsqueeze(pb, axis);
    void *res = strand_np_concat(ua, ub, axis);
    strand_nd_free(ua);
    strand_nd_free(ub);
    return res;
}

void *strand_np_vstack(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b) return nd_alloc_1d(0);
    if (a->ndim == 1 && b->ndim == 1) return strand_np_stack(pa, pb, 0);
    return strand_np_concat(pa, pb, 0);
}

void *strand_np_hstack(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b) return nd_alloc_1d(0);
    if (a->ndim == 1 && b->ndim == 1) return strand_np_concat(pa, pb, 0);
    return strand_np_concat(pa, pb, 1);
}

/* ============================================================================
 * Broadcasting & Elementwise Operations
 * ============================================================================ */

enum {
    ND_OP_ADD = 0, ND_OP_SUB, ND_OP_MUL, ND_OP_DIV, ND_OP_POW,
    ND_OP_GT, ND_OP_GE, ND_OP_LT, ND_OP_LE, ND_OP_EQ,
    ND_OP_MAX, ND_OP_MIN
};

static inline double apply_binop(int op, double x, double y) {
    switch (op) {
        case ND_OP_ADD: return x + y;
        case ND_OP_SUB: return x - y;
        case ND_OP_MUL: return x * y;
        case ND_OP_DIV: return x / y;
        case ND_OP_POW: return pow(x, y);
        case ND_OP_GT:  return x > y ? 1.0 : 0.0;
        case ND_OP_GE:  return x >= y ? 1.0 : 0.0;
        case ND_OP_LT:  return x < y ? 1.0 : 0.0;
        case ND_OP_LE:  return x <= y ? 1.0 : 0.0;
        case ND_OP_EQ:  return fabs(x - y) <= 1e-12 ? 1.0 : 0.0;
        case ND_OP_MAX: return x > y ? x : y;
        case ND_OP_MIN: return x < y ? x : y;
        default: return 0.0;
    }
}

static StrandArray *nd_binop(const void *pa, const void *pb, int op) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b) return nd_alloc_1d(0);
    int32_t nd = 0;
    int64_t out_shape[STRAND_ND_MAX_DIMS];
    if (!nd_broadcast_shape(a, b, &nd, out_shape)) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc(nd, out_shape);
    if (!out || out->size == 0) return out;

    /* Fast path 1: identical shape */
    bool same = (a->ndim == b->ndim);
    if (same) {
        for (int i = 0; i < a->ndim; i++) if (a->shape[i] != b->shape[i]) { same = false; break; }
    }
    if (same) {
        const double *ad = a->data, *bd = b->data;
        double *od = out->data;
        int64_t n = out->size;
        if (op == ND_OP_ADD) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] + bd[i]; return out; }
        if (op == ND_OP_SUB) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] - bd[i]; return out; }
        if (op == ND_OP_MUL) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] * bd[i]; return out; }
        if (op == ND_OP_DIV) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] / bd[i]; return out; }
        for (int64_t i = 0; i < n; i++) od[i] = apply_binop(op, ad[i], bd[i]);
        return out;
    }

    /* General N-D broadcasting via zeroed broadcast strides */
    int64_t astr[STRAND_ND_MAX_DIMS], bstr[STRAND_ND_MAX_DIMS];
    for (int i = 0; i < nd; i++) {
        int ai = i - (nd - a->ndim);
        int bi = i - (nd - b->ndim);
        astr[i] = (ai >= 0 && a->shape[ai] > 1) ? a->strides[ai] : 0;
        bstr[i] = (bi >= 0 && b->shape[bi] > 1) ? b->strides[bi] : 0;
    }

    int64_t coords[STRAND_ND_MAX_DIMS] = {0};
    int64_t aoff = 0, boff = 0;
    for (int64_t flat = 0; flat < out->size; flat++) {
        out->data[flat] = apply_binop(op, a->data[aoff], b->data[boff]);
        for (int d = nd - 1; d >= 0; d--) {
            coords[d]++;
            aoff += astr[d];
            boff += bstr[d];
            if (coords[d] < out->shape[d]) break;
            aoff -= coords[d] * astr[d];
            boff -= coords[d] * bstr[d];
            coords[d] = 0;
        }
    }
    return out;
}

static StrandArray *nd_scalar_op(const void *pa, double s, int op, bool reverse) {
    const StrandArray *a = nd_check(pa);
    if (!a) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc(a->ndim, a->shape);
    if (!out) return NULL;
    const double *ad = a->data;
    double *od = out->data;
    int64_t n = a->size;
    if (!reverse) {
        if (op == ND_OP_ADD) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] + s; return out; }
        if (op == ND_OP_SUB) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] - s; return out; }
        if (op == ND_OP_MUL) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] * s; return out; }
        if (op == ND_OP_DIV) { for (int64_t i = 0; i < n; i++) od[i] = ad[i] / s; return out; }
        for (int64_t i = 0; i < n; i++) od[i] = apply_binop(op, ad[i], s);
    } else {
        for (int64_t i = 0; i < n; i++) od[i] = apply_binop(op, s, ad[i]);
    }
    return out;
}

void *strand_nd_add(const void *a, const void *b) { return nd_binop(a, b, ND_OP_ADD); }
void *strand_nd_sub(const void *a, const void *b) { return nd_binop(a, b, ND_OP_SUB); }
void *strand_nd_mul(const void *a, const void *b) { return nd_binop(a, b, ND_OP_MUL); }
void *strand_nd_div(const void *a, const void *b) { return nd_binop(a, b, ND_OP_DIV); }
void *strand_nd_pow(const void *a, const void *b) { return nd_binop(a, b, ND_OP_POW); }
void *strand_nd_gt(const void *a, const void *b)  { return nd_binop(a, b, ND_OP_GT); }
void *strand_nd_ge(const void *a, const void *b)  { return nd_binop(a, b, ND_OP_GE); }
void *strand_nd_lt(const void *a, const void *b)  { return nd_binop(a, b, ND_OP_LT); }
void *strand_nd_le(const void *a, const void *b)  { return nd_binop(a, b, ND_OP_LE); }
void *strand_nd_eq(const void *a, const void *b)  { return nd_binop(a, b, ND_OP_EQ); }
void *strand_nd_maximum(const void *a, const void *b) { return nd_binop(a, b, ND_OP_MAX); }
void *strand_nd_minimum(const void *a, const void *b) { return nd_binop(a, b, ND_OP_MIN); }

void *strand_nd_add_s(const void *a, double s) { return nd_scalar_op(a, s, ND_OP_ADD, false); }
void *strand_nd_sub_s(const void *a, double s) { return nd_scalar_op(a, s, ND_OP_SUB, false); }
void *strand_nd_rsub_s(double s, const void *a){ return nd_scalar_op(a, s, ND_OP_SUB, true); }
void *strand_nd_mul_s(const void *a, double s) { return nd_scalar_op(a, s, ND_OP_MUL, false); }
void *strand_nd_div_s(const void *a, double s) { return nd_scalar_op(a, s, ND_OP_DIV, false); }
void *strand_nd_rdiv_s(double s, const void *a){ return nd_scalar_op(a, s, ND_OP_DIV, true); }
void *strand_nd_pow_s(const void *a, double s) { return nd_scalar_op(a, s, ND_OP_POW, false); }
void *strand_nd_gt_s(const void *a, double s)  { return nd_scalar_op(a, s, ND_OP_GT, false); }
void *strand_nd_lt_s(const void *a, double s)  { return nd_scalar_op(a, s, ND_OP_LT, false); }

void *strand_np_where(const void *pcond, const void *px, const void *py) {
    const StrandArray *c = nd_check(pcond);
    const StrandArray *x = nd_check(px);
    const StrandArray *y = nd_check(py);
    if (!c || !x || !y) return nd_alloc_1d(0);
    int32_t nd1 = 0, nd = 0;
    int64_t sh1[STRAND_ND_MAX_DIMS], out_sh[STRAND_ND_MAX_DIMS];
    if (!nd_broadcast_shape(c, x, &nd1, sh1)) return nd_alloc_1d(0);
    StrandArray tmp; memset(&tmp, 0, sizeof(tmp)); tmp.ndim = nd1;
    memcpy(tmp.shape, sh1, sizeof(sh1));
    if (!nd_broadcast_shape(&tmp, y, &nd, out_sh)) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc(nd, out_sh);
    if (!out || out->size == 0) return out;
    int64_t cstr[STRAND_ND_MAX_DIMS], xstr[STRAND_ND_MAX_DIMS], ystr[STRAND_ND_MAX_DIMS];
    for (int i = 0; i < nd; i++) {
        int ci = i - (nd - c->ndim), xi = i - (nd - x->ndim), yi = i - (nd - y->ndim);
        cstr[i] = (ci >= 0 && c->shape[ci] > 1) ? c->strides[ci] : 0;
        xstr[i] = (xi >= 0 && x->shape[xi] > 1) ? x->strides[xi] : 0;
        ystr[i] = (yi >= 0 && y->shape[yi] > 1) ? y->strides[yi] : 0;
    }
    int64_t coords[STRAND_ND_MAX_DIMS] = {0};
    int64_t coff = 0, xoff = 0, yoff = 0;
    for (int64_t flat = 0; flat < out->size; flat++) {
        out->data[flat] = (c->data[coff] != 0.0) ? x->data[xoff] : y->data[yoff];
        for (int d = nd - 1; d >= 0; d--) {
            coords[d]++; coff += cstr[d]; xoff += xstr[d]; yoff += ystr[d];
            if (coords[d] < out->shape[d]) break;
            coff -= coords[d] * cstr[d]; xoff -= coords[d] * xstr[d]; yoff -= coords[d] * ystr[d];
            coords[d] = 0;
        }
    }
    return out;
}

/* Unary Elementwise Functions */
#define DEFINE_ND_UNARY(NAME, EXPR) \
void *strand_nd_##NAME(const void *p) { \
    const StrandArray *a = nd_check(p); \
    if (!a) return nd_alloc_1d(0); \
    StrandArray *out = nd_alloc(a->ndim, a->shape); \
    if (!out) return NULL; \
    for (int64_t i = 0; i < a->size; i++) { double v = a->data[i]; out->data[i] = (EXPR); } \
    return out; \
}

DEFINE_ND_UNARY(neg,   -v)
DEFINE_ND_UNARY(abs,   fabs(v))
DEFINE_ND_UNARY(sqrt,  sqrt(v))
DEFINE_ND_UNARY(exp,   exp(v))
DEFINE_ND_UNARY(log,   log(v))
DEFINE_ND_UNARY(log10, log10(v))
DEFINE_ND_UNARY(sin,   sin(v))
DEFINE_ND_UNARY(cos,   cos(v))
DEFINE_ND_UNARY(tan,   tan(v))
DEFINE_ND_UNARY(floor, floor(v))
DEFINE_ND_UNARY(ceil,  ceil(v))
DEFINE_ND_UNARY(round, round(v))

void *strand_nd_clip(const void *p, double lo, double hi) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc(a->ndim, a->shape);
    if (!out) return NULL;
    for (int64_t i = 0; i < a->size; i++) {
        double v = a->data[i];
        out->data[i] = v < lo ? lo : (v > hi ? hi : v);
    }
    return out;
}

/* ============================================================================
 * Reductions (Global & Axis-Wise) + Sorting & Cumulative Ops
 * ============================================================================ */

double strand_nd_sum(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 0.0;
    double s = 0.0;
    for (int64_t i = 0; i < a->size; i++) s += a->data[i];
    return s;
}

double strand_nd_prod(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 1.0;
    double s = 1.0;
    for (int64_t i = 0; i < a->size; i++) s *= a->data[i];
    return s;
}

double strand_nd_mean(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 0.0;
    return strand_nd_sum(p) / (double)a->size;
}

double strand_nd_min(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 0.0;
    double m = a->data[0];
    for (int64_t i = 1; i < a->size; i++) if (a->data[i] < m) m = a->data[i];
    return m;
}

double strand_nd_max(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 0.0;
    double m = a->data[0];
    for (int64_t i = 1; i < a->size; i++) if (a->data[i] > m) m = a->data[i];
    return m;
}

int64_t strand_nd_argmin(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return -1;
    int64_t idx = 0;
    for (int64_t i = 1; i < a->size; i++) if (a->data[i] < a->data[idx]) idx = i;
    return idx;
}

int64_t strand_nd_argmax(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return -1;
    int64_t idx = 0;
    for (int64_t i = 1; i < a->size; i++) if (a->data[i] > a->data[idx]) idx = i;
    return idx;
}

double strand_nd_var(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 0.0;
    double m = strand_nd_mean(p);
    double acc = 0.0;
    for (int64_t i = 0; i < a->size; i++) { double d = a->data[i] - m; acc += d * d; }
    return acc / (double)a->size;
}

double strand_nd_std(const void *p) { return sqrt(strand_nd_var(p)); }

static int cmp_dbl(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

double strand_nd_quantile(const void *p, double q) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return 0.0;
    if (q < 0.0) q = 0.0;
    if (q > 1.0) q = 1.0;
    double *tmp = (double *)malloc((size_t)a->size * sizeof(double));
    if (!tmp) return 0.0;
    memcpy(tmp, a->data, (size_t)a->size * sizeof(double));
    qsort(tmp, (size_t)a->size, sizeof(double), cmp_dbl);
    double pos = q * (double)(a->size - 1);
    int64_t lo = (int64_t)floor(pos), hi = (int64_t)ceil(pos);
    double val = tmp[lo] + (pos - (double)lo) * (tmp[hi] - tmp[lo]);
    free(tmp);
    return val;
}

double strand_nd_median(const void *p) { return strand_nd_quantile(p, 0.5); }

bool strand_nd_any(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return false;
    for (int64_t i = 0; i < a->size; i++) if (a->data[i] != 0.0) return true;
    return false;
}

bool strand_nd_all(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return false;
    for (int64_t i = 0; i < a->size; i++) if (a->data[i] == 0.0) return false;
    return true;
}

void *strand_nd_sort(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(a->size);
    if (!out) return NULL;
    if (a->size > 0) {
        memcpy(out->data, a->data, (size_t)a->size * sizeof(double));
        qsort(out->data, (size_t)a->size, sizeof(double), cmp_dbl);
    }
    return out;
}

void *strand_nd_cumsum(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(a->size);
    if (!out) return NULL;
    double acc = 0.0;
    for (int64_t i = 0; i < a->size; i++) { acc += a->data[i]; out->data[i] = acc; }
    return out;
}

void *strand_nd_cumprod(const void *p) {
    const StrandArray *a = nd_check(p);
    if (!a) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(a->size);
    if (!out) return NULL;
    double acc = 1.0;
    for (int64_t i = 0; i < a->size; i++) { acc *= a->data[i]; out->data[i] = acc; }
    return out;
}

/* Axis-wise reductions */
enum { RED_SUM = 0, RED_MEAN, RED_MIN, RED_MAX, RED_VAR, RED_STD, RED_ARGMIN, RED_ARGMAX };

static void *nd_reduce_axis(const void *p, int64_t axis, int kind) {
    const StrandArray *a = nd_check(p);
    if (!a || a->size == 0) return nd_alloc_1d(0);
    if (axis < 0) axis += a->ndim;
    if (axis < 0 || axis >= a->ndim) return nd_alloc_1d(0);

    int64_t out_shape[STRAND_ND_MAX_DIMS];
    int out_nd = 0;
    for (int i = 0; i < a->ndim; i++) {
        if (i != axis) out_shape[out_nd++] = a->shape[i];
    }
    if (out_nd == 0) { out_shape[0] = 1; out_nd = 1; }
    StrandArray *out = nd_alloc(out_nd, out_shape);
    if (!out) return NULL;

    int64_t outer = 1, inner = 1;
    for (int i = 0; i < axis; i++) outer *= a->shape[i];
    for (int i = axis + 1; i < a->ndim; i++) inner *= a->shape[i];
    int64_t K = a->shape[axis];

    for (int64_t o = 0; o < outer; o++) {
        for (int64_t in = 0; in < inner; in++) {
            int64_t out_idx = o * inner + in;
            int64_t base = o * K * inner + in;
            double v0 = a->data[base];
            double acc = (kind == RED_MIN || kind == RED_MAX || kind == RED_ARGMIN || kind == RED_ARGMAX) ? v0 : 0.0;
            int64_t best = 0;
            for (int64_t k = 0; k < K; k++) {
                double v = a->data[base + k * inner];
                switch (kind) {
                    case RED_SUM: case RED_MEAN: case RED_VAR: case RED_STD:
                        acc += v; break;
                    case RED_MIN:
                        if (v < acc) acc = v; break;
                    case RED_MAX:
                        if (v > acc) acc = v; break;
                    case RED_ARGMIN:
                        if (v < acc) { acc = v; best = k; } break;
                    case RED_ARGMAX:
                        if (v > acc) { acc = v; best = k; } break;
                }
            }
            if (kind == RED_SUM || kind == RED_MIN || kind == RED_MAX) out->data[out_idx] = acc;
            else if (kind == RED_MEAN) out->data[out_idx] = acc / (double)K;
            else if (kind == RED_ARGMIN || kind == RED_ARGMAX) out->data[out_idx] = (double)best;
            else {
                double mean = acc / (double)K;
                double sq = 0.0;
                for (int64_t k = 0; k < K; k++) {
                    double d = a->data[base + k * inner] - mean;
                    sq += d * d;
                }
                double var = sq / (double)K;
                out->data[out_idx] = (kind == RED_STD) ? sqrt(var) : var;
            }
        }
    }
    return out;
}

void *strand_nd_sum_axis(const void *p, int64_t axis)    { return nd_reduce_axis(p, axis, RED_SUM); }
void *strand_nd_mean_axis(const void *p, int64_t axis)   { return nd_reduce_axis(p, axis, RED_MEAN); }
void *strand_nd_min_axis(const void *p, int64_t axis)    { return nd_reduce_axis(p, axis, RED_MIN); }
void *strand_nd_max_axis(const void *p, int64_t axis)    { return nd_reduce_axis(p, axis, RED_MAX); }
void *strand_nd_var_axis(const void *p, int64_t axis)    { return nd_reduce_axis(p, axis, RED_VAR); }
void *strand_nd_std_axis(const void *p, int64_t axis)    { return nd_reduce_axis(p, axis, RED_STD); }
void *strand_nd_argmin_axis(const void *p, int64_t axis) { return nd_reduce_axis(p, axis, RED_ARGMIN); }
void *strand_nd_argmax_axis(const void *p, int64_t axis) { return nd_reduce_axis(p, axis, RED_ARGMAX); }

/* ============================================================================
 * Vector Dot, Outer Product & Cache-Blocked Matrix Multiply
 * ============================================================================ */

double strand_nd_dot(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b) return 0.0;
    int64_t n = a->size < b->size ? a->size : b->size;
    double acc = 0.0;
    const double *ad = a->data, *bd = b->data;
    for (int64_t i = 0; i < n; i++) acc += ad[i] * bd[i];
    return acc;
}

void *strand_np_outer(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b) return nd_alloc_2d(0, 0);
    StrandArray *out = nd_alloc_2d(a->size, b->size);
    if (!out) return NULL;
    for (int64_t i = 0; i < a->size; i++) {
        double ai = a->data[i];
        double *row = out->data + i * b->size;
        for (int64_t j = 0; j < b->size; j++) row[j] = ai * b->data[j];
    }
    return out;
}

void *strand_nd_matmul(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa);
    const StrandArray *b = nd_check(pb);
    if (!a || !b) return nd_alloc_1d(0);

    /* 1D x 1D -> 1-element dot */
    if (a->ndim == 1 && b->ndim == 1) {
        StrandArray *out = nd_alloc_1d(1);
        if (out) out->data[0] = strand_nd_dot(pa, pb);
        return out;
    }
    /* 2D x 1D -> 1D matvec */
    if (a->ndim == 2 && b->ndim == 1) {
        int64_t m = a->shape[0], k = a->shape[1];
        if (b->shape[0] != k) return nd_alloc_1d(0);
        StrandArray *out = nd_alloc_1d(m);
        if (!out) return NULL;
        for (int64_t i = 0; i < m; i++) {
            const double *ar = a->data + i * k;
            double acc = 0.0;
            for (int64_t kk = 0; kk < k; kk++) acc += ar[kk] * b->data[kk];
            out->data[i] = acc;
        }
        return out;
    }
    /* 1D x 2D -> 1D vecmat */
    if (a->ndim == 1 && b->ndim == 2) {
        int64_t k = a->shape[0], n = b->shape[1];
        if (b->shape[0] != k) return nd_alloc_1d(0);
        StrandArray *out = nd_alloc_1d(n);
        if (!out) return NULL;
        for (int64_t kk = 0; kk < k; kk++) {
            double ak = a->data[kk];
            const double *br = b->data + kk * n;
            for (int64_t j = 0; j < n; j++) out->data[j] += ak * br[j];
        }
        return out;
    }
    /* 2D x 2D -> Cache-blocked ikj matrix multiply (SIMD-friendly at -O3) */
    if (a->ndim == 2 && b->ndim == 2) {
        int64_t m = a->shape[0], k = a->shape[1], n = b->shape[1];
        if (b->shape[0] != k) return nd_alloc_2d(0, 0);
        StrandArray *out = nd_alloc_2d(m, n);
        if (!out) return NULL;
        const double *A = a->data, *B = b->data;
        double *C = out->data;
        const int64_t BS = 64;
        for (int64_t ii = 0; ii < m; ii += BS) {
            int64_t iend = (ii + BS < m) ? (ii + BS) : m;
            for (int64_t kk = 0; kk < k; kk += BS) {
                int64_t kend = (kk + BS < k) ? (kk + BS) : k;
                for (int64_t jj = 0; jj < n; jj += BS) {
                    int64_t jend = (jj + BS < n) ? (jj + BS) : n;
                    for (int64_t i = ii; i < iend; i++) {
                        double *crow = C + i * n;
                        const double *arow = A + i * k;
                        for (int64_t p = kk; p < kend; p++) {
                            double aip = arow[p];
                            const double *brow = B + p * n;
                            for (int64_t j = jj; j < jend; j++) {
                                crow[j] += aip * brow[j];
                            }
                        }
                    }
                }
            }
        }
        return out;
    }
    return nd_alloc_1d(0);
}
