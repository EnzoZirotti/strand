/*
 * Strand Native Data Engineering, ETL & Apache Parquet Engine (strand_etl.c)
 *
 * Pure C11, zero third-party dependencies, GCC & MSVC compatible:
 *   - Schema validation (required, int, float, bool, email, min, max,
 *     min_len, max_len, in, unique, starts, ends, contains, regex)
 *   - Data quality profiling (types, null counts, distinct counts, stats)
 *   - Key-based & full-row deduplication (keep first / last + duplicates audit)
 *   - Incremental Change Data Capture (CDC diff, apply_cdc, watermark persistence,
 *     incremental filter_since)
 *   - Native Apache Parquet v1 binary writer & reader with Thrift Compact
 *     Protocol metadata, PLAIN & RLE_DICTIONARY decoding, and schema inspection
 */

#include "strand_rt.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Shared Helpers
 * ============================================================================ */

static const char *etl_cstr(const char *s) {
    return s ? s : "";
}

static char *etl_text_new(const char *data, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (data && len > 0) memcpy(out, data, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

static char *etl_text_dup(const char *s) {
    s = etl_cstr(s);
    return etl_text_new(s, (int64_t)strlen(s));
}

static char *etl_c_strdup(const char *s) {
    s = etl_cstr(s);
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
} EtlBuf;

static int eb_grow(EtlBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 1;
    size_t cap = b->cap ? b->cap * 2 : 128;
    while (cap < b->len + extra + 1) cap *= 2;
    uint8_t *n = (uint8_t *)realloc(b->data, cap);
    if (!n) return 0;
    b->data = n;
    b->cap = cap;
    return 1;
}

static void eb_put_byte(EtlBuf *b, uint8_t v) {
    if (!eb_grow(b, 1)) return;
    b->data[b->len++] = v;
}

static void eb_put_bytes(EtlBuf *b, const void *p, size_t n) {
    if (n == 0) return;
    if (!eb_grow(b, n)) return;
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void eb_put_str(EtlBuf *b, const char *s) {
    s = etl_cstr(s);
    eb_put_bytes(b, s, strlen(s));
}

static void eb_put_u32_le(EtlBuf *b, uint32_t v) {
    uint8_t tmp[4];
    tmp[0] = (uint8_t)(v & 0xFFu);
    tmp[1] = (uint8_t)((v >> 8) & 0xFFu);
    tmp[2] = (uint8_t)((v >> 16) & 0xFFu);
    tmp[3] = (uint8_t)((v >> 24) & 0xFFu);
    eb_put_bytes(b, tmp, 4);
}

static void eb_put_i64_le(EtlBuf *b, int64_t v) {
    uint64_t u = (uint64_t)v;
    uint8_t tmp[8];
    for (int i = 0; i < 8; i++) tmp[i] = (uint8_t)((u >> (8 * i)) & 0xFFu);
    eb_put_bytes(b, tmp, 8);
}

static void eb_put_f64_le(EtlBuf *b, double v) {
    uint64_t u = 0;
    memcpy(&u, &v, 8);
    eb_put_i64_le(b, (int64_t)u);
}

static int strncasecmp_etl(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (!ca && !cb) return 0;
        int da = tolower(ca);
        int db = tolower(cb);
        if (da != db) return da - db;
    }
    return 0;
}

static int etl_is_null_str(const char *s) {
    if (!s) return 1;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return 1;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    if (len == 0) return 1;
    if (len == 4 && (strncasecmp_etl(s, "null", 4) == 0 || strncasecmp_etl(s, "none", 4) == 0)) return 1;
    if (len == 2 && strncasecmp_etl(s, "na", 2) == 0) return 1;
    if (len == 3 && strncasecmp_etl(s, "nan", 3) == 0) return 1;
    return 0;
}

static int etl_parse_int64_strict(const char *s, int64_t *out) {
    if (!s) return 0;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (end == s) return 0;
    while (*end && isspace((unsigned char)*end)) end++;
    if (*end != '\0') return 0;
    if (out) *out = (int64_t)v;
    return 1;
}

static int etl_parse_double_strict(const char *s, double *out) {
    if (!s) return 0;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s) return 0;
    while (*end && isspace((unsigned char)*end)) end++;
    if (*end != '\0') return 0;
    if (!isfinite(v)) return 0;
    if (out) *out = v;
    return 1;
}

static int etl_parse_bool_strict(const char *s, int *out) {
    if (!s) return 0;
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    if ((n == 4 && strncasecmp_etl(s, "true", 4) == 0) ||
        (n == 1 && s[0] == '1') ||
        (n == 3 && strncasecmp_etl(s, "yes", 3) == 0)) {
        if (out) *out = 1;
        return 1;
    }
    if ((n == 5 && strncasecmp_etl(s, "false", 5) == 0) ||
        (n == 1 && s[0] == '0') ||
        (n == 2 && strncasecmp_etl(s, "no", 2) == 0)) {
        if (out) *out = 0;
        return 1;
    }
    return 0;
}

static int etl_is_email(const char *s) {
    if (!s || !*s) return 0;
    const char *at = NULL;
    for (const char *p = s; *p; p++) {
        if (isspace((unsigned char)*p)) return 0;
        if (*p == '@') {
            if (at) return 0;
            at = p;
        }
    }
    if (!at || at == s) return 0;
    const char *dom = at + 1;
    if (!*dom || *dom == '.') return 0;
    const char *dot = strrchr(dom, '.');
    if (!dot || dot == dom || !dot[1]) return 0;
    return 1;
}

/* ============================================================================
 * Pure-C11 Lightweight Regex Matcher
 * Supports: ^, $, ., *, +, ?, [abc], [a-z], [^a-z], \d, \w, \s, {n}, {n,m}
 * ============================================================================ */

static int rx_match_atom(const char *p, char c, const char **next_p) {
    if (!c) return 0;
    if (*p == '.') {
        *next_p = p + 1;
        return c != '\n';
    }
    if (*p == '\\' && p[1]) {
        *next_p = p + 2;
        if (p[1] == 'd') return isdigit((unsigned char)c) != 0;
        if (p[1] == 'w') return isalnum((unsigned char)c) != 0 || c == '_';
        if (p[1] == 's') return isspace((unsigned char)c) != 0;
        if (p[1] == 'D') return isdigit((unsigned char)c) == 0;
        if (p[1] == 'W') return isalnum((unsigned char)c) == 0 && c != '_';
        if (p[1] == 'S') return isspace((unsigned char)c) == 0;
        return c == p[1];
    }
    if (*p == '[') {
        const char *q = p + 1;
        int neg = 0;
        if (*q == '^') { neg = 1; q++; }
        int hit = 0;
        int first = 1;
        while (*q && (*q != ']' || first)) {
            first = 0;
            if (q[1] == '-' && q[2] && q[2] != ']') {
                unsigned char lo = (unsigned char)q[0];
                unsigned char hi = (unsigned char)q[2];
                unsigned char uc = (unsigned char)c;
                if (uc >= lo && uc <= hi) hit = 1;
                q += 3;
            } else {
                if (c == *q) hit = 1;
                q++;
            }
        }
        *next_p = (*q == ']') ? q + 1 : q;
        return neg ? !hit : hit;
    }
    *next_p = p + 1;
    return c == *p;
}

static const char *rx_atom_end(const char *p) {
    if (*p == '\\' && p[1]) return p + 2;
    if (*p == '[') {
        const char *q = p + 1;
        if (*q == '^') q++;
        if (*q == ']') q++;
        while (*q && *q != ']') q++;
        return (*q == ']') ? q + 1 : q;
    }
    return *p ? p + 1 : p;
}

static int rx_match_here(const char *p, const char *s, int depth) {
    if (depth > 256) return 0;
    if (!*p) return 1;
    if (*p == '$' && !p[1]) return *s == '\0';

    const char *ae = rx_atom_end(p);
    int min_r = 1, max_r = 1;
    const char *rest = ae;

    if (*ae == '*') { min_r = 0; max_r = 1000000; rest = ae + 1; }
    else if (*ae == '+') { min_r = 1; max_r = 1000000; rest = ae + 1; }
    else if (*ae == '?') { min_r = 0; max_r = 1; rest = ae + 1; }
    else if (*ae == '{') {
        const char *q = ae + 1;
        if (isdigit((unsigned char)*q)) {
            int lo = (int)strtol(q, (char **)&q, 10);
            int hi = lo;
            if (*q == ',') {
                q++;
                if (isdigit((unsigned char)*q)) hi = (int)strtol(q, (char **)&q, 10);
                else hi = 1000000;
            }
            if (*q == '}') {
                min_r = lo;
                max_r = hi;
                rest = q + 1;
            }
        }
    }

    if (min_r == 1 && max_r == 1) {
        const char *np = NULL;
        if (*s && rx_match_atom(p, *s, &np)) {
            return rx_match_here(rest, s + 1, depth + 1);
        }
        return 0;
    }

    /* Count max greedy matches */
    int count = 0;
    const char *cur = s;
    while (count < max_r && *cur) {
        const char *np = NULL;
        if (!rx_match_atom(p, *cur, &np)) break;
        cur++;
        count++;
    }
    for (int k = count; k >= min_r; k--) {
        if (rx_match_here(rest, s + k, depth + 1)) return 1;
    }
    return 0;
}

static int etl_regex_match(const char *pattern, const char *text) {
    pattern = etl_cstr(pattern);
    text = etl_cstr(text);
    if (*pattern == '^') {
        return rx_match_here(pattern + 1, text, 0);
    }
    const char *s = text;
    do {
        if (rx_match_here(pattern, s, 0)) return 1;
    } while (*s++);
    return 0;
}

/* ============================================================================
 * Key-Column Parsing & Composite Key Hashing
 * ============================================================================ */

typedef struct {
    int64_t *cols;
    int64_t count;
} KeyCols;

static KeyCols parse_key_cols(const void *tbl, const char *csv) {
    KeyCols kc = {NULL, 0};
    int64_t ncols = strand_csv_cols(tbl);
    if (ncols <= 0) return kc;
    csv = etl_cstr(csv);
    while (*csv && isspace((unsigned char)*csv)) csv++;
    if (!*csv) {
        kc.cols = (int64_t *)malloc((size_t)ncols * sizeof(int64_t));
        if (!kc.cols) return kc;
        for (int64_t c = 0; c < ncols; c++) kc.cols[c] = c;
        kc.count = ncols;
        return kc;
    }
    int64_t cap = 8;
    kc.cols = (int64_t *)malloc((size_t)cap * sizeof(int64_t));
    if (!kc.cols) return kc;

    const char *p = csv;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',') p++;
        const char *end = p;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        size_t n = (size_t)(end - start);
        if (n > 0) {
            char *name = (char *)malloc(n + 1);
            if (name) {
                memcpy(name, start, n);
                name[n] = '\0';
                int64_t idx = strand_csv_header(tbl, name);
                free(name);
                if (idx >= 0) {
                    if (kc.count >= cap) {
                        cap *= 2;
                        int64_t *nc = (int64_t *)realloc(kc.cols, (size_t)cap * sizeof(int64_t));
                        if (nc) kc.cols = nc;
                    }
                    if (kc.count < cap) kc.cols[kc.count++] = idx;
                }
            }
        }
    }
    return kc;
}

