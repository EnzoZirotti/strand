#include "strand_rt.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} MBuf;

static int mb_need(MBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) {
        return 1;
    }
    size_t cap = b->cap ? b->cap : 256;
    while (b->len + extra + 1 > cap) {
        if (cap > SIZE_MAX / 2) {
            return 0;
        }
        cap *= 2;
    }
    char *next = (char *)realloc(b->data, cap);
    if (!next) {
        return 0;
    }
    b->data = next;
    b->cap = cap;
    return 1;
}

static int mb_add(MBuf *b, const char *s, size_t n) {
    if (!mb_need(b, n)) {
        return 0;
    }
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
    }
    b->len += n;
    b->data[b->len] = 0;
    return 1;
}

static int mb_str(MBuf *b, const char *s) {
    return mb_add(b, s ? s : "", s ? strlen(s) : 0);
}

static int mb_fmt(MBuf *b, const char *fmt, double value) {
    char tmp[192];
    snprintf(tmp, sizeof(tmp), fmt, value);
    return mb_str(b, tmp);
}

static char *mb_own(MBuf *b) {
    size_t n = b->len;
    char *out = (char *)strand_data_new((int64_t)n + 1, 1);
    if (!out) {
        free(b->data);
        b->data = NULL;
        return NULL;
    }
    if (b->data && n > 0) {
        memcpy(out, b->data, n);
    }
    out[n] = 0;
    strand_data_set_len(out, (int64_t)n);
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    return out;
}

static int64_t origin_of(const void *table) {
    int64_t rows = strand_csv_rows(table);
    int64_t cols = strand_csv_cols(table);
    if (rows <= 0 || cols <= 0) {
        return 0;
    }
    for (int64_t c = 0; c < cols; c++) {
        const char *text = strand_csv_at(table, 0, c);
        if (!text || text[0] == 0 || isfinite(strand_cell_number(text))) {
            return 0;
        }
        for (int64_t k = 0; k < c; k++) {
            if (strcmp(text, strand_csv_at(table, 0, k)) == 0) {
                return 0;
            }
        }
    }
    return 1;
}

static int num_at(const void *table, int64_t row, int64_t col, double *out) {
    if (row < 0 || col < 0 || row >= strand_csv_rows(table) || col >= strand_csv_cols(table)) {
        return 0;
    }
    double value = strand_csv_num(table, row, col);
    if (!isfinite(value)) {
        return 0;
    }
    if (out) {
        *out = value;
    }
    return 1;
}

static int64_t named_col(void *table, const char *name) {
    if (!table || !name || name[0] == 0) {
        return -1;
    }
    int64_t found = strand_csv_header(table, name);
    if (found >= 0) {
        return found;
    }
    int64_t before = strand_csv_cols(table);
    strand_csv_add_col(table);
    if (strand_csv_cols(table) != before + 1) {
        return -1;
    }
    if (strand_csv_rows(table) > 0) {
        strand_csv_set(table, 0, before, name);
    }
    return before;
}

static void *head2(const char *a, const char *b) {
    char line[160];
    snprintf(line, sizeof(line), "%s,%s", a, b);
    return strand_table_parse(line, (int64_t)strlen(line), ',');
}

static void add_stat(void *table, const char *name, double value) {
    if (!table) {
        return;
    }
    int64_t row = strand_csv_rows(table);
    strand_csv_add_row(table);
    if (strand_csv_rows(table) != row + 1) {
        return;
    }
    strand_csv_set(table, row, 0, name);
    if (isfinite(value)) {
        strand_csv_set_num(table, row, 1, value);
    }
}

typedef struct {
    int64_t n;
    double intercept;
    double slope;
    double r2;
    double rmse;
    int ok;
} LineFit;

static LineFit fit_line(const void *table, int64_t xcol, int64_t ycol) {
    LineFit fit;
    fit.n = 0;
    fit.intercept = NAN;
    fit.slope = NAN;
    fit.r2 = NAN;
    fit.rmse = NAN;
    fit.ok = 0;
    if (!table || xcol < 0 || ycol < 0) {
        return fit;
    }
    double sx = 0, sy = 0;
    int64_t rows = strand_csv_rows(table);
    int64_t start = origin_of(table);
    for (int64_t r = start; r < rows; r++) {
        double x, y;
        if (num_at(table, r, xcol, &x) && num_at(table, r, ycol, &y)) {
            sx += x;
            sy += y;
            fit.n++;
        }
    }
    if (fit.n < 2) {
        return fit;
    }
    double mx = sx / (double)fit.n;
    double my = sy / (double)fit.n;
    double sxx = 0, sxy = 0, syy = 0;
    for (int64_t r = start; r < rows; r++) {
        double x, y;
        if (num_at(table, r, xcol, &x) && num_at(table, r, ycol, &y)) {
            double dx = x - mx;
            double dy = y - my;
            sxx += dx * dx;
            sxy += dx * dy;
            syy += dy * dy;
        }
    }
    if (sxx == 0) {
        return fit;
    }
    fit.slope = sxy / sxx;
    fit.intercept = my - fit.slope * mx;
    fit.r2 = syy == 0 ? 1.0 : (sxy * sxy) / (sxx * syy);
    double sse = 0;
    for (int64_t r = start; r < rows; r++) {
        double x, y;
        if (num_at(table, r, xcol, &x) && num_at(table, r, ycol, &y)) {
            double err = y - (fit.intercept + fit.slope * x);
            sse += err * err;
        }
    }
    fit.rmse = sqrt(sse / (double)fit.n);
    fit.ok = 1;
    return fit;
}

void *strand_csv_linreg(const void *table, int64_t xcol, int64_t ycol) {
    LineFit fit = fit_line(table, xcol, ycol);
    void *dst = head2("stat", "value");
    add_stat(dst, "n", (double)fit.n);
    add_stat(dst, "intercept", fit.intercept);
    add_stat(dst, "slope", fit.slope);
    add_stat(dst, "r2", fit.r2);
    add_stat(dst, "rmse", fit.rmse);
    return dst;
}

