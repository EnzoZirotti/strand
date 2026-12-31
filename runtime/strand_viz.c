#include "strand_viz_int.h"

#define STRAND_CHART_MAGIC 0x56434854
#define STRAND_DASH_MAGIC  0x56445348

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * Helpers & String Buffer
 * ============================================================================ */

static const char *v_cstr(const char *s) { return s ? s : ""; }

static int v_strcasecmp(const char *a, const char *b) {
    a = v_cstr(a); b = v_cstr(b);
    while (*a && *b) {
        int ca = tolower((unsigned char)*a++);
        int cb = tolower((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static char *v_strdup(const char *s) {
    s = v_cstr(s);
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

static char *v_text_new(const char *s, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (s && len > 0) memcpy(out, s, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} VBuf;

static bool vb_grow(VBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return true;
    size_t cap = b->cap ? b->cap * 2 : 512;
    while (cap < b->len + extra + 1) cap *= 2;
    char *p = (char *)realloc(b->data, cap);
    if (!p) return false;
    b->data = p;
    b->cap = cap;
    return true;
}

static void vb_add(VBuf *b, const char *s, size_t n) {
    if (!s || n == 0) return;
    if (!vb_grow(b, n)) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void vb_str(VBuf *b, const char *s) { if (s) vb_add(b, s, strlen(s)); }
static void vb_ch(VBuf *b, char c) { if (vb_grow(b, 1)) { b->data[b->len++] = c; b->data[b->len] = '\0'; } }
static void vb_free(VBuf *b) { free(b->data); b->data = NULL; b->len = b->cap = 0; }

static void vb_esc(VBuf *b, const char *s) {
    s = v_cstr(s);
    for (const char *p = s; *p; p++) {
        switch (*p) {
            case '&':  vb_str(b, "&amp;"); break;
            case '<':  vb_str(b, "&lt;"); break;
            case '>':  vb_str(b, "&gt;"); break;
            case '"':  vb_str(b, "&quot;"); break;
            case '\'': vb_str(b, "&#39;"); break;
            default:   vb_ch(b, *p); break;
        }
    }
}

static void vb_fmt_num(VBuf *b, double v) {
    char tmp[64];
    if (fabs(v) >= 1e6) snprintf(tmp, sizeof(tmp), "%.2fM", v / 1e6);
    else if (fabs(v) >= 1e4) snprintf(tmp, sizeof(tmp), "%.1fK", v / 1e3);
    else if (fabs(v - round(v)) < 1e-6 && fabs(v) < 1e9) snprintf(tmp, sizeof(tmp), "%.0f", round(v));
    else snprintf(tmp, sizeof(tmp), "%.2f", v);
    vb_str(b, tmp);
}

static void fmt_tick_str(char *dst, size_t n, double v) {
    if (fabs(v) >= 1e6) snprintf(dst, n, "%.1fM", v / 1e6);
    else if (fabs(v) >= 1e4) snprintf(dst, n, "%.1fK", v / 1e3);
    else if (fabs(v - round(v)) < 1e-6 && fabs(v) < 1e9) snprintf(dst, n, "%.0f", round(v));
    else snprintf(dst, n, "%.2f", v);
}

/* ============================================================================
 * Theme & Color Palettes
 * ============================================================================ */

static const char *SERIES_COLORS[10] = {
    "#2563eb", /* blue */
    "#10b981", /* emerald */
    "#f59e0b", /* amber */
    "#ef4444", /* red */
    "#8b5cf6", /* violet */
    "#06b6d4", /* cyan */
    "#ec4899", /* pink */
    "#84cc16", /* lime */
    "#f97316", /* orange */
    "#14b8a6", /* teal */
};

typedef struct {
    const char *bg;
    const char *panel;
    const char *text;
    const char *muted;
    const char *grid;
    const char *axis;
    const char *border;
} VizTheme;

static VizTheme get_theme(bool dark) {
    if (dark) {
        VizTheme t = { "#0f172a", "#1e293b", "#f1f5f9", "#94a3b8", "#334155", "#64748b", "#334155" };
        return t;
    }
    VizTheme t = { "#ffffff", "#f8fafc", "#0f172a", "#475569", "#e2e8f0", "#94a3b8", "#cbd5e1" };
    return t;
}

static VizColor lerp_color(VizColor a, VizColor b, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    VizColor c;
    c.r = (uint8_t)round(a.r + (b.r - a.r) * t);
    c.g = (uint8_t)round(a.g + (b.g - a.g) * t);
    c.b = (uint8_t)round(a.b + (b.b - a.b) * t);
    c.a = 255;
    return c;
}

static VizColor heatmap_color(const char *palette, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    static const uint8_t viridis[5][3] = {
        {68, 1, 84}, {59, 82, 139}, {33, 145, 140}, {94, 201, 98}, {253, 231, 37}
    };
    static const uint8_t plasma[5][3] = {
        {13, 8, 135}, {126, 3, 168}, {204, 71, 120}, {248, 149, 64}, {240, 249, 33}
    };
    static const uint8_t coolwarm[5][3] = {
        {59, 76, 192}, {124, 159, 249}, {221, 221, 221}, {244, 152, 122}, {180, 4, 38}
    };
    const uint8_t (*stops)[3] = viridis;
    if (palette && v_strcasecmp(palette, "plasma") == 0) stops = plasma;
    else if (palette && (v_strcasecmp(palette, "coolwarm") == 0 || v_strcasecmp(palette, "warm") == 0)) stops = coolwarm;

    double scaled = t * 4.0;
    int idx = (int)floor(scaled);
    if (idx < 0) idx = 0;
    if (idx >= 4) idx = 3;
    double frac = scaled - idx;
    VizColor a = { stops[idx][0], stops[idx][1], stops[idx][2], 255 };
    VizColor b = { stops[idx + 1][0], stops[idx + 1][1], stops[idx + 1][2], 255 };
    return lerp_color(a, b, frac);
}

static void color_to_hex(VizColor c, char out[8]) {
    snprintf(out, 8, "#%02x%02x%02x", c.r, c.g, c.b);
}

/* ============================================================================
 * Chart Data Structures
 * ============================================================================ */

typedef struct {
    char *name;
    double *xs;
    double *ys;
    int count;
    bool has_xs;
} VizSeries;

typedef struct {
    char *label;
    double o, h, l, c;
} VizOhlc;

typedef struct {
    int64_t magic;
    char *kind;    /* line, bar, stacked_bar, area, scatter, hist, box, violin, heatmap, pie, donut, candlestick */
    char *title;
    char *x_label;
    char *y_label;
    char *palette;
    bool dark;
    int width;
    int height;
    int bins;
    char **labels;
    int nlabels;
    VizSeries *series;
    int nseries;
    VizOhlc *ohlc;
    int nohlc;
} VizChart;

static VizChart *as_chart(const void *p) {
    if (!p) return NULL;
    const VizChart *c = (const VizChart *)p;
    return c->magic == STRAND_CHART_MAGIC ? (VizChart *)c : NULL;
}

static int split_csv_strings(const char *csv, char ***out) {
    *out = NULL;
    if (!csv || !csv[0]) return 0;
    int n = 0;
    const char *p = csv;
    while (*p) {
        const char *comma = strchr(p, ',');
        const char *end = comma ? comma : p + strlen(p);
        while (p < end && isspace((unsigned char)*p)) p++;
        const char *e = end;
        while (e > p && isspace((unsigned char)e[-1])) e--;
        size_t len = (size_t)(e - p);
        char *item = (char *)malloc(len + 1);
        if (item) { memcpy(item, p, len); item[len] = '\0'; }
        *out = (char **)realloc(*out, (size_t)(n + 1) * sizeof(char *));
        (*out)[n++] = item ? item : v_strdup("");
        if (!comma) break;
        p = comma + 1;
    }
    return n;
}

static int split_csv_doubles(const char *csv, double **out) {
    *out = NULL;
    if (!csv || !csv[0]) return 0;
    int n = 0;
    const char *p = csv;
    while (*p) {
        const char *comma = strchr(p, ',');
        char *endp = NULL;
        double v = strtod(p, &endp);
        if (endp != p && isfinite(v)) {
            *out = (double *)realloc(*out, (size_t)(n + 1) * sizeof(double));
            (*out)[n++] = v;
        }
        if (!comma) break;
        p = comma + 1;
    }
    return n;
}

static int cmp_double(const void *a, const void *b) {
    double da = *(const double *)a, db = *(const double *)b;
    return (da > db) - (da < db);
}

static double sorted_quantile(const double *sorted, int n, double q) {
    if (n <= 0) return 0.0;
    if (n == 1) return sorted[0];
    double pos = q * (n - 1);
    int lo = (int)floor(pos);
    int hi = (int)ceil(pos);
    if (lo < 0) lo = 0;
    if (hi >= n) hi = n - 1;
    double frac = pos - lo;
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

typedef struct {
    double q1, med, q3, wlo, whi, minv, maxv;
} BoxStats;

static BoxStats compute_box_stats(const double *vals, int n) {
    BoxStats st = {0};
    if (n <= 0) return st;
    double *s = (double *)malloc((size_t)n * sizeof(double));
    memcpy(s, vals, (size_t)n * sizeof(double));
    qsort(s, (size_t)n, sizeof(double), cmp_double);
    st.minv = s[0];
    st.maxv = s[n - 1];
    st.q1 = sorted_quantile(s, n, 0.25);
    st.med = sorted_quantile(s, n, 0.50);
    st.q3 = sorted_quantile(s, n, 0.75);
    double iqr = st.q3 - st.q1;
    double lo_fence = st.q1 - 1.5 * iqr;
    double hi_fence = st.q3 + 1.5 * iqr;
    st.wlo = st.q1;
    for (int i = 0; i < n; i++) { if (s[i] >= lo_fence) { st.wlo = s[i]; break; } }
    st.whi = st.q3;
    for (int i = n - 1; i >= 0; i--) { if (s[i] <= hi_fence) { st.whi = s[i]; break; } }
    free(s);
    return st;
}

static double nice_bound(double v, bool upper) {
    if (fabs(v) < 1e-12) return 0.0;
    double sign = v < 0 ? -1.0 : 1.0;
    double av = fabs(v);
    double p = pow(10.0, floor(log10(av)));
    double norm = av / p;
    double nice = 1.0;
    if ((upper && sign > 0) || (!upper && sign < 0)) {
        if (norm <= 1.0) nice = 1.0;
        else if (norm <= 1.2) nice = 1.2;
        else if (norm <= 1.5) nice = 1.5;
        else if (norm <= 2.0) nice = 2.0;
        else if (norm <= 2.5) nice = 2.5;
        else if (norm <= 3.0) nice = 3.0;
        else if (norm <= 4.0) nice = 4.0;
        else if (norm <= 5.0) nice = 5.0;
        else if (norm <= 6.0) nice = 6.0;
        else if (norm <= 8.0) nice = 8.0;
        else nice = 10.0;
    } else {
        if (norm >= 8.0) nice = 8.0;
        else if (norm >= 5.0) nice = 5.0;
        else if (norm >= 4.0) nice = 4.0;
        else if (norm >= 2.0) nice = 2.0;
        else if (norm >= 1.0) nice = 1.0;
        else nice = 0.0;
    }
    return sign * nice * p;
}

/* ============================================================================
 * Public Chart Builder API
 * ============================================================================ */

void *strand_viz_chart(const char *kind, const char *title) {
    VizChart *ch = (VizChart *)calloc(1, sizeof(VizChart));
    if (!ch) return NULL;
    ch->magic = STRAND_CHART_MAGIC;
    ch->kind = v_strdup(kind && kind[0] ? kind : "line");
    ch->title = v_strdup(title ? title : "");
    ch->x_label = v_strdup("");
    ch->y_label = v_strdup("");
    ch->palette = v_strdup("viridis");
    ch->width = 800;
    ch->height = 440;
    ch->bins = 0;
    return ch;
}

void strand_viz_size(void *p, int64_t w, int64_t h) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    if (w >= 240 && w <= 3200) ch->width = (int)w;
    if (h >= 180 && h <= 2400) ch->height = (int)h;
}

void strand_viz_axis(void *p, const char *x_label, const char *y_label) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    free(ch->x_label); ch->x_label = v_strdup(x_label);
    free(ch->y_label); ch->y_label = v_strdup(y_label);
}

void strand_viz_theme(void *p, const char *theme) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    ch->dark = (theme && v_strcasecmp(theme, "dark") == 0);
}

void strand_viz_palette(void *p, const char *palette) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    free(ch->palette);
    ch->palette = v_strdup(palette && palette[0] ? palette : "viridis");
}

void strand_viz_bins(void *p, int64_t bins) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    if (bins >= 2 && bins <= 200) ch->bins = (int)bins;
}

void strand_viz_labels(void *p, const char *csv) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    for (int i = 0; i < ch->nlabels; i++) free(ch->labels[i]);
    free(ch->labels);
    ch->nlabels = split_csv_strings(csv, &ch->labels);
}

void strand_viz_add_series(void *p, const char *name, const char *values_csv) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    double *ys = NULL;
    int n = split_csv_doubles(values_csv, &ys);
    ch->series = (VizSeries *)realloc(ch->series, (size_t)(ch->nseries + 1) * sizeof(VizSeries));
    VizSeries *s = &ch->series[ch->nseries++];
    memset(s, 0, sizeof(*s));
    s->name = v_strdup(name && name[0] ? name : "Series");
    s->ys = ys;
    s->count = n;
}

void strand_viz_add_xy(void *p, const char *name, const char *xs_csv, const char *ys_csv) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    double *xs = NULL, *ys = NULL;
    int nx = split_csv_doubles(xs_csv, &xs);
    int ny = split_csv_doubles(ys_csv, &ys);
    int n = nx < ny ? nx : ny;
    ch->series = (VizSeries *)realloc(ch->series, (size_t)(ch->nseries + 1) * sizeof(VizSeries));
    VizSeries *s = &ch->series[ch->nseries++];
    memset(s, 0, sizeof(*s));
    s->name = v_strdup(name && name[0] ? name : "Series");
    s->xs = xs;
    s->ys = ys;
    s->count = n;
    s->has_xs = true;
}