static char *build_row_key(const void *tbl, int64_t row, const KeyCols *kc) {
    EtlBuf b = {NULL, 0, 0};
    for (int64_t i = 0; i < kc->count; i++) {
        if (i > 0) eb_put_byte(&b, 0x1F);
        const char *cell = strand_csv_at(tbl, row, kc->cols[i]);
        eb_put_str(&b, cell ? cell : "");
    }
    eb_put_byte(&b, 0);
    return (char *)b.data;
}

typedef struct {
    char *key;
    int64_t row_idx;
    int used;
} RowHashEntry;

typedef struct {
    RowHashEntry *entries;
    size_t cap;
    size_t len;
} RowHash;

static uint64_t fnv1a_hash(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint64_t)(*p);
        h *= 1099511628211ULL;
    }
    return h;
}

static void rh_init(RowHash *rh, size_t expected) {
    size_t cap = 32;
    while (cap < expected * 2 + 8) cap *= 2;
    rh->entries = (RowHashEntry *)calloc(cap, sizeof(RowHashEntry));
    rh->cap = cap;
    rh->len = 0;
}

static void rh_free(RowHash *rh) {
    if (!rh->entries) return;
    for (size_t i = 0; i < rh->cap; i++) {
        if (rh->entries[i].used) free(rh->entries[i].key);
    }
    free(rh->entries);
    rh->entries = NULL;
    rh->cap = 0;
    rh->len = 0;
}

static int64_t rh_find(const RowHash *rh, const char *key) {
    if (!rh->entries || rh->cap == 0) return -1;
    size_t mask = rh->cap - 1;
    size_t idx = (size_t)fnv1a_hash(key) & mask;
    while (rh->entries[idx].used) {
        if (strcmp(rh->entries[idx].key, key) == 0) return rh->entries[idx].row_idx;
        idx = (idx + 1) & mask;
    }
    return -1;
}

static void rh_put(RowHash *rh, char *owned_key, int64_t row_idx, int overwrite) {
    if (!rh->entries || rh->cap == 0) { free(owned_key); return; }
    size_t mask = rh->cap - 1;
    size_t idx = (size_t)fnv1a_hash(owned_key) & mask;
    while (rh->entries[idx].used) {
        if (strcmp(rh->entries[idx].key, owned_key) == 0) {
            if (overwrite) rh->entries[idx].row_idx = row_idx;
            free(owned_key);
            return;
        }
        idx = (idx + 1) & mask;
    }
    rh->entries[idx].key = owned_key;
    rh->entries[idx].row_idx = row_idx;
    rh->entries[idx].used = 1;
    rh->len++;
}

/* ============================================================================
 * 1. Schema Validation & Data Quality Profiling
 * ============================================================================ */

typedef struct {
    int64_t row;
    char *col;
    char *val;
    char *rule;
    char *msg;
} EtlError;

typedef struct {
    EtlError *items;
    int64_t len;
    int64_t cap;
} EtlErrorList;

static void err_push(EtlErrorList *el, int64_t row, const char *col, const char *val, const char *rule, const char *msg) {
    if (el->len >= el->cap) {
        int64_t ncap = el->cap ? el->cap * 2 : 32;
        EtlError *ni = (EtlError *)realloc(el->items, (size_t)ncap * sizeof(EtlError));
        if (!ni) return;
        el->items = ni;
        el->cap = ncap;
    }
    EtlError *e = &el->items[el->len++];
    e->row = row;
    e->col = etl_c_strdup(col);
    e->val = etl_c_strdup(val);
    e->rule = etl_c_strdup(rule);
    e->msg = etl_c_strdup(msg);
}

static void err_free(EtlErrorList *el) {
    for (int64_t i = 0; i < el->len; i++) {
        free(el->items[i].col);
        free(el->items[i].val);
        free(el->items[i].rule);
        free(el->items[i].msg);
    }
    free(el->items);
    el->items = NULL;
    el->len = el->cap = 0;
}

static int check_single_rule(const char *val, const char *rule_str, char *msg_buf, size_t msg_sz) {
    /* Trim whitespace around rule_str */
    while (*rule_str && isspace((unsigned char)*rule_str)) rule_str++;
    size_t rlen = strlen(rule_str);
    while (rlen > 0 && isspace((unsigned char)rule_str[rlen - 1])) rlen--;
    if (rlen == 0) return 1;

    char rule[256];
    if (rlen >= sizeof(rule)) rlen = sizeof(rule) - 1;
    memcpy(rule, rule_str, rlen);
    rule[rlen] = '\0';

    int is_null = etl_is_null_str(val);

    if (strcmp(rule, "required") == 0 || strcmp(rule, "not_null") == 0) {
        if (is_null) {
            snprintf(msg_buf, msg_sz, "value is required");
            return 0;
        }
        return 1;
    }
    if (strcmp(rule, "unique") == 0) {
        /* Handled at column pass level */
        return 1;
    }

    /* Other rules skip empty values unless 'required' was also specified */
    if (is_null) return 1;

    if (strcmp(rule, "int") == 0) {
        if (!etl_parse_int64_strict(val, NULL)) {
            snprintf(msg_buf, msg_sz, "expected integer, got '%s'", val);
            return 0;
        }
        return 1;
    }
    if (strcmp(rule, "float") == 0 || strcmp(rule, "number") == 0) {
        if (!etl_parse_double_strict(val, NULL)) {
            snprintf(msg_buf, msg_sz, "expected number, got '%s'", val);
            return 0;
        }
        return 1;
    }
    if (strcmp(rule, "bool") == 0) {
        if (!etl_parse_bool_strict(val, NULL)) {
            snprintf(msg_buf, msg_sz, "expected bool, got '%s'", val);
            return 0;
        }
        return 1;
    }
    if (strcmp(rule, "email") == 0) {
        if (!etl_is_email(val)) {
            snprintf(msg_buf, msg_sz, "invalid email '%s'", val);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "min:", 4) == 0) {
        double lo = atof(rule + 4);
        double v = 0.0;
        if (!etl_parse_double_strict(val, &v) || v < lo) {
            snprintf(msg_buf, msg_sz, "value '%s' below min %s", val, rule + 4);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "max:", 4) == 0) {
        double hi = atof(rule + 4);
        double v = 0.0;
        if (!etl_parse_double_strict(val, &v) || v > hi) {
            snprintf(msg_buf, msg_sz, "value '%s' exceeds max %s", val, rule + 4);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "min_len:", 8) == 0) {
        int64_t lo = strtoll(rule + 8, NULL, 10);
        if ((int64_t)strlen(val) < lo) {
            snprintf(msg_buf, msg_sz, "length %lld < min_len %lld", (long long)strlen(val), (long long)lo);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "max_len:", 8) == 0) {
        int64_t hi = strtoll(rule + 8, NULL, 10);
        if ((int64_t)strlen(val) > hi) {
            snprintf(msg_buf, msg_sz, "length %lld > max_len %lld", (long long)strlen(val), (long long)hi);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "in:", 3) == 0) {
        const char *list = rule + 3;
        const char *p = list;
        int matched = 0;
        while (*p) {
            const char *q = strchr(p, ',');
            size_t len = q ? (size_t)(q - p) : strlen(p);
            if (strlen(val) == len && memcmp(val, p, len) == 0) {
                matched = 1;
                break;
            }
            if (!q) break;
            p = q + 1;
        }
        if (!matched) {
            snprintf(msg_buf, msg_sz, "'%s' not in [%s]", val, list);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "starts:", 7) == 0) {
        size_t plen = strlen(rule + 7);
        if (strncmp(val, rule + 7, plen) != 0) {
            snprintf(msg_buf, msg_sz, "'%s' must start with '%s'", val, rule + 7);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "ends:", 5) == 0) {
        size_t slen = strlen(rule + 5);
        size_t vlen = strlen(val);
        if (vlen < slen || strcmp(val + vlen - slen, rule + 5) != 0) {
            snprintf(msg_buf, msg_sz, "'%s' must end with '%s'", val, rule + 5);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "contains:", 9) == 0) {
        if (!strstr(val, rule + 9)) {
            snprintf(msg_buf, msg_sz, "'%s' must contain '%s'", val, rule + 9);
            return 0;
        }
        return 1;
    }
    if (strncmp(rule, "regex:", 6) == 0 || strncmp(rule, "pattern:", 8) == 0) {
        const char *pat = (rule[0] == 'r') ? rule + 6 : rule + 8;
        if (!etl_regex_match(pat, val)) {
            snprintf(msg_buf, msg_sz, "'%s' failed regex /%s/", val, pat);
            return 0;
        }
        return 1;
    }
    return 1;
}

static void run_validation(const void *tbl, const void *rules_map, EtlErrorList *el, uint8_t *row_bad, char **row_err) {
    int64_t nrows = strand_csv_rows(tbl);
    void *keys = strand_map_keys(rules_map);
    int64_t nkeys = strand_list_len(keys);

    for (int64_t k = 0; k < nkeys; k++) {
        const char *col_name = strand_list_get(keys, k);
        const char *spec = strand_map_get(rules_map, col_name);
        if (!col_name || !spec) continue;
        int64_t col_idx = strand_csv_header(tbl, col_name);
        if (col_idx < 0) {
            err_push(el, 0, col_name, "", "missing_column", "required column missing from table");
            continue;
        }

        /* Check if 'unique' rule is present in spec */
        int want_unique = 0;
        {
            const char *p = spec;
            while (*p) {
                const char *bar = strchr(p, '|');
                size_t len = bar ? (size_t)(bar - p) : strlen(p);
                while (len > 0 && isspace((unsigned char)*p)) { p++; len--; }
                while (len > 0 && isspace((unsigned char)p[len - 1])) len--;
                if (len == 6 && memcmp(p, "unique", 6) == 0) want_unique = 1;
                if (!bar) break;
                p = bar + 1;
            }
        }

        RowHash seen = {NULL, 0, 0};
        if (want_unique && nrows > 1) rh_init(&seen, (size_t)nrows);

        for (int64_t r = 1; r < nrows; r++) {
            const char *val = strand_csv_at(tbl, r, col_idx);
            val = val ? val : "";

            if (want_unique && !etl_is_null_str(val)) {
                int64_t prev = rh_find(&seen, val);
                if (prev >= 0) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "duplicate value '%s' (first seen at row %lld)", val, (long long)prev);
                    err_push(el, r, col_name, val, "unique", msg);
                    if (row_bad) row_bad[r] = 1;
                    if (row_err && !row_err[r]) {
                        char full[320];
                        snprintf(full, sizeof(full), "%s: %s", col_name, msg);
                        row_err[r] = etl_c_strdup(full);
                    }
                } else {
                    rh_put(&seen, etl_c_strdup(val), r, 0);
                }
            }

            const char *p = spec;
            while (*p) {
                const char *bar = strchr(p, '|');
                size_t len = bar ? (size_t)(bar - p) : strlen(p);
                char one[256];
                if (len >= sizeof(one)) len = sizeof(one) - 1;
                memcpy(one, p, len);
                one[len] = '\0';
                char msg[256];
                msg[0] = '\0';
                if (!check_single_rule(val, one, msg, sizeof(msg))) {
                    err_push(el, r, col_name, val, one, msg);
                    if (row_bad) row_bad[r] = 1;
                    if (row_err && !row_err[r]) {
                        char full[320];
                        snprintf(full, sizeof(full), "%s: %s", col_name, msg);
                        row_err[r] = etl_c_strdup(full);
                    }
                }
                if (!bar) break;
                p = bar + 1;
            }
        }
        rh_free(&seen);
    }
    strand_list_free(keys);
}

