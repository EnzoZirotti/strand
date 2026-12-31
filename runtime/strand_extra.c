/* Arguments, text, queries, models, files, and sockets. */

#include "strand_rt.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#endif

static char *text_new(const char *s, int64_t n) {
    if (n < 0) {
        n = 0;
    }
    char *buf = (char *)strand_data_new(n + 1, 1);
    if (!buf) {
        return NULL;
    }
    if (s && n > 0) {
        memcpy(buf, s, (size_t)n);
    }
    buf[n] = 0;
    strand_data_set_len(buf, n);
    return buf;
}

static char *text_dup(const char *s) {
    if (!s) {
        s = "";
    }
    return text_new(s, (int64_t)strlen(s));
}

static const char *cstr(const char *s) {
    return s ? s : "";
}

static int64_t origin_of(const void *table) {
    int64_t cols = strand_csv_cols(table);
    int64_t rows = strand_csv_rows(table);
    if (rows < 1 || cols < 1) {
        return 0;
    }
    for (int64_t c = 0; c < cols; c++) {
        const char *text = strand_csv_at(table, 0, c);
        if (!text || !text[0]) {
            return 0;
        }
        double n = strand_cell_number(text);
        if (n == n) {
            return 0;
        }
        for (int64_t k = 0; k < c; k++) {
            const char *other = strand_csv_at(table, 0, k);
            if (other && strcmp(text, other) == 0) {
                return 0;
            }
        }
    }
    return 1;
}

static int64_t find_col(const void *table, const char *name) {
    if (!name || !name[0]) {
        return -1;
    }
    int64_t cols = strand_csv_cols(table);
    for (int64_t c = 0; c < cols; c++) {
        const char *text = strand_csv_at(table, 0, c);
        if (text && strcmp(text, name) == 0) {
            return c;
        }
    }
    return -1;
}

static void *error_table(const char *msg) {
    char buf[512];
    snprintf(buf, sizeof(buf), "error\n\"%s\"\n", msg ? msg : "error");
    return strand_table_parse(buf, (int64_t)strlen(buf), ',');
}

typedef struct Buf {
    char *data;
    size_t len;
    size_t cap;
} Buf;

static void buf_add(Buf *b, const char *s, size_t n) {
    if (!s || n == 0) {
        return;
    }
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 128;
        while (cap < b->len + n + 1) {
            cap *= 2;
        }
        char *next = (char *)realloc(b->data, cap);
        if (!next) {
            return;
        }
        b->data = next;
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = 0;
}

static void buf_field(Buf *b, const char *text, int comma) {
    if (comma) {
        buf_add(b, ",", 1);
    }
    buf_add(b, "\"", 1);
    text = cstr(text);
    for (const char *p = text; *p; p++) {
        if (*p == '"') {
            buf_add(b, "\"\"", 2);
        } else {
            buf_add(b, p, 1);
        }
    }
    buf_add(b, "\"", 1);
}

static void buf_num(Buf *b, double value, int comma) {
    char tmp[64];
    if (!isfinite(value)) {
        buf_field(b, "", comma);
        return;
    }
    if (value > -1e15 && value < 1e15 && value == (double)(int64_t)value) {
        snprintf(tmp, sizeof(tmp), "%lld", (long long)(int64_t)value);
    } else {
        snprintf(tmp, sizeof(tmp), "%.15g", value);
    }
    buf_field(b, tmp, comma);
}

static void *buf_table(Buf *b) {
    if (!b->data) {
        buf_add(b, "\n", 1);
    }
    void *table = strand_table_parse(b->data, (int64_t)b->len, ',');
    free(b->data);
    b->data = NULL;
    return table;
}

static int g_argc = 0;
static char **g_argv = NULL;

void strand_set_args(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
}

int64_t strand_arg_count(void) {
    return g_argc;
}

char *strand_arg(int64_t index) {
    if (index < 0 || index >= g_argc || !g_argv || !g_argv[index]) {
        return text_dup("");
    }
    return text_dup(g_argv[index]);
}

char *strand_fmt_i64(int64_t value) {
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%lld", (long long)value);
    return text_dup(tmp);
}

char *strand_fmt_f64(double value) {
    char tmp[64];
    if (isfinite(value) && value > -1e15 && value < 1e15 && value == (double)(int64_t)value) {
        snprintf(tmp, sizeof(tmp), "%lld", (long long)(int64_t)value);
    } else {
        snprintf(tmp, sizeof(tmp), "%.15g", value);
    }
    return text_dup(tmp);
}

char *strand_fmt_text(const char *text) {
    return text_dup(cstr(text));
}

char *strand_format(const char *fmt, const char *a0, const char *a1, const char *a2, const char *a3, const char *a4, const char *a5, const char *a6, const char *a7) {
    const char *slot[8] = {a0, a1, a2, a3, a4, a5, a6, a7};
    fmt = cstr(fmt);
    Buf b = {0};
    int used = 0;
    for (const char *p = fmt; *p; p++) {
        if (p[0] == '{' && p[1] == '{') {
            buf_add(&b, "{", 1);
            p++;
            continue;
        }
        if (p[0] == '}' && p[1] == '}') {
            buf_add(&b, "}", 1);
            p++;
            continue;
        }
        if (p[0] == '{' && p[1] == '}') {
            if (used < 8 && slot[used]) {
                buf_add(&b, slot[used], strlen(slot[used]));
            }
            used++;
            p++;
            continue;
        }
        buf_add(&b, p, 1);
    }
    for (int i = 0; i < 8; i++) {
        if (slot[i]) {
            strand_data_free((void *)slot[i]);
        }
    }
    if (!b.data) {
        return text_dup("");
    }
    char *out = text_dup(b.data);
    free(b.data);
    return out;
}

bool strand_text_eq(const char *left, const char *right) {
    return strcmp(cstr(left), cstr(right)) == 0;
}

typedef struct Atom {
    int kind;
    int neg;
    unsigned char bits[32];
    char lit;
} Atom;

static void bit_set(Atom *atom, unsigned char c) {
    atom->bits[c >> 3] |= (unsigned char)(1u << (c & 7));
}

static int bit_has(const Atom *atom, unsigned char c) {
    return (atom->bits[c >> 3] & (unsigned char)(1u << (c & 7))) != 0;
}

static const char *parse_atom(const char *p, Atom *atom) {
    memset(atom, 0, sizeof(*atom));
    if (*p == 0 || *p == '|' || *p == '*' || *p == '+' || *p == '?') {
        return NULL;
    }
    if (*p == '^') {
        atom->kind = 7;
        return p + 1;
    }
    if (*p == '$') {
        atom->kind = 6;
        return p + 1;
    }
    if (*p == '.') {
        atom->kind = 1;
        return p + 1;
    }
    if (*p == '\\') {
        char e = p[1];
        if (e == 0) {
            return NULL;
        }
        if (e == 'd') {
            atom->kind = 3;
        } else if (e == 'w') {
            atom->kind = 4;
        } else if (e == 's') {
            atom->kind = 5;
        } else {
            atom->kind = 0;
            atom->lit = e;
        }
        return p + 2;
    }
    if (*p == '[') {
        atom->kind = 2;
        p++;
        if (*p == '^') {
            atom->neg = 1;
            p++;
        }
        if (*p == ']') {
            bit_set(atom, (unsigned char)']');
            p++;
        }
        while (*p && *p != ']') {
            unsigned char a = (unsigned char)*p++;
            if (*p == '-' && p[1] && p[1] != ']') {
                unsigned char b = (unsigned char)p[1];
                p += 2;
                if (a > b) {
                    unsigned char t = a;
                    a = b;
                    b = t;
                }
                for (unsigned c = a; c <= b; c++) {
                    bit_set(atom, (unsigned char)c);
                }
            } else {
                bit_set(atom, a);
            }
        }
        if (*p != ']') {
            return NULL;
        }
        return p + 1;
    }
    atom->kind = 0;
    atom->lit = *p;
    return p + 1;
}