static void write_fit(void *table, int64_t xcol, int64_t ycol, const char *into, int residual) {
    if (!table) {
        return;
    }
    int64_t dest = named_col(table, into);
    if (dest < 0) {
        return;
    }
    LineFit fit = fit_line(table, xcol, ycol);
    int64_t rows = strand_csv_rows(table);
    int64_t start = origin_of(table);
    for (int64_t r = start; r < rows; r++) {
        double x, y;
        int has_x = num_at(table, r, xcol, &x);
        int has_y = num_at(table, r, ycol, &y);
        if (!fit.ok || !has_x || (residual && !has_y)) {
            strand_csv_set(table, r, dest, "");
        } else if (residual) {
            strand_csv_set_num(table, r, dest, y - (fit.intercept + fit.slope * x));
        } else {
            strand_csv_set_num(table, r, dest, fit.intercept + fit.slope * x);
        }
    }
}

void strand_csv_predict(void *table, int64_t xcol, int64_t ycol, const char *into) {
    write_fit(table, xcol, ycol, into, 0);
}

void strand_csv_resid(void *table, int64_t xcol, int64_t ycol, const char *into) {
    write_fit(table, xcol, ycol, into, 1);
}

void *strand_csv_logistic(const void *table, int64_t xcol, int64_t ycol) {
    void *dst = head2("stat", "value");
    double b0 = 0, b1 = 0;
    int64_t n = 0;
    int64_t rows = table ? strand_csv_rows(table) : 0;
    int64_t start = table ? origin_of(table) : 0;
    if (table && xcol >= 0 && ycol >= 0) {
        for (int iter = 0; iter < 25; iter++) {
            double g0 = 0, g1 = 0, h00 = 0, h01 = 0, h11 = 0;
            n = 0;
            for (int64_t r = start; r < rows; r++) {
                double x, y;
                if (!num_at(table, r, xcol, &x) || !num_at(table, r, ycol, &y)) {
                    continue;
                }
                double z = b0 + b1 * x;
                if (z > 20) z = 20;
                if (z < -20) z = -20;
                double p = 1.0 / (1.0 + exp(-z));
                double w = p * (1.0 - p);
                if (w < 1e-6) w = 1e-6;
                double target = y >= 0.5 ? 1.0 : 0.0;
                g0 += target - p;
                g1 += (target - p) * x;
                h00 += w;
                h01 += w * x;
                h11 += w * x * x;
                n++;
            }
            if (n < 2) {
                break;
            }
            double det = h00 * h11 - h01 * h01;
            if (fabs(det) < 1e-12) {
                break;
            }
            double d0 = (h11 * g0 - h01 * g1) / det;
            double d1 = (h00 * g1 - h01 * g0) / det;
            b0 += d0;
            b1 += d1;
            if (fabs(d0) + fabs(d1) < 1e-8) {
                break;
            }
        }
    }
    int64_t hit = 0;
    int64_t seen = 0;
    if (n >= 2) {
        for (int64_t r = start; r < rows; r++) {
            double x, y;
            if (!num_at(table, r, xcol, &x) || !num_at(table, r, ycol, &y)) {
                continue;
            }
            double z = b0 + b1 * x;
            if (z > 20) z = 20;
            if (z < -20) z = -20;
            double p = 1.0 / (1.0 + exp(-z));
            double target = y >= 0.5 ? 1.0 : 0.0;
            if ((p >= 0.5 ? 1.0 : 0.0) == target) {
                hit++;
            }
            seen++;
        }
    }
    add_stat(dst, "n", (double)seen);
    add_stat(dst, "intercept", n >= 2 ? b0 : NAN);
    add_stat(dst, "slope", n >= 2 ? b1 : NAN);
    add_stat(dst, "accuracy", seen > 0 ? (double)hit / (double)seen : NAN);
    return dst;
}

static double pair_err(const void *table, int64_t actual, int64_t pred, int kind, int64_t *n_out) {
    double acc = 0;
    int64_t n = 0;
    if (table && actual >= 0 && pred >= 0) {
        int64_t rows = strand_csv_rows(table);
        for (int64_t r = origin_of(table); r < rows; r++) {
            double a, p;
            if (!num_at(table, r, actual, &a) || !num_at(table, r, pred, &p)) {
                continue;
            }
            double d = fabs(a - p);
            if (kind == 2) {
                if (a == 0) {
                    continue;
                }
                d /= fabs(a);
            } else if (kind == 1) {
                d *= d;
            }
            acc += d;
            n++;
        }
    }
    if (n_out) {
        *n_out = n;
    }
    if (n == 0) {
        return NAN;
    }
    if (kind == 1) {
        return sqrt(acc / (double)n);
    }
    return acc / (double)n;
}

double strand_csv_mae(const void *table, int64_t actual, int64_t pred) {
    return pair_err(table, actual, pred, 0, NULL);
}

double strand_csv_rmse(const void *table, int64_t actual, int64_t pred) {
    return pair_err(table, actual, pred, 1, NULL);
}

double strand_csv_mape(const void *table, int64_t actual, int64_t pred) {
    return pair_err(table, actual, pred, 2, NULL);
}

void *strand_csv_errors(const void *table, int64_t actual, int64_t pred) {
    int64_t n = 0;
    double mae = pair_err(table, actual, pred, 0, &n);
    void *dst = head2("stat", "value");
    add_stat(dst, "n", (double)n);
    add_stat(dst, "mae", mae);
    add_stat(dst, "rmse", pair_err(table, actual, pred, 1, NULL));
    add_stat(dst, "mape", pair_err(table, actual, pred, 2, NULL));
    return dst;
}