void strand_viz_add_ohlc(void *p, const char *label, double o, double h, double l, double c) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    ch->ohlc = (VizOhlc *)realloc(ch->ohlc, (size_t)(ch->nohlc + 1) * sizeof(VizOhlc));
    VizOhlc *bar = &ch->ohlc[ch->nohlc++];
    bar->label = v_strdup(label);
    bar->o = o; bar->h = h; bar->l = l; bar->c = c;
}

void strand_viz_from_table(void *p, const void *table, const char *x_col, const char *y_cols_csv) {
    VizChart *ch = as_chart(p);
    if (!ch || !table) return;
    int64_t rows = strand_csv_rows(table);
    if (rows <= 1) return;

    int64_t xidx = (x_col && x_col[0]) ? strand_csv_header(table, x_col) : -1;
    if (xidx >= 0) {
        for (int i = 0; i < ch->nlabels; i++) free(ch->labels[i]);
        free(ch->labels);
        ch->nlabels = (int)(rows - 1);
        ch->labels = (char **)calloc((size_t)ch->nlabels, sizeof(char *));
        for (int64_t r = 1; r < rows; r++) {
            ch->labels[r - 1] = v_strdup(strand_csv_at(table, r, xidx));
        }
    }

    char **ycols = NULL;
    int ny = split_csv_strings(y_cols_csv, &ycols);
    bool is_scatter = (v_strcasecmp(ch->kind, "scatter") == 0);

    for (int yi = 0; yi < ny; yi++) {
        int64_t yidx = strand_csv_header(table, ycols[yi]);
        if (yidx < 0) continue;
        ch->series = (VizSeries *)realloc(ch->series, (size_t)(ch->nseries + 1) * sizeof(VizSeries));
        VizSeries *s = &ch->series[ch->nseries++];
        memset(s, 0, sizeof(*s));
        s->name = v_strdup(ycols[yi]);
        s->count = (int)(rows - 1);
        s->ys = (double *)calloc((size_t)s->count, sizeof(double));
        if (is_scatter && xidx >= 0) {
            s->xs = (double *)calloc((size_t)s->count, sizeof(double));
            s->has_xs = true;
        }
        for (int64_t r = 1; r < rows; r++) {
            s->ys[r - 1] = strand_cell_number(strand_csv_at(table, r, yidx));
            if (s->has_xs) s->xs[r - 1] = strand_cell_number(strand_csv_at(table, r, xidx));
        }
    }
    for (int i = 0; i < ny; i++) free(ycols[i]);
    free(ycols);
}

void strand_viz_from_table_groups(void *p, const void *table, const char *group_col, const char *val_col) {
    VizChart *ch = as_chart(p);
    if (!ch || !table) return;
    int64_t rows = strand_csv_rows(table);
    int64_t gidx = strand_csv_header(table, group_col);
    int64_t vidx = strand_csv_header(table, val_col);
    if (rows <= 1 || gidx < 0 || vidx < 0) return;

    for (int64_t r = 1; r < rows; r++) {
        const char *gname = strand_csv_at(table, r, gidx);
        double val = strand_cell_number(strand_csv_at(table, r, vidx));
        if (!isfinite(val)) continue;
        int found = -1;
        for (int i = 0; i < ch->nseries; i++) {
            if (strcmp(ch->series[i].name, gname) == 0) { found = i; break; }
        }
        if (found < 0) {
            ch->series = (VizSeries *)realloc(ch->series, (size_t)(ch->nseries + 1) * sizeof(VizSeries));
            found = ch->nseries++;
            memset(&ch->series[found], 0, sizeof(VizSeries));
            ch->series[found].name = v_strdup(gname);
        }
        VizSeries *s = &ch->series[found];
        s->ys = (double *)realloc(s->ys, (size_t)(s->count + 1) * sizeof(double));
        s->ys[s->count++] = val;
    }
}

void strand_viz_from_table_matrix(void *p, const void *table, const char *row_col, const char *val_cols_csv) {
    VizChart *ch = as_chart(p);
    if (!ch || !table) return;
    int64_t rows = strand_csv_rows(table);
    int64_t ridx = (row_col && row_col[0]) ? strand_csv_header(table, row_col) : -1;
    if (rows <= 1) return;

    char **cols = NULL;
    int nc = split_csv_strings(val_cols_csv, &cols);
    for (int i = 0; i < ch->nlabels; i++) free(ch->labels[i]);
    free(ch->labels);
    ch->labels = cols;
    ch->nlabels = nc;

    for (int64_t r = 1; r < rows; r++) {
        const char *rlabel = (ridx >= 0) ? strand_csv_at(table, r, ridx) : "";
        ch->series = (VizSeries *)realloc(ch->series, (size_t)(ch->nseries + 1) * sizeof(VizSeries));
        VizSeries *s = &ch->series[ch->nseries++];
        memset(s, 0, sizeof(*s));
        s->name = v_strdup(rlabel);
        s->count = nc;
        s->ys = (double *)calloc((size_t)(nc > 0 ? nc : 1), sizeof(double));
        for (int c = 0; c < nc; c++) {
            int64_t ci = strand_csv_header(table, cols[c]);
            s->ys[c] = ci >= 0 ? strand_cell_number(strand_csv_at(table, r, ci)) : 0.0;
        }
    }
}

void strand_viz_from_table_ohlc(void *p, const void *table, const char *date_col,
                                const char *o_col, const char *h_col, const char *l_col, const char *c_col) {
    VizChart *ch = as_chart(p);
    if (!ch || !table) return;
    int64_t rows = strand_csv_rows(table);
    int64_t di = strand_csv_header(table, date_col);
    int64_t oi = strand_csv_header(table, o_col);
    int64_t hi = strand_csv_header(table, h_col);
    int64_t li = strand_csv_header(table, l_col);
    int64_t ci = strand_csv_header(table, c_col);
    if (rows <= 1 || oi < 0 || hi < 0 || li < 0 || ci < 0) return;

    for (int64_t r = 1; r < rows; r++) {
        const char *lbl = di >= 0 ? strand_csv_at(table, r, di) : "";
        strand_viz_add_ohlc(
            ch, lbl,
            strand_cell_number(strand_csv_at(table, r, oi)),
            strand_cell_number(strand_csv_at(table, r, hi)),
            strand_cell_number(strand_csv_at(table, r, li)),
            strand_cell_number(strand_csv_at(table, r, ci))
        );
    }
}

void strand_viz_free(void *p) {
    VizChart *ch = as_chart(p);
    if (!ch) return;
    free(ch->kind); free(ch->title); free(ch->x_label); free(ch->y_label); free(ch->palette);
    for (int i = 0; i < ch->nlabels; i++) free(ch->labels[i]);
    free(ch->labels);
    for (int i = 0; i < ch->nseries; i++) {
        free(ch->series[i].name); free(ch->series[i].xs); free(ch->series[i].ys);
    }
    free(ch->series);
    for (int i = 0; i < ch->nohlc; i++) free(ch->ohlc[i].label);
    free(ch->ohlc);
    ch->magic = 0;
    free(ch);
}

/* ============================================================================
 * Shared Plot Bounds & Dual SVG + PNG Renderer
 * ============================================================================ */

typedef struct {
    double x0, y0, pw, ph;
    double ymin, ymax;
    double xmin, xmax;
    int npts;
} PlotBox;

static void compute_plot_box(const VizChart *ch, PlotBox *pb) {
    bool has_legend = (ch->nseries > 1) || v_strcasecmp(ch->kind, "pie") == 0 || v_strcasecmp(ch->kind, "donut") == 0;
    double ml = v_strcasecmp(ch->kind, "heatmap") == 0 ? 96.0 : 72.0;
    double mr = v_strcasecmp(ch->kind, "heatmap") == 0 ? 78.0 : 28.0;
    double mt = ch->title[0] ? (has_legend ? 78.0 : 54.0) : (has_legend ? 50.0 : 26.0);
    double mb = ch->x_label[0] ? 64.0 : 46.0;
    pb->x0 = ml;
    pb->y0 = mt;
    pb->pw = ch->width - ml - mr;
    pb->ph = ch->height - mt - mb;
    if (pb->pw < 80) pb->pw = 80;
    if (pb->ph < 60) pb->ph = 60;

    pb->npts = ch->nlabels;
    for (int s = 0; s < ch->nseries; s++) {
        if (ch->series[s].count > pb->npts) pb->npts = ch->series[s].count;
    }

    double ymin = 1e300, ymax = -1e300;
    double xmin = 1e300, xmax = -1e300;
    if (v_strcasecmp(ch->kind, "candlestick") == 0) {
        pb->npts = ch->nohlc;
        for (int i = 0; i < ch->nohlc; i++) {
            if (ch->ohlc[i].l < ymin) ymin = ch->ohlc[i].l;
            if (ch->ohlc[i].h > ymax) ymax = ch->ohlc[i].h;
        }
    } else if (v_strcasecmp(ch->kind, "stacked_bar") == 0) {
        ymin = 0.0;
        ymax = 0.0;
        for (int i = 0; i < pb->npts; i++) {
            double pos_sum = 0.0, neg_sum = 0.0;
            for (int s = 0; s < ch->nseries; s++) {
                if (i < ch->series[s].count) {
                    double v = ch->series[s].ys[i];
                    if (v >= 0) pos_sum += v; else neg_sum += v;
                }
            }
            if (pos_sum > ymax) ymax = pos_sum;
            if (neg_sum < ymin) ymin = neg_sum;
        }
    } else {
        for (int s = 0; s < ch->nseries; s++) {
            for (int i = 0; i < ch->series[s].count; i++) {
                double y = ch->series[s].ys[i];
                if (y < ymin) ymin = y;
                if (y > ymax) ymax = y;
                double x = ch->series[s].has_xs ? ch->series[s].xs[i] : (double)i;
                if (x < xmin) xmin = x;
                if (x > xmax) xmax = x;
            }
        }
    }
    if (ymin > ymax) { ymin = 0.0; ymax = 1.0; }
    if (v_strcasecmp(ch->kind, "bar") == 0 || v_strcasecmp(ch->kind, "area") == 0 || v_strcasecmp(ch->kind, "stacked_bar") == 0) {
        if (ymin > 0.0) ymin = 0.0;
    }
    if (fabs(ymax - ymin) < 1e-9) { ymin -= 1.0; ymax += 1.0; }
    else {
        double pad = (ymax - ymin) * 0.08;
        if (ymin != 0.0) ymin = nice_bound(ymin - pad, false);
        ymax = nice_bound(ymax + pad, true);
    }
    if (xmin > xmax) { xmin = 0.0; xmax = 1.0; }
    if (fabs(xmax - xmin) < 1e-9) { xmin -= 1.0; xmax += 1.0; }
    pb->ymin = ymin; pb->ymax = ymax;
    pb->xmin = xmin; pb->xmax = xmax;
}