static int atom_width(const Atom *atom) {
    return (atom->kind == 6 || atom->kind == 7) ? 0 : 1;
}

static int atom_match(const Atom *atom, const char *t, const char *begin) {
    if (atom->kind == 7) {
        return t == begin;
    }
    if (atom->kind == 6) {
        return *t == 0;
    }
    if (*t == 0) {
        return 0;
    }
    unsigned char c = (unsigned char)*t;
    if (atom->kind == 0) {
        return c == (unsigned char)atom->lit;
    }
    if (atom->kind == 1) {
        return 1;
    }
    if (atom->kind == 3) {
        return c >= '0' && c <= '9';
    }
    if (atom->kind == 4) {
        return isalnum(c) || c == '_';
    }
    if (atom->kind == 5) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    }
    int has = bit_has(atom, c);
    return atom->neg ? !has : has;
}

static const char *re_from(const char *p, const char *t, const char *begin);

static const char *re_quant(const Atom *atom, int quant, const char *next, const char *t, const char *begin) {
    if (quant == 0) {
        if (!atom_match(atom, t, begin)) {
            return NULL;
        }
        return re_from(next, t + atom_width(atom), begin);
    }
    int min = quant == 2 ? 1 : 0;
    int max = quant == 3 ? 1 : 256;
    const char *pos[258];
    int npos = 0;
    pos[npos++] = t;
    const char *cur = t;
    if (atom_width(atom) == 0) {
        if (quant == 2 && !atom_match(atom, t, begin)) {
            return NULL;
        }
        return re_from(next, t, begin);
    }
    while (npos <= max && atom_match(atom, cur, begin)) {
        cur += atom_width(atom);
        pos[npos++] = cur;
        if (npos > max) {
            break;
        }
    }
    if (npos - 1 < min) {
        return NULL;
    }
    for (int i = npos - 1; i >= min; i--) {
        const char *end = re_from(next, pos[i], begin);
        if (end) {
            return end;
        }
    }
    return NULL;
}

static const char *re_from(const char *p, const char *t, const char *begin) {
    if (*p == 0 || *p == '|') {
        return t;
    }
    Atom atom;
    const char *next = parse_atom(p, &atom);
    if (!next) {
        return NULL;
    }
    int quant = 0;
    if (*next == '*') {
        quant = 1;
        next++;
    } else if (*next == '+') {
        quant = 2;
        next++;
    } else if (*next == '?') {
        quant = 3;
        next++;
    }
    return re_quant(&atom, quant, next, t, begin);
}

static const char *re_alt_at(const char *pat, const char *t, const char *begin) {
    const char *p = pat;
    while (p) {
        const char *end = re_from(p, t, begin);
        if (end) {
            return end;
        }
        const char *bar = NULL;
        int bracket = 0;
        for (const char *q = p; *q; q++) {
            if (*q == '\\' && q[1]) {
                q++;
                continue;
            }
            if (*q == '[') {
                bracket = 1;
            } else if (*q == ']') {
                bracket = 0;
            } else if (*q == '|' && !bracket) {
                bar = q;
                break;
            }
        }
        if (!bar) {
            break;
        }
        p = bar + 1;
    }
    return NULL;
}

static int re_find(const char *pat, const char *begin, const char *from, const char **m0, const char **m1) {
    if (!pat || !pat[0]) {
        return 0;
    }
    for (const char *t = from; ; t++) {
        int anchored = 0;
        const char *p = pat;
        while (p && *p) {
            if (*p == '^') {
                anchored = 1;
            }
            const char *bar = NULL;
            int bracket = 0;
            for (const char *q = p; *q; q++) {
                if (*q == '\\' && q[1]) {
                    q++;
                    continue;
                }
                if (*q == '[') bracket = 1;
                else if (*q == ']') bracket = 0;
                else if (*q == '|' && !bracket) {
                    bar = q;
                    break;
                }
            }
            if (!anchored || t == begin) {
                const char *end = re_from(p, t, begin);
                if (end && (bar == NULL || end <= bar)) {
                    *m0 = t;
                    *m1 = end;
                    return 1;
                }
            }
            if (!bar) {
                break;
            }
            p = bar + 1;
            anchored = 0;
        }
        if (*t == 0) {
            break;
        }
    }
    return 0;
}

bool strand_re_match(const char *text, const char *pattern) {
    const char *a = NULL;
    const char *b = NULL;
    return re_find(cstr(pattern), cstr(text), cstr(text), &a, &b);
}

char *strand_re_replace(const char *text, const char *pattern, const char *repl) {
    text = cstr(text);
    repl = cstr(repl);
    Buf b = {0};
    const char *cursor = text;
    int guard = 0;
    while (guard++ < 100000) {
        const char *m0 = NULL;
        const char *m1 = NULL;
        if (!re_find(cstr(pattern), text, cursor, &m0, &m1) || m0 < cursor) {
            break;
        }
        buf_add(&b, cursor, (size_t)(m0 - cursor));
        buf_add(&b, repl, strlen(repl));
        if (m1 == m0) {
            if (*m1 == 0) {
                cursor = m1;
                break;
            }
            buf_add(&b, m1, 1);
            cursor = m1 + 1;
        } else {
            cursor = m1;
        }
        if (*cursor == 0) {
            break;
        }
    }
    buf_add(&b, cursor, strlen(cursor));
    char *out = text_dup(b.data ? b.data : "");
    free(b.data);
    return out;
}

void *strand_csv_match_col(const void *table, int64_t col, const char *pattern) {
    if (!table || col < 0 || col >= strand_csv_cols(table)) {
        return error_table("match_col needs a column");
    }
    int64_t cols = strand_csv_cols(table);
    int64_t rows = strand_csv_rows(table);
    int64_t origin = origin_of(table);
    Buf b = {0};
    for (int64_t r = 0; r < rows; r++) {
        if (r >= origin) {
            const char *cell = strand_csv_at(table, r, col);
            if (!strand_re_match(cell, pattern)) {
                continue;
            }
        }
        for (int64_t c = 0; c < cols; c++) {
            buf_field(&b, strand_csv_at(table, r, c), c != 0);
        }
        buf_add(&b, "\n", 1);
    }
    return buf_table(&b);
}

void strand_csv_replace_re(void *table, int64_t col, const char *pattern, const char *repl) {
    if (!table || col < 0 || col >= strand_csv_cols(table)) {
        return;
    }
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        char *next = strand_re_replace(strand_csv_at(table, r, col), pattern, repl);
        strand_csv_set(table, r, col, next ? next : "");
        strand_data_free(next);
    }
}

