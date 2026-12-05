#include "strand_rt.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

/* ============================================================================
 * Shared helpers
 * ============================================================================ */

static const char *core_cstr(const char *s) {
    return s ? s : "";
}

static char *core_text_new(const char *data, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (data && len > 0) {
        memcpy(out, data, (size_t)len);
    }
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

static char *core_text_dup(const char *s) {
    s = core_cstr(s);
    return core_text_new(s, (int64_t)strlen(s));
}

static char *core_c_strdup(const char *s) {
    s = core_cstr(s);
    size_t n = strlen(s);
    char *copy = (char *)malloc(n + 1);
    if (!copy) return NULL;
    memcpy(copy, s, n + 1);
    return copy;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} CoreBuf;

static int cb_grow(CoreBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 1;
    size_t cap = b->cap ? b->cap * 2 : 64;
    while (cap < b->len + extra + 1) cap *= 2;
    char *next = (char *)realloc(b->data, cap);
    if (!next) return 0;
    b->data = next;
    b->cap = cap;
    return 1;
}

static int cb_add(CoreBuf *b, const char *s, size_t n) {
    if (n == 0) return 1;
    if (!cb_grow(b, n)) return 0;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 1;
}

static int cb_str(CoreBuf *b, const char *s) {
    s = core_cstr(s);
    return cb_add(b, s, strlen(s));
}

static int cb_ch(CoreBuf *b, char c) {
    return cb_add(b, &c, 1);
}

static char *cb_finish_text(CoreBuf *b) {
    char *out = core_text_new(b->data ? b->data : "", (int64_t)b->len);
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    return out;
}

static void core_fmt_double_buf(double v, char *buf, size_t cap) {
    if (isfinite(v) && v > -1e15 && v < 1e15 && v == (double)(int64_t)v) {
        snprintf(buf, cap, "%lld", (long long)(int64_t)v);
    } else {
        snprintf(buf, cap, "%.15g", v);
    }
}

/* ============================================================================
 * Text concatenation, conversions, and JSON escaping
 * ============================================================================ */

char *strand_text_concat(const char *a, const char *b) {
    a = core_cstr(a);
    b = core_cstr(b);
    size_t la = strlen(a);
    size_t lb = strlen(b);
    char *out = (char *)strand_data_new((int64_t)(la + lb + 1), 1);
    if (!out) return NULL;
    if (la > 0) memcpy(out, a, la);
    if (lb > 0) memcpy(out + la, b, lb);
    out[la + lb] = '\0';
    strand_data_set_len(out, (int64_t)(la + lb));
    return out;
}

char *strand_fmt_bool(bool value) {
    return core_text_dup(value ? "true" : "false");
}

int64_t strand_to_int(const char *text) {
    if (!text) return 0;
    while (*text && isspace((unsigned char)*text)) text++;
    if (!*text) return 0;
    char *end = NULL;
    long long v = strtoll(text, &end, 10);
    if (end == text) {
        double d = strtod(text, &end);
        if (end == text || !isfinite(d)) return 0;
        return (int64_t)d;
    }
    return (int64_t)v;
}

double strand_to_float(const char *text) {
    if (!text) return NAN;
    while (*text && isspace((unsigned char)*text)) text++;
    if (!*text) return NAN;
    char *end = NULL;
    double v = strtod(text, &end);
    if (end == text) return NAN;
    while (*end && isspace((unsigned char)*end)) end++;
    if (*end != '\0') return NAN;
    return v;
}

static void cb_json_escape_inner(CoreBuf *b, const char *s) {
    s = core_cstr(s);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        switch (c) {
            case '"':  cb_str(b, "\\\""); break;
            case '\\': cb_str(b, "\\\\"); break;
            case '\b': cb_str(b, "\\b"); break;
            case '\f': cb_str(b, "\\f"); break;
            case '\n': cb_str(b, "\\n"); break;
            case '\r': cb_str(b, "\\r"); break;
            case '\t': cb_str(b, "\\t"); break;
            default:
                if (c < 0x20) {
                    char esc[8];
                    snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)c);
                    cb_str(b, esc);
                } else {
                    cb_ch(b, (char)c);
                }
                break;
        }
    }
}

char *strand_json_escape(const char *text) {
    CoreBuf b = {0};
    cb_json_escape_inner(&b, text);
    return cb_finish_text(&b);
}

char *strand_json_quote(const char *text) {
    CoreBuf b = {0};
    cb_ch(&b, '"');
    cb_json_escape_inner(&b, text);
    cb_ch(&b, '"');
    return cb_finish_text(&b);
}

/* ============================================================================
 * Minimal JSON value parser for list.parse_json and map.parse_json
 * ============================================================================ */