static int hist_counts(const void *table, int64_t col, int bins, double *minv, double *maxv, int64_t *counts) {
    *minv = NAN;
    *maxv = NAN;
    for (int i = 0; i < bins; i++) {
        counts[i] = 0;
    }
    if (!table || col < 0 || bins < 1) {
        return 0;
    }
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        double value;
        if (!num_at(table, r, col, &value)) {
            continue;
        }
        if (!isfinite(*minv) || value < *minv) *minv = value;
        if (!isfinite(*maxv) || value > *maxv) *maxv = value;
    }
    if (!isfinite(*minv)) {
        return 0;
    }
    double width = bins == 1 || *maxv == *minv ? 0 : (*maxv - *minv) / (double)bins;
    for (int64_t r = origin_of(table); r < rows; r++) {
        double value;
        if (!num_at(table, r, col, &value)) {
            continue;
        }
        int bin = 0;
        if (width > 0) {
            bin = (int)((value - *minv) / width);
            if (bin >= bins) bin = bins - 1;
            if (bin < 0) bin = 0;
        }
        counts[bin]++;
    }
    return 1;
}

void *strand_csv_histogram(const void *table, int64_t col, int64_t bins) {
    if (bins < 1) bins = 1;
    if (bins > 48) bins = 48;
    double minv, maxv;
    int64_t *counts = (int64_t *)calloc((size_t)bins, sizeof(int64_t));
    void *dst = strand_table_parse("bin,low,high,n", 15, ',');
    if (!counts || !dst) {
        free(counts);
        return dst;
    }
    int ok = hist_counts(table, col, (int)bins, &minv, &maxv, counts);
    double width = !ok || bins == 1 || maxv == minv ? 0 : (maxv - minv) / (double)bins;
    for (int64_t i = 0; i < bins; i++) {
        int64_t row = strand_csv_rows(dst);
        strand_csv_add_row(dst);
        strand_csv_set_num(dst, row, 0, (double)i);
        if (ok) {
            double low = width == 0 ? minv : minv + (double)i * width;
            double high = width == 0 || i + 1 == bins ? maxv : low + width;
            strand_csv_set_num(dst, row, 1, low);
            strand_csv_set_num(dst, row, 2, high);
        }
        strand_csv_set_num(dst, row, 3, (double)counts[i]);
    }
    free(counts);
    return dst;
}

void *strand_csv_crosstab(const void *table, int64_t a, int64_t b) {
    char left[64];
    char right[64];
    const char *an = table ? strand_csv_at(table, 0, a) : "";
    const char *bn = table ? strand_csv_at(table, 0, b) : "";
    snprintf(left, sizeof(left), "%s", an && an[0] && strcmp(an, "n") != 0 ? an : "a");
    snprintf(right, sizeof(right), "%s", bn && bn[0] && strcmp(bn, "n") != 0 ? bn : "b");
    if (strcmp(left, right) == 0) {
        snprintf(right, sizeof(right), "%s2", left);
    }
    char head[160];
    snprintf(head, sizeof(head), "%s,%s,n", left, right);
    void *dst = strand_table_parse(head, (int64_t)strlen(head), ',');
    if (!table || !dst || a < 0 || b < 0) {
        return dst;
    }
    enum { CAP = 256 };
    int64_t ar[CAP], br[CAP], hits[CAP];
    int n = 0;
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows && n < CAP; r++) {
        const char *av = strand_csv_at(table, r, a);
        const char *bv = strand_csv_at(table, r, b);
        int slot = -1;
        for (int k = 0; k < n; k++) {
            if (strcmp(strand_csv_at(table, ar[k], a), av) == 0 && strcmp(strand_csv_at(table, br[k], b), bv) == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            ar[n] = r;
            br[n] = r;
            hits[n] = 1;
            n++;
        } else {
            hits[slot]++;
        }
    }
    for (int i = 0; i < n; i++) {
        int64_t row = strand_csv_rows(dst);
        strand_csv_add_row(dst);
        strand_csv_set(dst, row, 0, strand_csv_at(table, ar[i], a));
        strand_csv_set(dst, row, 1, strand_csv_at(table, br[i], b));
        strand_csv_set_num(dst, row, 2, (double)hits[i]);
    }
    return dst;
}

void strand_csv_ewma(void *table, int64_t col, double alpha, const char *into) {
    if (!table || col < 0) {
        return;
    }
    if (alpha < 0) alpha = 0;
    if (alpha > 1) alpha = 1;
    int64_t dest = named_col(table, into);
    if (dest < 0) {
        return;
    }
    int have = 0;
    double prev = 0;
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        double value;
        if (!num_at(table, r, col, &value)) {
            strand_csv_set(table, r, dest, "");
            continue;
        }
        prev = have ? alpha * value + (1.0 - alpha) * prev : value;
        have = 1;
        strand_csv_set_num(table, r, dest, prev);
    }
}

double strand_csv_acf(const void *table, int64_t col, int64_t lag) {
    if (!table || col < 0) {
        return NAN;
    }
    int64_t rows = strand_csv_rows(table);
    int64_t n = 0;
    for (int64_t r = origin_of(table); r < rows; r++) {
        if (num_at(table, r, col, NULL)) n++;
    }
    if (lag < 1) lag = 1;
    if (n - lag < 2) {
        return NAN;
    }
    double *vals = (double *)malloc((size_t)n * sizeof(double));
    if (!vals) {
        return NAN;
    }
    int64_t i = 0;
    for (int64_t r = origin_of(table); r < rows; r++) {
        double value;
        if (num_at(table, r, col, &value)) vals[i++] = value;
    }
    double sx = 0, sy = 0;
    int64_t m = n - lag;
    for (int64_t k = 0; k < m; k++) {
        sx += vals[k];
        sy += vals[k + lag];
    }
    double mx = sx / (double)m;
    double my = sy / (double)m;
    double sxx = 0, syy = 0, sxy = 0;
    for (int64_t k = 0; k < m; k++) {
        double dx = vals[k] - mx;
        double dy = vals[k + lag] - my;
        sxx += dx * dx;
        syy += dy * dy;
        sxy += dx * dy;
    }
    free(vals);
    if (sxx == 0 || syy == 0) {
        return NAN;
    }
    return sxy / sqrt(sxx * syy);
}