static const void *asof_table;
static int64_t asof_col;
static int asof_numeric;
static int64_t *asof_rows;

static int asof_cmp(const void *pa, const void *pb) {
    int64_t a = *(const int64_t *)pa;
    int64_t b = *(const int64_t *)pb;
    const char *ta = cstr(strand_csv_at(asof_table, asof_rows[a], asof_col));
    const char *tb = cstr(strand_csv_at(asof_table, asof_rows[b], asof_col));
    if (asof_numeric) {
        double xa = strand_cell_number(ta);
        double xb = strand_cell_number(tb);
        if (xa < xb) return -1;
        if (xa > xb) return 1;
        return 0;
    }
    return strcmp(ta, tb);
}

static int asof_less_eq(const char *key, const char *target, int numeric) {
    if (numeric) {
        double a = strand_cell_number(key);
        double b = strand_cell_number(target);
        return a == a && b == b && a <= b;
    }
    return strcmp(cstr(key), cstr(target)) <= 0;
}

void *strand_csv_asof(const void *left, const void *right, int64_t left_key, int64_t right_key) {
    if (!left || !right || left_key < 0 || right_key < 0 || left_key >= strand_csv_cols(left) || right_key >= strand_csv_cols(right)) {
        return error_table("asof needs two key columns");
    }
    int64_t lo = origin_of(left);
    int64_t ro = origin_of(right);
    int64_t lrows = strand_csv_rows(left);
    int64_t rrows = strand_csv_rows(right);
    int64_t lcols = strand_csv_cols(left);
    int64_t rcols = strand_csv_cols(right);
    int numeric = 1;
    for (int64_t r = lo; r < lrows; r++) {
        const char *t = strand_csv_at(left, r, left_key);
        if (t && t[0] && strand_cell_number(t) != strand_cell_number(t)) numeric = 0;
    }
    for (int64_t r = ro; r < rrows; r++) {
        const char *t = strand_csv_at(right, r, right_key);
        if (t && t[0] && strand_cell_number(t) != strand_cell_number(t)) numeric = 0;
    }
    int64_t rn = rrows - ro;
    if (rn < 0) rn = 0;
    int64_t *order = (int64_t *)malloc((size_t)(rn > 0 ? rn : 1) * sizeof(int64_t));
    int64_t *rows = (int64_t *)malloc((size_t)(rn > 0 ? rn : 1) * sizeof(int64_t));
    if (!order || !rows) {
        free(order);
        free(rows);
        return error_table("asof is out of memory");
    }
    for (int64_t i = 0; i < rn; i++) {
        rows[i] = ro + i;
        order[i] = i;
    }
    asof_table = right;
    asof_col = right_key;
    asof_numeric = numeric;
    asof_rows = rows;
    if (rn > 1) {
        qsort(order, (size_t)rn, sizeof(int64_t), asof_cmp);
    }
    Buf b = {0};
    for (int64_t r = 0; r < lrows; r++) {
        int64_t take = -1;
        if (r >= lo && rn > 0) {
            const char *target = strand_csv_at(left, r, left_key);
            int64_t low = 0, high = rn;
            while (low < high) {
                int64_t mid = (low + high) / 2;
                const char *key = strand_csv_at(right, rows[order[mid]], right_key);
                if (asof_less_eq(key, target, numeric)) {
                    take = mid;
                    low = mid + 1;
                } else {
                    high = mid;
                }
            }
        }
        int comma = 0;
        for (int64_t c = 0; c < lcols; c++) {
            buf_field(&b, strand_csv_at(left, r, c), comma);
            comma = 1;
        }
        for (int64_t c = 0; c < rcols; c++) {
            if (c == right_key) continue;
            const char *name = strand_csv_at(right, 0, c);
            int clash = find_col(left, name) >= 0;
            if (r < lo) {
                char titled[96];
                if (clash) snprintf(titled, sizeof(titled), "r_%s", cstr(name));
                buf_field(&b, clash ? titled : cstr(name), comma);
            } else if (take >= 0) {
                buf_field(&b, strand_csv_at(right, rows[order[take]], c), comma);
            } else {
                buf_field(&b, "", comma);
            }
            comma = 1;
        }
        buf_add(&b, "\n", 1);
    }
    free(order);
    free(rows);
    return buf_table(&b);
}

static char *find_kw(char *s, const char *word) {
    size_t n = strlen(word);
    for (char *p = s; *p; p++) {
        if ((p == s || p[-1] == ' ') && strncmp(p, word, n) == 0 && (p[n] == 0 || p[n] == ' ')) {
            return p;
        }
    }
    return NULL;
}