static const char *json_ws(const char *p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void cb_utf8(CoreBuf *b, unsigned cp) {
    if (cp <= 0x7F) {
        cb_ch(b, (char)cp);
    } else if (cp <= 0x7FF) {
        cb_ch(b, (char)(0xC0 | (cp >> 6)));
        cb_ch(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        cb_ch(b, (char)(0xE0 | (cp >> 12)));
        cb_ch(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        cb_ch(b, (char)(0x80 | (cp & 0x3F)));
    } else {
        cb_ch(b, (char)(0xF0 | (cp >> 18)));
        cb_ch(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
        cb_ch(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        cb_ch(b, (char)(0x80 | (cp & 0x3F)));
    }
}

static const char *json_parse_string(const char *p, CoreBuf *out) {
    if (!p || *p != '"') return NULL;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
                case '"':  cb_ch(out, '"'); p++; break;
                case '\\': cb_ch(out, '\\'); p++; break;
                case '/':  cb_ch(out, '/'); p++; break;
                case 'b':  cb_ch(out, '\b'); p++; break;
                case 'f':  cb_ch(out, '\f'); p++; break;
                case 'n':  cb_ch(out, '\n'); p++; break;
                case 'r':  cb_ch(out, '\r'); p++; break;
                case 't':  cb_ch(out, '\t'); p++; break;
                case 'u': {
                    int h0 = p[1] ? hex_val(p[1]) : -1;
                    int h1 = (h0 >= 0 && p[2]) ? hex_val(p[2]) : -1;
                    int h2 = (h1 >= 0 && p[3]) ? hex_val(p[3]) : -1;
                    int h3 = (h2 >= 0 && p[4]) ? hex_val(p[4]) : -1;
                    if (h3 >= 0) {
                        unsigned cp = (unsigned)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                        cb_utf8(out, cp);
                        p += 5;
                    } else {
                        cb_ch(out, 'u');
                        p++;
                    }
                    break;
                }
                default:
                    cb_ch(out, *p);
                    p++;
                    break;
            }
        } else {
            cb_ch(out, *p);
            p++;
        }
    }
    if (*p != '"') return NULL;
    return p + 1;
}

static const char *json_skip_value(const char *p) {
    p = json_ws(p);
    if (!p || !*p) return NULL;
    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) p += 2;
            else p++;
        }
        return *p == '"' ? p + 1 : NULL;
    }
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 1;
        p++;
        while (*p && depth > 0) {
            if (*p == '"') {
                p = json_skip_value(p);
                if (!p) return NULL;
                continue;
            }
            if (*p == open) depth++;
            else if (*p == close) depth--;
            p++;
        }
        return depth == 0 ? p : NULL;
    }
    while (*p && *p != ',' && *p != ']' && *p != '}' && !isspace((unsigned char)*p)) p++;
    return p;
}

static const char *json_parse_item(const char *p, CoreBuf *out) {
    p = json_ws(p);
    if (!p || !*p) return NULL;
    if (*p == '"') {
        return json_parse_string(p, out);
    }
    const char *end = json_skip_value(p);
    if (!end) return NULL;
    if (end > p) cb_add(out, p, (size_t)(end - p));
    return end;
}

/* ============================================================================
 * StrandList: growable list of text values
 * ============================================================================ */

#define STRAND_LIST_MAGIC 0x4C535431LL

typedef struct {
    int64_t magic;
    int64_t len;
    int64_t cap;
    char **items;
} StrandList;

static StrandList *live_list(const void *p) {
    if (!p) return NULL;
    StrandList *l = (StrandList *)p;
    return l->magic == STRAND_LIST_MAGIC ? l : NULL;
}

void *strand_list_new(void) {
    StrandList *l = (StrandList *)calloc(1, sizeof(StrandList));
    if (!l) return NULL;
    l->magic = STRAND_LIST_MAGIC;
    return l;
}

void strand_list_push(void *list, const char *val) {
    StrandList *l = live_list(list);
    if (!l) return;
    if (l->len >= l->cap) {
        int64_t cap = l->cap ? l->cap * 2 : 8;
        char **next = (char **)realloc(l->items, (size_t)cap * sizeof(char *));
        if (!next) return;
        l->items = next;
        l->cap = cap;
    }
    char *copy = core_c_strdup(val);
    if (!copy) return;
    l->items[l->len++] = copy;
}

void strand_list_push_i64(void *list, int64_t v) {
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%lld", (long long)v);
    strand_list_push(list, tmp);
}

void strand_list_push_f64(void *list, double v) {
    char tmp[64];
    core_fmt_double_buf(v, tmp, sizeof(tmp));
    strand_list_push(list, tmp);
}

void strand_list_push_bool(void *list, bool v) {
    strand_list_push(list, v ? "true" : "false");
}

void *strand_list_parse_json(const char *text) {
    StrandList *l = (StrandList *)strand_list_new();
    if (!l || !text) return l;
    const char *p = json_ws(text);
    if (!p || *p != '[') return l;
    p = json_ws(p + 1);
    if (*p == ']') return l;
    while (*p) {
        CoreBuf item = {0};
        p = json_parse_item(p, &item);
        if (!p) {
            free(item.data);
            break;
        }
        strand_list_push(l, item.data ? item.data : "");
        free(item.data);
        p = json_ws(p);
        if (*p == ',') {
            p = json_ws(p + 1);
            continue;
        }
        if (*p == ']') break;
        break;
    }
    return l;
}

char *strand_list_pop(void *list) {
    StrandList *l = live_list(list);
    if (!l || l->len == 0) return core_text_dup("");
    char *raw = l->items[--l->len];
    char *out = core_text_dup(raw);
    free(raw);
    return out;
}

static int64_t list_norm_idx(const StrandList *l, int64_t idx) {
    if (idx < 0) idx += l->len;
    if (idx < 0 || idx >= l->len) return -1;
    return idx;
}