void strand_csv_kmeans(void *table, int64_t col, int64_t k, const char *into) {
    if (!table || col < 0) {
        return;
    }
    if (k < 1) k = 1;
    if (k > 16) k = 16;
    int64_t dest = named_col(table, into);
    if (dest < 0) {
        return;
    }
    int64_t rows = strand_csv_rows(table);
    int64_t start = origin_of(table);
    int64_t n = 0;
    for (int64_t r = start; r < rows; r++) {
        if (num_at(table, r, col, NULL)) n++;
    }
    if (n == 0) {
        return;
    }
    if (k > n) k = n;
    double *vals = (double *)malloc((size_t)n * sizeof(double));
    double *center = (double *)malloc((size_t)k * sizeof(double));
    if (!vals || !center) {
        free(vals);
        free(center);
        return;
    }
    int64_t i = 0;
    for (int64_t r = start; r < rows; r++) {
        double value;
        if (num_at(table, r, col, &value)) vals[i++] = value;
    }
    for (int64_t a = 1; a < n; a++) {
        double key = vals[a];
        int64_t b = a;
        while (b > 0 && vals[b - 1] > key) {
            vals[b] = vals[b - 1];
            b--;
        }
        vals[b] = key;
    }
    for (int64_t c = 0; c < k; c++) {
        int64_t at = k == 1 ? 0 : (c * (n - 1)) / (k - 1);
        center[c] = vals[at];
    }
    free(vals);
    for (int iter = 0; iter < 20; iter++) {
        double sum[16];
        int64_t cnt[16];
        for (int64_t c = 0; c < k; c++) {
            sum[c] = 0;
            cnt[c] = 0;
        }
        for (int64_t r = start; r < rows; r++) {
            double value;
            if (!num_at(table, r, col, &value)) continue;
            int best = 0;
            double best_d = fabs(value - center[0]);
            for (int64_t c = 1; c < k; c++) {
                double d = fabs(value - center[c]);
                if (d < best_d) {
                    best = (int)c;
                    best_d = d;
                }
            }
            sum[best] += value;
            cnt[best]++;
        }
        for (int64_t c = 0; c < k; c++) {
            if (cnt[c] > 0) center[c] = sum[c] / (double)cnt[c];
        }
    }
    for (int64_t r = start; r < rows; r++) {
        double value;
        if (!num_at(table, r, col, &value)) {
            strand_csv_set(table, r, dest, "");
            continue;
        }
        int best = 0;
        double best_d = fabs(value - center[0]);
        for (int64_t c = 1; c < k; c++) {
            double d = fabs(value - center[c]);
            if (d < best_d) {
                best = (int)c;
                best_d = d;
            }
        }
        strand_csv_set_num(table, r, dest, (double)best);
    }
    free(center);
}

void strand_csv_mark(void *table, double frac, int64_t seed, const char *into) {
    if (!table) {
        return;
    }
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    int64_t dest = named_col(table, into);
    if (dest < 0) {
        return;
    }
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        uint64_t x = (uint64_t)seed * 0x9E3779B97F4A7C15ull ^ ((uint64_t)r * 0xBF58476D1CE4E5B9ull);
        x ^= x >> 30;
        x *= 0xBF58476D1CE4E5B9ull;
        x ^= x >> 27;
        double unit = (double)(x >> 11) / 9007199254740992.0;
        strand_csv_set_num(table, r, dest, unit < frac ? 1.0 : 0.0);
    }
}

static int mb_esc(MBuf *b, const char *s, int limit) {
    int wrote = 0;
    if (!s) s = "";
    for (; *s && wrote < limit; s++) {
        const char *rep = NULL;
        if (*s == '&') rep = "&amp;";
        else if (*s == '<') rep = "&lt;";
        else if (*s == '>') rep = "&gt;";
        else if (*s == '"') rep = "&quot;";
        if (rep) {
            if (!mb_str(b, rep)) return 0;
        } else if ((unsigned char)*s < 32) {
            if (!mb_str(b, " ")) return 0;
        } else if (!mb_add(b, s, 1)) {
            return 0;
        }
        wrote++;
    }
    return 1;
}

static int mb_num(MBuf *b, double value) {
    char tmp[64];
    if (!isfinite(value)) {
        return mb_str(b, "");
    }
    if (value >= (double)INT64_MIN && value <= (double)INT64_MAX) {
        int64_t iv = (int64_t)value;
        if ((double)iv == value) {
            snprintf(tmp, sizeof(tmp), "%lld", (long long)iv);
            return mb_str(b, tmp);
        }
    }
    snprintf(tmp, sizeof(tmp), "%.6g", value);
    return mb_str(b, tmp);
}

static char *svg_note(const char *message) {
    MBuf b = {0};
    mb_str(&b, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"640\" height=\"80\" viewBox=\"0 0 640 80\"><rect width=\"640\" height=\"80\" fill=\"#f7faf8\"/><text x=\"24\" y=\"46\" fill=\"#1f6d42\" font-family=\"Consolas,monospace\" font-size=\"16\">");
    mb_esc(&b, message, 80);
    mb_str(&b, "</text></svg>");
    return mb_own(&b);
}

static int y_of(double value, double lo, double hi) {
    double t = hi > lo ? (value - lo) / (hi - lo) : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return 300 - (int)(t * 250.0);
}