void *strand_csv_query(const void *table, const char *query) {
    if (!table) {
        return error_table("query needs a table");
    }
    char *owned = text_dup(cstr(query));
    if (!owned) {
        return error_table("query is empty");
    }
    char *sql = owned;
    while (*sql == ' ') sql++;
    size_t n = strlen(sql);
    while (n > 0 && (sql[n - 1] == ' ' || sql[n - 1] == '\n' || sql[n - 1] == '\r')) sql[--n] = 0;
    char *by = find_kw(sql, "by");
    char *where = find_kw(sql, "where");
    if (by && where && where > by) {
        where = NULL;
    }
    if (by) *by = 0;
    if (where) *where = 0;
    char *by_name = by ? by + 2 : NULL;
    while (by_name && *by_name == ' ') by_name++;
    char *where_text = where ? where + 5 : NULL;
    while (where_text && *where_text == ' ') where_text++;
    typedef struct {
        int agg;
        char fn[16];
        char col[64];
    } Sel;
    Sel sel[8];
    int ns = 0;
    char *p = sql;
    while (*p && ns < 8) {
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        char *start = p;
        int depth = 0;
        while (*p && !(*p == ',' && depth == 0)) {
            if (*p == '(') depth++;
            else if (*p == ')') depth--;
            p++;
        }
        char saved = *p;
        *p = 0;
        while (*start == ' ') start++;
        char *end = start + strlen(start);
        while (end > start && end[-1] == ' ') *--end = 0;
        Sel *item = &sel[ns++];
        memset(item, 0, sizeof(*item));
        char *paren = strchr(start, '(');
        if (paren && end > start && end[-1] == ')') {
            item->agg = 1;
            size_t fn = (size_t)(paren - start);
            if (fn > 15) fn = 15;
            memcpy(item->fn, start, fn);
            item->fn[fn] = 0;
            paren++;
            size_t cn = (size_t)(end - 1 - paren);
            if (cn > 63) cn = 63;
            memcpy(item->col, paren, cn);
            item->col[cn] = 0;
        } else {
            strncpy(item->col, start, 63);
        }
        *p = saved;
    }
    if (ns == 0) {
        strand_data_free(owned);
        return error_table("query needs a column");
    }
    int64_t origin = origin_of(table);
    int64_t rows = strand_csv_rows(table);
    int64_t key = -1;
    if (by_name && by_name[0]) {
        key = find_col(table, by_name);
        if (key < 0) {
            strand_data_free(owned);
            return error_table("query has no such group");
        }
    }
    int where_num = 0;
    int where_op = 0;
    double where_n = 0;
    char where_txt[64] = {0};
    int64_t where_col = -1;
    if (where_text && where_text[0]) {
        char wcol[64] = {0};
        const char *op = NULL;
        const char *ops[] = {">=", "<=", "!=", ">", "<", "=", NULL};
        for (int i = 0; ops[i]; i++) {
            char *at = strstr(where_text, ops[i]);
            if (at) {
                op = ops[i];
                size_t cn = (size_t)(at - where_text);
                while (cn > 0 && where_text[cn - 1] == ' ') cn--;
                if (cn > 63) cn = 63;
                memcpy(wcol, where_text, cn);
                wcol[cn] = 0;
                const char *val = at + strlen(op);
                while (*val == ' ') val++;
                where_op = i + 1;
                where_n = strand_cell_number(val);
                where_num = where_n == where_n;
                strncpy(where_txt, val, 63);
                break;
            }
        }
        where_col = find_col(table, wcol);
        if (where_col < 0 || where_op == 0) {
            strand_data_free(owned);
            return error_table("query where clause needs a column and a comparison");
        }
    }
    typedef struct {
        char key[96];
        char plain[8][96];
        double acc[8];
        double acc2[8];
        int64_t cnt[8];
        int ready[8];
    } Grp;
    Grp *groups = (Grp *)calloc(1024, sizeof(Grp));
    int ng = 0;
    if (!groups) {
        strand_data_free(owned);
        return error_table("query is out of memory");
    }
    int grouped = key >= 0 || sel[0].agg;
    if (!grouped && key < 0) {
        Buf b = {0};
        for (int i = 0; i < ns; i++) {
            buf_field(&b, sel[i].col, i != 0);
        }
        buf_add(&b, "\n", 1);
        for (int64_t r = origin; r < rows; r++) {
            if (where_col >= 0) {
                const char *cell = cstr(strand_csv_at(table, r, where_col));
                int keep = 0;
                if (where_num) {
                    double v = strand_cell_number(cell);
                    if (v == v) {
                        if (where_op == 1) keep = v >= where_n;
                        else if (where_op == 2) keep = v <= where_n;
                        else if (where_op == 3) keep = v != where_n;
                        else if (where_op == 4) keep = v > where_n;
                        else if (where_op == 5) keep = v < where_n;
                        else keep = v == where_n;
                    }
                } else {
                    int cmp = strcmp(cell, where_txt);
                    if (where_op == 1) keep = cmp >= 0;
                    else if (where_op == 2) keep = cmp <= 0;
                    else if (where_op == 3) keep = cmp != 0;
                    else if (where_op == 4) keep = cmp > 0;
                    else if (where_op == 5) keep = cmp < 0;
                    else keep = cmp == 0;
                }
                if (!keep) continue;
            }
            for (int i = 0; i < ns; i++) {
                int64_t c = find_col(table, sel[i].col);
                buf_field(&b, c >= 0 ? strand_csv_at(table, r, c) : "", i != 0);
            }
            buf_add(&b, "\n", 1);
        }
        free(groups);
        strand_data_free(owned);
        return buf_table(&b);
    }
    for (int64_t r = origin; r < rows; r++) {
        if (where_col >= 0) {
            const char *cell = cstr(strand_csv_at(table, r, where_col));
            int keep = 0;
            if (where_num) {
                double v = strand_cell_number(cell);
                if (v == v) {
                    if (where_op == 1) keep = v >= where_n;
                    else if (where_op == 2) keep = v <= where_n;
                    else if (where_op == 3) keep = v != where_n;
                    else if (where_op == 4) keep = v > where_n;
                    else if (where_op == 5) keep = v < where_n;
                    else keep = v == where_n;
                }
            } else {
                int cmp = strcmp(cell, where_txt);
                if (where_op == 1) keep = cmp >= 0;
                else if (where_op == 2) keep = cmp <= 0;
                else if (where_op == 3) keep = cmp != 0;
                else if (where_op == 4) keep = cmp > 0;
                else if (where_op == 5) keep = cmp < 0;
                else keep = cmp == 0;
            }
            if (!keep) continue;
        }
        const char *ks = key >= 0 ? cstr(strand_csv_at(table, r, key)) : "";
        int g = -1;
        for (int i = 0; i < ng; i++) {
            if (strcmp(groups[i].key, ks) == 0) {
                g = i;
                break;
            }
        }
        if (g < 0 && ng < 1024) {
            g = ng++;
            strncpy(groups[g].key, ks, 95);
        }
        if (g < 0) continue;
        for (int i = 0; i < ns; i++) {
            if (!sel[i].agg) {
                if (!groups[g].plain[i][0]) {
                    int64_t c = find_col(table, sel[i].col);
                    const char *text = c == key ? ks : (c >= 0 ? cstr(strand_csv_at(table, r, c)) : "");
                    strncpy(groups[g].plain[i], text, 95);
                }
                continue;
            }
            if (strcmp(sel[i].fn, "count") == 0 && sel[i].col[0] == 0) {
                groups[g].cnt[i]++;
                continue;
            }
            int64_t c = find_col(table, sel[i].col);
            const char *cell = c >= 0 ? strand_csv_at(table, r, c) : "";
            double v = strand_cell_number(cell);
            if (strcmp(sel[i].fn, "count") == 0) {
                if (v == v) groups[g].cnt[i]++;
                continue;
            }
            if (v != v) continue;
            int first = groups[g].cnt[i] == 0;
            groups[g].cnt[i]++;
            if (strcmp(sel[i].fn, "min") == 0) {
                if (first || v < groups[g].acc[i]) groups[g].acc[i] = v;
            } else if (strcmp(sel[i].fn, "max") == 0) {
                if (first || v > groups[g].acc[i]) groups[g].acc[i] = v;
            } else {
                groups[g].acc[i] = first ? v : groups[g].acc[i] + v;
            }
        }
    }
    Buf b = {0};
    for (int i = 0; i < ns; i++) {
        const char *title = sel[i].agg ? (sel[i].fn[0] ? sel[i].fn : "agg") : sel[i].col;
        buf_field(&b, title, i != 0);
    }
    buf_add(&b, "\n", 1);
    for (int g = 0; g < ng; g++) {
        for (int i = 0; i < ns; i++) {
            if (!sel[i].agg) {
                const char *text = groups[g].plain[i];
                if (key >= 0 && strcmp(sel[i].col, by_name) == 0) text = groups[g].key;
                buf_field(&b, text, i != 0);
                continue;
            }
            if (strcmp(sel[i].fn, "count") == 0) {
                buf_num(&b, (double)groups[g].cnt[i], i != 0);
            } else if (strcmp(sel[i].fn, "mean") == 0 && groups[g].cnt[i] > 0) {
                buf_num(&b, groups[g].acc[i] / (double)groups[g].cnt[i], i != 0);
            } else if (groups[g].cnt[i] > 0 && (strcmp(sel[i].fn, "sum") == 0 || strcmp(sel[i].fn, "min") == 0 || strcmp(sel[i].fn, "max") == 0)) {
                buf_num(&b, groups[g].acc[i], i != 0);
            } else {
                buf_field(&b, "", i != 0);
            }
        }
        buf_add(&b, "\n", 1);
    }
    free(groups);
    strand_data_free(owned);
    return buf_table(&b);
}

static const char *skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    return s;
}