const char *strand_list_get(const void *list, int64_t idx) {
    StrandList *l = live_list(list);
    if (!l) return "";
    int64_t pos = list_norm_idx(l, idx);
    if (pos < 0) return "";
    return l->items[pos] ? l->items[pos] : "";
}

double strand_list_num(const void *list, int64_t idx) {
    return strand_to_float(strand_list_get(list, idx));
}

void strand_list_set(void *list, int64_t idx, const char *val) {
    StrandList *l = live_list(list);
    if (!l) return;
    int64_t pos = list_norm_idx(l, idx);
    if (pos < 0) return;
    char *copy = core_c_strdup(val);
    if (!copy) return;
    free(l->items[pos]);
    l->items[pos] = copy;
}

void strand_list_set_i64(void *list, int64_t idx, int64_t v) {
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%lld", (long long)v);
    strand_list_set(list, idx, tmp);
}

void strand_list_set_f64(void *list, int64_t idx, double v) {
    char tmp[64];
    core_fmt_double_buf(v, tmp, sizeof(tmp));
    strand_list_set(list, idx, tmp);
}

void strand_list_set_bool(void *list, int64_t idx, bool v) {
    strand_list_set(list, idx, v ? "true" : "false");
}

bool strand_list_del(void *list, int64_t idx) {
    StrandList *l = live_list(list);
    if (!l) return false;
    int64_t pos = list_norm_idx(l, idx);
    if (pos < 0) return false;
    free(l->items[pos]);
    for (int64_t i = pos + 1; i < l->len; i++) {
        l->items[i - 1] = l->items[i];
    }
    l->len--;
    return true;
}

int64_t strand_list_len(const void *list) {
    StrandList *l = live_list(list);
    return l ? l->len : 0;
}

int64_t strand_list_find(const void *list, const char *val) {
    StrandList *l = live_list(list);
    if (!l) return -1;
    val = core_cstr(val);
    for (int64_t i = 0; i < l->len; i++) {
        if (strcmp(l->items[i], val) == 0) return i;
    }
    return -1;
}

bool strand_list_has(const void *list, const char *val) {
    return strand_list_find(list, val) >= 0;
}

char *strand_list_join(const void *list, const char *sep) {
    StrandList *l = live_list(list);
    if (!l || l->len == 0) return core_text_dup("");
    sep = core_cstr(sep);
    CoreBuf b = {0};
    for (int64_t i = 0; i < l->len; i++) {
        if (i > 0) cb_str(&b, sep);
        cb_str(&b, l->items[i]);
    }
    return cb_finish_text(&b);
}

static int cmp_str_asc(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(core_cstr(sa), core_cstr(sb));
}

static int cmp_num_asc(const void *a, const void *b) {
    double da = strand_to_float(*(const char *const *)a);
    double db = strand_to_float(*(const char *const *)b);
    int na = isnan(da), nb = isnan(db);
    if (na && nb) return cmp_str_asc(a, b);
    if (na) return 1;
    if (nb) return -1;
    return (da > db) - (da < db);
}

void strand_list_sort(void *list) {
    StrandList *l = live_list(list);
    if (!l || l->len < 2) return;
    qsort(l->items, (size_t)l->len, sizeof(char *), cmp_str_asc);
}

void strand_list_sort_num(void *list) {
    StrandList *l = live_list(list);
    if (!l || l->len < 2) return;
    qsort(l->items, (size_t)l->len, sizeof(char *), cmp_num_asc);
}

void strand_list_reverse(void *list) {
    StrandList *l = live_list(list);
    if (!l || l->len < 2) return;
    for (int64_t i = 0, j = l->len - 1; i < j; i++, j--) {
        char *tmp = l->items[i];
        l->items[i] = l->items[j];
        l->items[j] = tmp;
    }
}

void *strand_list_slice(const void *list, int64_t start, int64_t count) {
    StrandList *dst = (StrandList *)strand_list_new();
    StrandList *l = live_list(list);
    if (!dst || !l || count <= 0) return dst;
    if (start < 0) start += l->len;
    if (start < 0) start = 0;
    for (int64_t i = 0; i < count && start + i < l->len; i++) {
        strand_list_push(dst, l->items[start + i]);
    }
    return dst;
}

void strand_list_clear(void *list) {
    StrandList *l = live_list(list);
    if (!l) return;
    for (int64_t i = 0; i < l->len; i++) free(l->items[i]);
    l->len = 0;
}

char *strand_list_json(const void *list) {
    StrandList *l = live_list(list);
    CoreBuf b = {0};
    cb_ch(&b, '[');
    if (l) {
        for (int64_t i = 0; i < l->len; i++) {
            if (i > 0) cb_ch(&b, ',');
            cb_ch(&b, '"');
            cb_json_escape_inner(&b, l->items[i]);
            cb_ch(&b, '"');
        }
    }
    cb_ch(&b, ']');
    return cb_finish_text(&b);
}

void strand_list_print(const void *list) {
    char *j = strand_list_json(list);
    printf("%s\n", j ? j : "[]");
    fflush(stdout);
    strand_data_free(j);
}

void strand_list_free(void *list) {
    StrandList *l = live_list(list);
    if (!l) return;
    strand_list_clear(l);
    free(l->items);
    l->magic = 0;
    free(l);
}

/* ============================================================================
 * StrandMap: insertion-ordered hash map (text -> text)
 * ============================================================================ */