void *strand_etl_validate(const void *tbl, const void *rules_map) {
    EtlErrorList el = {NULL, 0, 0};
    run_validation(tbl, rules_map, &el, NULL, NULL);

    int64_t rows = 1 + el.len;
    int64_t cols = 5;
    char **cells = (char **)calloc((size_t)(rows * cols), sizeof(char *));
    cells[0] = etl_text_dup("row");
    cells[1] = etl_text_dup("column");
    cells[2] = etl_text_dup("value");
    cells[3] = etl_text_dup("rule");
    cells[4] = etl_text_dup("message");

    for (int64_t i = 0; i < el.len; i++) {
        char rb[32];
        snprintf(rb, sizeof(rb), "%lld", (long long)el.items[i].row);
        int64_t base = (i + 1) * cols;
        cells[base + 0] = etl_text_dup(rb);
        cells[base + 1] = etl_text_dup(el.items[i].col);
        cells[base + 2] = etl_text_dup(el.items[i].val);
        cells[base + 3] = etl_text_dup(el.items[i].rule);
        cells[base + 4] = etl_text_dup(el.items[i].msg);
    }
    err_free(&el);
    return strand_csv_from_grid(cells, rows, cols);
}

bool strand_etl_is_valid(const void *tbl, const void *rules_map) {
    EtlErrorList el = {NULL, 0, 0};
    run_validation(tbl, rules_map, &el, NULL, NULL);
    bool ok = (el.len == 0);
    err_free(&el);
    return ok;
}

void *strand_etl_valid_rows(const void *tbl, const void *rules_map) {
    int64_t nrows = strand_csv_rows(tbl);
    int64_t ncols = strand_csv_cols(tbl);
    if (nrows <= 0 || ncols <= 0) return strand_table_parse("", 0, ',');
    uint8_t *bad = (uint8_t *)calloc((size_t)nrows, 1);
    EtlErrorList el = {NULL, 0, 0};
    run_validation(tbl, rules_map, &el, bad, NULL);
    err_free(&el);

    int64_t keep = 1;
    for (int64_t r = 1; r < nrows; r++) if (!bad[r]) keep++;

    char **cells = (char **)calloc((size_t)(keep * ncols), sizeof(char *));
    for (int64_t c = 0; c < ncols; c++) cells[c] = etl_text_dup(strand_csv_at(tbl, 0, c));
    int64_t out_r = 1;
    for (int64_t r = 1; r < nrows; r++) {
        if (bad[r]) continue;
        for (int64_t c = 0; c < ncols; c++) {
            cells[out_r * ncols + c] = etl_text_dup(strand_csv_at(tbl, r, c));
        }
        out_r++;
    }
    free(bad);
    return strand_csv_from_grid(cells, keep, ncols);
}

void *strand_etl_invalid_rows(const void *tbl, const void *rules_map) {
    int64_t nrows = strand_csv_rows(tbl);
    int64_t ncols = strand_csv_cols(tbl);
    if (nrows <= 0 || ncols <= 0) return strand_table_parse("", 0, ',');
    uint8_t *bad = (uint8_t *)calloc((size_t)nrows, 1);
    char **errs = (char **)calloc((size_t)nrows, sizeof(char *));
    EtlErrorList el = {NULL, 0, 0};
    run_validation(tbl, rules_map, &el, bad, errs);
    err_free(&el);

    int64_t keep = 1;
    for (int64_t r = 1; r < nrows; r++) if (bad[r]) keep++;

    int64_t out_cols = ncols + 1;
    char **cells = (char **)calloc((size_t)(keep * out_cols), sizeof(char *));
    for (int64_t c = 0; c < ncols; c++) cells[c] = etl_text_dup(strand_csv_at(tbl, 0, c));
    cells[ncols] = etl_text_dup("_error");

    int64_t out_r = 1;
    for (int64_t r = 1; r < nrows; r++) {
        if (!bad[r]) continue;
        for (int64_t c = 0; c < ncols; c++) {
            cells[out_r * out_cols + c] = etl_text_dup(strand_csv_at(tbl, r, c));
        }
        cells[out_r * out_cols + ncols] = etl_text_dup(errs[r] ? errs[r] : "invalid");
        out_r++;
    }
    for (int64_t r = 0; r < nrows; r++) free(errs[r]);
    free(errs);
    free(bad);
    return strand_csv_from_grid(cells, keep, out_cols);
}

void *strand_etl_profile(const void *tbl) {
    int64_t nrows = strand_csv_rows(tbl);
    int64_t ncols = strand_csv_cols(tbl);
    int64_t data_rows = nrows > 1 ? nrows - 1 : 0;
    int64_t out_rows = 1 + (ncols > 0 ? ncols : 0);
    int64_t out_cols = 9;
    char **cells = (char **)calloc((size_t)(out_rows * out_cols), sizeof(char *));
    const char *hdrs[9] = {"column", "rows", "non_null", "nulls", "distinct", "inferred_type", "min", "max", "mean"};
    for (int64_t i = 0; i < 9; i++) cells[i] = etl_text_dup(hdrs[i]);

    for (int64_t c = 0; c < ncols; c++) {
        const char *cname = strand_csv_at(tbl, 0, c);
        int64_t non_null = 0, nulls = 0;
        int all_int = 1, all_num = 1, all_bool = 1;
        double mn = 0.0, mx = 0.0, sum = 0.0;
        int64_t nnum = 0;
        RowHash uniq = {NULL, 0, 0};
        rh_init(&uniq, (size_t)(data_rows > 4 ? data_rows : 4));

        for (int64_t r = 1; r < nrows; r++) {
            const char *v = strand_csv_at(tbl, r, c);
            if (etl_is_null_str(v)) {
                nulls++;
                continue;
            }
            non_null++;
            if (rh_find(&uniq, v) < 0) rh_put(&uniq, etl_c_strdup(v), r, 0);
            int64_t iv = 0;
            double dv = 0.0;
            if (!etl_parse_int64_strict(v, &iv)) all_int = 0;
            if (etl_parse_double_strict(v, &dv)) {
                if (nnum == 0 || dv < mn) mn = dv;
                if (nnum == 0 || dv > mx) mx = dv;
                sum += dv;
                nnum++;
            } else {
                all_num = 0;
            }
            if (!etl_parse_bool_strict(v, NULL)) all_bool = 0;
        }
        int64_t distinct = (int64_t)uniq.len;
        rh_free(&uniq);

        const char *itype = "text";
        if (non_null == 0) itype = "empty";
        else if (all_int) itype = "int";
        else if (all_num) itype = "float";
        else if (all_bool) itype = "bool";

        char b_rows[32], b_nn[32], b_null[32], b_dist[32], b_min[48], b_max[48], b_mean[48];
        snprintf(b_rows, sizeof(b_rows), "%lld", (long long)data_rows);
        snprintf(b_nn, sizeof(b_nn), "%lld", (long long)non_null);
        snprintf(b_null, sizeof(b_null), "%lld", (long long)nulls);
        snprintf(b_dist, sizeof(b_dist), "%lld", (long long)distinct);
        if (all_num && nnum > 0) {
            snprintf(b_min, sizeof(b_min), "%.6g", mn);
            snprintf(b_max, sizeof(b_max), "%.6g", mx);
            snprintf(b_mean, sizeof(b_mean), "%.6g", sum / (double)nnum);
        } else {
            b_min[0] = b_max[0] = b_mean[0] = '\0';
        }

        int64_t base = (c + 1) * out_cols;
        cells[base + 0] = etl_text_dup(cname);
        cells[base + 1] = etl_text_dup(b_rows);
        cells[base + 2] = etl_text_dup(b_nn);
        cells[base + 3] = etl_text_dup(b_null);
        cells[base + 4] = etl_text_dup(b_dist);
        cells[base + 5] = etl_text_dup(itype);
        cells[base + 6] = etl_text_dup(b_min);
        cells[base + 7] = etl_text_dup(b_max);
        cells[base + 8] = etl_text_dup(b_mean);
    }
    return strand_csv_from_grid(cells, out_rows, out_cols);
}

/* ============================================================================
 * 2. Deduplication (keep="first" | "last", plus duplicate audit)
 * ============================================================================ */

static void *etl_dedup_impl(const void *tbl, const char *key_cols, int keep_last, int only_dups) {
    int64_t nrows = strand_csv_rows(tbl);
    int64_t ncols = strand_csv_cols(tbl);
    if (nrows <= 0 || ncols <= 0) return strand_table_parse("", 0, ',');
    KeyCols kc = parse_key_cols(tbl, key_cols);
    uint8_t *selected = (uint8_t *)calloc((size_t)nrows, 1);

    RowHash seen = {NULL, 0, 0};
    rh_init(&seen, (size_t)(nrows > 4 ? nrows : 4));

    if (!keep_last) {
        for (int64_t r = 1; r < nrows; r++) {
            char *k = build_row_key(tbl, r, &kc);
            if (rh_find(&seen, k) < 0) {
                rh_put(&seen, k, r, 0);
                if (!only_dups) selected[r] = 1;
            } else {
                free(k);
                if (only_dups) selected[r] = 1;
            }
        }
    } else {
        for (int64_t r = nrows - 1; r >= 1; r--) {
            char *k = build_row_key(tbl, r, &kc);
            if (rh_find(&seen, k) < 0) {
                rh_put(&seen, k, r, 0);
                if (!only_dups) selected[r] = 1;
            } else {
                free(k);
                if (only_dups) selected[r] = 1;
            }
        }
    }
    rh_free(&seen);
    free(kc.cols);

    int64_t out_rows = 1;
    for (int64_t r = 1; r < nrows; r++) if (selected[r]) out_rows++;

    char **cells = (char **)calloc((size_t)(out_rows * ncols), sizeof(char *));
    for (int64_t c = 0; c < ncols; c++) cells[c] = etl_text_dup(strand_csv_at(tbl, 0, c));
    int64_t out_r = 1;
    for (int64_t r = 1; r < nrows; r++) {
        if (!selected[r]) continue;
        for (int64_t c = 0; c < ncols; c++) {
            cells[out_r * ncols + c] = etl_text_dup(strand_csv_at(tbl, r, c));
        }
        out_r++;
    }
    free(selected);
    return strand_csv_from_grid(cells, out_rows, ncols);
}

void *strand_etl_dedup(const void *tbl, const char *key_cols) {
    return etl_dedup_impl(tbl, key_cols, 0, 0);
}

void *strand_etl_dedup_keep(const void *tbl, const char *key_cols, const char *keep) {
    int keep_last = (keep && strcmp(keep, "last") == 0);
    return etl_dedup_impl(tbl, key_cols, keep_last, 0);
}

void *strand_etl_duplicates(const void *tbl, const char *key_cols) {
    return etl_dedup_impl(tbl, key_cols, 0, 1);
}

/* ============================================================================
 * 3. Incremental CDC (Change Data Capture) & Watermarks
 * ============================================================================ */