char *strand_csv_chart(const void *table, const char *kind, int64_t col, int64_t col2) {
    if (!kind) kind = "";
    int scatter = strcmp(kind, "scatter") == 0 || strcmp(kind, "fit") == 0;
    int line = strcmp(kind, "line") == 0;
    int bins = strcmp(kind, "bins") == 0;
    int hist = strcmp(kind, "hist") == 0 || strcmp(kind, "bar") == 0;
    if (!table || col < 0 || (!scatter && !line && !hist && !bins)) {
        return svg_note("chart kind is bar, line, hist, bins, scatter, or fit");
    }
    if (((strcmp(kind, "scatter") == 0 || strcmp(kind, "fit") == 0) || bins) && col2 < 0) {
        return svg_note("scatter, fit, and bins take two columns");
    }
    MBuf b = {0};
    mb_str(&b, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"640\" height=\"360\" viewBox=\"0 0 640 360\">");
    mb_str(&b, "<rect width=\"640\" height=\"360\" fill=\"#f7faf8\"/>");
    mb_str(&b, "<line x1=\"48\" y1=\"300\" x2=\"600\" y2=\"300\" stroke=\"#9bb5a6\"/>");
    mb_str(&b, "<line x1=\"48\" y1=\"40\" x2=\"48\" y2=\"300\" stroke=\"#9bb5a6\"/>");
    if (bins) {
        int64_t rows = strand_csv_rows(table);
        int64_t start = origin_of(table);
        int64_t n = 0;
        double peak = 1;
        for (int64_t r = start; r < rows && n < 24; r++) {
            double height;
            if (!num_at(table, r, col2, &height)) continue;
            if (height > peak) peak = height;
            n++;
        }
        int64_t shown = 0;
        int width = n > 0 ? 544 / (int)n - 4 : 36;
        if (width > 132) width = 132;
        for (int64_t r = start; r < rows && shown < 24; r++) {
            double height;
            if (!num_at(table, r, col2, &height)) continue;
            int x = 56 + (int)shown * (width + 4);
            int h = (int)(height / peak * 240.0);
            if (h < 0) h = 0;
            char piece[96];
            snprintf(piece, sizeof(piece), "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"#1f6d42\"/>", x, 300 - h, width, h);
            mb_str(&b, piece);
            mb_fmt(&b, "<text x=\"%g\" y=\"318\" fill=\"#245c3a\" font-family=\"Consolas,monospace\" font-size=\"11\">", (double)x);
            mb_esc(&b, strand_csv_at(table, r, col), 8);
            mb_str(&b, "</text>");
            shown++;
        }
        mb_str(&b, "</svg>");
        return mb_own(&b);
    }
    if (hist && (strcmp(kind, "hist") == 0 || col2 < 0)) {
        int numeric = 0;
        int64_t seen = 0, nums = 0;
        int64_t rows = strand_csv_rows(table);
        int64_t start = origin_of(table);
        for (int64_t r = start; r < rows; r++) {
            const char *text = strand_csv_at(table, r, col);
            if (!text || text[0] == 0) continue;
            seen++;
            if (num_at(table, r, col, NULL)) nums++;
        }
        numeric = seen > 0 && nums * 2 >= seen;
        if (numeric || strcmp(kind, "hist") == 0) {
            enum { BINS = 12 };
            double minv, maxv;
            int64_t counts[BINS];
            if (!hist_counts(table, col, BINS, &minv, &maxv, counts)) {
                free(b.data);
                return svg_note("no numbers");
            }
            int64_t peak = 1;
            for (int i = 0; i < BINS; i++) if (counts[i] > peak) peak = counts[i];
            for (int i = 0; i < BINS; i++) {
                int x = 56 + i * 44;
                int h = (int)((double)counts[i] / (double)peak * 250.0);
                char piece[80];
                snprintf(piece, sizeof(piece), "<rect x=\"%d\" y=\"%d\" width=\"36\" height=\"%d\" fill=\"#1f6d42\"/>", x, 300 - h, h);
                mb_str(&b, piece);
            }
            mb_str(&b, "<text x=\"56\" y=\"318\" fill=\"#245c3a\" font-family=\"Consolas,monospace\" font-size=\"11\">");
            mb_num(&b, minv);
            mb_str(&b, "</text><text x=\"500\" y=\"318\" fill=\"#245c3a\" font-family=\"Consolas,monospace\" font-size=\"11\">");
            mb_num(&b, maxv);
            mb_str(&b, "</text><text x=\"48\" y=\"28\" fill=\"#245c3a\" font-family=\"Consolas,monospace\" font-size=\"12\">");
            mb_num(&b, (double)peak);
            mb_str(&b, "</text>");
        } else {
            enum { CAP = 64, SHOW = 12 };
            int64_t which[CAP], hits[CAP];
            int n = 0;
            for (int64_t r = start; r < rows && n < CAP; r++) {
                const char *text = strand_csv_at(table, r, col);
                if (!text || text[0] == 0) continue;
                int slot = -1;
                for (int k = 0; k < n; k++) {
                    if (strcmp(strand_csv_at(table, which[k], col), text) == 0) {
                        slot = k;
                        break;
                    }
                }
                if (slot < 0) {
                    which[n] = r;
                    hits[n] = 1;
                    n++;
                } else {
                    hits[slot]++;
                }
            }
            for (int i = 0; i < n; i++) {
                for (int j = i + 1; j < n; j++) {
                    if (hits[j] > hits[i]) {
                        int64_t th = hits[i], tw = which[i];
                        hits[i] = hits[j];
                        which[i] = which[j];
                        hits[j] = th;
                        which[j] = tw;
                    }
                }
            }
            if (n > SHOW) n = SHOW;
            if (n == 0) {
                free(b.data);
                return svg_note("no values");
            }
            int64_t peak = hits[0] > 0 ? hits[0] : 1;
            int width = 544 / n - 6;
            if (width > 132) width = 132;
            for (int i = 0; i < n; i++) {
                int x = 56 + i * (width + 6);
                int h = (int)((double)hits[i] / (double)peak * 230.0);
                char piece[96];
                snprintf(piece, sizeof(piece), "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"#1f6d42\"/>", x, 300 - h, width, h);
                mb_str(&b, piece);
                mb_fmt(&b, "<text x=\"%g\" y=\"318\" fill=\"#245c3a\" font-family=\"Consolas,monospace\" font-size=\"11\">", (double)x);
                mb_esc(&b, strand_csv_at(table, which[i], col), 8);
                mb_str(&b, "</text>");
            }
        }
    } else {
        int64_t rows = strand_csv_rows(table);
        int64_t start = origin_of(table);
        int64_t n = 0;
        for (int64_t r = start; r < rows; r++) {
            double x, y;
            if (col2 >= 0) {
                if (num_at(table, r, col, &x) && num_at(table, r, col2, &y)) n++;
            } else if (num_at(table, r, col, &y)) {
                n++;
            }
        }
        if (n == 0) {
            free(b.data);
            return svg_note("no numbers");
        }
        int64_t stride = n > 180 ? (n + 179) / 180 : 1;
        double *xs = (double *)malloc((size_t)n * sizeof(double));
        double *ys = (double *)malloc((size_t)n * sizeof(double));
        if (!xs || !ys) {
            free(xs);
            free(ys);
            free(b.data);
            return svg_note("chart could not allocate");
        }
        int64_t i = 0;
        for (int64_t r = start; r < rows; r++) {
            double x, y;
            if (col2 >= 0) {
                if (num_at(table, r, col, &x) && num_at(table, r, col2, &y)) {
                    xs[i] = x;
                    ys[i] = y;
                    i++;
                }
            } else if (num_at(table, r, col, &y)) {
                xs[i] = (double)i;
                ys[i] = y;
                i++;
            }
        }
        double xmin = xs[0], xmax = xs[0], ymin = ys[0], ymax = ys[0];
        for (int64_t k = 1; k < n; k++) {
            if (xs[k] < xmin) xmin = xs[k];
            if (xs[k] > xmax) xmax = xs[k];
            if (ys[k] < ymin) ymin = ys[k];
            if (ys[k] > ymax) ymax = ys[k];
        }
        if (line) {
            mb_str(&b, "<polyline fill=\"none\" stroke=\"#1f6d42\" stroke-width=\"2\" points=\"");
            int first = 1;
            for (int64_t k = 0; k < n; k += stride) {
                double tx = col2 < 0
                    ? (n == 1 ? 0 : (double)k / (double)(n - 1))
                    : (xmax > xmin ? (xs[k] - xmin) / (xmax - xmin) : 0.5);
                int x = 48 + (int)(tx * 540.0);
                int y = y_of(ys[k], ymin, ymax);
                char piece[32];
                snprintf(piece, sizeof(piece), "%s%d,%d", first ? "" : " ", x, y);
                mb_str(&b, piece);
                first = 0;
            }
            mb_str(&b, "\"/>");
        } else {
            for (int64_t k = 0; k < n; k += stride) {
                double tx = xmax > xmin ? (xs[k] - xmin) / (xmax - xmin) : 0.5;
                int x = 48 + (int)(tx * 540.0);
                int y = y_of(ys[k], ymin, ymax);
                char piece[80];
                snprintf(piece, sizeof(piece), "<circle cx=\"%d\" cy=\"%d\" r=\"3\" fill=\"#1f6d42\"/>", x, y);
                mb_str(&b, piece);
            }
            if (strcmp(kind, "fit") == 0) {
                LineFit fit = fit_line(table, col, col2);
                if (fit.ok) {
                    double y0 = fit.intercept + fit.slope * xmin;
                    double y1 = fit.intercept + fit.slope * xmax;
                    char piece[96];
                    snprintf(piece, sizeof(piece), "<line x1=\"48\" y1=\"%d\" x2=\"588\" y2=\"%d\" stroke=\"#c4552a\" stroke-width=\"2\"/>", y_of(y0, ymin, ymax), y_of(y1, ymin, ymax));
                    mb_str(&b, piece);
                }
            }
        }
        mb_str(&b, "<text x=\"48\" y=\"28\" fill=\"#245c3a\" font-family=\"Consolas,monospace\" font-size=\"12\">");
        mb_num(&b, ymax);
        mb_str(&b, "</text>");
        free(xs);
        free(ys);
    }
    mb_str(&b, "</svg>");
    return mb_own(&b);
}

void strand_csv_apply_line(void *table, double intercept, double slope, int64_t xcol, const char *into) {
    if (!table || xcol < 0) {
        return;
    }
    int64_t dest = named_col(table, into);
    if (dest < 0) {
        return;
    }
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        double x;
        if (!num_at(table, r, xcol, &x) || !isfinite(intercept) || !isfinite(slope)) {
            strand_csv_set(table, r, dest, "");
        } else {
            strand_csv_set_num(table, r, dest, intercept + slope * x);
        }
    }
}

void *strand_csv_profile(const void *table) {
    void *dst = strand_table_parse("column,empty,numeric,distinct", 32, ',');
    if (!table || !dst) {
        return dst;
    }
    int64_t cols = strand_csv_cols(table);
    int64_t rows = strand_csv_rows(table);
    int64_t start = origin_of(table);
    for (int64_t c = 0; c < cols; c++) {
        int64_t empty = 0, numeric = 0, distinct = 0;
        int64_t *seen = (int64_t *)malloc((size_t)(rows > 0 ? rows : 1) * sizeof(int64_t));
        int64_t nseen = 0;
        for (int64_t r = start; r < rows; r++) {
            const char *text = strand_csv_at(table, r, c);
            if (!text || text[0] == 0) {
                empty++;
                continue;
            }
            if (num_at(table, r, c, NULL)) {
                numeric++;
            }
            int found = 0;
            for (int64_t k = 0; k < nseen; k++) {
                if (strcmp(strand_csv_at(table, seen[k], c), text) == 0) {
                    found = 1;
                    break;
                }
            }
            if (!found && seen) {
                seen[nseen++] = r;
                distinct++;
            }
        }
        free(seen);
        int64_t row = strand_csv_rows(dst);
        strand_csv_add_row(dst);
        const char *title = strand_csv_at(table, 0, c);
        if (start == 1 && title && title[0]) {
            strand_csv_set(dst, row, 0, title);
        } else {
            char name[32];
            snprintf(name, sizeof(name), "%lld", (long long)c);
            strand_csv_set(dst, row, 0, name);
        }
        strand_csv_set_num(dst, row, 1, (double)empty);
        strand_csv_set_num(dst, row, 2, (double)numeric);
        strand_csv_set_num(dst, row, 3, (double)distinct);
    }
    return dst;
}

static int64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (unsigned)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

static int parse_date(const char *text, int64_t *out) {
    int a = 0, b = 0, c = 0;
    char sep = 0;
    if (!text || sscanf(text, "%d%c%d%c%d", &a, &sep, &b, &sep, &c) != 5) {
        return 0;
    }
    int y, m, d;
    if (a > 31) {
        y = a;
        m = b;
        d = c;
    } else if (c > 31) {
        y = c;
        m = a;
        d = b;
    } else {
        return 0;
    }
    if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1 || y > 9999) {
        return 0;
    }
    *out = days_from_civil(y, m, d);
    return 1;
}