#define STRAND_MAP_MAGIC 0x4D415031LL

typedef struct {
    char *key;
    char *val;
    uint64_t hash;
    int alive;
} MapEntry;

typedef struct {
    int64_t magic;
    int64_t len;
    int64_t slots;
    int64_t cap;
    MapEntry *entries;
    int64_t bucket_cap;
    int64_t *buckets;
} StrandMap;

static StrandMap *live_map(const void *p) {
    if (!p) return NULL;
    StrandMap *m = (StrandMap *)p;
    return m->magic == STRAND_MAP_MAGIC ? m : NULL;
}

static uint64_t fnv1a_str(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)core_cstr(s); *p; p++) {
        h ^= (uint64_t)*p;
        h *= 1099511628211ULL;
    }
    return h;
}

static int map_rehash(StrandMap *m, int64_t new_bcap) {
    int64_t *nb = (int64_t *)malloc((size_t)new_bcap * sizeof(int64_t));
    if (!nb) return 0;
    for (int64_t i = 0; i < new_bcap; i++) nb[i] = -1;
    uint64_t mask = (uint64_t)(new_bcap - 1);
    for (int64_t i = 0; i < m->slots; i++) {
        if (!m->entries[i].alive) continue;
        uint64_t pos = m->entries[i].hash & mask;
        while (nb[pos] != -1) pos = (pos + 1) & mask;
        nb[pos] = i;
    }
    free(m->buckets);
    m->buckets = nb;
    m->bucket_cap = new_bcap;
    return 1;
}

static int64_t map_find_slot(const StrandMap *m, const char *key, uint64_t h) {
    if (!m || m->bucket_cap == 0) return -1;
    uint64_t mask = (uint64_t)(m->bucket_cap - 1);
    uint64_t pos = h & mask;
    for (int64_t step = 0; step < m->bucket_cap; step++) {
        int64_t idx = m->buckets[pos];
        if (idx == -1) return -1;
        if (idx >= 0 && m->entries[idx].alive && m->entries[idx].hash == h &&
            strcmp(m->entries[idx].key, key) == 0) {
            return idx;
        }
        pos = (pos + 1) & mask;
    }
    return -1;
}

void *strand_map_new(void) {
    StrandMap *m = (StrandMap *)calloc(1, sizeof(StrandMap));
    if (!m) return NULL;
    m->magic = STRAND_MAP_MAGIC;
    return m;
}

void strand_map_set(void *map, const char *key, const char *val) {
    StrandMap *m = live_map(map);
    if (!m) return;
    key = core_cstr(key);
    val = core_cstr(val);
    uint64_t h = fnv1a_str(key);
    int64_t existing = map_find_slot(m, key, h);
    if (existing >= 0) {
        char *nv = core_c_strdup(val);
        if (!nv) return;
        free(m->entries[existing].val);
        m->entries[existing].val = nv;
        return;
    }
    if (m->bucket_cap == 0 || (m->len + 1) * 10 >= m->bucket_cap * 6) {
        int64_t bcap = m->bucket_cap ? m->bucket_cap * 2 : 16;
        if (!map_rehash(m, bcap)) return;
    }
    if (m->slots >= m->cap) {
        int64_t cap = m->cap ? m->cap * 2 : 8;
        MapEntry *ne = (MapEntry *)realloc(m->entries, (size_t)cap * sizeof(MapEntry));
        if (!ne) return;
        m->entries = ne;
        m->cap = cap;
    }
    char *nk = core_c_strdup(key);
    char *nv = core_c_strdup(val);
    if (!nk || !nv) {
        free(nk);
        free(nv);
        return;
    }
    int64_t idx = m->slots++;
    m->entries[idx].key = nk;
    m->entries[idx].val = nv;
    m->entries[idx].hash = h;
    m->entries[idx].alive = 1;
    m->len++;
    uint64_t mask = (uint64_t)(m->bucket_cap - 1);
    uint64_t pos = h & mask;
    while (m->buckets[pos] >= 0) pos = (pos + 1) & mask;
    m->buckets[pos] = idx;
}

void strand_map_set_i64(void *map, const char *key, int64_t v) {
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%lld", (long long)v);
    strand_map_set(map, key, tmp);
}

void strand_map_set_f64(void *map, const char *key, double v) {
    char tmp[64];
    core_fmt_double_buf(v, tmp, sizeof(tmp));
    strand_map_set(map, key, tmp);
}

void strand_map_set_bool(void *map, const char *key, bool v) {
    strand_map_set(map, key, v ? "true" : "false");
}

void *strand_map_parse_json(const char *text) {
    StrandMap *m = (StrandMap *)strand_map_new();
    if (!m || !text) return m;
    const char *p = json_ws(text);
    if (!p || *p != '{') return m;
    p = json_ws(p + 1);
    if (*p == '}') return m;
    while (*p) {
        CoreBuf k = {0}, v = {0};
        p = json_parse_string(p, &k);
        if (!p) {
            free(k.data);
            break;
        }
        p = json_ws(p);
        if (*p != ':') {
            free(k.data);
            break;
        }
        p = json_parse_item(p + 1, &v);
        if (!p) {
            free(k.data);
            free(v.data);
            break;
        }
        strand_map_set(m, k.data ? k.data : "", v.data ? v.data : "");
        free(k.data);
        free(v.data);
        p = json_ws(p);
        if (*p == ',') {
            p = json_ws(p + 1);
            continue;
        }
        if (*p == '}') break;
        break;
    }
    return m;
}