void *strand_etl_cdc(const void *old_tbl, const void *new_tbl, const char *key_cols) {
    int64_t onr = strand_csv_rows(old_tbl);
    int64_t onc = strand_csv_cols(old_tbl);
    int64_t nnr = strand_csv_rows(new_tbl);
    int64_t nnc = strand_csv_cols(new_tbl);

    /* Use new_tbl schema when available, else old_tbl schema */
    const void *schema_tbl = (nnc > 0) ? new_tbl : old_tbl;
    int64_t ncols = strand_csv_cols(schema_tbl);
    if (ncols <= 0) return strand_table_parse("", 0, ',');

    KeyCols okc = parse_key_cols(old_tbl, key_cols);
    KeyCols nkc = parse_key_cols(new_tbl, key_cols);

    /* Map schema col index -> old_tbl col index */
    int64_t *old_col_map = (int64_t *)malloc((size_t)ncols * sizeof(int64_t));
    for (int64_t c = 0; c < ncols; c++) {
        old_col_map[c] = strand_csv_header(old_tbl, strand_csv_at(schema_tbl, 0, c));
    }

    RowHash old_idx = {NULL, 0, 0};
    RowHash new_idx = {NULL, 0, 0};
    rh_init(&old_idx, (size_t)(onr > 4 ? onr : 4));
    rh_init(&new_idx, (size_t)(nnr > 4 ? nnr : 4));

    for (int64_t r = 1; r < onr; r++) {
        rh_put(&old_idx, build_row_key(old_tbl, r, &okc), r, 1);
    }
    for (int64_t r = 1; r < nnr; r++) {
        rh_put(&new_idx, build_row_key(new_tbl, r, &nkc), r, 1);
    }

    /* Collect delta events: (op, src_is_new, src_row, changed_cols) */
    typedef struct {
        const char *op;
        int from_new;
        int64_t row;
        char *changed;
    } CdcRow;

    int64_t cap = (onr + nnr) > 16 ? (onr + nnr) : 16;
    CdcRow *events = (CdcRow *)calloc((size_t)cap, sizeof(CdcRow));
    int64_t nev = 0;

    /* Pass 1: INSERT and UPDATE from new_tbl */
    for (int64_t r = 1; r < nnr; r++) {
        char *k = build_row_key(new_tbl, r, &nkc);
        int64_t prev_r = rh_find(&old_idx, k);
        free(k);
        if (prev_r < 0) {
            events[nev].op = "INSERT";
            events[nev].from_new = 1;
            events[nev].row = r;
            events[nev].changed = etl_c_strdup("");
            nev++;
        } else {
            EtlBuf ch = {NULL, 0, 0};
            for (int64_t c = 0; c < ncols; c++) {
                const char *nv = (c < nnc) ? etl_cstr(strand_csv_at(new_tbl, r, c)) : "";
                const char *ov = (old_col_map[c] >= 0 && old_col_map[c] < onc)
                    ? etl_cstr(strand_csv_at(old_tbl, prev_r, old_col_map[c])) : "";
                int same = (strcmp(nv, ov) == 0);
                if (!same) {
                    /* Treat numerically identical floats (e.g. "249.50" vs "249.5") as unchanged,
                       unless either has a leading zero like a ZIP/ID code ("007"). */
                    int lead_zero = (nv[0] == '0' && isdigit((unsigned char)nv[1])) ||
                                    (ov[0] == '0' && isdigit((unsigned char)ov[1]));
                    double nd = 0.0, od = 0.0;
                    if (!lead_zero && etl_parse_double_strict(nv, &nd) && etl_parse_double_strict(ov, &od) && nd == od) {
                        same = 1;
                    }
                }
                if (!same) {
                    if (ch.len > 0) eb_put_byte(&ch, ',');
                    eb_put_str(&ch, strand_csv_at(schema_tbl, 0, c));
                }
            }
            if (ch.len > 0) {
                eb_put_byte(&ch, 0);
                events[nev].op = "UPDATE";
                events[nev].from_new = 1;
                events[nev].row = r;
                events[nev].changed = (char *)ch.data;
                nev++;
            } else {
                free(ch.data);
            }
        }
    }

    /* Pass 2: DELETE from old_tbl */
    for (int64_t r = 1; r < onr; r++) {
        char *k = build_row_key(old_tbl, r, &okc);
        int64_t next_r = rh_find(&new_idx, k);
        free(k);
        if (next_r < 0) {
            events[nev].op = "DELETE";
            events[nev].from_new = 0;
            events[nev].row = r;
            events[nev].changed = etl_c_strdup("");
            nev++;
        }
    }

    int64_t out_rows = 1 + nev;
    int64_t out_cols = ncols + 2;
    char **cells = (char **)calloc((size_t)(out_rows * out_cols), sizeof(char *));
    cells[0] = etl_text_dup("_cdc_op");
    cells[1] = etl_text_dup("_cdc_changed");
    for (int64_t c = 0; c < ncols; c++) {
        cells[2 + c] = etl_text_dup(strand_csv_at(schema_tbl, 0, c));
    }

    for (int64_t i = 0; i < nev; i++) {
        int64_t base = (i + 1) * out_cols;
        cells[base + 0] = etl_text_dup(events[i].op);
        cells[base + 1] = etl_text_dup(events[i].changed);
        for (int64_t c = 0; c < ncols; c++) {
            const char *v = "";
            if (events[i].from_new) {
                if (c < nnc) v = strand_csv_at(new_tbl, events[i].row, c);
            } else {
                if (old_col_map[c] >= 0 && old_col_map[c] < onc) {
                    v = strand_csv_at(old_tbl, events[i].row, old_col_map[c]);
                }
            }
            cells[base + 2 + c] = etl_text_dup(v);
        }
        free(events[i].changed);
    }

    free(events);
    free(old_col_map);
    rh_free(&old_idx);
    rh_free(&new_idx);
    free(okc.cols);
    free(nkc.cols);
    return strand_csv_from_grid(cells, out_rows, out_cols);
}

void *strand_etl_apply_cdc(const void *base_tbl, const void *cdc_tbl, const char *key_cols) {
    int64_t bnr = strand_csv_rows(base_tbl);
    int64_t bnc = strand_csv_cols(base_tbl);
    int64_t cnr = strand_csv_rows(cdc_tbl);
    if (bnr <= 0 || bnc <= 0) return strand_table_parse("", 0, ',');

    int64_t op_col = strand_csv_header(cdc_tbl, "_cdc_op");
    if (op_col < 0) return strand_csv_head(base_tbl, bnr);

    KeyCols bkc = parse_key_cols(base_tbl, key_cols);
    KeyCols ckc = parse_key_cols(cdc_tbl, key_cols);

    int64_t *cdc_col_map = (int64_t *)malloc((size_t)bnc * sizeof(int64_t));
    for (int64_t c = 0; c < bnc; c++) {
        cdc_col_map[c] = strand_csv_header(cdc_tbl, strand_csv_at(base_tbl, 0, c));
    }

    /* Store mutable rows: each row is array of bnc strdup'd strings */
    int64_t cap = (bnr + cnr) > 16 ? (bnr + cnr) : 16;
    char ***rows = (char ***)calloc((size_t)cap, sizeof(char **));
    uint8_t *alive = (uint8_t *)calloc((size_t)cap, 1);
    int64_t nrows = 0;

    RowHash idx = {NULL, 0, 0};
    rh_init(&idx, (size_t)cap);

    for (int64_t r = 1; r < bnr; r++) {
        char **row = (char **)malloc((size_t)bnc * sizeof(char *));
        for (int64_t c = 0; c < bnc; c++) row[c] = etl_c_strdup(strand_csv_at(base_tbl, r, c));
        rows[nrows] = row;
        alive[nrows] = 1;
        rh_put(&idx, build_row_key(base_tbl, r, &bkc), nrows, 1);
        nrows++;
    }

    for (int64_t r = 1; r < cnr; r++) {
        const char *op = etl_cstr(strand_csv_at(cdc_tbl, r, op_col));
        char *k = build_row_key(cdc_tbl, r, &ckc);
        int64_t pos = rh_find(&idx, k);
        if (strcmp(op, "DELETE") == 0) {
            if (pos >= 0 && pos < nrows) alive[pos] = 0;
            free(k);
        } else if (strcmp(op, "UPDATE") == 0 || strcmp(op, "INSERT") == 0) {
            if (pos >= 0 && pos < nrows) {
                for (int64_t c = 0; c < bnc; c++) {
                    if (cdc_col_map[c] >= 0) {
                        free(rows[pos][c]);
                        rows[pos][c] = etl_c_strdup(strand_csv_at(cdc_tbl, r, cdc_col_map[c]));
                    }
                }
                alive[pos] = 1;
                free(k);
            } else {
                if (nrows >= cap) {
                    cap *= 2;
                    rows = (char ***)realloc(rows, (size_t)cap * sizeof(char **));
                    alive = (uint8_t *)realloc(alive, (size_t)cap);
                }
                char **row = (char **)malloc((size_t)bnc * sizeof(char *));
                for (int64_t c = 0; c < bnc; c++) {
                    const char *v = (cdc_col_map[c] >= 0) ? strand_csv_at(cdc_tbl, r, cdc_col_map[c]) : "";
                    row[c] = etl_c_strdup(v);
                }
                rows[nrows] = row;
                alive[nrows] = 1;
                rh_put(&idx, k, nrows, 1);
                nrows++;
            }
        } else {
            free(k);
        }
    }

    int64_t out_rows = 1;
    for (int64_t i = 0; i < nrows; i++) if (alive[i]) out_rows++;

    char **cells = (char **)calloc((size_t)(out_rows * bnc), sizeof(char *));
    for (int64_t c = 0; c < bnc; c++) cells[c] = etl_text_dup(strand_csv_at(base_tbl, 0, c));
    int64_t out_r = 1;
    for (int64_t i = 0; i < nrows; i++) {
        if (alive[i]) {
            for (int64_t c = 0; c < bnc; c++) cells[out_r * bnc + c] = etl_text_dup(rows[i][c]);
            out_r++;
        }
        for (int64_t c = 0; c < bnc; c++) free(rows[i][c]);
        free(rows[i]);
    }

    free(rows);
    free(alive);
    free(cdc_col_map);
    rh_free(&idx);
    free(bkc.cols);
    free(ckc.cols);
    return strand_csv_from_grid(cells, out_rows, bnc);
}

char *strand_etl_watermark_get(const char *state_path, const char *pipeline) {
    if (!state_path || !*state_path) return etl_text_dup("");
    int64_t n = 0;
    uint8_t *raw = strand_read_file(state_path, &n);
    if (!raw) return etl_text_dup("");
    void *m = strand_map_parse_json((const char *)raw);
    free(raw);
    const char *v = strand_map_get(m, pipeline);
    char *out = etl_text_dup(v ? v : "");
    strand_map_free(m);
    return out;
}

bool strand_etl_watermark_set(const char *state_path, const char *pipeline, const char *value) {
    if (!state_path || !*state_path || !pipeline) return false;
    int64_t n = 0;
    uint8_t *raw = strand_read_file(state_path, &n);
    void *m = raw ? strand_map_parse_json((const char *)raw) : strand_map_new();
    free(raw);
    strand_map_set(m, pipeline, etl_cstr(value));
    char *json = strand_map_json(m);
    strand_map_free(m);
    int64_t w = strand_write_text(state_path, json ? json : "{}");
    strand_data_free(json);
    return w >= 0;
}