static void render_chart_dual(const VizChart *ch, VBuf *svg, VizCanvas *cv) {
    VizTheme th = get_theme(ch->dark);
    VizColor c_text = viz_hex_color(th.text, 255);
    VizColor c_muted = viz_hex_color(th.muted, 255);
    VizColor c_grid = viz_hex_color(th.grid, 255);
    VizColor c_axis = viz_hex_color(th.axis, 255);
    VizColor c_panel = viz_hex_color(th.panel, 255);

    PlotBox pb;
    compute_plot_box(ch, &pb);
    char buf[512];

    if (svg) {
        snprintf(buf, sizeof(buf),
            "<svg xmlns=\"http://www.w3.org/2000/svg\" class=\"strand-viz-svg\" width=\"%d\" height=\"%d\" viewBox=\"0 0 %d %d\">"
            "<rect width=\"%d\" height=\"%d\" rx=\"10\" fill=\"%s\"/>",
            ch->width, ch->height, ch->width, ch->height, ch->width, ch->height, th.bg);
        vb_str(svg, buf);
    }

    /* Title */
    if (ch->title[0]) {
        if (svg) {
            snprintf(buf, sizeof(buf),
                "<text x=\"%.1f\" y=\"28\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,-apple-system,sans-serif\" font-size=\"17\" font-weight=\"700\">",
                ch->width * 0.5, th.text);
            vb_str(svg, buf);
            vb_esc(svg, ch->title);
            vb_str(svg, "</text>");
        }
        if (cv) {
            int tw = viz_text_width(ch->title, 2);
            viz_draw_text(cv, (ch->width - tw) / 2, 12, ch->title, 2, c_text);
        }
    }

    bool is_pie = (v_strcasecmp(ch->kind, "pie") == 0 || v_strcasecmp(ch->kind, "donut") == 0);
    bool is_heat = (v_strcasecmp(ch->kind, "heatmap") == 0);
    bool is_hist = (v_strcasecmp(ch->kind, "hist") == 0);
    bool is_box = (v_strcasecmp(ch->kind, "box") == 0);
    bool is_violin = (v_strcasecmp(ch->kind, "violin") == 0);
    bool is_candle = (v_strcasecmp(ch->kind, "candlestick") == 0);
    bool is_scatter = (v_strcasecmp(ch->kind, "scatter") == 0);
    bool is_bar = (v_strcasecmp(ch->kind, "bar") == 0);
    bool is_stacked = (v_strcasecmp(ch->kind, "stacked_bar") == 0);
    bool is_area = (v_strcasecmp(ch->kind, "area") == 0);

    /* Legend for multi-series Cartesian charts */
    if (!is_pie && !is_heat && !is_box && !is_violin && !is_candle && !is_hist && ch->nseries > 1) {
        double lx = pb.x0;
        double ly = ch->title[0] ? 48.0 : 20.0;
        for (int s = 0; s < ch->nseries; s++) {
            const char *col = SERIES_COLORS[s % 10];
            if (svg) {
                snprintf(buf, sizeof(buf),
                    "<g class=\"sv-leg\" data-series=\"%d\" style=\"cursor:pointer\">"
                    "<rect x=\"%.1f\" y=\"%.1f\" width=\"12\" height=\"12\" rx=\"3\" fill=\"%s\"/>"
                    "<text x=\"%.1f\" y=\"%.1f\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"12\">",
                    s, lx, ly - 10.0, col, lx + 17.0, ly, th.text);
                vb_str(svg, buf);
                vb_esc(svg, ch->series[s].name);
                vb_str(svg, "</text></g>");
            }
            if (cv) {
                viz_fill_rect(cv, (int)lx, (int)(ly - 9), 10, 10, viz_hex_color(col, 255));
                viz_draw_text(cv, (int)(lx + 14), (int)(ly - 7), ch->series[s].name, 1, c_text);
            }
            lx += 34.0 + (double)strlen(ch->series[s].name) * 7.2;
        }
    }

    /* ================= PIE / DONUT ================= */
    if (is_pie) {
        if (ch->nseries == 0 || ch->series[0].count == 0) {
            if (svg) vb_str(svg, "</svg>");
            return;
        }
        const VizSeries *s0 = &ch->series[0];
        double total = 0.0;
        for (int i = 0; i < s0->count; i++) if (s0->ys[i] > 0) total += s0->ys[i];
        if (total <= 0) total = 1.0;

        double cx = ch->width * 0.38;
        double cy = ch->height * 0.54;
        double r_out = (ch->height * 0.34 < ch->width * 0.28) ? ch->height * 0.34 : ch->width * 0.28;
        double r_in = v_strcasecmp(ch->kind, "donut") == 0 ? r_out * 0.55 : 0.0;
        double angle = -M_PI * 0.5;

        if (svg) vb_str(svg, "<g class=\"sv-plot\">");
        for (int i = 0; i < s0->count; i++) {
            double v = s0->ys[i] > 0 ? s0->ys[i] : 0.0;
            double sweep = (v / total) * 2.0 * M_PI;
            double a1 = angle, a2 = angle + sweep;
            const char *col = SERIES_COLORS[i % 10];
            const char *lbl = (i < ch->nlabels) ? ch->labels[i] : "Slice";
            double pct = (v / total) * 100.0;

            if (svg && sweep > 1e-4) {
                int large = sweep > M_PI ? 1 : 0;
                double x1 = cx + r_out * cos(a1), y1 = cy + r_out * sin(a1);
                double x2 = cx + r_out * cos(a2), y2 = cy + r_out * sin(a2);
                snprintf(buf, sizeof(buf), "<path class=\"sv-item sv-s-%d\" data-tip=\"", i);
                vb_str(svg, buf);
                vb_esc(svg, lbl);
                snprintf(buf, sizeof(buf), ": %.2f (%.1f%%)\" fill=\"%s\" stroke=\"%s\" stroke-width=\"2\" d=\"", v, pct, col, th.bg);
                vb_str(svg, buf);
                if (r_in > 0.5) {
                    double ix1 = cx + r_in * cos(a2), iy1 = cy + r_in * sin(a2);
                    double ix2 = cx + r_in * cos(a1), iy2 = cy + r_in * sin(a1);
                    snprintf(buf, sizeof(buf),
                        "M %.2f %.2f A %.2f %.2f 0 %d 1 %.2f %.2f L %.2f %.2f A %.2f %.2f 0 %d 0 %.2f %.2f Z\"/>",
                        x1, y1, r_out, r_out, large, x2, y2, ix1, iy1, r_in, r_in, large, ix2, iy2);
                } else {
                    snprintf(buf, sizeof(buf),
                        "M %.2f %.2f L %.2f %.2f A %.2f %.2f 0 %d 1 %.2f %.2f Z\"/>",
                        cx, cy, x1, y1, r_out, r_out, large, x2, y2);
                }
                vb_str(svg, buf);
            }
            if (cv && sweep > 1e-4) {
                int steps = (int)ceil(sweep * 24.0);
                if (steps < 4) steps = 4;
                int npts = (r_in > 0.5) ? (steps + 1) * 2 : (steps + 2);
                double *px = (double *)malloc((size_t)npts * sizeof(double));
                double *py = (double *)malloc((size_t)npts * sizeof(double));
                int k = 0;
                if (r_in <= 0.5) { px[k] = cx; py[k] = cy; k++; }
                for (int t = 0; t <= steps; t++) {
                    double a = a1 + sweep * ((double)t / steps);
                    px[k] = cx + r_out * cos(a); py[k] = cy + r_out * sin(a); k++;
                }
                if (r_in > 0.5) {
                    for (int t = steps; t >= 0; t--) {
                        double a = a1 + sweep * ((double)t / steps);
                        px[k] = cx + r_in * cos(a); py[k] = cy + r_in * sin(a); k++;
                    }
                }
                viz_fill_poly(cv, px, py, k, viz_hex_color(col, 255));
                free(px); free(py);
            }

            /* Legend item on right */
            double lx = ch->width * 0.68;
            double ly = 72.0 + i * 24.0;
            char legtxt[128];
            snprintf(legtxt, sizeof(legtxt), "%s (%.1f%%)", lbl, pct);
            if (svg) {
                snprintf(buf, sizeof(buf),
                    "<g class=\"sv-leg\" data-series=\"%d\" style=\"cursor:pointer\">"
                    "<rect x=\"%.1f\" y=\"%.1f\" width=\"12\" height=\"12\" rx=\"3\" fill=\"%s\"/>"
                    "<text x=\"%.1f\" y=\"%.1f\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"12\">",
                    i, lx, ly - 10.0, col, lx + 18.0, ly, th.text);
                vb_str(svg, buf);
                vb_esc(svg, legtxt);
                vb_str(svg, "</text></g>");
            }
            if (cv) {
                viz_fill_rect(cv, (int)lx, (int)(ly - 9), 10, 10, viz_hex_color(col, 255));
                viz_draw_text(cv, (int)(lx + 15), (int)(ly - 7), legtxt, 1, c_text);
            }
            angle = a2;
        }
        if (svg) vb_str(svg, "</g></svg>");
        return;
    }

    /* ================= HEATMAP ================= */
    if (is_heat) {
        int nrows = ch->nseries;
        int ncols = ch->nlabels;
        for (int r = 0; r < nrows; r++) if (ch->series[r].count > ncols) ncols = ch->series[r].count;
        if (nrows <= 0 || ncols <= 0) { if (svg) vb_str(svg, "</svg>"); return; }

        double vmin = 1e300, vmax = -1e300;
        for (int r = 0; r < nrows; r++) {
            for (int c = 0; c < ch->series[r].count; c++) {
                double v = ch->series[r].ys[c];
                if (v < vmin) vmin = v;
                if (v > vmax) vmax = v;
            }
        }
        if (fabs(vmax - vmin) < 1e-9) vmax = vmin + 1.0;

        double cw = pb.pw / ncols;
        double rh = pb.ph / nrows;
        if (svg) vb_str(svg, "<g class=\"sv-plot\">");
        for (int r = 0; r < nrows; r++) {
            const char *rname = ch->series[r].name;
            double ry = pb.y0 + r * rh;
            if (svg) {
                snprintf(buf, sizeof(buf),
                    "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"end\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"11\">",
                    pb.x0 - 8.0, ry + rh * 0.5 + 4.0, th.muted);
                vb_str(svg, buf); vb_esc(svg, rname); vb_str(svg, "</text>");
            }
            if (cv) {
                int tw = viz_text_width(rname, 1);
                viz_draw_text(cv, (int)(pb.x0 - 8 - tw), (int)(ry + rh * 0.5 - 3), rname, 1, c_muted);
            }
            for (int c = 0; c < ncols; c++) {
                double val = c < ch->series[r].count ? ch->series[r].ys[c] : 0.0;
                double t = (val - vmin) / (vmax - vmin);
                VizColor col = heatmap_color(ch->palette, t);
                char hex[8]; color_to_hex(col, hex);
                double rx = pb.x0 + c * cw;
                double lum = 0.299 * col.r + 0.587 * col.g + 0.114 * col.b;
                const char *fg = lum > 140 ? "#0f172a" : "#ffffff";
                char vtxt[32]; fmt_tick_str(vtxt, sizeof(vtxt), val);
                const char *cname = c < ch->nlabels ? ch->labels[c] : "";

                if (svg) {
                    snprintf(buf, sizeof(buf), "<rect class=\"sv-item\" data-tip=\"");
                    vb_str(svg, buf); vb_esc(svg, rname); vb_str(svg, " x "); vb_esc(svg, cname);
                    snprintf(buf, sizeof(buf), ": %.2f\" x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" fill=\"%s\" stroke=\"%s\" stroke-width=\"1\"/>",
                        val, rx, ry, cw, rh, hex, th.bg);
                    vb_str(svg, buf);
                    if (cw >= 32 && rh >= 20) {
                        snprintf(buf, sizeof(buf),
                            "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"11\" pointer-events=\"none\">%s</text>",
                            rx + cw * 0.5, ry + rh * 0.5 + 4.0, fg, vtxt);
                        vb_str(svg, buf);
                    }
                }
                if (cv) {
                    viz_fill_rect(cv, (int)rx, (int)ry, (int)ceil(cw), (int)ceil(rh), col);
                    if (cw >= 28 && rh >= 14) {
                        int tw = viz_text_width(vtxt, 1);
                        viz_draw_text(cv, (int)(rx + (cw - tw) * 0.5), (int)(ry + rh * 0.5 - 3), vtxt, 1, viz_hex_color(fg, 255));
                    }
                }
            }
        }
        /* Column labels */
        for (int c = 0; c < ncols; c++) {
            const char *cname = c < ch->nlabels ? ch->labels[c] : "";
            double cx = pb.x0 + (c + 0.5) * cw;
            if (svg) {
                snprintf(buf, sizeof(buf),
                    "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"11\">",
                    cx, pb.y0 + pb.ph + 18.0, th.muted);
                vb_str(svg, buf); vb_esc(svg, cname); vb_str(svg, "</text>");
            }
            if (cv) {
                int tw = viz_text_width(cname, 1);
                viz_draw_text(cv, (int)(cx - tw * 0.5), (int)(pb.y0 + pb.ph + 8), cname, 1, c_muted);
            }
        }
        /* Colorbar on right */
        double cbx = pb.x0 + pb.pw + 16.0;
        int steps = 24;
        for (int i = 0; i < steps; i++) {
            double t = 1.0 - (double)i / (steps - 1);
            VizColor col = heatmap_color(ch->palette, t);
            char hex[8]; color_to_hex(col, hex);
            double sy = pb.y0 + (pb.ph * i) / steps;
            double sh = pb.ph / steps + 1.0;
            if (svg) {
                snprintf(buf, sizeof(buf), "<rect x=\"%.1f\" y=\"%.1f\" width=\"14\" height=\"%.1f\" fill=\"%s\"/>", cbx, sy, sh, hex);
                vb_str(svg, buf);
            }
            if (cv) viz_fill_rect(cv, (int)cbx, (int)sy, 14, (int)ceil(sh), col);
        }
        char t_hi[32], t_lo[32];
        fmt_tick_str(t_hi, sizeof(t_hi), vmax);
        fmt_tick_str(t_lo, sizeof(t_lo), vmin);
        if (svg) {
            snprintf(buf, sizeof(buf),
                "<text x=\"%.1f\" y=\"%.1f\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"10\">%s</text>"
                "<text x=\"%.1f\" y=\"%.1f\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"10\">%s</text></g></svg>",
                cbx + 18.0, pb.y0 + 10.0, th.muted, t_hi, cbx + 18.0, pb.y0 + pb.ph, th.muted, t_lo);
            vb_str(svg, buf);
        }
        if (cv) {
            viz_draw_text(cv, (int)(cbx + 18), (int)pb.y0, t_hi, 1, c_muted);
            viz_draw_text(cv, (int)(cbx + 18), (int)(pb.y0 + pb.ph - 7), t_lo, 1, c_muted);
        }
        return;
    }

    /* ================= HISTOGRAM PRECOMPUTE ================= */
    int hist_bins = 0;
    double *hist_counts = NULL;
    double hist_min = 0, hist_max = 1;
    if (is_hist && ch->nseries > 0 && ch->series[0].count > 0) {
        const VizSeries *s0 = &ch->series[0];
        hist_min = s0->ys[0]; hist_max = s0->ys[0];
        for (int i = 1; i < s0->count; i++) {
            if (s0->ys[i] < hist_min) hist_min = s0->ys[i];
            if (s0->ys[i] > hist_max) hist_max = s0->ys[i];
        }
        if (fabs(hist_max - hist_min) < 1e-9) { hist_min -= 0.5; hist_max += 0.5; }
        hist_bins = ch->bins > 1 ? ch->bins : (int)ceil(log2((double)s0->count) + 1.0);
        if (hist_bins < 4) hist_bins = 4;
        if (hist_bins > 40) hist_bins = 40;
        hist_counts = (double *)calloc((size_t)hist_bins, sizeof(double));
        double bw = (hist_max - hist_min) / hist_bins;
        for (int i = 0; i < s0->count; i++) {
            int bi = (int)floor((s0->ys[i] - hist_min) / bw);
            if (bi < 0) bi = 0;
            if (bi >= hist_bins) bi = hist_bins - 1;
            hist_counts[bi] += 1.0;
        }
        pb.ymin = 0.0;
        double hmax = 1.0;
        for (int i = 0; i < hist_bins; i++) if (hist_counts[i] > hmax) hmax = hist_counts[i];
        pb.ymax = nice_bound(hmax * 1.1, true);
    }

    /* ================= CARTESIAN PANEL, GRIDLINES & AXES ================= */
    if (svg) {
        snprintf(buf, sizeof(buf),
            "<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" fill=\"%s\" stroke=\"%s\" stroke-width=\"1\"/>",
            pb.x0, pb.y0, pb.pw, pb.ph, th.panel, th.grid);
        vb_str(svg, buf);
    }
    if (cv) {
        viz_fill_rect(cv, (int)pb.x0, (int)pb.y0, (int)pb.pw, (int)pb.ph, c_panel);
        viz_stroke_rect(cv, (int)pb.x0, (int)pb.y0, (int)pb.pw, (int)pb.ph, 1, c_grid);
    }

    int yticks = 5;
    for (int t = 0; t <= yticks; t++) {
        double frac = (double)t / yticks;
        double val = pb.ymin + (pb.ymax - pb.ymin) * (1.0 - frac);
        double gy = pb.y0 + pb.ph * frac;
        char lbl[32]; fmt_tick_str(lbl, sizeof(lbl), val);
        if (svg) {
            snprintf(buf, sizeof(buf),
                "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"1\" stroke-dasharray=\"3,3\"/>"
                "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"end\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"11\">%s</text>",
                pb.x0, gy, pb.x0 + pb.pw, gy, th.grid, pb.x0 - 8.0, gy + 4.0, th.muted, lbl);
            vb_str(svg, buf);
        }
        if (cv) {
            viz_draw_line(cv, pb.x0, gy, pb.x0 + pb.pw, gy, 1.0, c_grid);
            int tw = viz_text_width(lbl, 1);
            viz_draw_text(cv, (int)(pb.x0 - 8 - tw), (int)(gy - 3), lbl, 1, c_muted);
        }
    }

    /* Axis titles */
    if (ch->x_label[0]) {
        if (svg) {
            snprintf(buf, sizeof(buf),
                "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"12\" font-weight=\"600\">",
                pb.x0 + pb.pw * 0.5, (double)ch->height - 10.0, th.muted);
            vb_str(svg, buf); vb_esc(svg, ch->x_label); vb_str(svg, "</text>");
        }
        if (cv) {
            int tw = viz_text_width(ch->x_label, 1);
            viz_draw_text(cv, (int)(pb.x0 + (pb.pw - tw) * 0.5), ch->height - 14, ch->x_label, 1, c_muted);
        }
    }
    if (ch->y_label[0] && svg) {
        snprintf(buf, sizeof(buf),
            "<text x=\"18\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"12\" font-weight=\"600\" transform=\"rotate(-90 18 %.1f)\">",
            pb.y0 + pb.ph * 0.5, th.muted, pb.y0 + pb.ph * 0.5);
        vb_str(svg, buf); vb_esc(svg, ch->y_label); vb_str(svg, "</text>");
    }

    /* Helper lambda-like macros for coordinate mapping */
    #define MAP_Y(v) (pb.y0 + pb.ph - (((v) - pb.ymin) / (pb.ymax - pb.ymin)) * pb.ph)

    if (svg) vb_str(svg, "<g class=\"sv-plot\">");

    /* ================= HISTOGRAM ================= */
    if (is_hist && hist_counts) {
        double bw = pb.pw / hist_bins;
        double span = (hist_max - hist_min) / hist_bins;
        const char *col = SERIES_COLORS[0];
        VizColor vc = viz_hex_color(col, 220);
        for (int i = 0; i < hist_bins; i++) {
            double x = pb.x0 + i * bw + 2.0;
            double w = bw - 4.0; if (w < 2.0) w = 2.0;
            double y = MAP_Y(hist_counts[i]);
            double h = (pb.y0 + pb.ph) - y;
            double lo = hist_min + i * span, hi = lo + span;
            if (svg) {
                snprintf(buf, sizeof(buf),
                    "<rect class=\"sv-item sv-s-0\" data-tip=\"[%.2f, %.2f): %.0f\" x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" rx=\"2\" fill=\"%s\" fill-opacity=\"0.85\"/>",
                    lo, hi, hist_counts[i], x, y, w, h, col);
                vb_str(svg, buf);
            }
            if (cv) viz_fill_rect(cv, (int)x, (int)y, (int)ceil(w), (int)ceil(h), vc);
            if (i == 0 || i == hist_bins - 1 || (hist_bins <= 8) || (i % ((hist_bins + 4) / 5) == 0)) {
                char xl[24]; fmt_tick_str(xl, sizeof(xl), lo);
                if (svg) {
                    snprintf(buf, sizeof(buf), "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"10\">%s</text>",
                        x + w * 0.5, pb.y0 + pb.ph + 16.0, th.muted, xl);
                    vb_str(svg, buf);
                }
                if (cv) viz_draw_text(cv, (int)(x + w * 0.5 - viz_text_width(xl, 1) * 0.5), (int)(pb.y0 + pb.ph + 8), xl, 1, c_muted);
            }
        }
        free(hist_counts);
    }
    /* ================= BOX & VIOLIN ================= */
    else if ((is_box || is_violin) && ch->nseries > 0) {
        double slot = pb.pw / ch->nseries;
        for (int s = 0; s < ch->nseries; s++) {
            const VizSeries *gs = &ch->series[s];
            if (gs->count <= 0) continue;
            BoxStats st = compute_box_stats(gs->ys, gs->count);
            double cx = pb.x0 + (s + 0.5) * slot;
            double bw = slot * 0.42; if (bw > 64.0) bw = 64.0;
            const char *col = SERIES_COLORS[s % 10];
            VizColor vc_fill = viz_hex_color(col, 140);
            VizColor vc_stroke = viz_hex_color(col, 255);

            if (is_violin && gs->count >= 2) {
                /* Gaussian KDE mirrored density curve */
                double mean = 0.0;
                for (int i = 0; i < gs->count; i++) mean += gs->ys[i];
                mean /= gs->count;
                double var = 0.0;
                for (int i = 0; i < gs->count; i++) { double d = gs->ys[i] - mean; var += d * d; }
                double sd = sqrt(var / gs->count);
                double h = 1.06 * (sd > 1e-6 ? sd : (st.maxv - st.minv + 1.0) * 0.2) * pow((double)gs->count, -0.2);
                if (h < 1e-6) h = 1.0;

                const int K = 28;
                double ys_k[28], dens[28], max_d = 1e-12;
                double lo = st.minv, hi = st.maxv;
                if (fabs(hi - lo) < 1e-9) { lo -= 0.5; hi += 0.5; }
                for (int k = 0; k < K; k++) {
                    double yv = lo + (hi - lo) * ((double)k / (K - 1));
                    ys_k[k] = yv;
                    double sum = 0.0;
                    for (int i = 0; i < gs->count; i++) {
                        double u = (yv - gs->ys[i]) / h;
                        sum += exp(-0.5 * u * u);
                    }
                    dens[k] = sum / (gs->count * h * sqrt(2.0 * M_PI));
                    if (dens[k] > max_d) max_d = dens[k];
                }
                double max_hw = slot * 0.38; if (max_hw > 54.0) max_hw = 54.0;
                double pxs[56], pys[56];
                for (int k = 0; k < K; k++) {
                    double hw = (dens[k] / max_d) * max_hw;
                    pxs[k] = cx + hw;
                    pys[k] = MAP_Y(ys_k[k]);
                    pxs[2 * K - 1 - k] = cx - hw;
                    pys[2 * K - 1 - k] = MAP_Y(ys_k[k]);
                }
                if (svg) {
                    vb_str(svg, "<polygon class=\"sv-item\" data-tip=\"");
                    vb_esc(svg, gs->name);
                    snprintf(buf, sizeof(buf), " (n=%d) Med=%.2f IQR=[%.2f, %.2f]\" fill=\"%s\" fill-opacity=\"0.35\" stroke=\"%s\" stroke-width=\"2\" points=\"",
                        gs->count, st.med, st.q1, st.q3, col, col);
                    vb_str(svg, buf);
                    for (int k = 0; k < 2 * K; k++) {
                        snprintf(buf, sizeof(buf), "%.1f,%.1f ", pxs[k], pys[k]);
                        vb_str(svg, buf);
                    }
                    vb_str(svg, "\"/>");
                }
                if (cv) {
                    viz_fill_poly(cv, pxs, pys, 2 * K, viz_hex_color(col, 110));
                    for (int k = 0; k < 2 * K; k++) {
                        int nk = (k + 1) % (2 * K);
                        viz_draw_line(cv, pxs[k], pys[k], pxs[nk], pys[nk], 1.6, vc_stroke);
                    }
                }
                bw = 10.0; /* inner IQR bar inside violin */
            }

            double y_wlo = MAP_Y(st.wlo), y_whi = MAP_Y(st.whi);
            double y_q1 = MAP_Y(st.q1), y_q3 = MAP_Y(st.q3), y_med = MAP_Y(st.med);
            if (svg) {
                snprintf(buf, sizeof(buf),
                    "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"2\"/>"
                    "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"2\"/>"
                    "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"2\"/>",
                    cx, y_whi, cx, y_wlo, col,
                    cx - bw * 0.35, y_whi, cx + bw * 0.35, y_whi, col,
                    cx - bw * 0.35, y_wlo, cx + bw * 0.35, y_wlo, col);
                vb_str(svg, buf);
                vb_str(svg, "<rect class=\"sv-item\" data-tip=\"");
                vb_esc(svg, gs->name);
                snprintf(buf, sizeof(buf), ": Q1=%.2f Med=%.2f Q3=%.2f\" x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" rx=\"3\" fill=\"%s\" fill-opacity=\"0.55\" stroke=\"%s\" stroke-width=\"2\"/>"
                    "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"3\"/>",
                    st.q1, st.med, st.q3, cx - bw * 0.5, y_q3, bw, (y_q1 - y_q3 > 2.0 ? y_q1 - y_q3 : 2.0), col, col,
                    cx - bw * 0.5, y_med, cx + bw * 0.5, y_med, th.text);
                vb_str(svg, buf);
            }
            if (cv) {
                viz_draw_line(cv, cx, y_whi, cx, y_wlo, 2.0, vc_stroke);
                viz_draw_line(cv, cx - bw * 0.35, y_whi, cx + bw * 0.35, y_whi, 2.0, vc_stroke);
                viz_draw_line(cv, cx - bw * 0.35, y_wlo, cx + bw * 0.35, y_wlo, 2.0, vc_stroke);
                int bh = (int)ceil(y_q1 - y_q3); if (bh < 2) bh = 2;
                viz_fill_rect(cv, (int)(cx - bw * 0.5), (int)y_q3, (int)ceil(bw), bh, vc_fill);
                viz_stroke_rect(cv, (int)(cx - bw * 0.5), (int)y_q3, (int)ceil(bw), bh, 2, vc_stroke);
                viz_draw_line(cv, cx - bw * 0.5, y_med, cx + bw * 0.5, y_med, 2.5, c_text);
            }
            /* Outliers */
            if (is_box) {
                for (int i = 0; i < gs->count; i++) {
                    if (gs->ys[i] < st.wlo || gs->ys[i] > st.whi) {
                        double oy = MAP_Y(gs->ys[i]);
                        if (svg) {
                            snprintf(buf, sizeof(buf), "<circle class=\"sv-item\" data-tip=\"Outlier: %.2f\" cx=\"%.1f\" cy=\"%.1f\" r=\"3.5\" fill=\"%s\"/>", gs->ys[i], cx, oy, col);
                            vb_str(svg, buf);
                        }
                        if (cv) viz_fill_circle(cv, cx, oy, 3.5, vc_stroke);
                    }
                }
            }
            /* Group X label */
            if (svg) {
                snprintf(buf, sizeof(buf), "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"11\">",
                    cx, pb.y0 + pb.ph + 18.0, th.muted);
                vb_str(svg, buf); vb_esc(svg, gs->name); vb_str(svg, "</text>");
            }
            if (cv) viz_draw_text(cv, (int)(cx - viz_text_width(gs->name, 1) * 0.5), (int)(pb.y0 + pb.ph + 8), gs->name, 1, c_muted);
        }
    }
    /* ================= CANDLESTICK (OHLC) ================= */
    else if (is_candle && ch->nohlc > 0) {
        double slot = pb.pw / ch->nohlc;
        double bw = slot * 0.58; if (bw > 28.0) bw = 28.0; if (bw < 3.0) bw = 3.0;
        int label_step = ch->nohlc > 10 ? (ch->nohlc + 7) / 8 : 1;
        for (int i = 0; i < ch->nohlc; i++) {
            const VizOhlc *o = &ch->ohlc[i];
            bool bull = (o->c >= o->o);
            const char *col = bull ? "#10b981" : "#ef4444";
            VizColor vc = viz_hex_color(col, 255);
            double cx = pb.x0 + (i + 0.5) * slot;
            double yh = MAP_Y(o->h), yl = MAP_Y(o->l);
            double yo = MAP_Y(o->o), yc = MAP_Y(o->c);
            double top = yo < yc ? yo : yc;
            double bh = fabs(yc - yo); if (bh < 2.0) bh = 2.0;

            if (svg) {
                snprintf(buf, sizeof(buf), "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"1.8\"/>", cx, yh, cx, yl, col);
                vb_str(svg, buf);
                vb_str(svg, "<rect class=\"sv-item\" data-tip=\"");
                vb_esc(svg, o->label);
                snprintf(buf, sizeof(buf), " O:%.2f H:%.2f L:%.2f C:%.2f\" x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" rx=\"1\" fill=\"%s\"/>",
                    o->o, o->h, o->l, o->c, cx - bw * 0.5, top, bw, bh, col);
                vb_str(svg, buf);
            }
            if (cv) {
                viz_draw_line(cv, cx, yh, cx, yl, 1.8, vc);
                viz_fill_rect(cv, (int)(cx - bw * 0.5), (int)top, (int)ceil(bw), (int)ceil(bh), vc);
            }
            if (i % label_step == 0 || i == ch->nohlc - 1) {
                if (svg) {
                    snprintf(buf, sizeof(buf), "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"10\">",
                        cx, pb.y0 + pb.ph + 16.0, th.muted);
                    vb_str(svg, buf); vb_esc(svg, o->label); vb_str(svg, "</text>");
                }
                if (cv) viz_draw_text(cv, (int)(cx - viz_text_width(o->label, 1) * 0.5), (int)(pb.y0 + pb.ph + 8), o->label, 1, c_muted);
            }
        }
    }
    /* ================= SCATTER ================= */
    else if (is_scatter && ch->nseries > 0) {
        int xticks = 5;
        for (int t = 0; t <= xticks; t++) {
            double frac = (double)t / xticks;
            double val = pb.xmin + (pb.xmax - pb.xmin) * frac;
            double gx = pb.x0 + pb.pw * frac;
            char xl[24]; fmt_tick_str(xl, sizeof(xl), val);
            if (svg) {
                snprintf(buf, sizeof(buf), "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"10\">%s</text>",
                    gx, pb.y0 + pb.ph + 16.0, th.muted, xl);
                vb_str(svg, buf);
            }
            if (cv) viz_draw_text(cv, (int)(gx - viz_text_width(xl, 1) * 0.5), (int)(pb.y0 + pb.ph + 8), xl, 1, c_muted);
        }
        for (int s = 0; s < ch->nseries; s++) {
            const VizSeries *gs = &ch->series[s];
            const char *col = SERIES_COLORS[s % 10];
            VizColor vc = viz_hex_color(col, 210);
            for (int i = 0; i < gs->count; i++) {
                double xv = gs->has_xs ? gs->xs[i] : (double)i;
                double yv = gs->ys[i];
                double px = pb.x0 + ((xv - pb.xmin) / (pb.xmax - pb.xmin)) * pb.pw;
                double py = MAP_Y(yv);
                if (svg) {
                    snprintf(buf, sizeof(buf), "<circle class=\"sv-item sv-s-%d\" data-tip=\"", s);
                    vb_str(svg, buf); vb_esc(svg, gs->name);
                    snprintf(buf, sizeof(buf), " (%.2f, %.2f)\" cx=\"%.1f\" cy=\"%.1f\" r=\"5\" fill=\"%s\" fill-opacity=\"0.82\"/>", xv, yv, px, py, col);
                    vb_str(svg, buf);
                }
                if (cv) viz_fill_circle(cv, px, py, 4.5, vc);
            }
        }
    }
    /* ================= GROUPED BAR & STACKED BAR ================= */
    else if ((is_bar || is_stacked) && ch->nseries > 0 && pb.npts > 0) {
        double slot = pb.pw / pb.npts;
        double yzero = MAP_Y(0.0);
        if (yzero < pb.y0) yzero = pb.y0;
        if (yzero > pb.y0 + pb.ph) yzero = pb.y0 + pb.ph;
        int label_step = pb.npts > 12 ? (pb.npts + 9) / 10 : 1;

        for (int i = 0; i < pb.npts; i++) {
            const char *xl = (i < ch->nlabels) ? ch->labels[i] : "";
            double gx0 = pb.x0 + i * slot;
            double pos_base = 0.0, neg_base = 0.0;

            for (int s = 0; s < ch->nseries; s++) {
                if (i >= ch->series[s].count) continue;
                double v = ch->series[s].ys[i];
                const char *col = SERIES_COLORS[s % 10];
                VizColor vc = viz_hex_color(col, 235);
                double bx, bw, by, bh;
                if (is_stacked) {
                    bw = slot * 0.64;
                    bx = gx0 + (slot - bw) * 0.5;
                    double v0 = v >= 0 ? pos_base : neg_base;
                    double v1 = v0 + v;
                    if (v >= 0) pos_base = v1; else neg_base = v1;
                    double y0 = MAP_Y(v0), y1 = MAP_Y(v1);
                    by = y1 < y0 ? y1 : y0;
                    bh = fabs(y0 - y1);
                } else {
                    double gw = slot * 0.78;
                    bw = (gw / ch->nseries) - 2.0; if (bw < 2.0) bw = 2.0;
                    bx = gx0 + (slot - gw) * 0.5 + s * (gw / ch->nseries) + 1.0;
                    double yv = MAP_Y(v);
                    by = yv < yzero ? yv : yzero;
                    bh = fabs(yzero - yv);
                }
                if (bh < 1.0) bh = 1.0;
                if (svg) {
                    snprintf(buf, sizeof(buf), "<rect class=\"sv-item sv-s-%d\" data-tip=\"", s);
                    vb_str(svg, buf); vb_esc(svg, ch->series[s].name);
                    if (xl[0]) { vb_str(svg, " ("); vb_esc(svg, xl); vb_str(svg, ")"); }
                    snprintf(buf, sizeof(buf), ": %.2f\" x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" rx=\"2\" fill=\"%s\"/>", v, bx, by, bw, bh, col);
                    vb_str(svg, buf);
                }
                if (cv) viz_fill_rect(cv, (int)bx, (int)by, (int)ceil(bw), (int)ceil(bh), vc);
            }
            if (xl[0] && (i % label_step == 0 || i == pb.npts - 1)) {
                double cx = gx0 + slot * 0.5;
                if (svg) {
                    snprintf(buf, sizeof(buf), "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"11\">",
                        cx, pb.y0 + pb.ph + 18.0, th.muted);
                    vb_str(svg, buf); vb_esc(svg, xl); vb_str(svg, "</text>");
                }
                if (cv) viz_draw_text(cv, (int)(cx - viz_text_width(xl, 1) * 0.5), (int)(pb.y0 + pb.ph + 8), xl, 1, c_muted);
            }
        }
    }
    /* ================= MULTI-SERIES LINE & AREA ================= */
    else if (ch->nseries > 0 && pb.npts > 0) {
        double base_y = MAP_Y(pb.ymin > 0 ? pb.ymin : 0.0);
        if (base_y > pb.y0 + pb.ph) base_y = pb.y0 + pb.ph;
        int label_step = pb.npts > 12 ? (pb.npts + 9) / 10 : 1;

        for (int i = 0; i < pb.npts; i++) {
            const char *xl = (i < ch->nlabels) ? ch->labels[i] : "";
            if (!xl[0] || (i % label_step != 0 && i != pb.npts - 1)) continue;
            double px = pb.npts == 1 ? (pb.x0 + pb.pw * 0.5) : (pb.x0 + (pb.pw * i) / (pb.npts - 1));
            if (svg) {
                snprintf(buf, sizeof(buf), "<text x=\"%.1f\" y=\"%.1f\" text-anchor=\"middle\" fill=\"%s\" font-family=\"system-ui,sans-serif\" font-size=\"11\">",
                    px, pb.y0 + pb.ph + 18.0, th.muted);
                vb_str(svg, buf); vb_esc(svg, xl); vb_str(svg, "</text>");
            }
            if (cv) viz_draw_text(cv, (int)(px - viz_text_width(xl, 1) * 0.5), (int)(pb.y0 + pb.ph + 8), xl, 1, c_muted);
        }

        for (int s = 0; s < ch->nseries; s++) {
            const VizSeries *gs = &ch->series[s];
            if (gs->count <= 0) continue;
            const char *col = SERIES_COLORS[s % 10];
            VizColor vc_line = viz_hex_color(col, 255);
            VizColor vc_area = viz_hex_color(col, 65);
            int n = gs->count;
            double *pxs = (double *)malloc((size_t)(n + 2) * sizeof(double));
            double *pys = (double *)malloc((size_t)(n + 2) * sizeof(double));
            for (int i = 0; i < n; i++) {
                pxs[i] = pb.npts == 1 ? (pb.x0 + pb.pw * 0.5) : (pb.x0 + (pb.pw * i) / (pb.npts - 1));
                pys[i] = MAP_Y(gs->ys[i]);
            }

            if (is_area && n >= 2) {
                pxs[n] = pxs[n - 1]; pys[n] = base_y;
                pxs[n + 1] = pxs[0]; pys[n + 1] = base_y;
                if (svg) {
                    snprintf(buf, sizeof(buf), "<polygon class=\"sv-s-%d\" fill=\"%s\" fill-opacity=\"0.24\" points=\"", s, col);
                    vb_str(svg, buf);
                    for (int i = 0; i < n + 2; i++) {
                        snprintf(buf, sizeof(buf), "%.1f,%.1f ", pxs[i], pys[i]);
                        vb_str(svg, buf);
                    }
                    vb_str(svg, "\"/>");
                }
                if (cv) viz_fill_poly(cv, pxs, pys, n + 2, vc_area);
            }

            if (svg && n >= 2) {
                snprintf(buf, sizeof(buf), "<polyline class=\"sv-s-%d\" fill=\"none\" stroke=\"%s\" stroke-width=\"2.6\" stroke-linejoin=\"round\" stroke-linecap=\"round\" points=\"", s, col);
                vb_str(svg, buf);
                for (int i = 0; i < n; i++) {
                    snprintf(buf, sizeof(buf), "%.1f,%.1f ", pxs[i], pys[i]);
                    vb_str(svg, buf);
                }
                vb_str(svg, "\"/>");
            }
            if (cv) {
                for (int i = 0; i + 1 < n; i++) {
                    viz_draw_line(cv, pxs[i], pys[i], pxs[i + 1], pys[i + 1], 2.4, vc_line);
                }
            }
            for (int i = 0; i < n; i++) {
                const char *xl = (i < ch->nlabels) ? ch->labels[i] : "";
                if (svg) {
                    snprintf(buf, sizeof(buf), "<circle class=\"sv-item sv-s-%d\" data-tip=\"", s);
                    vb_str(svg, buf); vb_esc(svg, gs->name);
                    if (xl[0]) { vb_str(svg, " ("); vb_esc(svg, xl); vb_str(svg, ")"); }
                    snprintf(buf, sizeof(buf), ": %.2f\" cx=\"%.1f\" cy=\"%.1f\" r=\"4\" fill=\"%s\" stroke=\"%s\" stroke-width=\"1.5\"/>",
                        gs->ys[i], pxs[i], pys[i], col, th.bg);
                    vb_str(svg, buf);
                }
                if (cv) viz_fill_circle(cv, pxs[i], pys[i], 3.5, vc_line);
            }
            free(pxs); free(pys);
        }
    }

    /* Crisp bottom/left axes */
    if (svg) {
        snprintf(buf, sizeof(buf),
            "</g><line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"1.2\"/>"
            "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"1.2\"/></svg>",
            pb.x0, pb.y0 + pb.ph, pb.x0 + pb.pw, pb.y0 + pb.ph, th.axis,
            pb.x0, pb.y0, pb.x0, pb.y0 + pb.ph, th.axis);
        vb_str(svg, buf);
    }
    if (cv) {
        viz_draw_line(cv, pb.x0, pb.y0 + pb.ph, pb.x0 + pb.pw, pb.y0 + pb.ph, 1.4, c_axis);
        viz_draw_line(cv, pb.x0, pb.y0, pb.x0, pb.y0 + pb.ph, 1.4, c_axis);
    }
    #undef MAP_Y
}