const char *strand_map_get(const void *map, const char *key) {
    StrandMap *m = live_map(map);
    if (!m) return "";
    key = core_cstr(key);
    int64_t idx = map_find_slot(m, key, fnv1a_str(key));
    return idx >= 0 ? m->entries[idx].val : "";
}

const char *strand_map_get_or(const void *map, const char *key, const char *fallback) {
    StrandMap *m = live_map(map);
    if (!m) return core_cstr(fallback);
    key = core_cstr(key);
    int64_t idx = map_find_slot(m, key, fnv1a_str(key));
    return idx >= 0 ? m->entries[idx].val : core_cstr(fallback);
}

double strand_map_num(const void *map, const char *key) {
    StrandMap *m = live_map(map);
    if (!m) return NAN;
    key = core_cstr(key);
    int64_t idx = map_find_slot(m, key, fnv1a_str(key));
    if (idx < 0) return NAN;
    return strand_to_float(m->entries[idx].val);
}

bool strand_map_has(const void *map, const char *key) {
    StrandMap *m = live_map(map);
    if (!m) return false;
    key = core_cstr(key);
    return map_find_slot(m, key, fnv1a_str(key)) >= 0;
}

bool strand_map_del(void *map, const char *key) {
    StrandMap *m = live_map(map);
    if (!m || m->bucket_cap == 0) return false;
    key = core_cstr(key);
    uint64_t h = fnv1a_str(key);
    uint64_t mask = (uint64_t)(m->bucket_cap - 1);
    uint64_t pos = h & mask;
    for (int64_t step = 0; step < m->bucket_cap; step++) {
        int64_t idx = m->buckets[pos];
        if (idx == -1) return false;
        if (idx >= 0 && m->entries[idx].alive && m->entries[idx].hash == h &&
            strcmp(m->entries[idx].key, key) == 0) {
            free(m->entries[idx].key);
            free(m->entries[idx].val);
            m->entries[idx].key = NULL;
            m->entries[idx].val = NULL;
            m->entries[idx].alive = 0;
            m->buckets[pos] = -2;
            m->len--;
            return true;
        }
        pos = (pos + 1) & mask;
    }
    return false;
}

int64_t strand_dict_len(const void *map) {
    StrandMap *m = live_map(map);
    return m ? m->len : 0;
}

void *strand_map_keys(const void *map) {
    StrandList *l = (StrandList *)strand_list_new();
    StrandMap *m = live_map(map);
    if (!l || !m) return l;
    for (int64_t i = 0; i < m->slots; i++) {
        if (m->entries[i].alive) strand_list_push(l, m->entries[i].key);
    }
    return l;
}

void *strand_map_values(const void *map) {
    StrandList *l = (StrandList *)strand_list_new();
    StrandMap *m = live_map(map);
    if (!l || !m) return l;
    for (int64_t i = 0; i < m->slots; i++) {
        if (m->entries[i].alive) strand_list_push(l, m->entries[i].val);
    }
    return l;
}

void strand_map_clear(void *map) {
    StrandMap *m = live_map(map);
    if (!m) return;
    for (int64_t i = 0; i < m->slots; i++) {
        if (m->entries[i].alive) {
            free(m->entries[i].key);
            free(m->entries[i].val);
        }
    }
    m->len = 0;
    m->slots = 0;
    for (int64_t i = 0; i < m->bucket_cap; i++) m->buckets[i] = -1;
}

char *strand_map_json(const void *map) {
    StrandMap *m = live_map(map);
    CoreBuf b = {0};
    cb_ch(&b, '{');
    if (m) {
        int first = 1;
        for (int64_t i = 0; i < m->slots; i++) {
            if (!m->entries[i].alive) continue;
            if (!first) cb_ch(&b, ',');
            first = 0;
            cb_ch(&b, '"');
            cb_json_escape_inner(&b, m->entries[i].key);
            cb_str(&b, "\":\"");
            cb_json_escape_inner(&b, m->entries[i].val);
            cb_ch(&b, '"');
        }
    }
    cb_ch(&b, '}');
    return cb_finish_text(&b);
}

void strand_map_print(const void *map) {
    char *j = strand_map_json(map);
    printf("%s\n", j ? j : "{}");
    fflush(stdout);
    strand_data_free(j);
}

void strand_map_free(void *map) {
    StrandMap *m = live_map(map);
    if (!m) return;
    strand_map_clear(m);
    free(m->entries);
    free(m->buckets);
    m->magic = 0;
    free(m);
}

/* ============================================================================
 * OS cryptographic entropy + xoshiro256** PRNG
 * ============================================================================ */

static int core_os_random(uint8_t *buf, size_t n) {
    if (n == 0) return 1;
#ifdef _WIN32
    typedef long (__stdcall *BCryptGenRandomFn)(void *, unsigned char *, unsigned long, unsigned long);
    static BCryptGenRandomFn fn = NULL;
    static int probed = 0;
    if (!probed) {
        probed = 1;
        HMODULE mod = LoadLibraryA("bcrypt.dll");
        if (mod) {
            fn = (BCryptGenRandomFn)GetProcAddress(mod, "BCryptGenRandom");
        }
    }
    if (fn && fn(NULL, buf, (unsigned long)n, 0x00000002UL /* BCRYPT_USE_SYSTEM_PREFERRED_RNG */) == 0) {
        return 1;
    }
#else
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t done = 0;
        while (done < n) {
            ssize_t got = read(fd, buf + done, n - done);
            if (got <= 0) break;
            done += (size_t)got;
        }
        close(fd);
        if (done == n) return 1;
    }