void *strand_etl_filter_since(const void *tbl, const char *col_name, const char *watermark) {
    int64_t nrows = strand_csv_rows(tbl);
    int64_t ncols = strand_csv_cols(tbl);
    if (nrows <= 0 || ncols <= 0) return strand_table_parse("", 0, ',');
    int64_t col = strand_csv_header(tbl, col_name);
    if (col < 0) return strand_csv_head(tbl, nrows);

    watermark = etl_cstr(watermark);
    double wm_num = 0.0;
    int wm_is_num = (*watermark != '\0') && etl_parse_double_strict(watermark, &wm_num);

    uint8_t *keep = (uint8_t *)calloc((size_t)nrows, 1);
    int64_t out_rows = 1;
    for (int64_t r = 1; r < nrows; r++) {
        const char *v = etl_cstr(strand_csv_at(tbl, r, col));
        int ok = 0;
        if (!*watermark) {
            ok = 1;
        } else if (wm_is_num) {
            double dv = 0.0;
            if (etl_parse_double_strict(v, &dv) && dv > wm_num) ok = 1;
        } else {
            if (strcmp(v, watermark) > 0) ok = 1;
        }
        if (ok) { keep[r] = 1; out_rows++; }
    }

    char **cells = (char **)calloc((size_t)(out_rows * ncols), sizeof(char *));
    for (int64_t c = 0; c < ncols; c++) cells[c] = etl_text_dup(strand_csv_at(tbl, 0, c));
    int64_t out_r = 1;
    for (int64_t r = 1; r < nrows; r++) {
        if (!keep[r]) continue;
        for (int64_t c = 0; c < ncols; c++) cells[out_r * ncols + c] = etl_text_dup(strand_csv_at(tbl, r, c));
        out_r++;
    }
    free(keep);
    return strand_csv_from_grid(cells, out_rows, ncols);
}

/* ============================================================================
 * 4. Native Apache Parquet v1 Binary Writer & Reader (Pure C11)
 *    Implements Apache Thrift Compact Protocol + Parquet Data Pages (PLAIN +
 *    RLE/Bit-Packed definition levels + Dictionary pages)
 * ============================================================================ */

enum {
    PQ_TYPE_BOOLEAN = 0,
    PQ_TYPE_INT32 = 1,
    PQ_TYPE_INT64 = 2,
    PQ_TYPE_INT96 = 3,
    PQ_TYPE_FLOAT = 4,
    PQ_TYPE_DOUBLE = 5,
    PQ_TYPE_BYTE_ARRAY = 6,
    PQ_TYPE_FIXED_LEN_BYTE_ARRAY = 7
};

enum {
    PQ_ENC_PLAIN = 0,
    PQ_ENC_PLAIN_DICTIONARY = 2,
    PQ_ENC_RLE = 3,
    PQ_ENC_BIT_PACKED = 4,
    PQ_ENC_RLE_DICTIONARY = 8
};

enum {
    PQ_PAGE_DATA = 0,
    PQ_PAGE_INDEX = 1,
    PQ_PAGE_DICTIONARY = 2,
    PQ_PAGE_DATA_V2 = 3
};

/* Thrift Compact Protocol Type IDs */
enum {
    TC_STOP = 0,
    TC_BOOL_TRUE = 1,
    TC_BOOL_FALSE = 2,
    TC_BYTE = 3,
    TC_I16 = 4,
    TC_I32 = 5,
    TC_I64 = 6,
    TC_DOUBLE = 7,
    TC_BINARY = 8,
    TC_LIST = 9,
    TC_SET = 10,
    TC_MAP = 11,
    TC_STRUCT = 12
};

static const char *pq_type_name(int t) {
    switch (t) {
        case PQ_TYPE_BOOLEAN: return "BOOLEAN";
        case PQ_TYPE_INT32: return "INT32";
        case PQ_TYPE_INT64: return "INT64";
        case PQ_TYPE_INT96: return "INT96";
        case PQ_TYPE_FLOAT: return "FLOAT";
        case PQ_TYPE_DOUBLE: return "DOUBLE";
        case PQ_TYPE_BYTE_ARRAY: return "BYTE_ARRAY";
        case PQ_TYPE_FIXED_LEN_BYTE_ARRAY: return "FIXED_LEN_BYTE_ARRAY";
        default: return "UNKNOWN";
    }
}

/* --- Thrift Compact Protocol Writer --- */

static void tc_write_uvarint(EtlBuf *b, uint64_t v) {
    while (v >= 0x80ULL) {
        eb_put_byte(b, (uint8_t)((v & 0x7Fu) | 0x80u));
        v >>= 7;
    }
    eb_put_byte(b, (uint8_t)v);
}

static void tc_write_zigzag64(EtlBuf *b, int64_t v) {
    uint64_t z = ((uint64_t)v << 1) ^ (uint64_t)(v >> 63);
    tc_write_uvarint(b, z);
}

static void tc_write_zigzag32(EtlBuf *b, int32_t v) {
    uint32_t z = ((uint32_t)v << 1) ^ (uint32_t)(v >> 31);
    tc_write_uvarint(b, (uint64_t)z);
}

static void tc_write_field_hdr(EtlBuf *b, int16_t *last_id, int16_t field_id, uint8_t type_id) {
    int16_t delta = field_id - *last_id;
    if (delta > 0 && delta <= 15) {
        eb_put_byte(b, (uint8_t)(((uint8_t)delta << 4) | (type_id & 0x0Fu)));
    } else {
        eb_put_byte(b, type_id & 0x0Fu);
        tc_write_zigzag32(b, (int32_t)field_id);
    }
    *last_id = field_id;
}

static void tc_write_i32_field(EtlBuf *b, int16_t *last_id, int16_t fid, int32_t val) {
    tc_write_field_hdr(b, last_id, fid, TC_I32);
    tc_write_zigzag32(b, val);
}

static void tc_write_i64_field(EtlBuf *b, int16_t *last_id, int16_t fid, int64_t val) {
    tc_write_field_hdr(b, last_id, fid, TC_I64);
    tc_write_zigzag64(b, val);
}

static void tc_write_bin_field(EtlBuf *b, int16_t *last_id, int16_t fid, const char *s) {
    s = etl_cstr(s);
    size_t n = strlen(s);
    tc_write_field_hdr(b, last_id, fid, TC_BINARY);
    tc_write_uvarint(b, (uint64_t)n);
    eb_put_bytes(b, s, n);
}

static void tc_write_list_hdr(EtlBuf *b, uint8_t elem_type, uint32_t size) {
    if (size < 15) {
        eb_put_byte(b, (uint8_t)((size << 4) | (elem_type & 0x0Fu)));
    } else {
        eb_put_byte(b, (uint8_t)(0xF0u | (elem_type & 0x0Fu)));
        tc_write_uvarint(b, (uint64_t)size);
    }
}

/* --- Thrift Compact Protocol Reader --- */

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    int err;
} TcReader;

static uint8_t tcr_u8(TcReader *r) {
    if (r->pos >= r->len) { r->err = 1; return 0; }
    return r->buf[r->pos++];
}

static uint64_t tcr_uvarint(TcReader *r) {
    uint64_t out = 0;
    int shift = 0;
    while (r->pos < r->len && shift < 70) {
        uint8_t b = r->buf[r->pos++];
        out |= (uint64_t)(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0) return out;
        shift += 7;
    }
    r->err = 1;
    return 0;
}

static int64_t tcr_zigzag64(TcReader *r) {
    uint64_t z = tcr_uvarint(r);
    return (int64_t)((z >> 1) ^ (uint64_t)(-(int64_t)(z & 1ULL)));
}

static int32_t tcr_zigzag32(TcReader *r) {
    uint32_t z = (uint32_t)tcr_uvarint(r);
    return (int32_t)((z >> 1) ^ (uint32_t)(-(int32_t)(z & 1u)));
}

static char *tcr_string(TcReader *r) {
    uint64_t n = tcr_uvarint(r);
    if (r->err || r->pos + (size_t)n > r->len) { r->err = 1; return etl_c_strdup(""); }
    char *s = (char *)malloc((size_t)n + 1);
    if (!s) { r->err = 1; return NULL; }
    if (n > 0) memcpy(s, r->buf + r->pos, (size_t)n);
    s[n] = '\0';
    r->pos += (size_t)n;
    return s;
}

static int tcr_field_hdr(TcReader *r, int16_t *last_id, int16_t *out_fid, uint8_t *out_type) {
    uint8_t b = tcr_u8(r);
    if (r->err || b == TC_STOP) return 0;
    uint8_t type_id = b & 0x0Fu;
    uint8_t delta = (b >> 4) & 0x0Fu;
    int16_t fid = 0;
    if (delta == 0) {
        fid = (int16_t)tcr_zigzag32(r);
    } else {
        fid = (int16_t)(*last_id + (int16_t)delta);
    }
    *last_id = fid;
    *out_fid = fid;
    *out_type = type_id;
    return 1;
}

static void tcr_skip(TcReader *r, uint8_t type_id, int depth);

static void tcr_skip_struct(TcReader *r, int depth) {
    int16_t last = 0, fid = 0;
    uint8_t ft = 0;
    while (!r->err && tcr_field_hdr(r, &last, &fid, &ft)) {
        tcr_skip(r, ft, depth + 1);
    }
}

static void tcr_skip(TcReader *r, uint8_t type_id, int depth) {
    if (depth > 32 || r->err) { r->err = 1; return; }
    switch (type_id) {
        case TC_BOOL_TRUE:
        case TC_BOOL_FALSE:
            break;
        case TC_BYTE:
            tcr_u8(r);
            break;
        case TC_I16:
        case TC_I32:
        case TC_I64:
            tcr_uvarint(r);
            break;
        case TC_DOUBLE:
            if (r->pos + 8 > r->len) r->err = 1;
            else r->pos += 8;
            break;
        case TC_BINARY: {
            uint64_t n = tcr_uvarint(r);
            if (r->pos + (size_t)n > r->len) r->err = 1;
            else r->pos += (size_t)n;
            break;
        }
        case TC_LIST:
        case TC_SET: {
            uint8_t h = tcr_u8(r);
            uint32_t sz = (h >> 4) & 0x0Fu;
            uint8_t et = h & 0x0Fu;
            if (sz == 15) sz = (uint32_t)tcr_uvarint(r);
            for (uint32_t i = 0; i < sz && !r->err; i++) tcr_skip(r, et, depth + 1);
            break;
        }
        case TC_MAP: {
            uint64_t sz = tcr_uvarint(r);
            if (sz > 0) {
                uint8_t kt_vt = tcr_u8(r);
                uint8_t kt = (kt_vt >> 4) & 0x0Fu;
                uint8_t vt = kt_vt & 0x0Fu;
                for (uint64_t i = 0; i < sz && !r->err; i++) {
                    tcr_skip(r, kt, depth + 1);
                    tcr_skip(r, vt, depth + 1);
                }
            }
            break;
        }
        case TC_STRUCT:
            tcr_skip_struct(r, depth + 1);
            break;
        default:
            r->err = 1;
            break;
    }
}

/* --- RLE / Bit-Packed Hybrid Decoder (for def levels & dictionary indices) --- */

static int pq_decode_rle(const uint8_t *buf, size_t len, int bit_width, int64_t max_vals, int32_t *out) {
    if (bit_width == 0) {
        for (int64_t i = 0; i < max_vals; i++) out[i] = 0;
        return (int)max_vals;
    }
    size_t pos = 0;
    int64_t count = 0;
    int byte_width = (bit_width + 7) / 8;
    uint32_t mask = (bit_width == 32) ? 0xFFFFFFFFu : ((1u << bit_width) - 1u);

    while (pos < len && count < max_vals) {
        /* Read unsigned varint header */
        uint32_t hdr = 0;
        int shift = 0;
        while (pos < len && shift < 35) {
            uint8_t b = buf[pos++];
            hdr |= (uint32_t)(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) break;
            shift += 7;
        }
        if ((hdr & 1u) == 0) {
            /* RLE run */
            uint32_t run_len = hdr >> 1;
            uint32_t val = 0;
            for (int b = 0; b < byte_width && pos < len; b++) {
                val |= (uint32_t)buf[pos++] << (8 * b);
            }
            for (uint32_t i = 0; i < run_len && count < max_vals; i++) {
                out[count++] = (int32_t)val;
            }
        } else {
            /* Bit-packed run: (hdr >> 1) * 8 values */
            uint32_t groups = hdr >> 1;
            uint32_t total = groups * 8u;
            uint64_t bitbuf = 0;
            int bits = 0;
            for (uint32_t i = 0; i < total; i++) {
                while (bits < bit_width && pos < len) {
                    bitbuf |= (uint64_t)buf[pos++] << bits;
                    bits += 8;
                }
                uint32_t v = (uint32_t)(bitbuf & mask);
                bitbuf >>= bit_width;
                bits -= bit_width;
                if (count < max_vals) out[count++] = (int32_t)v;
            }
        }
    }
    return (int)count;
}