/* ============================================================================
 * Public Chart Export APIs (SVG, Interactive HTML, Native PNG)
 * ============================================================================ */

char *strand_viz_svg(const void *p) {
    VizChart *ch = as_chart(p);
    if (!ch) return v_text_new("", 0);
    VBuf svg = {0};
    render_chart_dual(ch, &svg, NULL);
    char *res = v_text_new(svg.data ? svg.data : "", (int64_t)svg.len);
    vb_free(&svg);
    return res;
}

uint8_t *strand_viz_chart_png_bytes(const void *p, size_t *out_len) {
    if (out_len) *out_len = 0;
    VizChart *ch = as_chart(p);
    if (!ch) return NULL;
    VizTheme th = get_theme(ch->dark);
    VizCanvas *cv = viz_canvas_new(ch->width, ch->height, viz_hex_color(th.bg, 255));
    if (!cv) return NULL;
    render_chart_dual(ch, NULL, cv);
    uint8_t *png = viz_encode_png(cv, out_len);
    viz_canvas_free(cv);
    return png;
}

bool strand_viz_save_png(const void *p, const char *path) {
    if (!path || !path[0]) return false;
    size_t len = 0;
    uint8_t *bytes = strand_viz_chart_png_bytes(p, &len);
    if (!bytes || len == 0) { free(bytes); return false; }
    FILE *f = fopen(path, "wb");
    if (!f) { free(bytes); return false; }
    size_t w = fwrite(bytes, 1, len, f);
    fclose(f);
    free(bytes);
    return w == len;
}