#endif
    uint64_t z = (uint64_t)time(NULL) ^ (uint64_t)(uintptr_t)buf ^ (uint64_t)strand_clock_ns();
    for (size_t i = 0; i < n; i++) {
        z += 0x9e3779b97f4a7c15ULL;
        uint64_t t = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        t = (t ^ (t >> 27)) * 0x94d049bb133111ebULL;
        buf[i] = (uint8_t)((t ^ (t >> 31)) & 0xFF);
    }
    return 1;
}

static uint64_t rng_s[4];
static int rng_ready = 0;

static uint64_t splitmix64(uint64_t *x) {
    uint64_t z = (*x += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

void strand_rand_seed(int64_t seed) {
    uint64_t x = (uint64_t)seed;
    rng_s[0] = splitmix64(&x);
    rng_s[1] = splitmix64(&x);
    rng_s[2] = splitmix64(&x);
    rng_s[3] = splitmix64(&x);
    rng_ready = 1;
}

static uint64_t rotl64(uint64_t x, int k) {
    return (x << k) | (x >> (64 - k));
}

static uint64_t rng_next(void) {
    if (!rng_ready) {
        uint8_t ent[32];
        core_os_random(ent, sizeof(ent));
        memcpy(rng_s, ent, sizeof(rng_s));
        if ((rng_s[0] | rng_s[1] | rng_s[2] | rng_s[3]) == 0) {
            strand_rand_seed(1);
        }
        rng_ready = 1;
    }
    uint64_t result = rotl64(rng_s[1] * 5, 7) * 9;
    uint64_t t = rng_s[1] << 17;
    rng_s[2] ^= rng_s[0];
    rng_s[3] ^= rng_s[1];
    rng_s[1] ^= rng_s[2];
    rng_s[0] ^= rng_s[3];
    rng_s[2] ^= t;
    rng_s[3] = rotl64(rng_s[3], 45);
    return result;
}

double strand_rand_float(void) {
    return (double)(rng_next() >> 11) * (1.0 / 9007199254740992.0);
}

int64_t strand_rand_range(int64_t lo, int64_t hi) {
    if (hi <= lo) return lo;
    uint64_t span = (uint64_t)(hi - lo);
    uint64_t limit = UINT64_MAX - (UINT64_MAX % span);
    uint64_t r;
    do {
        r = rng_next();
    } while (r >= limit);
    return lo + (int64_t)(r % span);
}

double strand_rand_uniform(double lo, double hi) {
    return lo + (hi - lo) * strand_rand_float();
}

double strand_rand_normal(double mean, double sd) {
    double u1 = strand_rand_float();
    double u2 = strand_rand_float();
    if (u1 < 1e-15) u1 = 1e-15;
    double z = sqrt(-2.0 * log(u1)) * cos(6.28318530717958647692 * u2);
    return mean + sd * z;
}

void strand_rand_shuffle(void *list) {
    StrandList *l = live_list(list);
    if (!l || l->len < 2) return;
    for (int64_t i = l->len - 1; i > 0; i--) {
        int64_t j = strand_rand_range(0, i + 1);
        char *tmp = l->items[i];
        l->items[i] = l->items[j];
        l->items[j] = tmp;
    }
}

const char *strand_rand_choice(const void *list) {
    StrandList *l = live_list(list);
    if (!l || l->len == 0) return "";
    return l->items[strand_rand_range(0, l->len)];
}

/* ============================================================================
 * Native Cryptography: SHA-256, HMAC-SHA256, PBKDF2, Base64/URL, CSPRNG, UUID
 * ============================================================================ */

typedef struct {
    uint32_t state[8];
    uint64_t bits;
    uint8_t buf[64];
    size_t idx;
} Sha256Ctx;

static const uint32_t SHA256_K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static uint32_t rotr32(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}

static void sha256_block(Sha256Ctx *ctx, const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + SHA256_K[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void sha256_init(Sha256Ctx *ctx) {
    ctx->state[0] = 0x6a09e667U; ctx->state[1] = 0xbb67ae85U;
    ctx->state[2] = 0x3c6ef372U; ctx->state[3] = 0xa54ff53aU;
    ctx->state[4] = 0x510e527fU; ctx->state[5] = 0x9b05688cU;
    ctx->state[6] = 0x1f83d9abU; ctx->state[7] = 0x5be0cd19U;
    ctx->bits = 0;
    ctx->idx = 0;
}

static void sha256_update(Sha256Ctx *ctx, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        ctx->buf[ctx->idx++] = data[i];
        if (ctx->idx == 64) {
            sha256_block(ctx, ctx->buf);
            ctx->bits += 512;
            ctx->idx = 0;
        }
    }
}

static void sha256_final(Sha256Ctx *ctx, uint8_t out[32]) {
    uint64_t total_bits = ctx->bits + (uint64_t)ctx->idx * 8;
    ctx->buf[ctx->idx++] = 0x80;
    if (ctx->idx > 56) {
        while (ctx->idx < 64) ctx->buf[ctx->idx++] = 0;
        sha256_block(ctx, ctx->buf);
        ctx->idx = 0;
    }
    while (ctx->idx < 56) ctx->buf[ctx->idx++] = 0;
    for (int i = 7; i >= 0; i--) {
        ctx->buf[ctx->idx++] = (uint8_t)((total_bits >> (i * 8)) & 0xFF);
    }
    sha256_block(ctx, ctx->buf);
    for (int i = 0; i < 8; i++) {
        out[i * 4]     = (uint8_t)((ctx->state[i] >> 24) & 0xFF);
        out[i * 4 + 1] = (uint8_t)((ctx->state[i] >> 16) & 0xFF);
        out[i * 4 + 2] = (uint8_t)((ctx->state[i] >> 8) & 0xFF);
        out[i * 4 + 3] = (uint8_t)(ctx->state[i] & 0xFF);
    }
}

static void sha256_raw(const uint8_t *data, size_t len, uint8_t out[32]) {
    Sha256Ctx ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, data, len);
    sha256_final(&ctx, out);
}

static void hmac_sha256_raw(const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen, uint8_t out[32]) {
    uint8_t kblock[64];
    memset(kblock, 0, sizeof(kblock));
    if (klen > 64) {
        sha256_raw(key, klen, kblock);
    } else if (klen > 0) {
        memcpy(kblock, key, klen);
    }
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = kblock[i] ^ 0x36;
        opad[i] = kblock[i] ^ 0x5c;
    }
    uint8_t inner[32];
    Sha256Ctx ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, ipad, 64);
    sha256_update(&ctx, msg, mlen);
    sha256_final(&ctx, inner);

    sha256_init(&ctx);
    sha256_update(&ctx, opad, 64);
    sha256_update(&ctx, inner, 32);
    sha256_final(&ctx, out);
}