void strand_csv_date_col(void *table, int64_t col, const char *into) {
    if (!table || col < 0) {
        return;
    }
    int64_t dest = named_col(table, into);
    if (dest < 0) {
        return;
    }
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        int64_t days = 0;
        if (!parse_date(strand_csv_at(table, r, col), &days)) {
            strand_csv_set(table, r, dest, "");
        } else {
            strand_csv_set_num(table, r, dest, (double)days);
        }
    }
}

static void *group_fit(const void *table, int64_t key, int64_t xcol, int64_t ycol, int corr_only) {
    const char *title = table ? strand_csv_at(table, 0, key) : "key";
    char head[192];
    if (corr_only) {
        snprintf(head, sizeof(head), "%s,n,corr", title && title[0] ? title : "key");
    } else {
        snprintf(head, sizeof(head), "%s,n,intercept,slope,r2", title && title[0] ? title : "key");
    }
    void *dst = strand_table_parse(head, (int64_t)strlen(head), ',');
    if (!table || !dst || key < 0) {
        return dst;
    }
    enum { CAP = 128 };
    int64_t which[CAP];
    int n = 0;
    int64_t rows = strand_csv_rows(table);
    int64_t start = origin_of(table);
    for (int64_t r = start; r < rows && n < CAP; r++) {
        const char *text = strand_csv_at(table, r, key);
        int slot = -1;
        for (int k = 0; k < n; k++) {
            if (strcmp(strand_csv_at(table, which[k], key), text) == 0) {
                slot = k;
                break;
            }
        }
        if (slot < 0) {
            which[n++] = r;
        }
    }
    for (int i = 0; i < n; i++) {
        const char *name = strand_csv_at(table, which[i], key);
        double sx = 0, sy = 0;
        int64_t count = 0;
        for (int64_t r = start; r < rows; r++) {
            double x, y;
            if (strcmp(strand_csv_at(table, r, key), name) != 0) continue;
            if (corr_only) {
                if (num_at(table, r, xcol, &x) && num_at(table, r, ycol, &y)) {
                    sx += x;
                    sy += y;
                    count++;
                }
            } else if (num_at(table, r, xcol, &x) && num_at(table, r, ycol, &y)) {
                sx += x;
                sy += y;
                count++;
            }
        }
        int64_t row = strand_csv_rows(dst);
        strand_csv_add_row(dst);
        strand_csv_set(dst, row, 0, name);
        strand_csv_set_num(dst, row, 1, (double)count);
        if (count < 2) {
            continue;
        }
        double mx = sx / (double)count;
        double my = sy / (double)count;
        double sxx = 0, syy = 0, sxy = 0;
        for (int64_t r = start; r < rows; r++) {
            double x, y;
            if (strcmp(strand_csv_at(table, r, key), name) != 0) continue;
            if (!num_at(table, r, xcol, &x) || !num_at(table, r, ycol, &y)) continue;
            sxx += (x - mx) * (x - mx);
            syy += (y - my) * (y - my);
            sxy += (x - mx) * (y - my);
        }
        if (corr_only) {
            double value = (sxx == 0 || syy == 0) ? NAN : sxy / sqrt(sxx * syy);
            strand_csv_set_num(dst, row, 2, value);
        } else if (sxx == 0) {
            continue;
        } else {
            double slope = sxy / sxx;
            double intercept = my - slope * mx;
            double r2 = syy == 0 ? 1.0 : (sxy * sxy) / (sxx * syy);
            strand_csv_set_num(dst, row, 2, intercept);
            strand_csv_set_num(dst, row, 3, slope);
            strand_csv_set_num(dst, row, 4, r2);
        }
    }
    return dst;
}