static const char *skip_value(const char *s) {
    s = skip_ws(s);
    if (*s == '"') {
        s++;
        while (*s && *s != '"') {
            if (*s == '\\' && s[1]) s++;
            s++;
        }
        if (*s == '"') s++;
        return s;
    }
    if (*s == '{' || *s == '[') {
        char open = *s;
        char close = open == '{' ? '}' : ']';
        int depth = 0;
        int str = 0;
        for (; *s; s++) {
            if (str) {
                if (*s == '\\' && s[1]) s++;
                else if (*s == '"') str = 0;
                continue;
            }
            if (*s == '"') str = 1;
            else if (*s == open) depth++;
            else if (*s == close) {
                depth--;
                if (depth == 0) return s + 1;
            }
        }
        return s;
    }
    while (*s && *s != ',' && *s != '}' && *s != ']' && *s != ' ' && *s != '\n' && *s != '\r' && *s != '\t') s++;
    return s;
}

static const char *object_key(const char *s, const char *key, size_t kn) {
    s = skip_ws(s);
    if (*s != '{') return NULL;
    s++;
    while (*s) {
        s = skip_ws(s);
        if (*s == '}') return NULL;
        if (*s != '"') return NULL;
        s++;
        const char *k = s;
        while (*s && *s != '"') {
            if (*s == '\\' && s[1]) s += 2;
            else s++;
        }
        size_t n = (size_t)(s - k);
        if (*s == '"') s++;
        s = skip_ws(s);
        if (*s == ':') s++;
        s = skip_ws(s);
        if (n == kn && memcmp(k, key, kn) == 0) return s;
        s = skip_value(s);
        s = skip_ws(s);
        if (*s == ',') s++;
    }
    return NULL;
}

static const char *array_at(const char *s, int64_t index) {
    s = skip_ws(s);
    if (*s != '[') return NULL;
    s++;
    int64_t i = 0;
    while (*s) {
        s = skip_ws(s);
        if (*s == ']') return NULL;
        if (i == index) return s;
        s = skip_value(s);
        s = skip_ws(s);
        if (*s == ',') s++;
        i++;
    }
    return NULL;
}

char *strand_json_get(const char *text, const char *path) {
    const char *s = skip_ws(cstr(text));
    path = cstr(path);
    while (*path) {
        if (*path == '.') path++;
        char key[128];
        size_t n = 0;
        if (*path == '[') {
            path++;
            int64_t index = 0;
            while (*path >= '0' && *path <= '9') {
                index = index * 10 + (*path - '0');
                path++;
            }
            if (*path == ']') path++;
            s = array_at(s, index);
            if (!s) return text_dup("");
            continue;
        }
        while (*path && *path != '.' && *path != '[' && n + 1 < sizeof(key)) {
            key[n++] = *path++;
        }
        key[n] = 0;
        if (n == 0) break;
        int digits = 1;
        for (size_t i = 0; i < n; i++) if (key[i] < '0' || key[i] > '9') digits = 0;
        if (digits && s && *skip_ws(s) == '[') {
            s = array_at(s, atoll(key));
        } else {
            s = object_key(s, key, n);
        }
        if (!s) return text_dup("");
    }
    s = skip_ws(s);
    if (*s == '"') {
        s++;
        Buf b = {0};
        while (*s && *s != '"') {
            if (*s == '\\' && s[1]) {
                char e = s[1];
                char ch = e == 'n' ? '\n' : e == 't' ? '\t' : e;
                buf_add(&b, &ch, 1);
                s += 2;
            } else {
                buf_add(&b, s, 1);
                s++;
            }
        }
        char *out = text_dup(b.data ? b.data : "");
        free(b.data);
        return out;
    }
    const char *end = skip_value(s);
    return text_new(s, (int64_t)(end - s));
}

static int64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (unsigned)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

int64_t strand_time_parse(const char *text) {
    int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    text = cstr(text);
    int got = sscanf(text, "%d-%d-%d %d:%d:%d", &y, &m, &d, &hh, &mm, &ss);
    if (got < 3) got = sscanf(text, "%d-%d-%dT%d:%d:%d", &y, &m, &d, &hh, &mm, &ss);
    if (got < 3) got = sscanf(text, "%d/%d/%d %d:%d:%d", &y, &m, &d, &hh, &mm, &ss);
    if (got < 3 || m < 1 || m > 12 || d < 1 || d > 31 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) {
        return -1;
    }
    return days_from_civil(y, m, d) * 86400 + (int64_t)hh * 3600 + (int64_t)mm * 60 + ss;
}

void strand_csv_time_col(void *table, int64_t col, const char *into) {
    if (!table || col < 0 || col >= strand_csv_cols(table) || !into || !into[0]) return;
    int64_t dest = find_col(table, into);
    if (dest < 0) {
        strand_csv_add_col(table);
        dest = strand_csv_cols(table) - 1;
        if (origin_of(table) == 1) strand_csv_set(table, 0, dest, into);
    }
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        int64_t sec = strand_time_parse(strand_csv_at(table, r, col));
        if (sec < 0) strand_csv_set(table, r, dest, "");
        else strand_csv_set_num(table, r, dest, (double)sec);
    }
}

static int positive_cell(const void *table, int64_t row, int64_t col) {
    const char *text = cstr(strand_csv_at(table, row, col));
    double n = strand_cell_number(text);
    if (n == n) return n >= 0.5;
    return strcmp(text, "1") == 0 || strcmp(text, "true") == 0 || strcmp(text, "yes") == 0 || strcmp(text, "pos") == 0;
}

void *strand_csv_confusion(const void *table, int64_t actual, int64_t pred) {
    if (!table || actual < 0 || pred < 0 || actual >= strand_csv_cols(table) || pred >= strand_csv_cols(table)) {
        return error_table("confusion needs two columns");
    }
    int64_t tp = 0, fp = 0, tn = 0, fn = 0;
    int64_t rows = strand_csv_rows(table);
    for (int64_t r = origin_of(table); r < rows; r++) {
        int a = positive_cell(table, r, actual);
        int p = positive_cell(table, r, pred);
        if (a && p) tp++;
        else if (!a && p) fp++;
        else if (!a && !p) tn++;
        else fn++;
    }
    Buf b = {0};
    buf_field(&b, "tp", 0);
    buf_field(&b, "fp", 1);
    buf_field(&b, "tn", 1);
    buf_field(&b, "fn", 1);
    buf_add(&b, "\n", 1);
    buf_num(&b, (double)tp, 0);
    buf_num(&b, (double)fp, 1);
    buf_num(&b, (double)tn, 1);
    buf_num(&b, (double)fn, 1);
    buf_add(&b, "\n", 1);
    return buf_table(&b);
}

typedef struct TreePair {
    double x;
    int y;
} TreePair;

static int tree_cmp(const void *a, const void *b) {
    double x = ((const TreePair *)a)->x;
    double y = ((const TreePair *)b)->x;
    if (x < y) return -1;
    if (x > y) return 1;
    return 0;
}

static double tree_gini(const TreePair *ps, int n) {
    if (n <= 0) return 0;
    int pos = 0;
    for (int i = 0; i < n; i++) pos += ps[i].y;
    double p = (double)pos / (double)n;
    return 2 * p * (1 - p);
}