bool strand_viz_save_svg(const void *p, const char *path) {
    if (!path || !path[0]) return false;
    char *s = strand_viz_svg(p);
    bool ok = s ? (strand_write_text(path, s) >= 0) : false;
    strand_data_free(s);
    return ok;
}

static const char *INTERACTIVE_JS =
"<script>(function(){"
"if(window.__strandVizInit)return;window.__strandVizInit=true;"
"const tip=document.createElement('div');"
"tip.style.cssText='position:fixed;pointer-events:none;z-index:9999;background:#0f172a;color:#f8fafc;padding:6px 10px;border-radius:6px;font:12px/1.4 system-ui,sans-serif;box-shadow:0 4px 14px rgba(0,0,0,.35);border:1px solid #334155;display:none';"
"document.body.appendChild(tip);"
"document.addEventListener('mousemove',e=>{"
"  const el=e.target.closest&&e.target.closest('.sv-item');"
"  if(el&&el.dataset.tip){tip.textContent=el.dataset.tip;tip.style.display='block';tip.style.left=(e.clientX+12)+'px';tip.style.top=(e.clientY-28)+'px';}"
"  else{tip.style.display='none';}"
"});"
"document.querySelectorAll('.sv-card').forEach(card=>{"
"  const svg=card.querySelector('svg');if(!svg)return;"
"  const baseVB=(svg.getAttribute('viewBox')||'0 0 800 440').split(' ').map(Number);"
"  let vb=baseVB.slice(),drag=null;"
"  const setVB=()=>svg.setAttribute('viewBox',vb.map(n=>n.toFixed(1)).join(' '));"
"  svg.addEventListener('wheel',e=>{"
"    e.preventDefault();const f=e.deltaY>0?1.15:0.87;"
"    const r=svg.getBoundingClientRect();const mx=(e.clientX-r.left)/r.width,my=(e.clientY-r.top)/r.height;"
"    const nw=Math.min(baseVB[2]*2,Math.max(baseVB[2]*0.2,vb[2]*f));"
"    const nh=Math.min(baseVB[3]*2,Math.max(baseVB[3]*0.2,vb[3]*f));"
"    vb[0]+=(vb[2]-nw)*mx;vb[1]+=(vb[3]-nh)*my;vb[2]=nw;vb[3]=nh;setVB();"
"  },{passive:false});"
"  svg.addEventListener('mousedown',e=>{drag={x:e.clientX,y:e.clientY,vb:vb.slice()};});"
"  window.addEventListener('mousemove',e=>{if(!drag)return;const r=svg.getBoundingClientRect();vb[0]=drag.vb[0]-(e.clientX-drag.x)/r.width*drag.vb[2];vb[1]=drag.vb[1]-(e.clientY-drag.y)/r.height*drag.vb[3];setVB();});"
"  window.addEventListener('mouseup',()=>{drag=null;});"
"  card.querySelectorAll('.sv-leg').forEach(leg=>{"
"    leg.addEventListener('click',()=>{"
"      const idx=leg.dataset.series;const off=leg.classList.toggle('sv-off');leg.style.opacity=off?'0.35':'1';"
"      svg.querySelectorAll('.sv-s-'+idx).forEach(n=>{n.style.display=off?'none':'';});"
"    });"
"  });"
"  const rst=card.querySelector('.sv-reset');if(rst)rst.onclick=()=>{vb=baseVB.slice();setVB();};"
"  const dlSvg=card.querySelector('.sv-dl-svg');if(dlSvg)dlSvg.onclick=()=>{"
"    const b=new Blob([svg.outerHTML],{type:'image/svg+xml'});const a=document.createElement('a');a.href=URL.createObjectURL(b);a.download='chart.svg';a.click();"
"  };"
"});"
"})();</script>";