static void pq_encode_rle_def1(EtlBuf *out, const uint8_t *defs, int64_t n) {
    /* Encode bit_width=1 definition levels as [4-byte LE len][RLE runs] */
    EtlBuf body = {NULL, 0, 0};
    int64_t i = 0;
    while (i < n) {
        uint8_t v = defs[i] ? 1 : 0;
        int64_t j = i + 1;
        while (j < n && (defs[j] ? 1 : 0) == v) j++;
        uint32_t run = (uint32_t)(j - i);
        tc_write_uvarint(&body, (uint64_t)(run << 1));
        eb_put_byte(&body, v);
        i = j;
    }
    eb_put_u32_le(out, (uint32_t)body.len);
    eb_put_bytes(out, body.data, body.len);
    free(body.data);
}

/* --- Parquet Writer --- */

bool strand_parquet_write(const void *tbl, const char *path) {
    if (!tbl || !path || !*path) return false;
    int64_t nrows = strand_csv_rows(tbl);
    int64_t ncols = strand_csv_cols(tbl);
    if (nrows <= 0 || ncols <= 0) return false;
    int64_t data_rows = nrows - 1;

    typedef struct {
        char *name;
        int phys_type;
        int has_nulls;
        int64_t data_page_offset;
        int64_t total_size;
    } ColMeta;

    ColMeta *cols = (ColMeta *)calloc((size_t)ncols, sizeof(ColMeta));
    if (!cols) return false;

    /* Infer column physical types */
    for (int64_t c = 0; c < ncols; c++) {
        cols[c].name = etl_c_strdup(strand_csv_at(tbl, 0, c));
        int all_int = (data_rows > 0), all_num = (data_rows > 0);
        int non_null = 0, nulls = 0;
        for (int64_t r = 1; r < nrows; r++) {
            const char *v = etl_cstr(strand_csv_at(tbl, r, c));
            if (*v == '\0') {
                nulls++;
                continue;
            }
            non_null++;
            if (!etl_parse_int64_strict(v, NULL)) all_int = 0;
            if (!etl_parse_double_strict(v, NULL)) all_num = 0;
        }
        if (non_null > 0 && all_int) {
            cols[c].phys_type = PQ_TYPE_INT64;
            cols[c].has_nulls = (nulls > 0);
        } else if (non_null > 0 && all_num) {
            cols[c].phys_type = PQ_TYPE_DOUBLE;
            cols[c].has_nulls = (nulls > 0);
        } else {
            cols[c].phys_type = PQ_TYPE_BYTE_ARRAY;
            cols[c].has_nulls = 0; /* empty string stored directly */
        }
    }

    EtlBuf file = {NULL, 0, 0};
    eb_put_bytes(&file, "PAR1", 4);

    int64_t rg_total_bytes = 0;

    /* Write one ColumnChunk per column */
    for (int64_t c = 0; c < ncols; c++) {
        EtlBuf page_data = {NULL, 0, 0};

        if (cols[c].has_nulls && data_rows > 0) {
            uint8_t *defs = (uint8_t *)malloc((size_t)data_rows);
            for (int64_t r = 0; r < data_rows; r++) {
                const char *v = etl_cstr(strand_csv_at(tbl, r + 1, c));
                defs[r] = (*v != '\0') ? 1 : 0;
            }
            pq_encode_rle_def1(&page_data, defs, data_rows);
            free(defs);
        }

        for (int64_t r = 1; r < nrows; r++) {
            const char *v = etl_cstr(strand_csv_at(tbl, r, c));
            if (cols[c].has_nulls && *v == '\0') continue;
            if (cols[c].phys_type == PQ_TYPE_INT64) {
                int64_t iv = 0;
                etl_parse_int64_strict(v, &iv);
                eb_put_i64_le(&page_data, iv);
            } else if (cols[c].phys_type == PQ_TYPE_DOUBLE) {
                double dv = 0.0;
                etl_parse_double_strict(v, &dv);
                eb_put_f64_le(&page_data, dv);
            } else {
                uint32_t slen = (uint32_t)strlen(v);
                eb_put_u32_le(&page_data, slen);
                eb_put_bytes(&page_data, v, slen);
            }
        }

        /* Encode Thrift Compact PageHeader */
        EtlBuf phdr = {NULL, 0, 0};
        int16_t lid = 0;
        tc_write_i32_field(&phdr, &lid, 1, PQ_PAGE_DATA);
        tc_write_i32_field(&phdr, &lid, 2, (int32_t)page_data.len);
        tc_write_i32_field(&phdr, &lid, 3, (int32_t)page_data.len);
        /* field 5: DataPageHeader struct */
        tc_write_field_hdr(&phdr, &lid, 5, TC_STRUCT);
        {
            int16_t dlid = 0;
            tc_write_i32_field(&phdr, &dlid, 1, (int32_t)data_rows);
            tc_write_i32_field(&phdr, &dlid, 2, PQ_ENC_PLAIN);
            tc_write_i32_field(&phdr, &dlid, 3, PQ_ENC_RLE);
            tc_write_i32_field(&phdr, &dlid, 4, PQ_ENC_RLE);
            eb_put_byte(&phdr, TC_STOP);
        }
        eb_put_byte(&phdr, TC_STOP);

        cols[c].data_page_offset = (int64_t)file.len;
        cols[c].total_size = (int64_t)(phdr.len + page_data.len);
        rg_total_bytes += cols[c].total_size;

        eb_put_bytes(&file, phdr.data, phdr.len);
        eb_put_bytes(&file, page_data.data, page_data.len);
        free(phdr.data);
        free(page_data.data);
    }

    /* Encode Thrift Compact FileMetaData footer */
    EtlBuf meta = {NULL, 0, 0};
    int16_t flid = 0;
    tc_write_i32_field(&meta, &flid, 1, 1); /* version = 1 */

    /* field 2: schema list<SchemaElement> (root + ncols leaves) */
    tc_write_field_hdr(&meta, &flid, 2, TC_LIST);
    tc_write_list_hdr(&meta, TC_STRUCT, (uint32_t)(ncols + 1));
    {
        /* Root SchemaElement */
        int16_t slid = 0;
        tc_write_bin_field(&meta, &slid, 4, "schema");
        tc_write_i32_field(&meta, &slid, 5, (int32_t)ncols);
        eb_put_byte(&meta, TC_STOP);
    }
    for (int64_t c = 0; c < ncols; c++) {
        int16_t slid = 0;
        tc_write_i32_field(&meta, &slid, 1, cols[c].phys_type);
        tc_write_i32_field(&meta, &slid, 3, cols[c].has_nulls ? 1 : 0); /* OPTIONAL=1 / REQUIRED=0 */
        tc_write_bin_field(&meta, &slid, 4, cols[c].name);
        if (cols[c].phys_type == PQ_TYPE_BYTE_ARRAY) {
            tc_write_i32_field(&meta, &slid, 6, 0); /* ConvertedType::UTF8 = 0 */
        }
        eb_put_byte(&meta, TC_STOP);
    }

    /* field 3: num_rows */
    tc_write_i64_field(&meta, &flid, 3, data_rows);

    /* field 4: row_groups list<RowGroup> (1 RowGroup) */
    tc_write_field_hdr(&meta, &flid, 4, TC_LIST);
    tc_write_list_hdr(&meta, TC_STRUCT, 1);
    {
        int16_t rlid = 0;
        /* field 1: columns list<ColumnChunk> */
        tc_write_field_hdr(&meta, &rlid, 1, TC_LIST);
        tc_write_list_hdr(&meta, TC_STRUCT, (uint32_t)ncols);
        for (int64_t c = 0; c < ncols; c++) {
            int16_t clid = 0;
            tc_write_i64_field(&meta, &clid, 2, cols[c].data_page_offset);
            /* field 3: meta_data ColumnMetaData */
            tc_write_field_hdr(&meta, &clid, 3, TC_STRUCT);
            {
                int16_t mlid = 0;
                tc_write_i32_field(&meta, &mlid, 1, cols[c].phys_type);
                /* field 2: encodings list<i32> */
                tc_write_field_hdr(&meta, &mlid, 2, TC_LIST);
                tc_write_list_hdr(&meta, TC_I32, 2);
                tc_write_zigzag32(&meta, PQ_ENC_PLAIN);
                tc_write_zigzag32(&meta, PQ_ENC_RLE);
                /* field 3: path_in_schema list<string> */
                tc_write_field_hdr(&meta, &mlid, 3, TC_LIST);
                tc_write_list_hdr(&meta, TC_BINARY, 1);
                tc_write_uvarint(&meta, (uint64_t)strlen(cols[c].name));
                eb_put_bytes(&meta, cols[c].name, strlen(cols[c].name));
                /* field 4: codec = UNCOMPRESSED (0) */
                tc_write_i32_field(&meta, &mlid, 4, 0);
                /* field 5: num_values */
                tc_write_i64_field(&meta, &mlid, 5, data_rows);
                /* field 6: total_uncompressed_size */
                tc_write_i64_field(&meta, &mlid, 6, cols[c].total_size);
                /* field 7: total_compressed_size */
                tc_write_i64_field(&meta, &mlid, 7, cols[c].total_size);
                /* field 9: data_page_offset */
                tc_write_i64_field(&meta, &mlid, 9, cols[c].data_page_offset);
                eb_put_byte(&meta, TC_STOP);
            }
            eb_put_byte(&meta, TC_STOP);
        }
        /* field 2: total_byte_size */
        tc_write_i64_field(&meta, &rlid, 2, rg_total_bytes);
        /* field 3: num_rows */
        tc_write_i64_field(&meta, &rlid, 3, data_rows);
        eb_put_byte(&meta, TC_STOP);
    }

    /* field 6: created_by */
    tc_write_bin_field(&meta, &flid, 6, "strand-parquet 1.0");
    eb_put_byte(&meta, TC_STOP);

    /* Append footer + 4-byte LE footer len + PAR1 */
    eb_put_bytes(&file, meta.data, meta.len);
    eb_put_u32_le(&file, (uint32_t)meta.len);
    eb_put_bytes(&file, "PAR1", 4);

    FILE *fp = fopen(path, "wb");
    bool ok = false;
    if (fp) {
        ok = (fwrite(file.data, 1, file.len, fp) == file.len);
        fclose(fp);
    }

    for (int64_t c = 0; c < ncols; c++) free(cols[c].name);
    free(cols);
    free(meta.data);
    free(file.data);
    return ok;
}

/* --- Parquet Reader (parses FileMetaData + all RowGroups & Pages) --- */