static void tree_walk(TreePair *ps, int n, int depth, int64_t *splits, double *cut, int *have_cut, int64_t *correct) {
    int pos = 0;
    for (int i = 0; i < n; i++) pos += ps[i].y;
    int maj = pos * 2 >= n ? pos : n - pos;
    if (n < 2 || depth >= 4 || pos == 0 || pos == n) {
        *correct += maj;
        return;
    }
    int best = -1;
    double best_g = tree_gini(ps, n);
    double best_cut = 0;
    for (int i = 1; i < n; i++) {
        if (ps[i].x == ps[i - 1].x) continue;
        double g = ((double)i * tree_gini(ps, i) + (double)(n - i) * tree_gini(ps + i, n - i)) / (double)n;
        if (g < best_g - 1e-12) {
            best_g = g;
            best = i;
            best_cut = (ps[i - 1].x + ps[i].x) / 2;
        }
    }
    if (best < 0) {
        *correct += maj;
        return;
    }
    (*splits)++;
    if (!*have_cut) {
        *cut = best_cut;
        *have_cut = 1;
    }
    tree_walk(ps, best, depth + 1, splits, cut, have_cut, correct);
    tree_walk(ps + best, n - best, depth + 1, splits, cut, have_cut, correct);
}

void *strand_csv_tree(const void *table, int64_t xcol, int64_t ycol) {
    if (!table || xcol < 0 || ycol < 0 || xcol >= strand_csv_cols(table) || ycol >= strand_csv_cols(table)) {
        return error_table("tree needs two columns");
    }
    int64_t rows = strand_csv_rows(table);
    int64_t origin = origin_of(table);
    int64_t cap = rows - origin;
    if (cap < 0) cap = 0;
    TreePair *ps = (TreePair *)malloc((size_t)(cap > 0 ? cap : 1) * sizeof(TreePair));
    int n = 0;
    if (!ps) return error_table("tree is out of memory");
    for (int64_t r = origin; r < rows; r++) {
        double x = strand_cell_number(strand_csv_at(table, r, xcol));
        double y = strand_cell_number(strand_csv_at(table, r, ycol));
        if (x != x || y != y) continue;
        ps[n].x = x;
        ps[n].y = y >= 0.5;
        n++;
    }
    if (n > 1) qsort(ps, (size_t)n, sizeof(TreePair), tree_cmp);
    int64_t splits = 0, correct = 0;
    double cut = 0;
    int have = 0;
    if (n > 0) tree_walk(ps, n, 0, &splits, &cut, &have, &correct);
    double acc = n > 0 ? (double)correct / (double)n : 0;
    free(ps);
    Buf b = {0};
    buf_field(&b, "accuracy", 0);
    buf_field(&b, "cut", 1);
    buf_field(&b, "splits", 1);
    buf_add(&b, "\n", 1);
    buf_num(&b, acc, 0);
    buf_num(&b, have ? cut : 0, 1);
    buf_num(&b, (double)splits, 1);
    buf_add(&b, "\n", 1);
    return buf_table(&b);
}

static uint64_t fnv64(const unsigned char *p, size_t n) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static char *hex64(uint64_t h) {
    char tmp[17];
    snprintf(tmp, sizeof(tmp), "%016llx", (unsigned long long)h);
    return text_dup(tmp);
}

char *strand_hash(const char *text) {
    text = cstr(text);
    return hex64(fnv64((const unsigned char *)text, strlen(text)));
}

char *strand_file_hash(const char *path) {
    FILE *f = fopen(cstr(path), "rb");
    if (!f) return text_dup("");
    uint64_t h = 14695981039346656037ull;
    unsigned char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        for (size_t i = 0; i < n; i++) {
            h ^= buf[i];
            h *= 1099511628211ull;
        }
    }
    fclose(f);
    return hex64(h);
}

#ifdef _WIN32
typedef struct MapSlot {
    void *view;
    HANDLE file;
    HANDLE mapping;
    int64_t len;
} MapSlot;
#else
typedef struct MapSlot {
    void *view;
    int fd;
    int64_t len;
} MapSlot;
#endif
static MapSlot maps[32];

void *strand_map_file(const char *path) {
#ifdef _WIN32
    HANDLE file = CreateFileA(cstr(path), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(file, &sz) || sz.QuadPart <= 0) {
        CloseHandle(file);
        return NULL;
    }
    HANDLE mapping = CreateFileMappingA(file, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!mapping) {
        CloseHandle(file);
        return NULL;
    }
    void *view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    if (!view) {
        CloseHandle(mapping);
        CloseHandle(file);
        return NULL;
    }
    for (int i = 0; i < 32; i++) {
        if (!maps[i].view) {
            maps[i].view = view;
            maps[i].file = file;
            maps[i].mapping = mapping;
            maps[i].len = (int64_t)sz.QuadPart;
            return view;
        }
    }
    UnmapViewOfFile(view);
    CloseHandle(mapping);
    CloseHandle(file);
    return NULL;
#else
    int fd = open(cstr(path), O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        return NULL;
    }
    void *view = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (view == MAP_FAILED) {
        close(fd);
        return NULL;
    }
    for (int i = 0; i < 32; i++) {
        if (!maps[i].view) {
            maps[i].view = view;
            maps[i].fd = fd;
            maps[i].len = (int64_t)st.st_size;
            return view;
        }
    }
    munmap(view, (size_t)st.st_size);
    close(fd);
    return NULL;
#endif
}

int64_t strand_map_len(const void *view) {
    for (int i = 0; i < 32; i++) {
        if (maps[i].view == view) return maps[i].len;
    }
    return 0;
}

void strand_unmap(void *view) {
    for (int i = 0; i < 32; i++) {
        if (maps[i].view == view) {
#ifdef _WIN32
            UnmapViewOfFile(maps[i].view);
            CloseHandle(maps[i].mapping);
            CloseHandle(maps[i].file);
#else
            munmap(maps[i].view, (size_t)maps[i].len);
            close(maps[i].fd);
#endif
            maps[i].view = NULL;
            return;
        }
    }
}

int64_t strand_write_cols(const char *path, const void *table) {
    if (!path || !table) return 0;
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int64_t rows = strand_csv_rows(table);
    int64_t cols = strand_csv_cols(table);
    int64_t origin = origin_of(table);
    fwrite("STRDCOL1", 1, 8, f);
    fwrite(&rows, sizeof(rows), 1, f);
    fwrite(&cols, sizeof(cols), 1, f);
    for (int64_t c = 0; c < cols; c++) {
        const char *name = cstr(strand_csv_at(table, 0, c));
        int32_t nlen = (int32_t)strlen(name);
        fwrite(&nlen, sizeof(nlen), 1, f);
        fwrite(name, 1, (size_t)nlen, f);
        int numeric = 1;
        for (int64_t r = origin; r < rows; r++) {
            const char *cell = strand_csv_at(table, r, c);
            if (cell && cell[0] && strand_cell_number(cell) != strand_cell_number(cell)) numeric = 0;
        }
        uint8_t kind = numeric ? 1 : 2;
        fwrite(&kind, 1, 1, f);
        if (kind == 1) {
            for (int64_t r = 0; r < rows; r++) {
                double v = NAN;
                if (r == 0 && origin == 1) v = NAN;
                else v = strand_cell_number(strand_csv_at(table, r, c));
                fwrite(&v, sizeof(v), 1, f);
            }
        } else {
            for (int64_t r = 0; r < rows; r++) {
                const char *cell = cstr(strand_csv_at(table, r, c));
                int32_t len = (int32_t)strlen(cell);
                fwrite(&len, sizeof(len), 1, f);
                fwrite(cell, 1, (size_t)len, f);
            }
        }
    }
    int ok = ferror(f) == 0;
    fclose(f);
    return ok ? 1 : 0;
}