char *strand_viz_embed_html(const void *p) {
    VizChart *ch = as_chart(p);
    if (!ch) return v_text_new("", 0);
    char *svg = strand_viz_svg(ch);
    VizTheme th = get_theme(ch->dark);
    VBuf b = {0};
    char hdr[1024]; /* The markup alone is over 600 bytes. Cut short, it swallows the chart. */
    snprintf(hdr, sizeof(hdr),
        "<div class=\"sv-card\" style=\"background:%s;border:1px solid %s;border-radius:12px;padding:12px;overflow:hidden\">"
        "<div style=\"display:flex;justify-content:flex-end;gap:6px;margin-bottom:4px\">"
        "<button type=\"button\" class=\"sv-reset\" style=\"font-size:11px;padding:3px 8px;border-radius:6px;border:1px solid %s;background:%s;color:%s;cursor:pointer\">Reset Zoom</button>"
        "<button type=\"button\" class=\"sv-dl-svg\" style=\"font-size:11px;padding:3px 8px;border-radius:6px;border:1px solid %s;background:%s;color:%s;cursor:pointer\">Download SVG</button>"
        "</div><div style=\"width:100%%;overflow:auto\">",
        th.bg, th.border, th.border, th.panel, th.text, th.border, th.panel, th.text);
    vb_str(&b, hdr);
    vb_str(&b, svg ? svg : "");
    vb_str(&b, "</div></div>");
    strand_data_free(svg);
    char *res = v_text_new(b.data ? b.data : "", (int64_t)b.len);
    vb_free(&b);
    return res;
}