typedef struct {
    char *name;
    int phys_type;
    int type_len;
    int rep_type; /* 0=REQ, 1=OPT, 2=REP */
    int converted_type;
    int num_children;
    int has_type;
} PqSchemaElem;

typedef struct {
    int phys_type;
    int codec;
    int64_t num_values;
    int64_t uncompressed_size;
    int64_t compressed_size;
    int64_t data_page_offset;
    int64_t dict_page_offset;
    int has_dict_offset;
} PqColChunk;

typedef struct {
    PqColChunk *cols;
    int64_t ncols;
    int64_t num_rows;
} PqRowGroup;

typedef struct {
    int version;
    int64_t num_rows;
    char *created_by;
    PqSchemaElem *schema;
    int64_t nschema;
    PqRowGroup *rgs;
    int64_t nrgs;
} PqFileMeta;

static void pq_meta_free(PqFileMeta *m) {
    free(m->created_by);
    for (int64_t i = 0; i < m->nschema; i++) free(m->schema[i].name);
    free(m->schema);
    for (int64_t i = 0; i < m->nrgs; i++) free(m->rgs[i].cols);
    free(m->rgs);
    memset(m, 0, sizeof(*m));
}

static uint32_t rd_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int64_t rd_i64_le(const uint8_t *p) {
    uint64_t u = 0;
    for (int i = 0; i < 8; i++) u |= (uint64_t)p[i] << (8 * i);
    return (int64_t)u;
}

static void pq_parse_schema_elem(TcReader *r, PqSchemaElem *se) {
    memset(se, 0, sizeof(*se));
    se->converted_type = -1;
    int16_t last = 0, fid = 0;
    uint8_t ft = 0;
    while (!r->err && tcr_field_hdr(r, &last, &fid, &ft)) {
        if (fid == 1 && ft == TC_I32) { se->phys_type = tcr_zigzag32(r); se->has_type = 1; }
        else if (fid == 2 && ft == TC_I32) se->type_len = tcr_zigzag32(r);
        else if (fid == 3 && ft == TC_I32) se->rep_type = tcr_zigzag32(r);
        else if (fid == 4 && ft == TC_BINARY) { free(se->name); se->name = tcr_string(r); }
        else if (fid == 5 && ft == TC_I32) se->num_children = tcr_zigzag32(r);
        else if (fid == 6 && ft == TC_I32) se->converted_type = tcr_zigzag32(r);
        else tcr_skip(r, ft, 0);
    }
    if (!se->name) se->name = etl_c_strdup("");
}

static void pq_parse_col_meta(TcReader *r, PqColChunk *cc) {
    int16_t last = 0, fid = 0;
    uint8_t ft = 0;
    while (!r->err && tcr_field_hdr(r, &last, &fid, &ft)) {
        if (fid == 1 && ft == TC_I32) cc->phys_type = tcr_zigzag32(r);
        else if (fid == 4 && ft == TC_I32) cc->codec = tcr_zigzag32(r);
        else if (fid == 5 && ft == TC_I64) cc->num_values = tcr_zigzag64(r);
        else if (fid == 6 && ft == TC_I64) cc->uncompressed_size = tcr_zigzag64(r);
        else if (fid == 7 && ft == TC_I64) cc->compressed_size = tcr_zigzag64(r);
        else if (fid == 9 && ft == TC_I64) cc->data_page_offset = tcr_zigzag64(r);
        else if (fid == 11 && ft == TC_I64) { cc->dict_page_offset = tcr_zigzag64(r); cc->has_dict_offset = 1; }
        else tcr_skip(r, ft, 0);
    }
}

static void pq_parse_col_chunk(TcReader *r, PqColChunk *cc) {
    memset(cc, 0, sizeof(*cc));
    int16_t last = 0, fid = 0;
    uint8_t ft = 0;
    while (!r->err && tcr_field_hdr(r, &last, &fid, &ft)) {
        if (fid == 3 && ft == TC_STRUCT) pq_parse_col_meta(r, cc);
        else tcr_skip(r, ft, 0);
    }
}

static void pq_parse_row_group(TcReader *r, PqRowGroup *rg) {
    memset(rg, 0, sizeof(*rg));
    int16_t last = 0, fid = 0;
    uint8_t ft = 0;
    while (!r->err && tcr_field_hdr(r, &last, &fid, &ft)) {
        if (fid == 1 && ft == TC_LIST) {
            uint8_t h = tcr_u8(r);
            uint32_t sz = (h >> 4) & 0x0Fu;
            if (sz == 15) sz = (uint32_t)tcr_uvarint(r);
            rg->ncols = (int64_t)sz;
            rg->cols = (PqColChunk *)calloc(sz > 0 ? sz : 1, sizeof(PqColChunk));
            for (uint32_t i = 0; i < sz && !r->err; i++) pq_parse_col_chunk(r, &rg->cols[i]);
        } else if (fid == 3 && ft == TC_I64) {
            rg->num_rows = tcr_zigzag64(r);
        } else {
            tcr_skip(r, ft, 0);
        }
    }
}

static int pq_read_metadata(const uint8_t *raw, size_t len, PqFileMeta *out) {
    memset(out, 0, sizeof(*out));
    if (!raw || len < 12) return 0;
    if (memcmp(raw, "PAR1", 4) != 0 || memcmp(raw + len - 4, "PAR1", 4) != 0) return 0;
    uint32_t flen = rd_u32_le(raw + len - 8);
    if ((size_t)flen + 12 > len) return 0;

    TcReader r = {raw + len - 8 - flen, (size_t)flen, 0, 0};
    int16_t last = 0, fid = 0;
    uint8_t ft = 0;
    while (!r.err && tcr_field_hdr(&r, &last, &fid, &ft)) {
        if (fid == 1 && ft == TC_I32) {
            out->version = tcr_zigzag32(&r);
        } else if (fid == 2 && ft == TC_LIST) {
            uint8_t h = tcr_u8(&r);
            uint32_t sz = (h >> 4) & 0x0Fu;
            if (sz == 15) sz = (uint32_t)tcr_uvarint(&r);
            out->nschema = (int64_t)sz;
            out->schema = (PqSchemaElem *)calloc(sz > 0 ? sz : 1, sizeof(PqSchemaElem));
            for (uint32_t i = 0; i < sz && !r.err; i++) pq_parse_schema_elem(&r, &out->schema[i]);
        } else if (fid == 3 && ft == TC_I64) {
            out->num_rows = tcr_zigzag64(&r);
        } else if (fid == 4 && ft == TC_LIST) {
            uint8_t h = tcr_u8(&r);
            uint32_t sz = (h >> 4) & 0x0Fu;
            if (sz == 15) sz = (uint32_t)tcr_uvarint(&r);
            out->nrgs = (int64_t)sz;
            out->rgs = (PqRowGroup *)calloc(sz > 0 ? sz : 1, sizeof(PqRowGroup));
            for (uint32_t i = 0; i < sz && !r.err; i++) pq_parse_row_group(&r, &out->rgs[i]);
        } else if (fid == 6 && ft == TC_BINARY) {
            free(out->created_by);
            out->created_by = tcr_string(&r);
        } else {
            tcr_skip(&r, ft, 0);
        }
    }
    return !r.err;
}

typedef struct {
    int page_type;
    int32_t uncompressed_size;
    int32_t compressed_size;
    int32_t num_values;
    int32_t encoding;
    int32_t def_len_v2;
    int32_t rep_len_v2;
} PqPageHdr;

static int pq_parse_page_hdr(const uint8_t *buf, size_t len, size_t *consumed, PqPageHdr *ph) {
    memset(ph, 0, sizeof(*ph));
    TcReader r = {buf, len, 0, 0};
    int16_t last = 0, fid = 0;
    uint8_t ft = 0;
    while (!r.err && tcr_field_hdr(&r, &last, &fid, &ft)) {
        if (fid == 1 && ft == TC_I32) ph->page_type = tcr_zigzag32(&r);
        else if (fid == 2 && ft == TC_I32) ph->uncompressed_size = tcr_zigzag32(&r);
        else if (fid == 3 && ft == TC_I32) ph->compressed_size = tcr_zigzag32(&r);
        else if (fid == 5 && ft == TC_STRUCT) {
            int16_t dl = 0, df = 0; uint8_t dt = 0;
            while (!r.err && tcr_field_hdr(&r, &dl, &df, &dt)) {
                if (df == 1 && dt == TC_I32) ph->num_values = tcr_zigzag32(&r);
                else if (df == 2 && dt == TC_I32) ph->encoding = tcr_zigzag32(&r);
                else tcr_skip(&r, dt, 0);
            }
        } else if (fid == 7 && ft == TC_STRUCT) {
            int16_t dl = 0, df = 0; uint8_t dt = 0;
            while (!r.err && tcr_field_hdr(&r, &dl, &df, &dt)) {
                if (df == 1 && dt == TC_I32) ph->num_values = tcr_zigzag32(&r);
                else if (df == 2 && dt == TC_I32) ph->encoding = tcr_zigzag32(&r);
                else tcr_skip(&r, dt, 0);
            }
        } else if (fid == 8 && ft == TC_STRUCT) {
            int16_t dl = 0, df = 0; uint8_t dt = 0;
            while (!r.err && tcr_field_hdr(&r, &dl, &df, &dt)) {
                if (df == 1 && dt == TC_I32) ph->num_values = tcr_zigzag32(&r);
                else if (df == 4 && dt == TC_I32) ph->encoding = tcr_zigzag32(&r);
                else if (df == 5 && dt == TC_I32) ph->def_len_v2 = tcr_zigzag32(&r);
                else if (df == 6 && dt == TC_I32) ph->rep_len_v2 = tcr_zigzag32(&r);
                else tcr_skip(&r, dt, 0);
            }
        } else {
            tcr_skip(&r, ft, 0);
        }
    }
    *consumed = r.pos;
    return !r.err;
}

static char *pq_decode_plain_val(int phys_type, int type_len, const uint8_t *buf, size_t len, size_t *pos, int *bool_bit) {
    char tmp[64];
    switch (phys_type) {
        case PQ_TYPE_BOOLEAN: {
            size_t bi = (size_t)(*bool_bit);
            int bit = 0;
            if (*pos + (bi >> 3) < len) bit = (buf[*pos + (bi >> 3)] >> (bi & 7)) & 1;
            (*bool_bit)++;
            return etl_text_dup(bit ? "true" : "false");
        }
        case PQ_TYPE_INT32: {
            if (*pos + 4 > len) return etl_text_dup("");
            int32_t v = (int32_t)rd_u32_le(buf + *pos);
            *pos += 4;
            snprintf(tmp, sizeof(tmp), "%d", (int)v);
            return etl_text_dup(tmp);
        }
        case PQ_TYPE_INT64: {
            if (*pos + 8 > len) return etl_text_dup("");
            int64_t v = rd_i64_le(buf + *pos);
            *pos += 8;
            snprintf(tmp, sizeof(tmp), "%lld", (long long)v);
            return etl_text_dup(tmp);
        }
        case PQ_TYPE_FLOAT: {
            if (*pos + 4 > len) return etl_text_dup("");
            uint32_t u = rd_u32_le(buf + *pos);
            float f = 0.0f;
            memcpy(&f, &u, 4);
            *pos += 4;
            snprintf(tmp, sizeof(tmp), "%.7g", (double)f);
            return etl_text_dup(tmp);
        }
        case PQ_TYPE_DOUBLE: {
            if (*pos + 8 > len) return etl_text_dup("");
            int64_t u = rd_i64_le(buf + *pos);
            double d = 0.0;
            memcpy(&d, &u, 8);
            *pos += 8;
            snprintf(tmp, sizeof(tmp), "%.15g", d);
            return etl_text_dup(tmp);
        }
        case PQ_TYPE_BYTE_ARRAY: {
            if (*pos + 4 > len) return etl_text_dup("");
            uint32_t sl = rd_u32_le(buf + *pos);
            *pos += 4;
            if (*pos + sl > len) return etl_text_dup("");
            char *s = etl_text_new((const char *)(buf + *pos), (int64_t)sl);
            *pos += sl;
            return s;
        }
        case PQ_TYPE_FIXED_LEN_BYTE_ARRAY: {
            if (type_len <= 0 || *pos + (size_t)type_len > len) return etl_text_dup("");
            char *s = etl_text_new((const char *)(buf + *pos), (int64_t)type_len);
            *pos += (size_t)type_len;
            return s;
        }
        default:
            return etl_text_dup("");
    }
}