static char *bytes_to_hex(const uint8_t *bytes, size_t n) {
    static const char HEX[] = "0123456789abcdef";
    char *out = (char *)strand_data_new((int64_t)(n * 2 + 1), 1);
    if (!out) return NULL;
    for (size_t i = 0; i < n; i++) {
        out[i * 2]     = HEX[bytes[i] >> 4];
        out[i * 2 + 1] = HEX[bytes[i] & 0x0F];
    }
    out[n * 2] = '\0';
    strand_data_set_len(out, (int64_t)(n * 2));
    return out;
}

static char *b64_encode_raw(const uint8_t *data, size_t len, int url_safe) {
    const char *tab = url_safe
        ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
        : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    CoreBuf b = {0};
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)data[i] << 16);
        if (i + 1 < len) v |= ((uint32_t)data[i + 1] << 8);
        if (i + 2 < len) v |= (uint32_t)data[i + 2];
        cb_ch(&b, tab[(v >> 18) & 63]);
        cb_ch(&b, tab[(v >> 12) & 63]);
        if (i + 1 < len) cb_ch(&b, tab[(v >> 6) & 63]);
        else if (!url_safe) cb_ch(&b, '=');
        if (i + 2 < len) cb_ch(&b, tab[v & 63]);
        else if (!url_safe) cb_ch(&b, '=');
    }
    return cb_finish_text(&b);
}

static int b64_val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

static char *b64_decode_raw(const char *text) {
    text = core_cstr(text);
    CoreBuf b = {0};
    uint32_t acc = 0;
    int bits = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == '=') break;
        int v = b64_val(*p);
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            cb_ch(&b, (char)((acc >> bits) & 0xFF));
        }
    }
    return cb_finish_text(&b);
}

char *strand_crypto_sha256(const char *text) {
    text = core_cstr(text);
    uint8_t digest[32];
    sha256_raw((const uint8_t *)text, strlen(text), digest);
    return bytes_to_hex(digest, 32);
}

char *strand_crypto_hmac_sha256(const char *key, const char *msg) {
    key = core_cstr(key);
    msg = core_cstr(msg);
    uint8_t mac[32];
    hmac_sha256_raw((const uint8_t *)key, strlen(key), (const uint8_t *)msg, strlen(msg), mac);
    return bytes_to_hex(mac, 32);
}

char *strand_crypto_hmac_sha256_b64url(const char *key, const char *msg) {
    key = core_cstr(key);
    msg = core_cstr(msg);
    uint8_t mac[32];
    hmac_sha256_raw((const uint8_t *)key, strlen(key), (const uint8_t *)msg, strlen(msg), mac);
    return b64_encode_raw(mac, 32, 1);
}

char *strand_crypto_pbkdf2(const char *password, const char *salt, int64_t iterations) {
    password = core_cstr(password);
    salt = core_cstr(salt);
    if (iterations < 1) iterations = 1;
    if (iterations > 2000000) iterations = 2000000;
    size_t plen = strlen(password);
    size_t slen = strlen(salt);
    uint8_t *sb = (uint8_t *)malloc(slen + 4);
    if (!sb) return core_text_dup("");
    if (slen > 0) memcpy(sb, salt, slen);
    sb[slen] = 0; sb[slen + 1] = 0; sb[slen + 2] = 0; sb[slen + 3] = 1;
    uint8_t u[32], t[32];
    hmac_sha256_raw((const uint8_t *)password, plen, sb, slen + 4, u);
    memcpy(t, u, 32);
    for (int64_t i = 1; i < iterations; i++) {
        hmac_sha256_raw((const uint8_t *)password, plen, u, 32, u);
        for (int j = 0; j < 32; j++) t[j] ^= u[j];
    }
    free(sb);
    return bytes_to_hex(t, 32);
}