char *strand_viz_html(const void *p) {
    VizChart *ch = as_chart(p);
    if (!ch) return v_text_new("", 0);
    VizTheme th = get_theme(ch->dark);
    char *card = strand_viz_embed_html(ch);
    VBuf b = {0};
    vb_str(&b, "<!doctype html><html><head><meta charset=\"utf-8\"><title>");
    vb_esc(&b, ch->title[0] ? ch->title : "Strand Chart");
    vb_str(&b, "</title><style>body{margin:24px auto;max-width:960px;padding:0 16px;font-family:system-ui,-apple-system,sans-serif;background:");
    vb_str(&b, ch->dark ? "#020617" : "#f1f5f9");
    vb_str(&b, ";color:");
    vb_str(&b, th.text);
    vb_str(&b, "}svg{max-width:100%;height:auto;display:block;margin:0 auto}</style></head><body>");
    vb_str(&b, card ? card : "");
    vb_str(&b, INTERACTIVE_JS);
    vb_str(&b, "</body></html>");
    strand_data_free(card);
    char *res = v_text_new(b.data ? b.data : "", (int64_t)b.len);
    vb_free(&b);
    return res;
}

bool strand_viz_save_html(const void *p, const char *path) {
    if (!path || !path[0]) return false;
    char *h = strand_viz_html(p);
    bool ok = h ? (strand_write_text(path, h) >= 0) : false;
    strand_data_free(h);
    return ok;
}

/* ============================================================================
 * Interactive Dashboard Builder (dash)
 * ============================================================================ */

typedef struct { char *label, *value, *delta, *trend; } DashKpi;
typedef struct {
    int kind; /* 0=select, 1=range, 2=search */
    char *name, *label, *extra, *selected;
    double min_v, max_v, cur_v;
} DashFilter;
typedef struct { char *html; int span; } DashBlock;

typedef struct {
    int64_t magic;
    char *title;
    char *subtitle;
    char *export_url;
    bool dark;
    DashKpi *kpis; int nkpis;
    DashFilter *filters; int nfilters;
    DashBlock *blocks; int nblocks;
} VizDash;

static VizDash *as_dash(const void *p) {
    if (!p) return NULL;
    const VizDash *d = (const VizDash *)p;
    return d->magic == STRAND_DASH_MAGIC ? (VizDash *)d : NULL;
}

void *strand_dash_new(const char *title) {
    VizDash *d = (VizDash *)calloc(1, sizeof(VizDash));
    if (!d) return NULL;
    d->magic = STRAND_DASH_MAGIC;
    d->title = v_strdup(title && title[0] ? title : "Strand Dashboard");
    d->subtitle = v_strdup("");
    d->export_url = v_strdup("");
    return d;
}

void strand_dash_subtitle(void *p, const char *sub) {
    VizDash *d = as_dash(p); if (!d) return;
    free(d->subtitle); d->subtitle = v_strdup(sub);
}

void strand_dash_theme(void *p, const char *theme) {
    VizDash *d = as_dash(p); if (!d) return;
    d->dark = (theme && v_strcasecmp(theme, "dark") == 0);
}

void strand_dash_export_url(void *p, const char *url) {
    VizDash *d = as_dash(p); if (!d) return;
    free(d->export_url); d->export_url = v_strdup(url);
}

void strand_dash_kpi(void *p, const char *label, const char *value, const char *delta, const char *trend) {
    VizDash *d = as_dash(p); if (!d) return;
    d->kpis = (DashKpi *)realloc(d->kpis, (size_t)(d->nkpis + 1) * sizeof(DashKpi));
    DashKpi *k = &d->kpis[d->nkpis++];
    k->label = v_strdup(label);
    k->value = v_strdup(value);
    k->delta = v_strdup(delta);
    k->trend = v_strdup(trend);
}

void strand_dash_filter_select(void *p, const char *name, const char *label, const char *options_csv, const char *selected) {
    VizDash *d = as_dash(p); if (!d) return;
    d->filters = (DashFilter *)realloc(d->filters, (size_t)(d->nfilters + 1) * sizeof(DashFilter));
    DashFilter *f = &d->filters[d->nfilters++];
    memset(f, 0, sizeof(*f));
    f->kind = 0; f->name = v_strdup(name); f->label = v_strdup(label);
    f->extra = v_strdup(options_csv); f->selected = v_strdup(selected);
}

void strand_dash_filter_range(void *p, const char *name, const char *label, double min_v, double max_v, double cur_v) {
    VizDash *d = as_dash(p); if (!d) return;
    d->filters = (DashFilter *)realloc(d->filters, (size_t)(d->nfilters + 1) * sizeof(DashFilter));
    DashFilter *f = &d->filters[d->nfilters++];
    memset(f, 0, sizeof(*f));
    f->kind = 1; f->name = v_strdup(name); f->label = v_strdup(label);
    f->min_v = min_v; f->max_v = max_v; f->cur_v = cur_v;
}

void strand_dash_filter_search(void *p, const char *name, const char *label, const char *placeholder) {
    VizDash *d = as_dash(p); if (!d) return;
    d->filters = (DashFilter *)realloc(d->filters, (size_t)(d->nfilters + 1) * sizeof(DashFilter));
    DashFilter *f = &d->filters[d->nfilters++];
    memset(f, 0, sizeof(*f));
    f->kind = 2; f->name = v_strdup(name); f->label = v_strdup(label);
    f->extra = v_strdup(placeholder); f->selected = v_strdup("");
}

static void dash_push_block(VizDash *d, const char *html, int span) {
    d->blocks = (DashBlock *)realloc(d->blocks, (size_t)(d->nblocks + 1) * sizeof(DashBlock));
    d->blocks[d->nblocks].html = v_strdup(html);
    d->blocks[d->nblocks].span = (span >= 2) ? 2 : 1;
    d->nblocks++;
}

void strand_dash_add_chart(void *p, const void *chart, int64_t span_cols) {
    VizDash *d = as_dash(p); if (!d || !as_chart(chart)) return;
    char *emb = strand_viz_embed_html(chart);
    dash_push_block(d, emb ? emb : "", (int)span_cols);
    strand_data_free(emb);
}

void strand_dash_add_note(void *p, const char *title, const char *body) {
    VizDash *d = as_dash(p); if (!d) return;
    VizTheme th = get_theme(d->dark);
    VBuf b = {0};
    vb_str(&b, "<div style=\"background:"); vb_str(&b, th.bg);
    vb_str(&b, ";border:1px solid "); vb_str(&b, th.border);
    vb_str(&b, ";border-radius:12px;padding:16px\"><h3 style=\"margin:0 0 8px;font-size:15px\">");
    vb_esc(&b, title);
    vb_str(&b, "</h3><p style=\"margin:0;line-height:1.55;color:"); vb_str(&b, th.muted); vb_str(&b, "\">");
    vb_esc(&b, body);
    vb_str(&b, "</p></div>");
    dash_push_block(d, b.data ? b.data : "", 2);
    vb_free(&b);
}