void *strand_parquet_read(const char *path) {
    if (!path || !*path) return strand_table_parse("", 0, ',');
    int64_t raw_len = 0;
    uint8_t *raw = strand_read_file(path, &raw_len);
    if (!raw || raw_len < 12) { free(raw); return strand_table_parse("", 0, ','); }

    PqFileMeta meta;
    if (!pq_read_metadata(raw, (size_t)raw_len, &meta)) {
        free(raw);
        pq_meta_free(&meta);
        return strand_table_parse("", 0, ',');
    }

    /* Collect leaf schema columns */
    int64_t *leaf_idx = (int64_t *)calloc((size_t)(meta.nschema > 0 ? meta.nschema : 1), sizeof(int64_t));
    int64_t ncols = 0;
    for (int64_t i = 0; i < meta.nschema; i++) {
        if (meta.schema[i].has_type) leaf_idx[ncols++] = i;
    }
    int64_t total_rows = meta.num_rows;
    if (ncols <= 0) {
        free(leaf_idx);
        pq_meta_free(&meta);
        free(raw);
        return strand_table_parse("", 0, ',');
    }

    int64_t grid_rows = 1 + total_rows;
    char **cells = (char **)calloc((size_t)(grid_rows * ncols), sizeof(char *));
    for (int64_t c = 0; c < ncols; c++) {
        cells[c] = etl_text_dup(meta.schema[leaf_idx[c]].name);
    }

    int64_t row_base = 0;
    for (int64_t g = 0; g < meta.nrgs; g++) {
        PqRowGroup *rg = &meta.rgs[g];
        for (int64_t c = 0; c < ncols && c < rg->ncols; c++) {
            PqColChunk *cc = &rg->cols[c];
            PqSchemaElem *se = &meta.schema[leaf_idx[c]];
            if (cc->codec != 0) continue; /* Only UNCOMPRESSED supported in pure C11 */

            /* Optional dictionary page */
            char **dict = NULL;
            int64_t dict_n = 0;
            size_t scan = (size_t)(cc->has_dict_offset && cc->dict_page_offset < cc->data_page_offset
                                   ? cc->dict_page_offset : cc->data_page_offset);
            int64_t col_written = 0;

            while (col_written < rg->num_rows && scan < (size_t)raw_len) {
                PqPageHdr ph;
                size_t hdr_len = 0;
                if (!pq_parse_page_hdr(raw + scan, (size_t)raw_len - scan, &hdr_len, &ph)) break;
                scan += hdr_len;
                if (ph.compressed_size < 0 || scan + (size_t)ph.compressed_size > (size_t)raw_len) break;
                const uint8_t *pbuf = raw + scan;
                size_t plen = (size_t)ph.compressed_size;
                scan += plen;

                if (ph.page_type == PQ_PAGE_DICTIONARY) {
                    if (dict) {
                        for (int64_t i = 0; i < dict_n; i++) strand_data_free(dict[i]);
                        free(dict);
                    }
                    dict_n = ph.num_values;
                    dict = (char **)calloc((size_t)(dict_n > 0 ? dict_n : 1), sizeof(char *));
                    size_t dpos = 0;
                    int bbit = 0;
                    for (int64_t i = 0; i < dict_n; i++) {
                        dict[i] = pq_decode_plain_val(cc->phys_type, se->type_len, pbuf, plen, &dpos, &bbit);
                    }
                    continue;
                }

                if (ph.page_type != PQ_PAGE_DATA && ph.page_type != PQ_PAGE_DATA_V2) continue;
                int64_t nv = ph.num_values;
                if (nv <= 0) continue;

                size_t ppos = 0;
                int32_t *defs = NULL;
                int optional = (se->rep_type == 1);

                if (ph.page_type == PQ_PAGE_DATA_V2) {
                    ppos += (size_t)ph.rep_len_v2;
                    if (optional && ph.def_len_v2 > 0 && ppos + (size_t)ph.def_len_v2 <= plen) {
                        defs = (int32_t *)calloc((size_t)nv, sizeof(int32_t));
                        pq_decode_rle(pbuf + ppos, (size_t)ph.def_len_v2, 1, nv, defs);
                    }
                    ppos += (size_t)ph.def_len_v2;
                } else {
                    if (optional && ppos + 4 <= plen) {
                        uint32_t dlen = rd_u32_le(pbuf + ppos);
                        ppos += 4;
                        if (ppos + dlen <= plen) {
                            defs = (int32_t *)calloc((size_t)nv, sizeof(int32_t));
                            pq_decode_rle(pbuf + ppos, dlen, 1, nv, defs);
                            ppos += dlen;
                        }
                    }
                }

                if ((ph.encoding == PQ_ENC_RLE_DICTIONARY || ph.encoding == PQ_ENC_PLAIN_DICTIONARY) && dict) {
                    int bw = (ppos < plen) ? (int)pbuf[ppos++] : 0;
                    int64_t non_nulls = 0;
                    for (int64_t i = 0; i < nv; i++) if (!defs || defs[i] != 0) non_nulls++;
                    int32_t *idxs = (int32_t *)calloc((size_t)(non_nulls > 0 ? non_nulls : 1), sizeof(int32_t));
                    pq_decode_rle(pbuf + ppos, plen - ppos, bw, non_nulls, idxs);
                    int64_t di = 0;
                    for (int64_t i = 0; i < nv && col_written < rg->num_rows; i++) {
                        int64_t gr = row_base + col_written;
                        if (gr < total_rows) {
                            if (defs && defs[i] == 0) {
                                cells[(1 + gr) * ncols + c] = etl_text_dup("");
                            } else {
                                int32_t idx = (di < non_nulls) ? idxs[di++] : 0;
                                const char *s = (idx >= 0 && idx < dict_n && dict[idx]) ? dict[idx] : "";
                                cells[(1 + gr) * ncols + c] = etl_text_dup(s);
                            }
                        }
                        col_written++;
                    }
                    free(idxs);
                } else {
                    int bbit = 0;
                    for (int64_t i = 0; i < nv && col_written < rg->num_rows; i++) {
                        int64_t gr = row_base + col_written;
                        if (gr < total_rows) {
                            if (defs && defs[i] == 0) {
                                cells[(1 + gr) * ncols + c] = etl_text_dup("");
                            } else {
                                cells[(1 + gr) * ncols + c] = pq_decode_plain_val(
                                    cc->phys_type, se->type_len, pbuf, plen, &ppos, &bbit);
                            }
                        }
                        col_written++;
                    }
                }
                free(defs);
            }
            if (dict) {
                for (int64_t i = 0; i < dict_n; i++) strand_data_free(dict[i]);
                free(dict);
            }
        }
        row_base += rg->num_rows;
    }

    /* Fill any untouched cells with empty string */
    for (int64_t i = 0; i < grid_rows * ncols; i++) {
        if (!cells[i]) cells[i] = etl_text_dup("");
    }

    free(leaf_idx);
    pq_meta_free(&meta);
    free(raw);
    return strand_csv_from_grid(cells, grid_rows, ncols);
}

void *strand_parquet_schema(const char *path) {
    int64_t raw_len = 0;
    uint8_t *raw = strand_read_file(path, &raw_len);
    PqFileMeta meta;
    if (!raw || !pq_read_metadata(raw, (size_t)raw_len, &meta)) {
        free(raw);
        return strand_table_parse("column,physical_type,repetition,num_values,uncompressed_bytes\n", 57, ',');
    }

    int64_t ncols = 0;
    for (int64_t i = 0; i < meta.nschema; i++) if (meta.schema[i].has_type) ncols++;

    int64_t out_rows = 1 + ncols;
    int64_t out_cols = 5;
    char **cells = (char **)calloc((size_t)(out_rows * out_cols), sizeof(char *));
    cells[0] = etl_text_dup("column");
    cells[1] = etl_text_dup("physical_type");
    cells[2] = etl_text_dup("repetition");
    cells[3] = etl_text_dup("num_values");
    cells[4] = etl_text_dup("uncompressed_bytes");

    int64_t ci = 0;
    for (int64_t i = 0; i < meta.nschema; i++) {
        if (!meta.schema[i].has_type) continue;
        int64_t nvals = 0, bytes = 0;
        for (int64_t g = 0; g < meta.nrgs; g++) {
            if (ci < meta.rgs[g].ncols) {
                nvals += meta.rgs[g].cols[ci].num_values;
                bytes += meta.rgs[g].cols[ci].uncompressed_size;
            }
        }
        const char *rep = meta.schema[i].rep_type == 0 ? "REQUIRED"
                        : meta.schema[i].rep_type == 1 ? "OPTIONAL" : "REPEATED";
        char b_nv[32], b_by[32];
        snprintf(b_nv, sizeof(b_nv), "%lld", (long long)nvals);
        snprintf(b_by, sizeof(b_by), "%lld", (long long)bytes);
        int64_t base = (ci + 1) * out_cols;
        cells[base + 0] = etl_text_dup(meta.schema[i].name);
        cells[base + 1] = etl_text_dup(pq_type_name(meta.schema[i].phys_type));
        cells[base + 2] = etl_text_dup(rep);
        cells[base + 3] = etl_text_dup(b_nv);
        cells[base + 4] = etl_text_dup(b_by);
        ci++;
    }

    pq_meta_free(&meta);
    free(raw);
    return strand_csv_from_grid(cells, out_rows, out_cols);
}

void *strand_parquet_info(const char *path) {
    void *m = strand_map_new();
    int64_t raw_len = 0;
    uint8_t *raw = strand_read_file(path, &raw_len);
    PqFileMeta meta;
    if (!raw || !pq_read_metadata(raw, (size_t)raw_len, &meta)) {
        free(raw);
        strand_map_set_bool(m, "valid_magic", false);
        strand_map_set_i64(m, "rows", 0);
        strand_map_set_i64(m, "cols", 0);
        return m;
    }
    int64_t ncols = 0;
    for (int64_t i = 0; i < meta.nschema; i++) if (meta.schema[i].has_type) ncols++;
    strand_map_set_bool(m, "valid_magic", true);
    strand_map_set_i64(m, "version", meta.version);
    strand_map_set_i64(m, "rows", meta.num_rows);
    strand_map_set_i64(m, "cols", ncols);
    strand_map_set_i64(m, "row_groups", meta.nrgs);
    strand_map_set_i64(m, "file_bytes", raw_len);
    strand_map_set(m, "created_by", meta.created_by ? meta.created_by : "");
    pq_meta_free(&meta);
    free(raw);
    return m;
}