void *strand_read_cols(const char *path) {
    FILE *f = fopen(cstr(path), "rb");
    if (!f) return error_table("read_cols could not open the file");
    char magic[8];
    int64_t rows = 0, cols = 0;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "STRDCOL1", 8) != 0 || fread(&rows, sizeof(rows), 1, f) != 1 || fread(&cols, sizeof(cols), 1, f) != 1 || rows < 0 || cols < 0 || rows > 1000000 || cols > 10000) {
        fclose(f);
        return error_table("read_cols found a file that is not a columnar sheet");
    }
    Buf b = {0};
    char **cells = (char **)calloc((size_t)rows * (size_t)(cols > 0 ? cols : 1), sizeof(char *));
    if (!cells) {
        fclose(f);
        return error_table("read_cols is out of memory");
    }
    for (int64_t c = 0; c < cols; c++) {
        int32_t nlen = 0;
        if (fread(&nlen, sizeof(nlen), 1, f) != 1 || nlen < 0 || nlen > 1000) {
            fclose(f);
            free(cells);
            return error_table("read_cols stopped early");
        }
        char name[1008];
        if (fread(name, 1, (size_t)nlen, f) != (size_t)nlen) {
            fclose(f);
            free(cells);
            return error_table("read_cols stopped early");
        }
        name[nlen] = 0;
        uint8_t kind = 0;
        if (fread(&kind, 1, 1, f) != 1) {
            fclose(f);
            free(cells);
            return error_table("read_cols stopped early");
        }
        for (int64_t r = 0; r < rows; r++) {
            char tmp[64];
            const char *text = "";
            char *owned = NULL;
            if (kind == 1) {
                double v = 0;
                if (fread(&v, sizeof(v), 1, f) != 1) {
                    fclose(f);
                    free(cells);
                    return error_table("read_cols stopped early");
                }
                if (r == 0) text = name;
                else if (v == v) {
                    if (v > -1e15 && v < 1e15 && v == (double)(int64_t)v) snprintf(tmp, sizeof(tmp), "%lld", (long long)(int64_t)v);
                    else snprintf(tmp, sizeof(tmp), "%.15g", v);
                    text = tmp;
                }
            } else {
                int32_t len = 0;
                if (fread(&len, sizeof(len), 1, f) != 1 || len < 0 || len > 1000000) {
                    fclose(f);
                    free(cells);
                    return error_table("read_cols stopped early");
                }
                owned = (char *)malloc((size_t)len + 1);
                if (!owned || fread(owned, 1, (size_t)len, f) != (size_t)len) {
                    free(owned);
                    fclose(f);
                    free(cells);
                    return error_table("read_cols stopped early");
                }
                owned[len] = 0;
                text = owned;
            }
            cells[r * cols + c] = text_dup(text);
            free(owned);
        }
    }
    fclose(f);
    for (int64_t r = 0; r < rows; r++) {
        for (int64_t c = 0; c < cols; c++) {
            buf_field(&b, cells[r * cols + c], c != 0);
            strand_data_free(cells[r * cols + c]);
        }
        buf_add(&b, "\n", 1);
    }
    free(cells);
    return buf_table(&b);
}

#ifdef _WIN32
static SOCKET socks[64];
static void net_init(void) {
    static int once = 0;
    if (!once) {
        once = 1;
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
    }
}
static int64_t sock_store(SOCKET s) {
    for (int i = 0; i < 64; i++) {
        if (socks[i] == 0) {
            socks[i] = s;
            return i + 1;
        }
    }
    closesocket(s);
    return 0;
}
static SOCKET sock_get(int64_t handle) {
    if (handle < 1 || handle > 64) return 0;
    return socks[handle - 1];
}
#else
static int socks[64];
static void net_init(void) {}
static int64_t sock_store(int s) {
    for (int i = 0; i < 64; i++) {
        if (socks[i] == 0) {
            socks[i] = s;
            return i + 1;
        }
    }
    close(s);
    return 0;
}
static int sock_get(int64_t handle) {
    if (handle < 1 || handle > 64) return 0;
    return socks[handle - 1];
}
#endif

int64_t strand_tcp_connect(const char *host, int64_t port) {
    net_init();
    if (port < 1 || port > 65535) return 0;
    char service[16];
    snprintf(service, sizeof(service), "%lld", (long long)port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *info = NULL;
    if (getaddrinfo(cstr(host), service, &hints, &info) != 0) return 0;
#ifdef _WIN32
    SOCKET s = socket(info->ai_family, info->ai_socktype, info->ai_protocol);
    if (s == INVALID_SOCKET) {
        freeaddrinfo(info);
        return 0;
    }
    int ok = connect(s, info->ai_addr, (int)info->ai_addrlen) == 0;
#else
    int s = socket(info->ai_family, info->ai_socktype, info->ai_protocol);
    if (s < 0) {
        freeaddrinfo(info);
        return 0;
    }
    int ok = connect(s, info->ai_addr, info->ai_addrlen) == 0;
#endif
    freeaddrinfo(info);
    if (!ok) {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return 0;
    }
    return sock_store(s);
}

int64_t strand_tcp_send(int64_t handle, const char *text) {
#ifdef _WIN32
    SOCKET s = sock_get(handle);
    if (!s) return 0;
    text = cstr(text);
    int n = send(s, text, (int)strlen(text), 0);
    return n < 0 ? 0 : n;
#else
    int s = sock_get(handle);
    if (!s) return 0;
    text = cstr(text);
    ssize_t n = send(s, text, strlen(text), 0);
    return n < 0 ? 0 : (int64_t)n;
#endif
}

char *strand_tcp_recv(int64_t handle, int64_t n) {
    if (n < 1) n = 1;
    if (n > 1000000) n = 1000000;
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) return text_dup("");
#ifdef _WIN32
    SOCKET s = sock_get(handle);
    int got = s ? recv(s, buf, (int)n, 0) : 0;
#else
    int s = sock_get(handle);
    ssize_t got = s ? recv(s, buf, (size_t)n, 0) : 0;
#endif
    if (got < 0) got = 0;
    buf[got] = 0;
    char *out = text_new(buf, got);
    free(buf);
    return out;
}

void strand_tcp_close(int64_t handle) {
    if (handle < 1 || handle > 64) return;
#ifdef _WIN32
    if (socks[handle - 1]) closesocket(socks[handle - 1]);
#else
    if (socks[handle - 1]) close(socks[handle - 1]);
#endif
    socks[handle - 1] = 0;
}

int64_t strand_serve(int64_t port, const void *table) {
    net_init();
    if (!table || port < 1 || port > 65535) return 0;
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return 0;
#else
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return 0;
#endif
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((unsigned short)port);
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(s, 1) != 0) {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return 0;
    }