void strand_dash_add_table(void *p, const char *title, const void *table, const char *export_url) {
    VizDash *d = as_dash(p); if (!d || !table) return;
    VizTheme th = get_theme(d->dark);
    int64_t rows = strand_csv_rows(table);
    int64_t cols = strand_csv_cols(table);
    VBuf b = {0};
    vb_str(&b, "<div class=\"sd-tbl-card\" style=\"background:"); vb_str(&b, th.bg);
    vb_str(&b, ";border:1px solid "); vb_str(&b, th.border);
    vb_str(&b, ";border-radius:12px;padding:16px\"><div style=\"display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap;margin-bottom:10px\">"
               "<h3 style=\"margin:0;font-size:15px\">");
    vb_esc(&b, title && title[0] ? title : "Data Table");
    vb_str(&b, "</h3><div style=\"display:flex;gap:8px;align-items:center\">"
               "<input type=\"search\" class=\"sd-tbl-search\" placeholder=\"Filter rows...\" style=\"padding:5px 9px;border-radius:6px;border:1px solid ");
    vb_str(&b, th.border); vb_str(&b, ";background:"); vb_str(&b, th.panel); vb_str(&b, ";color:"); vb_str(&b, th.text);
    vb_str(&b, ";font-size:12px\"/>");
    if (export_url && export_url[0]) {
        vb_str(&b, "<a class=\"sd-btn\" href=\""); vb_esc(&b, export_url);
        vb_str(&b, "\" download>Export CSV</a>");
    } else {
        vb_str(&b, "<button type=\"button\" class=\"sd-btn sd-dl-csv\">Export CSV</button>");
    }
    vb_str(&b, "</div></div><div style=\"overflow:auto;max-height:420px\"><table class=\"sd-table\"><thead><tr>");
    for (int64_t c = 0; c < cols; c++) {
        vb_str(&b, "<th class=\"sd-sort\" style=\"cursor:pointer\">");
        vb_esc(&b, strand_csv_at(table, 0, c));
        vb_str(&b, "</th>");
    }
    vb_str(&b, "</tr></thead><tbody>");
    for (int64_t r = 1; r < rows; r++) {
        vb_str(&b, "<tr>");
        for (int64_t c = 0; c < cols; c++) {
            vb_str(&b, "<td>");
            vb_esc(&b, strand_csv_at(table, r, c));
            vb_str(&b, "</td>");
        }
        vb_str(&b, "</tr>");
    }
    vb_str(&b, "</tbody></table></div></div>");
    dash_push_block(d, b.data ? b.data : "", 2);
    vb_free(&b);
}

char *strand_dash_html(const void *p) {
    VizDash *d = as_dash(p);
    if (!d) return v_text_new("", 0);
    VizTheme th = get_theme(d->dark);
    const char *page_bg = d->dark ? "#020617" : "#f1f5f9";
    VBuf b = {0};

    vb_str(&b, "<!doctype html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>");
    vb_esc(&b, d->title);
    vb_str(&b, "</title><style>"
        "*{box-sizing:border-box}body{margin:0;font-family:system-ui,-apple-system,sans-serif;background:");
    vb_str(&b, page_bg); vb_str(&b, ";color:"); vb_str(&b, th.text);
    vb_str(&b, "}.wrap{max-width:1280px;margin:0 auto;padding:24px}"
        ".hdr{display:flex;justify-content:space-between;align-items:flex-end;gap:16px;flex-wrap:wrap;margin-bottom:20px}"
        ".hdr h1{margin:0;font-size:24px}.sub{margin:4px 0 0;color:");
    vb_str(&b, th.muted);
    vb_str(&b, ";font-size:14px}.sd-btn{display:inline-block;background:#2563eb;color:#fff;text-decoration:none;border:0;border-radius:8px;padding:7px 14px;font-size:12px;font-weight:600;cursor:pointer}"
        ".filters{display:flex;gap:14px;flex-wrap:wrap;align-items:flex-end;background:");
    vb_str(&b, th.bg); vb_str(&b, ";border:1px solid "); vb_str(&b, th.border);
    vb_str(&b, ";border-radius:12px;padding:14px 16px;margin-bottom:18px}"
        ".fgrp{display:flex;flex-direction:column;gap:4px;font-size:12px;color:");
    vb_str(&b, th.muted);
    vb_str(&b, "}.fgrp select,.fgrp input{padding:6px 10px;border-radius:6px;border:1px solid ");
    vb_str(&b, th.border); vb_str(&b, ";background:"); vb_str(&b, th.panel); vb_str(&b, ";color:"); vb_str(&b, th.text);
    vb_str(&b, "}.kpis{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:14px;margin-bottom:18px}"
        ".kpi{background:"); vb_str(&b, th.bg); vb_str(&b, ";border:1px solid "); vb_str(&b, th.border);
    vb_str(&b, ";border-radius:12px;padding:16px}.kpi-lbl{font-size:12px;color:");
    vb_str(&b, th.muted); vb_str(&b, ";text-transform:uppercase;letter-spacing:.04em}"
        ".kpi-val{font-size:26px;font-weight:700;margin:6px 0 4px}.kpi-up{color:#10b981;font-size:12px;font-weight:600}"
        ".kpi-down{color:#ef4444;font-size:12px;font-weight:600}.kpi-flat{color:"); vb_str(&b, th.muted); vb_str(&b, ";font-size:12px}"
        ".grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:16px}"
        ".span2{grid-column:span 2}@media(max-width:860px){.grid{grid-template-columns:1fr}.span2{grid-column:span 1}}"
        "svg{max-width:100%;height:auto;display:block;margin:0 auto}"
        ".sd-table{width:100%;border-collapse:collapse;font-size:13px}"
        ".sd-table th,.sd-table td{padding:8px 10px;border-bottom:1px solid "); vb_str(&b, th.border);
    vb_str(&b, ";text-align:left}.sd-table th{background:"); vb_str(&b, th.panel);
    vb_str(&b, ";position:sticky;top:0;font-weight:600}</style></head><body><div class=\"wrap\">");

    /* Header */
    vb_str(&b, "<div class=\"hdr\"><div><h1>"); vb_esc(&b, d->title); vb_str(&b, "</h1>");
    if (d->subtitle[0]) { vb_str(&b, "<p class=\"sub\">"); vb_esc(&b, d->subtitle); vb_str(&b, "</p>"); }
    vb_str(&b, "</div>");
    if (d->export_url[0]) {
        vb_str(&b, "<a class=\"sd-btn\" href=\""); vb_esc(&b, d->export_url); vb_str(&b, "\" download>Download CSV</a>");
    }
    vb_str(&b, "</div>");

    /* Filters Bar */
    if (d->nfilters > 0) {
        vb_str(&b, "<form class=\"filters\" method=\"get\">");
        for (int i = 0; i < d->nfilters; i++) {
            const DashFilter *f = &d->filters[i];
            vb_str(&b, "<label class=\"fgrp\"><span>"); vb_esc(&b, f->label); vb_str(&b, "</span>");
            if (f->kind == 0) {
                vb_str(&b, "<select name=\""); vb_esc(&b, f->name); vb_str(&b, "\" onchange=\"this.form.submit()\">");
                char **opts = NULL;
                int no = split_csv_strings(f->extra, &opts);
                for (int o = 0; o < no; o++) {
                    vb_str(&b, "<option value=\""); vb_esc(&b, opts[o]); vb_str(&b, "\"");
                    if (strcmp(opts[o], f->selected) == 0) vb_str(&b, " selected");
                    vb_str(&b, ">"); vb_esc(&b, opts[o]); vb_str(&b, "</option>");
                    free(opts[o]);
                }
                free(opts);
                vb_str(&b, "</select>");
            } else if (f->kind == 1) {
                char nb[128];
                snprintf(nb, sizeof(nb), " min=\"%g\" max=\"%g\" value=\"%g\"", f->min_v, f->max_v, f->cur_v);
                vb_str(&b, "<input type=\"range\" name=\""); vb_esc(&b, f->name); vb_str(&b, "\"");
                vb_str(&b, nb); vb_str(&b, " onchange=\"this.form.submit()\"/>");
            } else {
                vb_str(&b, "<input type=\"search\" name=\""); vb_esc(&b, f->name);
                vb_str(&b, "\" placeholder=\""); vb_esc(&b, f->extra); vb_str(&b, "\"/>");
            }
            vb_str(&b, "</label>");
        }
        vb_str(&b, "<button class=\"sd-btn\" type=\"submit\">Apply Filters</button></form>");
    }

    /* KPIs */
    if (d->nkpis > 0) {
        vb_str(&b, "<div class=\"kpis\">");
        for (int i = 0; i < d->nkpis; i++) {
            const DashKpi *k = &d->kpis[i];
            const char *tcls = v_strcasecmp(k->trend, "up") == 0 ? "kpi-up" :
                               (v_strcasecmp(k->trend, "down") == 0 ? "kpi-down" : "kpi-flat");
            vb_str(&b, "<div class=\"kpi\"><div class=\"kpi-lbl\">"); vb_esc(&b, k->label);
            vb_str(&b, "</div><div class=\"kpi-val\">"); vb_esc(&b, k->value);
            vb_str(&b, "</div><div class=\""); vb_str(&b, tcls); vb_str(&b, "\">");
            vb_esc(&b, k->delta); vb_str(&b, "</div></div>");
        }
        vb_str(&b, "</div>");
    }

    /* Main Grid */
    vb_str(&b, "<div class=\"grid\">");
    for (int i = 0; i < d->nblocks; i++) {
        vb_str(&b, d->blocks[i].span >= 2 ? "<div class=\"span2\">" : "<div>");
        vb_str(&b, d->blocks[i].html);
        vb_str(&b, "</div>");
    }
    vb_str(&b, "</div></div>");
    vb_str(&b, INTERACTIVE_JS);
    /* Interactive Table Search, Sort & Client-Side CSV Export */
    vb_str(&b,
        "<script>(function(){"
        "document.querySelectorAll('.sd-tbl-card').forEach(card=>{"
        "  const tbl=card.querySelector('.sd-table');if(!tbl)return;"
        "  const tbody=tbl.querySelector('tbody');"
        "  const inp=card.querySelector('.sd-tbl-search');"
        "  if(inp)inp.addEventListener('input',()=>{"
        "    const q=inp.value.toLowerCase();"
        "    Array.from(tbody.rows).forEach(r=>{r.style.display=r.textContent.toLowerCase().includes(q)?'':'none';});"
        "  });"
        "  tbl.querySelectorAll('th.sd-sort').forEach((th,ci)=>{"
        "    let asc=true;th.onclick=()=>{"
        "      const rows=Array.from(tbody.rows);"
        "      rows.sort((a,b)=>{const av=a.cells[ci].textContent,bv=b.cells[ci].textContent;"
        "        const an=parseFloat(av),bn=parseFloat(bv);"
        "        if(!isNaN(an)&&!isNaN(bn))return asc?an-bn:bn-an;return asc?av.localeCompare(bv):bv.localeCompare(av);});"
        "      asc=!asc;rows.forEach(r=>tbody.appendChild(r));"
        "    };"
        "  });"
        "  const dl=card.querySelector('.sd-dl-csv');"
        "  if(dl)dl.onclick=()=>{"
        "    const lines=Array.from(tbl.querySelectorAll('tr')).filter(r=>r.style.display!=='none').map(r=>"
        "      Array.from(r.cells).map(c=>'\"'+c.textContent.replace(/\"/g,'\"\"')+'\"').join(','));"
        "    const blob=new Blob([lines.join('\\n')],{type:'text/csv'});"
        "    const a=document.createElement('a');a.href=URL.createObjectURL(blob);a.download='table_export.csv';a.click();"
        "  };"
        "});"
        "})();</script></body></html>");

    char *res = v_text_new(b.data ? b.data : "", (int64_t)b.len);
    vb_free(&b);
    return res;
}

bool strand_dash_save_html(const void *p, const char *path) {
    if (!path || !path[0]) return false;
    char *h = strand_dash_html(p);
    bool ok = h ? (strand_write_text(path, h) >= 0) : false;
    strand_data_free(h);
    return ok;
}

void strand_dash_free(void *p) {
    VizDash *d = as_dash(p);
    if (!d) return;
    free(d->title); free(d->subtitle); free(d->export_url);
    for (int i = 0; i < d->nkpis; i++) {
        free(d->kpis[i].label); free(d->kpis[i].value); free(d->kpis[i].delta); free(d->kpis[i].trend);
    }
    free(d->kpis);
    for (int i = 0; i < d->nfilters; i++) {
        free(d->filters[i].name); free(d->filters[i].label); free(d->filters[i].extra); free(d->filters[i].selected);
    }
    free(d->filters);
    for (int i = 0; i < d->nblocks; i++) free(d->blocks[i].html);
    free(d->blocks);
    d->magic = 0;
    free(d);
}