void *strand_csv_group_linreg(const void *table, int64_t key, int64_t xcol, int64_t ycol) {
    return group_fit(table, key, xcol, ycol, 0);
}

void *strand_csv_group_corr(const void *table, int64_t key, int64_t xcol, int64_t ycol) {
    return group_fit(table, key, xcol, ycol, 1);
}

static int solve_linear(double *a, double *rhs, int n) {
    for (int col = 0; col < n; col++) {
        int pivot = col;
        double best = fabs(a[col * n + col]);
        for (int row = col + 1; row < n; row++) {
            double value = fabs(a[row * n + col]);
            if (value > best) {
                best = value;
                pivot = row;
            }
        }
        if (best < 1e-12) {
            return 0;
        }
        if (pivot != col) {
            for (int k = 0; k < n; k++) {
                double tmp = a[col * n + k];
                a[col * n + k] = a[pivot * n + k];
                a[pivot * n + k] = tmp;
            }
            double tmp = rhs[col];
            rhs[col] = rhs[pivot];
            rhs[pivot] = tmp;
        }
        double div = a[col * n + col];
        for (int k = col; k < n; k++) {
            a[col * n + k] /= div;
        }
        rhs[col] /= div;
        for (int row = 0; row < n; row++) {
            if (row == col) continue;
            double factor = a[row * n + col];
            for (int k = col; k < n; k++) {
                a[row * n + k] -= factor * a[col * n + k];
            }
            rhs[row] -= factor * rhs[col];
        }
    }
    return 1;
}