#ifdef _WIN32
    SOCKET client = accept(s, NULL, NULL);
    closesocket(s);
    if (client == INVALID_SOCKET) return 0;
    char req[2048];
    int got = recv(client, req, (int)sizeof(req) - 1, 0);
#else
    int client = accept(s, NULL, NULL);
    close(s);
    if (client < 0) return 0;
    char req[2048];
    ssize_t got = recv(client, req, sizeof(req) - 1, 0);
#endif
    if (got < 0) got = 0;
    req[got] = 0;
    int as_json = strstr(req, "json") != NULL;
    /* A browser saves text/csv to disk. A person who opened the address wants to read it. */
    int as_page = strstr(req, "text/html") != NULL;
    char *body = as_json ? strand_json_text(table) : strand_csv_text(table);
    const char *payload = body ? body : "";
    char head[256];
    snprintf(head, sizeof(head),
             "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
             as_json ? "application/json" : as_page ? "text/plain; charset=utf-8" : "text/csv", strlen(payload));
#ifdef _WIN32
    send(client, head, (int)strlen(head), 0);
    send(client, payload, (int)strlen(payload), 0);
    closesocket(client);
#else
    send(client, head, strlen(head), 0);
    send(client, payload, strlen(payload), 0);
    close(client);
#endif
    strand_data_free(body);
    return 1;
}

#ifndef STRAND_CUDA
int strand_gpu_reduce(const double *vals, int64_t n, int op, double *out) {
    (void)vals;
    (void)n;
    (void)op;
    (void)out;
    return 0;
}
int strand_gpu_dot(const float *a, const float *b, int64_t n, float *out) {
    (void)a;
    (void)b;
    (void)n;
    (void)out;
    return 0;
}
int strand_gpu_matmul(const float *a, const float *b, float *c, int64_t m, int64_t n, int64_t k) {
    (void)a;
    (void)b;
    (void)c;
    (void)m;
    (void)n;
    (void)k;
    return 0;
}
#endif

float strand_dot_f32(const float *a, const float *b, int64_t n) {
    if (!a || !b || n <= 0) return 0;
    float gpu = 0;
    if (n >= 2 && strand_gpu_dot(a, b, n, &gpu)) return gpu;
    float sum = 0;
    for (int64_t i = 0; i < n; i++) sum += a[i] * b[i];
    return sum;
}

void strand_matmul_f32(const float *a, const float *b, float *c, int64_t m, int64_t n, int64_t k) {
    if (!a || !b || !c || m <= 0 || n <= 0 || k <= 0) return;
    if (m >= 2 && n >= 1 && k >= 1 && strand_gpu_matmul(a, b, c, m, n, k)) return;
    for (int64_t row = 0; row < m; row++) {
        for (int64_t col = 0; col < k; col++) {
            float sum = 0;
            for (int64_t t = 0; t < n; t++) sum += a[row * n + t] * b[t * k + col];
            c[row * k + col] = sum;
        }
    }
}

typedef struct TimeSlot {
    char name[32];
    int64_t ns;
    int64_t n;
} TimeSlot;
static TimeSlot time_slots[32];
static int time_armed = 0;

static void strand_time_report(void) {
    for (int i = 0; i < 32; i++) {
        if (time_slots[i].n > 0) {
            fprintf(stderr, "@@strand-time %s %lld %lld\n", time_slots[i].name,
                    (long long)(time_slots[i].ns / 1000), (long long)time_slots[i].n);
        }
    }
}

void strand_time_add(const char *name, int64_t ns) {
    const char *flag = getenv("STRAND_TIME_REPORT");
    if (!flag || flag[0] == 0 || flag[0] == '0' || !name) return;
    if (!time_armed) {
        time_armed = 1;
        atexit(strand_time_report);
    }
    if (ns < 0) ns = 0;
    for (int i = 0; i < 32; i++) {
        if (time_slots[i].name[0] == 0 || strcmp(time_slots[i].name, name) == 0) {
            if (time_slots[i].name[0] == 0) strncpy(time_slots[i].name, name, 31);
            time_slots[i].ns += ns;
            time_slots[i].n++;
            return;
        }
    }
}

static char debug_buf[16384];
static size_t debug_len = 0;

void strand_debug_clear(void) {
    debug_len = 0;
    debug_buf[0] = 0;
}

void strand_debug_bind(const char *name, const char *text) {
    name = cstr(name);
    const char *shown = text ? text : "";
    int wrote = snprintf(debug_buf + debug_len, sizeof(debug_buf) - debug_len, "%s = %s\n", name, shown);
    if (wrote > 0 && debug_len + (size_t)wrote < sizeof(debug_buf)) debug_len += (size_t)wrote;
    if (text) strand_data_free((void *)text);
}

void strand_debug_pause(int64_t line) {
    fprintf(stderr, "@@strand-break %lld\n%s@@strand-break-end\n", (long long)line, debug_buf);
    fflush(stderr);
    const char *path = getenv("STRAND_DEBUG_GO");
    if (!path || !path[0]) return;
    for (int i = 0; i < 12000; i++) {
        FILE *f = fopen(path, "rb");
        if (f) {
            fclose(f);
            remove(path);
            return;
        }
#ifdef _WIN32
        Sleep(50);
#else
        usleep(50000);
#endif
    }
}

static void field_append(char **buf, size_t *len, size_t *cap, const char *text) {
    text = text ? text : "";
    size_t n = strlen(text);
    if (*len + n + 1 > *cap) {
        size_t next = *cap ? *cap : 64;
        while (*len + n + 1 > next) next *= 2;
        char *grown = (char *)realloc(*buf, next);
        if (!grown) return;
        *buf = grown;
        *cap = next;
    }
    memcpy(*buf + *len, text, n);
    *len += n;
    (*buf)[*len] = 0;
}

static int field_plain(const char *text) {
    for (const char *p = text ? text : ""; *p; p++) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') return 0;
    }
    return 1;
}

static void field_cell(char **buf, size_t *len, size_t *cap, const char *text) {
    text = text ? text : "";
    if (field_plain(text)) {
        field_append(buf, len, cap, text);
        return;
    }
    field_append(buf, len, cap, "\"");
    for (const char *p = text; *p; p++) {
        if (*p == '"') field_append(buf, len, cap, "\"\"");
        else {
            char one[2] = {*p, 0};
            field_append(buf, len, cap, one);
        }
    }
    field_append(buf, len, cap, "\"");
}

void *strand_field_table(int64_t n, const char *const *names, const char *const *values) {
    if (n < 0) n = 0;
    if (n > 8) n = 8;
    size_t cap = 64;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return strand_table_parse("", 0, ',');
    buf[0] = 0;
    field_append(&buf, &len, &cap, "name,value\n");
    for (int64_t i = 0; i < n; i++) {
        const char *name = names ? names[i] : "";
        const char *value = values ? values[i] : "";
        field_cell(&buf, &len, &cap, name ? name : "");
        field_append(&buf, &len, &cap, ",");
        field_cell(&buf, &len, &cap, value ? value : "");
        field_append(&buf, &len, &cap, "\n");
        if (values && values[i]) strand_data_free((void *)values[i]);
    }
    void *table = strand_table_parse(buf, (int64_t)len, ',');
    free(buf);
    return table;
}
