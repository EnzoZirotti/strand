#include "strand_db_int.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

/* ============================================================================
 * String & Buffer Helpers
 * ============================================================================ */

int db_strcasecmp(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    while (*a && *b) {
        int ca = tolower((unsigned char)*a++);
        int cb = tolower((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

int db_strncasecmp(const char *a, const char *b, size_t n) {
    if (!a) a = "";
    if (!b) b = "";
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        int da = tolower(ca), db = tolower(cb);
        if (da != db) return da - db;
        if (!ca) return 0;
    }
    return 0;
}

char *db_strdup(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

char *db_strndup(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (p) {
        if (s && n) memcpy(p, s, n);
        p[n] = '\0';
    }
    return p;
}

char *db_text_new(const char *s, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (s && len > 0) memcpy(out, s, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

char *db_text_dup(const char *s) {
    if (!s) s = "";
    return db_text_new(s, (int64_t)strlen(s));
}

static bool db_buf_grow(DbBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return true;
    size_t cap = b->cap ? b->cap * 2 : 128;
    while (cap < b->len + extra + 1) cap *= 2;
    char *p = (char *)realloc(b->data, cap);
    if (!p) return false;
    b->data = p;
    b->cap = cap;
    return true;
}

void db_buf_ch(DbBuf *b, char c) {
    if (!db_buf_grow(b, 1)) return;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

void db_buf_add(DbBuf *b, const char *s, size_t n) {
    if (!s || n == 0) return;
    if (!db_buf_grow(b, n)) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void db_buf_str(DbBuf *b, const char *s) {
    if (!s) return;
    db_buf_add(b, s, strlen(s));
}

void db_buf_csv_cell(DbBuf *b, const char *s) {
    if (!s) return;
    bool quote = false;
    for (const char *p = s; *p; p++) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') {
            quote = true;
            break;
        }
    }
    if (!quote) {
        db_buf_str(b, s);
        return;
    }
    db_buf_ch(b, '"');
    for (const char *p = s; *p; p++) {
        if (*p == '"') db_buf_ch(b, '"');
        db_buf_ch(b, *p);
    }
    db_buf_ch(b, '"');
}

void db_buf_free(DbBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

/* ============================================================================
 * DbVal Operations
 * ============================================================================ */

DbVal db_val_null(void) {
    DbVal v = {DB_NULL, 0, 0.0, NULL};
    return v;
}

DbVal db_val_int(int64_t x) {
    DbVal v = {DB_INT, x, (double)x, NULL};
    return v;
}

DbVal db_val_real(double x) {
    DbVal v = {DB_REAL, (int64_t)x, x, NULL};
    return v;
}

DbVal db_val_text(const char *s) {
    DbVal v = {DB_TEXT, 0, 0.0, db_strdup(s ? s : "")};
    return v;
}

DbVal db_val_text_n(const char *s, size_t n) {
    DbVal v = {DB_TEXT, 0, 0.0, db_strndup(s ? s : "", n)};
    return v;
}

DbVal db_val_clone(const DbVal *v) {
    if (!v || v->kind == DB_NULL) return db_val_null();
    if (v->kind == DB_INT) return db_val_int(v->i);
    if (v->kind == DB_REAL) return db_val_real(v->d);
    return db_val_text(v->s);
}

void db_val_free(DbVal *v) {
    if (!v) return;
    if (v->kind == DB_TEXT) {
        free(v->s);
        v->s = NULL;
    }
    v->kind = DB_NULL;
}

static bool parse_strict_int(const char *s, int64_t *out) {
    if (!s) return false;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return false;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (end == s) return false;
    while (isspace((unsigned char)*end)) end++;
    if (*end != '\0') return false;
    *out = (int64_t)v;
    return true;
}

static bool parse_strict_real(const char *s, double *out) {
    if (!s) return false;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return false;
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s || !isfinite(v)) return false;
    while (isspace((unsigned char)*end)) end++;
    if (*end != '\0') return false;
    *out = v;
    return true;
}

bool db_val_is_num(const DbVal *v, double *out) {
    if (!v || v->kind == DB_NULL) return false;
    if (v->kind == DB_INT) { *out = (double)v->i; return true; }
    if (v->kind == DB_REAL) { *out = v->d; return true; }
    return parse_strict_real(v->s, out);
}

double db_val_as_real(const DbVal *v) {
    if (!v || v->kind == DB_NULL) return 0.0;
    if (v->kind == DB_INT) return (double)v->i;
    if (v->kind == DB_REAL) return v->d;
    return v->s ? strtod(v->s, NULL) : 0.0;
}

int64_t db_val_as_int(const DbVal *v) {
    if (!v || v->kind == DB_NULL) return 0;
    if (v->kind == DB_INT) return v->i;
    if (v->kind == DB_REAL) return (int64_t)v->d;
    return v->s ? (int64_t)strtoll(v->s, NULL, 10) : 0;
}

bool db_val_truthy(const DbVal *v) {
    if (!v || v->kind == DB_NULL) return false;
    if (v->kind == DB_INT) return v->i != 0;
    if (v->kind == DB_REAL) return v->d != 0.0;
    if (!v->s || !v->s[0]) return false;
    if (db_strcasecmp(v->s, "false") == 0 || strcmp(v->s, "0") == 0) return false;
    return true;
}

int db_val_cmp(const DbVal *a, const DbVal *b) {
    if (a->kind == DB_NULL && b->kind == DB_NULL) return 0;
    if (a->kind == DB_NULL) return -1;
    if (b->kind == DB_NULL) return 1;
    if (a->kind == DB_INT && b->kind == DB_INT) {
        return a->i < b->i ? -1 : (a->i > b->i ? 1 : 0);
    }
    double da = 0.0, db = 0.0;
    bool na = (a->kind == DB_INT || a->kind == DB_REAL);
    bool nb = (b->kind == DB_INT || b->kind == DB_REAL);
    if (na && nb) {
        da = db_val_as_real(a);
        db = db_val_as_real(b);
        return da < db ? -1 : (da > db ? 1 : 0);
    }
    if ((na && db_val_is_num(b, &db)) || (nb && db_val_is_num(a, &da))) {
        da = db_val_as_real(a);
        db = db_val_as_real(b);
        return da < db ? -1 : (da > db ? 1 : 0);
    }
    char *sa = db_val_to_cstr(a);
    char *sb = db_val_to_cstr(b);
    int r = strcmp(sa, sb);
    free(sa);
    free(sb);
    return r;
}

void db_val_format(const DbVal *v, DbBuf *b) {
    if (!v || v->kind == DB_NULL) return;
    if (v->kind == DB_INT) {
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%lld", (long long)v->i);
        db_buf_str(b, tmp);
    } else if (v->kind == DB_REAL) {
        char tmp[64];
        snprintf(tmp, sizeof(tmp), "%.15g", v->d);
        db_buf_str(b, tmp);
    } else if (v->s) {
        db_buf_str(b, v->s);
    }
}

char *db_val_to_cstr(const DbVal *v) {
    DbBuf b = {0};
    db_val_format(v, &b);
    if (!b.data) return db_strdup("");
    return b.data;
}

DbVal db_val_coerce(const DbVal *v, DbColType t) {
    if (!v || v->kind == DB_NULL) return db_val_null();
    if (t == COL_INT) {
        if (v->kind == DB_INT) return db_val_int(v->i);
        if (v->kind == DB_REAL) return db_val_int((int64_t)llround(v->d));
        int64_t iv = 0;
        if (parse_strict_int(v->s, &iv)) return db_val_int(iv);
        double dv = 0.0;
        if (parse_strict_real(v->s, &dv)) return db_val_int((int64_t)dv);
        return db_val_clone(v);
    }
    if (t == COL_REAL) {
        if (v->kind == DB_REAL) return db_val_real(v->d);
        if (v->kind == DB_INT) return db_val_real((double)v->i);
        double dv = 0.0;
        if (parse_strict_real(v->s, &dv)) return db_val_real(dv);
        return db_val_clone(v);
    }
    if (t == COL_TEXT) {
        if (v->kind == DB_TEXT) return db_val_clone(v);
        char *s = db_val_to_cstr(v);
        DbVal out = {DB_TEXT, 0, 0.0, s};
        return out;
    }
    return db_val_clone(v);
}

/* ============================================================================
 * Error, Table, Constraint & State Management
 * ============================================================================ */

void db_set_error(StrandDb *db, const char *fmt, ...) {
    if (!db) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(db->last_error, sizeof(db->last_error), fmt, ap);
    va_end(ap);
}

void db_clear_error(StrandDb *db) {
    if (db) db->last_error[0] = '\0';
}

int64_t db_find_table_idx(const StrandDb *db, const char *name) {
    if (!db || !name) return -1;
    for (int64_t i = 0; i < db->ntables; i++) {
        if (db_strcasecmp(db->tables[i].name, name) == 0) return i;
    }
    return -1;
}

DbTable *db_find_table(const StrandDb *db, const char *name) {
    int64_t idx = db_find_table_idx(db, name);
    return idx >= 0 ? &db->tables[idx] : NULL;
}

int64_t db_find_col(const DbTable *t, const char *name) {
    if (!t || !name) return -1;
    for (int64_t i = 0; i < t->ncols; i++) {
        if (db_strcasecmp(t->cols[i].name, name) == 0) return i;
    }
    return -1;
}

void db_table_free(DbTable *t) {
    if (!t) return;
    free(t->name);
    for (int64_t c = 0; c < t->ncols; c++) {
        free(t->cols[c].name);
        db_val_free(&t->cols[c].default_val);
    }
    free(t->cols);
    for (int64_t r = 0; r < t->nrows; r++) {
        for (int64_t c = 0; c < t->ncols; c++) {
            db_val_free(&t->rows[r].cells[c]);
        }
        free(t->rows[r].cells);
    }
    free(t->rows);
    memset(t, 0, sizeof(*t));
}

void db_table_add_col(DbTable *t, DbColDef col) {
    if (t->ncols == t->col_cap) {
        int64_t cap = t->col_cap ? t->col_cap * 2 : 8;
        DbColDef *p = (DbColDef *)realloc(t->cols, (size_t)cap * sizeof(DbColDef));
        if (!p) return;
        t->cols = p;
        t->col_cap = cap;
    }
    t->cols[t->ncols++] = col;
}

bool db_table_append_row(DbTable *t, DbVal *cells) {
    if (t->nrows == t->row_cap) {
        int64_t cap = t->row_cap ? t->row_cap * 2 : 16;
        DbRow *p = (DbRow *)realloc(t->rows, (size_t)cap * sizeof(DbRow));
        if (!p) return false;
        t->rows = p;
        t->row_cap = cap;
    }
    t->rows[t->nrows++].cells = cells;
    return true;
}

bool db_table_check_constraints(StrandDb *db, const DbTable *t, const DbVal *cells, int64_t skip_row) {
    for (int64_t c = 0; c < t->ncols; c++) {
        const DbColDef *col = &t->cols[c];
        if ((col->not_null || col->primary_key) && cells[c].kind == DB_NULL) {
            db_set_error(db, "NOT NULL constraint failed: %s.%s", t->name, col->name);
            return false;
        }
        bool need_unique = col->unique || col->primary_key;
        if (!need_unique) {
            for (int64_t ix = 0; ix < db->nindexes; ix++) {
                if (db->indexes[ix].unique &&
                    db_strcasecmp(db->indexes[ix].table_name, t->name) == 0 &&
                    db_strcasecmp(db->indexes[ix].col_name, col->name) == 0) {
                    need_unique = true;
                    break;
                }
            }
        }
        if (need_unique && cells[c].kind != DB_NULL) {
            for (int64_t r = 0; r < t->nrows; r++) {
                if (r == skip_row) continue;
                if (t->rows[r].cells[c].kind != DB_NULL &&
                    db_val_cmp(&t->rows[r].cells[c], &cells[c]) == 0) {
                    db_set_error(db, "UNIQUE constraint failed: %s.%s", t->name, col->name);
                    return false;
                }
            }
        }
    }
    return true;
}

void db_state_free_contents(StrandDb *db) {
    if (!db) return;
    for (int64_t i = 0; i < db->ntables; i++) db_table_free(&db->tables[i]);
    free(db->tables);
    db->tables = NULL;
    db->ntables = 0;
    db->table_cap = 0;
    for (int64_t i = 0; i < db->nindexes; i++) {
        free(db->indexes[i].name);
        free(db->indexes[i].table_name);
        free(db->indexes[i].col_name);
    }
    free(db->indexes);
    db->indexes = NULL;
    db->nindexes = 0;
    db->index_cap = 0;
}

StrandDb *db_state_clone(const StrandDb *src) {
    StrandDb *dst = (StrandDb *)calloc(1, sizeof(StrandDb));
    if (!dst) return NULL;
    dst->magic = STRAND_DB_MAGIC;
    if (src->ntables > 0) {
        dst->tables = (DbTable *)calloc((size_t)src->ntables, sizeof(DbTable));
        dst->ntables = src->ntables;
        dst->table_cap = src->ntables;
        for (int64_t i = 0; i < src->ntables; i++) {
            const DbTable *st = &src->tables[i];
            DbTable *dt = &dst->tables[i];
            dt->name = db_strdup(st->name);
            dt->next_rowid = st->next_rowid;
            if (st->ncols > 0) {
                dt->cols = (DbColDef *)calloc((size_t)st->ncols, sizeof(DbColDef));
                dt->ncols = st->ncols;
                dt->col_cap = st->ncols;
                for (int64_t c = 0; c < st->ncols; c++) {
                    dt->cols[c] = st->cols[c];
                    dt->cols[c].name = db_strdup(st->cols[c].name);
                    dt->cols[c].default_val = db_val_clone(&st->cols[c].default_val);
                }
            }
            if (st->nrows > 0) {
                dt->rows = (DbRow *)calloc((size_t)st->nrows, sizeof(DbRow));
                dt->nrows = st->nrows;
                dt->row_cap = st->nrows;
                for (int64_t r = 0; r < st->nrows; r++) {
                    dt->rows[r].cells = (DbVal *)calloc((size_t)st->ncols, sizeof(DbVal));
                    for (int64_t c = 0; c < st->ncols; c++) {
                        dt->rows[r].cells[c] = db_val_clone(&st->rows[r].cells[c]);
                    }
                }
            }
        }
    }
    if (src->nindexes > 0) {
        dst->indexes = (DbIndex *)calloc((size_t)src->nindexes, sizeof(DbIndex));
        dst->nindexes = src->nindexes;
        dst->index_cap = src->nindexes;
        for (int64_t i = 0; i < src->nindexes; i++) {
            dst->indexes[i].name = db_strdup(src->indexes[i].name);
            dst->indexes[i].table_name = db_strdup(src->indexes[i].table_name);
            dst->indexes[i].col_name = db_strdup(src->indexes[i].col_name);
            dst->indexes[i].unique = src->indexes[i].unique;
        }
    }
    return dst;
}

void db_res_free(DbRes *r) {
    if (!r) return;
    for (int64_t c = 0; c < r->ncols; c++) free(r->headers[c]);
    free(r->headers);
    for (int64_t i = 0; i < r->nrows; i++) {
        for (int64_t c = 0; c < r->ncols; c++) db_val_free(&r->rows[i].cells[c]);
        free(r->rows[i].cells);
    }
    free(r->rows);
    memset(r, 0, sizeof(*r));
}

void *db_res_to_strand_table(const DbRes *r) {
    if (!r || !r->has_result || r->ncols <= 0) {
        return strand_table_parse("", 0, ',');
    }
    DbBuf csv = {0};
    for (int64_t c = 0; c < r->ncols; c++) {
        if (c > 0) db_buf_ch(&csv, ',');
        db_buf_csv_cell(&csv, r->headers[c] ? r->headers[c] : "");
    }
    db_buf_ch(&csv, '\n');
    for (int64_t row = 0; row < r->nrows; row++) {
        for (int64_t c = 0; c < r->ncols; c++) {
            if (c > 0) db_buf_ch(&csv, ',');
            char *cell = db_val_to_cstr(&r->rows[row].cells[c]);
            db_buf_csv_cell(&csv, cell);
            free(cell);
        }
        db_buf_ch(&csv, '\n');
    }
    void *tbl = strand_table_parse(csv.data ? csv.data : "", (int64_t)csv.len, ',');
    db_buf_free(&csv);
    return tbl;
}

void *db_error_table(const char *msg) {
    DbBuf csv = {0};
    db_buf_str(&csv, "error\n");
    db_buf_csv_cell(&csv, (msg && msg[0]) ? msg : "database error");
    db_buf_ch(&csv, '\n');
    void *tbl = strand_table_parse(csv.data, (int64_t)csv.len, ',');
    db_buf_free(&csv);
    return tbl;
}

void *db_ok_table(void) {
    return strand_table_parse("ok\n1\n", 5, ',');
}

/* ============================================================================
 * SDB1 Binary Persistence (Atomic Save & Load)
 * ============================================================================ */

static bool wr_u8(FILE *fp, uint8_t v) { return fwrite(&v, 1, 1, fp) == 1; }
static bool wr_u32(FILE *fp, uint32_t v) { return fwrite(&v, 4, 1, fp) == 1; }
static bool wr_i64(FILE *fp, int64_t v) { return fwrite(&v, 8, 1, fp) == 1; }
static bool wr_f64(FILE *fp, double v) { return fwrite(&v, 8, 1, fp) == 1; }
static bool wr_str(FILE *fp, const char *s) {
    if (!s) s = "";
    uint32_t n = (uint32_t)strlen(s);
    if (!wr_u32(fp, n)) return false;
    return n == 0 || fwrite(s, 1, n, fp) == n;
}
static bool wr_val(FILE *fp, const DbVal *v) {
    if (!wr_u8(fp, (uint8_t)v->kind)) return false;
    if (v->kind == DB_INT) return wr_i64(fp, v->i);
    if (v->kind == DB_REAL) return wr_f64(fp, v->d);
    if (v->kind == DB_TEXT) return wr_str(fp, v->s);
    return true;
}

static bool rd_u8(FILE *fp, uint8_t *v) { return fread(v, 1, 1, fp) == 1; }
static bool rd_u32(FILE *fp, uint32_t *v) { return fread(v, 4, 1, fp) == 1; }
static bool rd_i64(FILE *fp, int64_t *v) { return fread(v, 8, 1, fp) == 1; }
static bool rd_f64(FILE *fp, double *v) { return fread(v, 8, 1, fp) == 1; }
static bool rd_str(FILE *fp, char **out) {
    uint32_t n = 0;
    if (!rd_u32(fp, &n) || n > 64u * 1024u * 1024u) return false;
    char *s = (char *)malloc((size_t)n + 1);
    if (!s) return false;
    if (n > 0 && fread(s, 1, n, fp) != n) { free(s); return false; }
    s[n] = '\0';
    *out = s;
    return true;
}
static bool rd_val(FILE *fp, DbVal *out) {
    uint8_t k = 0;
    if (!rd_u8(fp, &k)) return false;
    *out = db_val_null();
    if (k == DB_INT) {
        int64_t x = 0;
        if (!rd_i64(fp, &x)) return false;
        *out = db_val_int(x);
    } else if (k == DB_REAL) {
        double d = 0.0;
        if (!rd_f64(fp, &d)) return false;
        *out = db_val_real(d);
    } else if (k == DB_TEXT) {
        char *s = NULL;
        if (!rd_str(fp, &s)) return false;
        out->kind = DB_TEXT;
        out->s = s;
    }
    return true;
}

static bool is_memory_path(const char *path) {
    return !path || !path[0] || db_strcasecmp(path, ":memory:") == 0;
}

bool db_save_file(StrandDb *db) {
    if (!db || is_memory_path(db->path)) return true;
    size_t plen = strlen(db->path);
    char *tmp_path = (char *)malloc(plen + 16);
    if (!tmp_path) return false;
    snprintf(tmp_path, plen + 16, "%s.tmp", db->path);
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) {
        free(tmp_path);
        db_set_error(db, "cannot write database file '%s'", db->path);
        return false;
    }
    static const uint8_t HDR[8] = {'S', 'D', 'B', '1', 0, 0, 0, 1};
    bool ok = fwrite(HDR, 1, 8, fp) == 8 && wr_u32(fp, (uint32_t)db->ntables) && wr_u32(fp, (uint32_t)db->nindexes);
    for (int64_t i = 0; ok && i < db->ntables; i++) {
        const DbTable *t = &db->tables[i];
        ok = wr_str(fp, t->name) && wr_i64(fp, t->next_rowid) &&
             wr_u32(fp, (uint32_t)t->ncols) && wr_u32(fp, (uint32_t)t->nrows);
        for (int64_t c = 0; ok && c < t->ncols; c++) {
            const DbColDef *col = &t->cols[c];
            uint8_t flags = (uint8_t)((col->primary_key ? 1 : 0) |
                                      (col->autoinc ? 2 : 0) |
                                      (col->not_null ? 4 : 0) |
                                      (col->unique ? 8 : 0) |
                                      (col->has_default ? 16 : 0));
            ok = wr_str(fp, col->name) && wr_u8(fp, (uint8_t)col->type) && wr_u8(fp, flags);
            if (ok && col->has_default) ok = wr_val(fp, &col->default_val);
        }
        for (int64_t r = 0; ok && r < t->nrows; r++) {
            for (int64_t c = 0; ok && c < t->ncols; c++) {
                ok = wr_val(fp, &t->rows[r].cells[c]);
            }
        }
    }
    for (int64_t i = 0; ok && i < db->nindexes; i++) {
        ok = wr_str(fp, db->indexes[i].name) &&
             wr_str(fp, db->indexes[i].table_name) &&
             wr_str(fp, db->indexes[i].col_name) &&
             wr_u8(fp, db->indexes[i].unique ? 1 : 0);
    }
    if (fclose(fp) != 0) ok = false;
    if (!ok) {
        remove(tmp_path);
        free(tmp_path);
        db_set_error(db, "failed saving database file '%s'", db->path);
        return false;
    }
#ifdef _WIN32
    if (!MoveFileExA(tmp_path, db->path, MOVEFILE_REPLACE_EXISTING)) {
        remove(db->path);
        if (rename(tmp_path, db->path) != 0) {
            remove(tmp_path);
            free(tmp_path);
            db_set_error(db, "failed replacing database file '%s'", db->path);
            return false;
        }
    }
#else
    if (rename(tmp_path, db->path) != 0) {
        remove(tmp_path);
        free(tmp_path);
        db_set_error(db, "failed replacing database file '%s'", db->path);
        return false;
    }
#endif
    free(tmp_path);
    return true;
}

bool db_load_file(StrandDb *db) {
    if (!db || is_memory_path(db->path)) return true;
    FILE *fp = fopen(db->path, "rb");
    if (!fp) return true; /* New file will be created on first commit */
    uint8_t hdr[8];
    if (fread(hdr, 1, 8, fp) != 8) {
        fclose(fp);
        return true; /* Empty file */
    }
    if (memcmp(hdr, "SDB1", 4) != 0) {
        fclose(fp);
        db_set_error(db, "file '%s' is not a Strand SDB1 database", db->path);
        return false;
    }
    uint32_t nt = 0, ni = 0;
    if (!rd_u32(fp, &nt) || !rd_u32(fp, &ni)) {
        fclose(fp);
        db_set_error(db, "corrupt database header in '%s'", db->path);
        return false;
    }
    if (nt > 0) {
        db->tables = (DbTable *)calloc(nt, sizeof(DbTable));
        db->table_cap = nt;
    }
    for (uint32_t i = 0; i < nt; i++) {
        DbTable t = {0};
        uint32_t nc = 0, nr = 0;
        if (!rd_str(fp, &t.name) || !rd_i64(fp, &t.next_rowid) || !rd_u32(fp, &nc) || !rd_u32(fp, &nr)) {
            db_table_free(&t);
            fclose(fp);
            db_set_error(db, "corrupt table metadata in '%s'", db->path);
            return false;
        }
        if (nc > 0) {
            t.cols = (DbColDef *)calloc(nc, sizeof(DbColDef));
            t.col_cap = nc;
            t.ncols = nc;
            for (uint32_t c = 0; c < nc; c++) {
                uint8_t ctype = 0, flags = 0;
                if (!rd_str(fp, &t.cols[c].name) || !rd_u8(fp, &ctype) || !rd_u8(fp, &flags)) {
                    db_table_free(&t);
                    fclose(fp);
                    return false;
                }
                t.cols[c].type = (DbColType)ctype;
                t.cols[c].primary_key = (flags & 1) != 0;
                t.cols[c].autoinc = (flags & 2) != 0;
                t.cols[c].not_null = (flags & 4) != 0;
                t.cols[c].unique = (flags & 8) != 0;
                t.cols[c].has_default = (flags & 16) != 0;
                if (t.cols[c].has_default && !rd_val(fp, &t.cols[c].default_val)) {
                    db_table_free(&t);
                    fclose(fp);
                    return false;
                }
            }
        }
        if (nr > 0) {
            t.rows = (DbRow *)calloc(nr, sizeof(DbRow));
            t.row_cap = nr;
            for (uint32_t r = 0; r < nr; r++) {
                t.rows[r].cells = (DbVal *)calloc(nc ? nc : 1, sizeof(DbVal));
                t.nrows = (int64_t)r + 1;
                for (uint32_t c = 0; c < nc; c++) {
                    if (!rd_val(fp, &t.rows[r].cells[c])) {
                        db_table_free(&t);
                        fclose(fp);
                        return false;
                    }
                }
            }
        }
        db->tables[db->ntables++] = t;
    }
    if (ni > 0) {
        db->indexes = (DbIndex *)calloc(ni, sizeof(DbIndex));
        db->index_cap = ni;
        for (uint32_t i = 0; i < ni; i++) {
            uint8_t u = 0;
            if (!rd_str(fp, &db->indexes[i].name) ||
                !rd_str(fp, &db->indexes[i].table_name) ||
                !rd_str(fp, &db->indexes[i].col_name) ||
                !rd_u8(fp, &u)) {
                fclose(fp);
                return false;
            }
            db->indexes[i].unique = u != 0;
            db->nindexes++;
        }
    }
    fclose(fp);
    return true;
}

bool db_auto_persist(StrandDb *db) {
    if (!db || db->in_tx) return true;
    return db_save_file(db);
}

/* ============================================================================
 * Public Lifecycle, Transactions, Introspection, Bulk Load & Dump
 * ============================================================================ */

static StrandDb *as_db(const void *p) {
    if (!p) return NULL;
    const StrandDb *db = (const StrandDb *)p;
    return db->magic == STRAND_DB_MAGIC ? (StrandDb *)db : NULL;
}

void *strand_db_open(const char *path) {
    StrandDb *db = (StrandDb *)calloc(1, sizeof(StrandDb));
    if (!db) return NULL;
    db->magic = STRAND_DB_MAGIC;
    db_lock_init(db);
    db->path = db_strdup((path && path[0]) ? path : ":memory:");
    db_load_file(db);
    return db;
}

void strand_db_close(void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return;
    db_lock(db);
    if (db->snapshot) {
        db_state_free_contents(db->snapshot);
        free(db->snapshot);
        db->snapshot = NULL;
    }
    db_state_free_contents(db);
    free(db->path);
    db->magic = 0;
    db_unlock(db);
    db_lock_destroy(db);
    free(db);
}

char *strand_db_last_error(const void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return db_text_dup("invalid database handle");
    db_lock(db);
    char *out = db_text_dup(db->last_error);
    db_unlock(db);
    return out;
}

int64_t strand_db_changes(const void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return 0;
    db_lock(db);
    int64_t v = db->changes;
    db_unlock(db);
    return v;
}

int64_t strand_db_last_id(const void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return 0;
    db_lock(db);
    int64_t v = db->last_id;
    db_unlock(db);
    return v;
}

bool strand_db_begin(void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return false;
    db_lock(db);
    db_clear_error(db);
    if (db->in_tx) {
        db_set_error(db, "transaction already active");
        db_unlock(db);
        return false;
    }
    db->snapshot = db_state_clone(db);
    if (!db->snapshot) {
        db_set_error(db, "out of memory starting transaction");
        db_unlock(db);
        return false;
    }
    db->in_tx = true;
    db_unlock(db);
    return true;
}

bool strand_db_commit(void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return false;
    db_lock(db);
    db_clear_error(db);
    if (!db->in_tx) {
        bool ok = db_save_file(db);
        db_unlock(db);
        return ok;
    }
    if (!db_save_file(db)) {
        db_unlock(db);
        return false;
    }
    if (db->snapshot) {
        db_state_free_contents(db->snapshot);
        free(db->snapshot);
        db->snapshot = NULL;
    }
    db->in_tx = false;
    db_unlock(db);
    return true;
}

bool strand_db_rollback(void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return false;
    db_lock(db);
    db_clear_error(db);
    if (!db->in_tx || !db->snapshot) {
        db_set_error(db, "no active transaction to roll back");
        db_unlock(db);
        return false;
    }
    db_state_free_contents(db);
    db->tables = db->snapshot->tables;
    db->ntables = db->snapshot->ntables;
    db->table_cap = db->snapshot->table_cap;
    db->indexes = db->snapshot->indexes;
    db->nindexes = db->snapshot->nindexes;
    db->index_cap = db->snapshot->index_cap;
    free(db->snapshot);
    db->snapshot = NULL;
    db->in_tx = false;
    db_unlock(db);
    return true;
}

static const char *col_type_name(DbColType t) {
    switch (t) {
        case COL_INT: return "INTEGER";
        case COL_REAL: return "REAL";
        case COL_TEXT: return "TEXT";
        default: return "ANY";
    }
}

void *strand_db_tables(const void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return db_error_table("invalid database handle");
    DbBuf csv = {0};
    db_buf_str(&csv, "name,columns,rows\n");
    for (int64_t i = 0; i < db->ntables; i++) {
        char num[64];
        db_buf_csv_cell(&csv, db->tables[i].name);
        snprintf(num, sizeof(num), ",%lld,%lld\n",
                 (long long)db->tables[i].ncols, (long long)db->tables[i].nrows);
        db_buf_str(&csv, num);
    }
    void *tbl = strand_table_parse(csv.data, (int64_t)csv.len, ',');
    db_buf_free(&csv);
    return tbl;
}

void *strand_db_schema(const void *handle, const char *table_name) {
    StrandDb *db = as_db(handle);
    if (!db) return db_error_table("invalid database handle");
    DbTable *t = db_find_table(db, table_name);
    if (!t) return db_error_table("table not found");
    DbBuf csv = {0};
    db_buf_str(&csv, "column,type,nullable,primary_key,unique,default_value\n");
    for (int64_t c = 0; c < t->ncols; c++) {
        const DbColDef *col = &t->cols[c];
        db_buf_csv_cell(&csv, col->name);
        db_buf_ch(&csv, ',');
        db_buf_str(&csv, col_type_name(col->type));
        db_buf_str(&csv, (col->not_null || col->primary_key) ? ",false," : ",true,");
        db_buf_str(&csv, col->primary_key ? "true," : "false,");
        db_buf_str(&csv, (col->unique || col->primary_key) ? "true," : "false,");
        if (col->has_default) {
            char *dv = db_val_to_cstr(&col->default_val);
            db_buf_csv_cell(&csv, dv);
            free(dv);
        }
        db_buf_ch(&csv, '\n');
    }
    void *tbl = strand_table_parse(csv.data, (int64_t)csv.len, ',');
    db_buf_free(&csv);
    return tbl;
}

static DbColType infer_col_type(const void *table, int64_t col, int64_t nrows) {
    bool seen = false;
    bool all_int = true;
    bool all_real = true;
    for (int64_t r = 1; r < nrows; r++) {
        const char *cell = strand_csv_at(table, r, col);
        if (!cell || !cell[0]) continue;
        seen = true;
        int64_t iv = 0;
        double dv = 0.0;
        if (!parse_strict_int(cell, &iv)) all_int = false;
        if (!parse_strict_real(cell, &dv)) all_real = false;
        if (!all_real) break;
    }
    if (!seen) return COL_TEXT;
    if (all_int) return COL_INT;
    if (all_real) return COL_REAL;
    return COL_TEXT;
}

int64_t strand_db_load_table(void *handle, const char *table_name, const void *table) {
    StrandDb *db = as_db(handle);
    if (!db || !table_name || !table_name[0] || !table) {
        db_set_error(db, "load_table needs a database, table name, and table");
        return -1;
    }
    db_clear_error(db);
    int64_t rows = strand_csv_rows(table);
    int64_t cols = strand_csv_cols(table);
    if (rows <= 0 || cols <= 0) return 0;

    DbTable *t = db_find_table(db, table_name);
    if (!t) {
        if (db->ntables == db->table_cap) {
            int64_t cap = db->table_cap ? db->table_cap * 2 : 8;
            DbTable *p = (DbTable *)realloc(db->tables, (size_t)cap * sizeof(DbTable));
            if (!p) return -1;
            db->tables = p;
            db->table_cap = cap;
        }
        DbTable nt = {0};
        nt.name = db_strdup(table_name);
        nt.next_rowid = 1;
        for (int64_t c = 0; c < cols; c++) {
            const char *h = strand_csv_at(table, 0, c);
            char fallback[32];
            if (!h || !h[0]) {
                snprintf(fallback, sizeof(fallback), "col_%lld", (long long)c);
                h = fallback;
            }
            DbColDef cd = {0};
            cd.name = db_strdup(h);
            cd.type = infer_col_type(table, c, rows);
            db_table_add_col(&nt, cd);
        }
        db->tables[db->ntables++] = nt;
        t = &db->tables[db->ntables - 1];
    }

    int64_t *col_map = (int64_t *)malloc((size_t)cols * sizeof(int64_t));
    if (!col_map) return -1;
    for (int64_t c = 0; c < cols; c++) {
        const char *h = strand_csv_at(table, 0, c);
        int64_t idx = h ? db_find_col(t, h) : -1;
        col_map[c] = (idx >= 0) ? idx : (c < t->ncols ? c : -1);
    }

    int64_t inserted = 0;
    for (int64_t r = 1; r < rows; r++) {
        DbVal *cells = (DbVal *)calloc((size_t)t->ncols, sizeof(DbVal));
        for (int64_t c = 0; c < t->ncols; c++) {
            cells[c] = t->cols[c].has_default ? db_val_clone(&t->cols[c].default_val) : db_val_null();
        }
        for (int64_t c = 0; c < cols; c++) {
            int64_t dst = col_map[c];
            if (dst < 0 || dst >= t->ncols) continue;
            const char *s = strand_csv_at(table, r, c);
            db_val_free(&cells[dst]);
            if (!s || !s[0]) {
                cells[dst] = db_val_null();
            } else {
                DbVal raw = db_val_text(s);
                cells[dst] = db_val_coerce(&raw, t->cols[dst].type);
                db_val_free(&raw);
            }
        }
        for (int64_t c = 0; c < t->ncols; c++) {
            if (t->cols[c].primary_key && t->cols[c].type == COL_INT) {
                if (cells[c].kind == DB_NULL) {
                    cells[c] = db_val_int(t->next_rowid++);
                    db->last_id = cells[c].i;
                } else if (cells[c].kind == DB_INT && cells[c].i >= t->next_rowid) {
                    t->next_rowid = cells[c].i + 1;
                    db->last_id = cells[c].i;
                }
            }
        }
        if (!db_table_check_constraints(db, t, cells, -1)) {
            for (int64_t c = 0; c < t->ncols; c++) db_val_free(&cells[c]);
            free(cells);
            free(col_map);
            return -1;
        }
        db_table_append_row(t, cells);
        inserted++;
    }
    free(col_map);
    db->changes = inserted;
    if (!db_auto_persist(db)) return -1;
    return inserted;
}

int64_t strand_db_load_csv(void *handle, const char *table_name, const char *csv_path) {
    StrandDb *db = as_db(handle);
    if (!db) return -1;
    void *tbl = strand_open_csv(csv_path);
    if (!tbl) {
        db_set_error(db, "cannot open csv '%s'", csv_path ? csv_path : "");
        return -1;
    }
    int64_t n = strand_db_load_table(handle, table_name, tbl);
    strand_csv_free(tbl);
    return n;
}

static void sql_quote_str(DbBuf *b, const char *s) {
    db_buf_ch(b, '\'');
    if (s) {
        for (const char *p = s; *p; p++) {
            if (*p == '\'') db_buf_ch(b, '\'');
            db_buf_ch(b, *p);
        }
    }
    db_buf_ch(b, '\'');
}

char *strand_db_dump_sql(const void *handle) {
    StrandDb *db = as_db(handle);
    if (!db) return db_text_dup("");
    DbBuf out = {0};
    for (int64_t i = 0; i < db->ntables; i++) {
        const DbTable *t = &db->tables[i];
        db_buf_str(&out, "CREATE TABLE ");
        db_buf_str(&out, t->name);
        db_buf_str(&out, " (");
        for (int64_t c = 0; c < t->ncols; c++) {
            const DbColDef *col = &t->cols[c];
            if (c > 0) db_buf_str(&out, ", ");
            db_buf_str(&out, col->name);
            db_buf_ch(&out, ' ');
            db_buf_str(&out, col_type_name(col->type));
            if (col->primary_key) db_buf_str(&out, " PRIMARY KEY");
            if (col->autoinc) db_buf_str(&out, " AUTOINCREMENT");
            if (col->not_null && !col->primary_key) db_buf_str(&out, " NOT NULL");
            if (col->unique && !col->primary_key) db_buf_str(&out, " UNIQUE");
        }
        db_buf_str(&out, ");\n");
        for (int64_t r = 0; r < t->nrows; r++) {
            db_buf_str(&out, "INSERT INTO ");
            db_buf_str(&out, t->name);
            db_buf_str(&out, " VALUES (");
            for (int64_t c = 0; c < t->ncols; c++) {
                if (c > 0) db_buf_str(&out, ", ");
                const DbVal *v = &t->rows[r].cells[c];
                if (v->kind == DB_NULL) db_buf_str(&out, "NULL");
                else if (v->kind == DB_TEXT) sql_quote_str(&out, v->s);
                else db_val_format(v, &out);
            }
            db_buf_str(&out, ");\n");
        }
    }
    char *res = db_text_new(out.data ? out.data : "", (int64_t)out.len);
    db_buf_free(&out);
    return res;
}

/* ============================================================================
 * Native HTTP Warehouse Drivers (ClickHouse & Databricks, Zero Python)
 * ============================================================================ */

static bool str_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        if (db_strncasecmp(p, needle, nl) == 0) return true;
    }
    return false;
}

void *strand_db_clickhouse(const char *target, const char *sql) {
    if (!target || !target[0]) return db_error_table("clickhouse target is host or http://host:8123/");
    DbBuf url = {0};
    if (db_strncasecmp(target, "http://", 7) == 0 || db_strncasecmp(target, "https://", 8) == 0) {
        db_buf_str(&url, target);
    } else {
        db_buf_str(&url, "http://");
        db_buf_str(&url, target);
        if (!strchr(target, ':')) db_buf_str(&url, ":8123/");
        else if (!strchr(target, '/')) db_buf_ch(&url, '/');
    }
    DbBuf body = {0};
    db_buf_str(&body, sql ? sql : "");
    while (body.len > 0 && (isspace((unsigned char)body.data[body.len - 1]) || body.data[body.len - 1] == ';')) {
        body.data[--body.len] = '\0';
    }
    if (!str_contains_ci(body.data ? body.data : "", "FORMAT")) {
        db_buf_str(&body, "\nFORMAT CSVWithNames");
    }
    char *resp = strand_http("POST", url.data, body.data ? body.data : "", "Content-Type: text/plain");
    db_buf_free(&url);
    db_buf_free(&body);
    if (!resp || !resp[0]) {
        strand_data_free(resp);
        return db_error_table("clickhouse request returned no data");
    }
    void *tbl = strand_table_parse(resp, (int64_t)strlen(resp), ',');
    strand_data_free(resp);
    return tbl ? tbl : db_error_table("clickhouse response was not valid CSV");
}

static const char *json_skip_ws(const char *p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char *json_parse_str(const char *p, DbBuf *out) {
    if (!p || *p != '"') return NULL;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
                case '"': db_buf_ch(out, '"'); break;
                case '\\': db_buf_ch(out, '\\'); break;
                case '/': db_buf_ch(out, '/'); break;
                case 'n': db_buf_ch(out, '\n'); break;
                case 'r': db_buf_ch(out, '\r'); break;
                case 't': db_buf_ch(out, '\t'); break;
                default: db_buf_ch(out, *p); break;
            }
            p++;
        } else {
            db_buf_ch(out, *p++);
        }
    }
    return *p == '"' ? p + 1 : NULL;
}

static const char *json_skip_val(const char *p) {
    p = json_skip_ws(p);
    if (!p || !*p) return p;
    if (*p == '"') {
        DbBuf tmp = {0};
        p = json_parse_str(p, &tmp);
        db_buf_free(&tmp);
        return p;
    }
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 1;
        p++;
        while (*p && depth > 0) {
            if (*p == '"') {
                DbBuf tmp = {0};
                p = json_parse_str(p, &tmp);
                db_buf_free(&tmp);
                if (!p) return NULL;
            } else {
                if (*p == open) depth++;
                else if (*p == close) depth--;
                p++;
            }
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;
    return p;
}

static const char *json_find_key(const char *obj, const char *key) {
    const char *p = json_skip_ws(obj);
    if (!p || *p != '{') return NULL;
    p++;
    while (*p) {
        p = json_skip_ws(p);
        if (*p == '}') return NULL;
        DbBuf k = {0};
        p = json_parse_str(p, &k);
        if (!p) { db_buf_free(&k); return NULL; }
        p = json_skip_ws(p);
        if (*p != ':') { db_buf_free(&k); return NULL; }
        p = json_skip_ws(p + 1);
        bool match = k.data && strcmp(k.data, key) == 0;
        db_buf_free(&k);
        if (match) return p;
        p = json_skip_val(p);
        if (!p) return NULL;
        p = json_skip_ws(p);
        if (*p == ',') p++;
    }
    return NULL;
}

void *strand_db_databricks(const char *target, const char *sql) {
    if (!target) return db_error_table("databricks target is host;token;warehouse_id");
    const char *s1 = strchr(target, ';');
    const char *s2 = s1 ? strchr(s1 + 1, ';') : NULL;
    if (!s1 || !s2 || s1 == target || s2 == s1 + 1 || !s2[1]) {
        return db_error_table("databricks target is host;token;warehouse_id");
    }
    char *host = db_strndup(target, (size_t)(s1 - target));
    char *token = db_strndup(s1 + 1, (size_t)(s2 - (s1 + 1)));
    char *wh = db_strdup(s2 + 1);

    DbBuf url = {0};
    if (db_strncasecmp(host, "http://", 7) != 0 && db_strncasecmp(host, "https://", 8) != 0) {
        db_buf_str(&url, "https://");
    }
    db_buf_str(&url, host);
    while (url.len > 0 && url.data[url.len - 1] == '/') url.data[--url.len] = '\0';
    db_buf_str(&url, "/api/2.0/sql/statements");

    char *q_wh = strand_json_quote(wh);
    char *q_sql = strand_json_quote(sql ? sql : "");
    DbBuf payload = {0};
    db_buf_str(&payload, "{\"warehouse_id\":");
    db_buf_str(&payload, q_wh);
    db_buf_str(&payload, ",\"statement\":");
    db_buf_str(&payload, q_sql);
    db_buf_str(&payload, ",\"wait_timeout\":\"50s\",\"disposition\":\"INLINE\",\"format\":\"JSON_ARRAY\"}");
    strand_data_free(q_wh);
    strand_data_free(q_sql);

    DbBuf hdrs = {0};
    db_buf_str(&hdrs, "Authorization: Bearer ");
    db_buf_str(&hdrs, token);
    db_buf_str(&hdrs, "\nContent-Type: application/json");

    char *resp = strand_http("POST", url.data, payload.data, hdrs.data);
    free(host); free(token); free(wh);
    db_buf_free(&url); db_buf_free(&payload); db_buf_free(&hdrs);

    if (!resp || !resp[0]) {
        strand_data_free(resp);
        return db_error_table("databricks request returned no data");
    }

    const char *status = json_find_key(resp, "status");
    const char *state = status ? json_find_key(status, "state") : NULL;
    if (state && *state == '"') {
        DbBuf st = {0};
        json_parse_str(state, &st);
        if (st.data && st.data[0] && strcmp(st.data, "SUCCEEDED") != 0) {
            const char *err_obj = json_find_key(status, "error");
            const char *err_msg = err_obj ? json_find_key(err_obj, "message") : NULL;
            DbBuf em = {0};
            if (err_msg && *err_msg == '"') json_parse_str(err_msg, &em);
            void *et = db_error_table(em.data && em.data[0] ? em.data : st.data);
            db_buf_free(&em);
            db_buf_free(&st);
            strand_data_free(resp);
            return et;
        }
        db_buf_free(&st);
    }

    DbBuf csv = {0};
    const char *manifest = json_find_key(resp, "manifest");
    const char *schema = manifest ? json_find_key(manifest, "schema") : NULL;
    const char *cols = schema ? json_find_key(schema, "columns") : NULL;
    if (cols && *cols == '[') {
        const char *p = cols + 1;
        int col_i = 0;
        while (*p) {
            p = json_skip_ws(p);
            if (*p == ']') break;
            if (*p == '{') {
                const char *cname = json_find_key(p, "name");
                if (col_i > 0) db_buf_ch(&csv, ',');
                if (cname && *cname == '"') {
                    DbBuf cn = {0};
                    json_parse_str(cname, &cn);
                    db_buf_csv_cell(&csv, cn.data ? cn.data : "");
                    db_buf_free(&cn);
                }
                col_i++;
            }
            p = json_skip_val(p);
            if (!p) break;
            p = json_skip_ws(p);
            if (*p == ',') p++;
        }
        db_buf_ch(&csv, '\n');
    }

    const char *result = json_find_key(resp, "result");
    const char *arr = result ? json_find_key(result, "data_array") : NULL;
    if (arr && *arr == '[') {
        const char *p = arr + 1;
        while (*p) {
            p = json_skip_ws(p);
            if (*p == ']') break;
            if (*p == '[') {
                const char *q = p + 1;
                int ci = 0;
                while (*q) {
                    q = json_skip_ws(q);
                    if (*q == ']') { q++; break; }
                    if (ci > 0) db_buf_ch(&csv, ',');
                    if (*q == '"') {
                        DbBuf cell = {0};
                        q = json_parse_str(q, &cell);
                        db_buf_csv_cell(&csv, cell.data ? cell.data : "");
                        db_buf_free(&cell);
                    } else if (strncmp(q, "null", 4) == 0) {
                        q += 4;
                    } else {
                        const char *start = q;
                        q = json_skip_val(q);
                        if (q && q > start) {
                            char *raw = db_strndup(start, (size_t)(q - start));
                            db_buf_csv_cell(&csv, raw);
                            free(raw);
                        }
                    }
                    ci++;
                    if (!q) break;
                    q = json_skip_ws(q);
                    if (*q == ',') q++;
                }
                db_buf_ch(&csv, '\n');
                p = q;
            } else {
                p = json_skip_val(p);
            }
            if (!p) break;
            p = json_skip_ws(p);
            if (*p == ',') p++;
        }
    }
    strand_data_free(resp);
    if (csv.len == 0) {
        db_buf_free(&csv);
        return db_ok_table();
    }
    void *tbl = strand_table_parse(csv.data, (int64_t)csv.len, ',');
    db_buf_free(&csv);
    return tbl;
}