void *strand_csv_mlinreg(const void *table, int64_t ycol, int64_t n, const int64_t *xs) {
    void *dst = head2("stat", "value");
    if (!table || !xs || n < 1 || n > 4 || ycol < 0) {
        add_stat(dst, "n", 0);
        return dst;
    }
    int dim = (int)n + 1;
    double a[25];
    double rhs[5];
    memset(a, 0, sizeof(a));
    memset(rhs, 0, sizeof(rhs));
    int64_t count = 0;
    int64_t rows = strand_csv_rows(table);
    int64_t start = origin_of(table);
    for (int64_t r = start; r < rows; r++) {
        double y;
        double x[4];
        int ok = num_at(table, r, ycol, &y);
        for (int64_t i = 0; ok && i < n; i++) {
            ok = num_at(table, r, xs[i], &x[i]);
        }
        if (!ok) continue;
        double v[5];
        v[0] = 1;
        for (int64_t i = 0; i < n; i++) v[i + 1] = x[i];
        for (int i = 0; i < dim; i++) {
            rhs[i] += v[i] * y;
            for (int j = 0; j < dim; j++) {
                a[i * dim + j] += v[i] * v[j];
            }
        }
        count++;
    }
    add_stat(dst, "n", (double)count);
    int solved = count > n && solve_linear(a, rhs, dim);
    add_stat(dst, "intercept", solved ? rhs[0] : NAN);
    for (int64_t i = 0; i < n; i++) {
        char name[16];
        snprintf(name, sizeof(name), "b%lld", (long long)(i + 1));
        add_stat(dst, name, solved ? rhs[i + 1] : NAN);
    }
    double sse = 0, sst = 0, sy = 0;
    int64_t seen = 0;
    if (solved) {
        for (int64_t r = start; r < rows; r++) {
            double y, x[4];
            int ok = num_at(table, r, ycol, &y);
            for (int64_t i = 0; ok && i < n; i++) ok = num_at(table, r, xs[i], &x[i]);
            if (!ok) continue;
            sy += y;
            seen++;
        }
        double my = seen ? sy / (double)seen : 0;
        for (int64_t r = start; r < rows; r++) {
            double y, x[4];
            int ok = num_at(table, r, ycol, &y);
            for (int64_t i = 0; ok && i < n; i++) ok = num_at(table, r, xs[i], &x[i]);
            if (!ok) continue;
            double hat = rhs[0];
            for (int64_t i = 0; i < n; i++) hat += rhs[i + 1] * x[i];
            sse += (y - hat) * (y - hat);
            sst += (y - my) * (y - my);
        }
    }
    add_stat(dst, "r2", solved ? (sst == 0 ? 1.0 : 1.0 - sse / sst) : NAN);
    return dst;
}

void strand_csv_replace_part(void *table, int64_t col, const char *find, const char *repl) {
    if (!table || col < 0 || !find || find[0] == 0) {
        return;
    }
    if (!repl) repl = "";
    size_t flen = strlen(find);
    size_t rlen = strlen(repl);
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        const char *text = strand_csv_at(table, r, col);
        if (!text || !strstr(text, find)) continue;
        size_t cap = strlen(text) + 1;
        char *buf = (char *)malloc(cap);
        if (!buf) return;
        size_t n = 0;
        const char *p = text;
        while (*p) {
            if (strncmp(p, find, flen) == 0) {
                if (n + rlen + 1 > cap) {
                    cap = cap * 2 + rlen;
                    char *grown = (char *)realloc(buf, cap);
                    if (!grown) {
                        free(buf);
                        return;
                    }
                    buf = grown;
                }
                memcpy(buf + n, repl, rlen);
                n += rlen;
                p += flen;
            } else {
                if (n + 2 > cap) {
                    cap *= 2;
                    char *grown = (char *)realloc(buf, cap);
                    if (!grown) {
                        free(buf);
                        return;
                    }
                    buf = grown;
                }
                buf[n++] = *p++;
            }
        }
        buf[n] = 0;
        strand_csv_set(table, r, col, buf);
        free(buf);
    }
}

void *strand_read_rows(const char *path, int64_t start, int64_t count) {
    if (!path || start < 0 || count < 0) {
        return NULL;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }
    char sep = ',';
    size_t len = strlen(path);
    if (len >= 4 && (strcmp(path + len - 4, ".tsv") == 0 || strcmp(path + len - 4, ".tab") == 0)) {
        sep = '\t';
    }
    MBuf kept = {0};
    MBuf line = {0};
    int quote = 0;
    int c;
    int64_t data_index = -1;
    int64_t kept_rows = 0;
    while ((c = fgetc(fp)) != EOF) {
        if (c == '"') {
            quote = !quote;
        }
        if (c == '\n' && !quote) {
            data_index++;
            int keep = data_index == 0 || (data_index > start && kept_rows < count);
            if (data_index > 0 && data_index > start) {
                /* data_index 1 is the first data row when start is 0 */
            }
            keep = data_index == 0 || (data_index - 1 >= start && data_index - 1 < start + count);
            if (keep) {
                if (kept.len) mb_str(&kept, "\n");
                mb_add(&kept, line.data ? line.data : "", line.len);
                if (data_index > 0) kept_rows++;
            }
            line.len = 0;
            if (line.data) line.data[0] = 0;
            if (data_index > 0 && data_index - 1 >= start + count - 1 && count > 0) {
                break;
            }
        } else if (!(c == '\r' && !quote)) {
            char ch = (char)c;
            mb_add(&line, &ch, 1);
        }
    }
    if (line.len > 0) {
        data_index++;
        int keep = data_index == 0 || (data_index - 1 >= start && data_index - 1 < start + count);
        if (keep) {
            if (kept.len) mb_str(&kept, "\n");
            mb_add(&kept, line.data ? line.data : "", line.len);
        }
    }
    fclose(fp);
    free(line.data);
    void *table = strand_table_parse(kept.data ? kept.data : "", (int64_t)kept.len, sep);
    free(kept.data);
    return table;
}

bool strand_csv_failed(const void *table) {
    if (!table || strand_csv_cols(table) != 1 || strand_csv_rows(table) < 1) {
        return table == NULL;
    }
    const char *name = strand_csv_at(table, 0, 0);
    return name && strcmp(name, "error") == 0;
}

void strand_assert(int64_t cond, const char *message) {
    if (cond) {
        return;
    }
    fprintf(stderr, "%s\n", message && message[0] ? message : "assert failed");
    fflush(stderr);
    exit(1);
}