bool strand_crypto_eq(const char *a, const char *b) {
    a = core_cstr(a);
    b = core_cstr(b);
    size_t la = strlen(a), lb = strlen(b);
    size_t n = la < lb ? la : lb;
    unsigned char diff = (unsigned char)(la != lb);
    for (size_t i = 0; i < n; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

char *strand_crypto_b64_enc(const char *text) {
    text = core_cstr(text);
    return b64_encode_raw((const uint8_t *)text, strlen(text), 0);
}

char *strand_crypto_b64_dec(const char *text) {
    return b64_decode_raw(text);
}

char *strand_crypto_b64url_enc(const char *text) {
    text = core_cstr(text);
    return b64_encode_raw((const uint8_t *)text, strlen(text), 1);
}

char *strand_crypto_b64url_dec(const char *text) {
    return b64_decode_raw(text);
}

char *strand_crypto_url_enc(const char *text) {
    static const char HEX[] = "0123456789ABCDEF";
    text = core_cstr(text);
    CoreBuf b = {0};
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            cb_ch(&b, (char)c);
        } else {
            char esc[3] = {'%', HEX[c >> 4], HEX[c & 0x0F]};
            cb_add(&b, esc, 3);
        }
    }
    return cb_finish_text(&b);
}

char *strand_crypto_url_dec(const char *text) {
    text = core_cstr(text);
    CoreBuf b = {0};
    for (const char *p = text; *p; p++) {
        if (*p == '+') {
            cb_ch(&b, ' ');
        } else if (*p == '%' && p[1] && p[2]) {
            int hi = hex_val(p[1]), lo = hex_val(p[2]);
            if (hi >= 0 && lo >= 0) {
                cb_ch(&b, (char)((hi << 4) | lo));
                p += 2;
            } else {
                cb_ch(&b, *p);
            }
        } else {
            cb_ch(&b, *p);
        }
    }
    return cb_finish_text(&b);
}

char *strand_crypto_random_hex(int64_t nbytes) {
    if (nbytes < 1) return core_text_dup("");
    if (nbytes > 4096) nbytes = 4096;
    uint8_t *buf = (uint8_t *)malloc((size_t)nbytes);
    if (!buf) return core_text_dup("");
    core_os_random(buf, (size_t)nbytes);
    char *hex = bytes_to_hex(buf, (size_t)nbytes);
    free(buf);
    return hex;
}

char *strand_crypto_uuid(void) {
    uint8_t b[16];
    core_os_random(b, sizeof(b));
    b[6] = (uint8_t)((b[6] & 0x0F) | 0x40);
    b[8] = (uint8_t)((b[8] & 0x3F) | 0x80);
    char out[40];
    snprintf(out, sizeof(out),
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
             b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return core_text_dup(out);
}

/* ============================================================================
 * Structured Logger
 * ============================================================================ */

static int g_log_level = 1; /* 0=debug, 1=info, 2=warn, 3=error */
static int g_log_json = 0;
static char g_log_path[1024] = {0};

void strand_log_level(const char *level) {
    level = core_cstr(level);
    if (strcmp(level, "debug") == 0 || strcmp(level, "DEBUG") == 0) g_log_level = 0;
    else if (strcmp(level, "info") == 0 || strcmp(level, "INFO") == 0) g_log_level = 1;
    else if (strcmp(level, "warn") == 0 || strcmp(level, "WARN") == 0) g_log_level = 2;
    else if (strcmp(level, "error") == 0 || strcmp(level, "ERROR") == 0) g_log_level = 3;
}

void strand_log_file(const char *path) {
    path = core_cstr(path);
    snprintf(g_log_path, sizeof(g_log_path), "%s", path);
}

void strand_log_json(bool enabled) {
    g_log_json = enabled ? 1 : 0;
}

void strand_log_write(int64_t level, const char *msg) {
    if (level < g_log_level) return;
    const char *label = level == 0 ? "DEBUG" : level == 1 ? "INFO" : level == 2 ? "WARN" : "ERROR";
    time_t now = time(NULL);
    struct tm tm_now;
#ifdef _WIN32
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_now);
    CoreBuf line = {0};
    if (g_log_json) {
        cb_str(&line, "{\"time\":\"");
        cb_str(&line, ts);
        cb_str(&line, "\",\"level\":\"");
        cb_str(&line, label);
        cb_str(&line, "\",\"msg\":\"");
        cb_json_escape_inner(&line, msg);
        cb_str(&line, "\"}\n");
    } else {
        cb_ch(&line, '[');
        cb_str(&line, ts);
        cb_str(&line, "] ");
        cb_str(&line, label);
        cb_ch(&line, ' ');
        cb_str(&line, msg);
        cb_ch(&line, '\n');
    }
    if (line.data) {
        fputs(line.data, stderr);
        fflush(stderr);
        if (g_log_path[0]) {
            FILE *fp = fopen(g_log_path, "ab");
            if (fp) {
                fwrite(line.data, 1, line.len, fp);
                fclose(fp);
            }
        }
        free(line.data);
    }
}
