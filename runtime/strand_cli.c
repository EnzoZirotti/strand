/*
 * Strand Native CLI Flag Parser, Terminal UI & Test Runner (strand_cli.c)
 *
 * Pure C11, zero third-party dependencies, GCC & MSVC compatible:
 *   - CLI flag & option parser (cli.*): --long, -s, --k=v, --no-flag, positionals,
 *     required option validation, auto-generated --help usage text
 *   - Terminal formatting (term.*): ANSI colors/styles, badges, strip_ansi,
 *     divider rules, bordered boxes, aligned table formatter, progress bars, KV blocks
 *   - Native test runner (testing.*): named cases, assertions (true, false, eq,
 *     near, contains, gt, lt), structured results table, colored summary report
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

static const char *cli_cstr(const char *s) { return s ? s : ""; }

static char *cli_text_new(const char *data, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (data && len > 0) memcpy(out, data, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

static char *cli_text_dup(const char *s) {
    s = cli_cstr(s);
    return cli_text_new(s, (int64_t)strlen(s));
}

static char *cli_c_strdup(const char *s) {
    s = cli_cstr(s);
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} CliBuf;

static int cbuf_grow(CliBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 1;
    size_t cap = b->cap ? b->cap * 2 : 128;
    while (cap < b->len + extra + 1) cap *= 2;
    char *n = (char *)realloc(b->data, cap);
    if (!n) return 0;
    b->data = n;
    b->cap = cap;
    return 1;
}

static void cbuf_putc(CliBuf *b, char c) {
    if (!cbuf_grow(b, 1)) return;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void cbuf_puts(CliBuf *b, const char *s) {
    if (!s || !*s) return;
    size_t n = strlen(s);
    if (!cbuf_grow(b, n)) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void cbuf_repeat(CliBuf *b, char c, int count) {
    for (int i = 0; i < count; i++) cbuf_putc(b, c);
}

/* ============================================================================
 * 1. CLI Flag & Option Parser (cli.*)
 * ============================================================================ */

typedef struct {
    char *long_name;
    char *short_name;
    char *def_val;
    char *desc;
    int is_flag;
    int required;
    int seen;
    char *value;
} CliOpt;

typedef struct {
    char *name;
    char *desc;
    CliOpt *opts;
    int nopts;
    int cap_opts;
    char **pos;
    int npos;
    int cap_pos;
    char *err;
} StrandCli;

static CliOpt *cli_find_long(StrandCli *c, const char *name) {
    for (int i = 0; i < c->nopts; i++) {
        if (strcmp(c->opts[i].long_name, name) == 0) return &c->opts[i];
    }
    return NULL;
}

static CliOpt *cli_find_short(StrandCli *c, const char *name) {
    if (!name || !*name) return NULL;
    for (int i = 0; i < c->nopts; i++) {
        if (c->opts[i].short_name[0] && strcmp(c->opts[i].short_name, name) == 0) return &c->opts[i];
    }
    return NULL;
}

static void cli_add_opt(StrandCli *c, const char *lname, const char *sname, const char *def, const char *desc, int is_flag, int req) {
    if (!c || !lname || !*lname) return;
    if (c->nopts >= c->cap_opts) {
        int cap = c->cap_opts ? c->cap_opts * 2 : 16;
        CliOpt *no = (CliOpt *)realloc(c->opts, (size_t)cap * sizeof(CliOpt));
        if (!no) return;
        c->opts = no;
        c->cap_opts = cap;
    }
    CliOpt *o = &c->opts[c->nopts++];
    memset(o, 0, sizeof(*o));
    o->long_name = cli_c_strdup(lname);
    o->short_name = cli_c_strdup(sname ? sname : "");
    o->def_val = cli_c_strdup(def ? def : (is_flag ? "false" : ""));
    o->desc = cli_c_strdup(desc ? desc : "");
    o->is_flag = is_flag;
    o->required = req;
    o->value = cli_c_strdup(o->def_val);
}

static void cli_reset_state(StrandCli *c) {
    for (int i = 0; i < c->nopts; i++) {
        c->opts[i].seen = 0;
        free(c->opts[i].value);
        c->opts[i].value = cli_c_strdup(c->opts[i].def_val);
    }
    for (int i = 0; i < c->npos; i++) free(c->pos[i]);
    c->npos = 0;
    free(c->err);
    c->err = cli_c_strdup("");
}

static void cli_push_pos(StrandCli *c, const char *val) {
    if (c->npos >= c->cap_pos) {
        int cap = c->cap_pos ? c->cap_pos * 2 : 8;
        char **np = (char **)realloc(c->pos, (size_t)cap * sizeof(char *));
        if (!np) return;
        c->pos = np;
        c->cap_pos = cap;
    }
    c->pos[c->npos++] = cli_c_strdup(val);
}

static bool cli_parse_tokens(StrandCli *c, const char **toks, int ntoks) {
    if (!c) return false;
    cli_reset_state(c);
    int only_pos = 0;
    for (int i = 0; i < ntoks; i++) {
        const char *t = cli_cstr(toks[i]);
        if (only_pos) {
            cli_push_pos(c, t);
            continue;
        }
        if (strcmp(t, "--") == 0) {
            only_pos = 1;
            continue;
        }
        if (strncmp(t, "--", 2) == 0 && t[2] != '\0') {
            const char *rest = t + 2;
            const char *eq = strchr(rest, '=');
            char key[128];
            if (eq) {
                size_t kl = (size_t)(eq - rest);
                if (kl >= sizeof(key)) kl = sizeof(key) - 1;
                memcpy(key, rest, kl);
                key[kl] = '\0';
            } else {
                snprintf(key, sizeof(key), "%s", rest);
            }
            /* Support --no-<flag> negation */
            if (!eq && strncmp(key, "no-", 3) == 0) {
                CliOpt *neg = cli_find_long(c, key + 3);
                if (neg && neg->is_flag) {
                    neg->seen = 0;
                    free(neg->value);
                    neg->value = cli_c_strdup("false");
                    continue;
                }
            }
            CliOpt *o = cli_find_long(c, key);
            if (!o) {
                char ebuf[256];
                snprintf(ebuf, sizeof(ebuf), "unknown option '--%s'", key);
                free(c->err);
                c->err = cli_c_strdup(ebuf);
                return false;
            }
            if (o->is_flag) {
                if (eq) {
                    const char *v = eq + 1;
                    int is_true = (strcmp(v, "true") == 0 || strcmp(v, "1") == 0 || strcmp(v, "yes") == 0);
                    o->seen = is_true ? 1 : 0;
                    free(o->value);
                    o->value = cli_c_strdup(is_true ? "true" : "false");
                } else {
                    o->seen = 1;
                    free(o->value);
                    o->value = cli_c_strdup("true");
                }
            } else {
                const char *val = NULL;
                if (eq) {
                    val = eq + 1;
                } else if (i + 1 < ntoks) {
                    val = toks[++i];
                } else {
                    char ebuf[256];
                    snprintf(ebuf, sizeof(ebuf), "option '--%s' requires a value", key);
                    free(c->err);
                    c->err = cli_c_strdup(ebuf);
                    return false;
                }
                o->seen = 1;
                free(o->value);
                o->value = cli_c_strdup(val);
            }
        } else if (t[0] == '-' && t[1] != '\0' && !(isdigit((unsigned char)t[1]) || t[1] == '.')) {
            char sk[2] = {t[1], '\0'};
            CliOpt *o = cli_find_short(c, sk);
            if (!o) {
                char ebuf[256];
                snprintf(ebuf, sizeof(ebuf), "unknown flag '-%s'", sk);
                free(c->err);
                c->err = cli_c_strdup(ebuf);
                return false;
            }
            if (o->is_flag) {
                o->seen = 1;
                free(o->value);
                o->value = cli_c_strdup("true");
                /* Support combined short flags like -vq */
                for (size_t k = 2; t[k]; k++) {
                    char sk2[2] = {t[k], '\0'};
                    CliOpt *o2 = cli_find_short(c, sk2);
                    if (!o2 || !o2->is_flag) {
                        char ebuf[256];
                        snprintf(ebuf, sizeof(ebuf), "unknown flag '-%s'", sk2);
                        free(c->err);
                        c->err = cli_c_strdup(ebuf);
                        return false;
                    }
                    o2->seen = 1;
                    free(o2->value);
                    o2->value = cli_c_strdup("true");
                }
            } else {
                const char *val = NULL;
                if (t[2] != '\0') {
                    val = (t[2] == '=') ? t + 3 : t + 2;
                } else if (i + 1 < ntoks) {
                    val = toks[++i];
                } else {
                    char ebuf[256];
                    snprintf(ebuf, sizeof(ebuf), "option '-%s' requires a value", sk);
                    free(c->err);
                    c->err = cli_c_strdup(ebuf);
                    return false;
                }
                o->seen = 1;
                free(o->value);
                o->value = cli_c_strdup(val);
            }
        } else {
            cli_push_pos(c, t);
        }
    }

    for (int i = 0; i < c->nopts; i++) {
        if (c->opts[i].required && !c->opts[i].seen) {
            char ebuf[256];
            snprintf(ebuf, sizeof(ebuf), "missing required option '--%s'", c->opts[i].long_name);
            free(c->err);
            c->err = cli_c_strdup(ebuf);
            return false;
        }
    }
    return true;
}

void *strand_cli_new(const char *name, const char *desc) {
    StrandCli *c = (StrandCli *)calloc(1, sizeof(StrandCli));
    if (!c) return NULL;
    c->name = cli_c_strdup(name && *name ? name : "app");
    c->desc = cli_c_strdup(desc ? desc : "");
    c->err = cli_c_strdup("");
    return c;
}

void strand_cli_flag(void *p, const char *lname, const char *sname, const char *desc) {
    cli_add_opt((StrandCli *)p, lname, sname, "false", desc, 1, 0);
}

void strand_cli_option(void *p, const char *lname, const char *sname, const char *def, const char *desc) {
    cli_add_opt((StrandCli *)p, lname, sname, def, desc, 0, 0);
}

void strand_cli_required(void *p, const char *lname, const char *sname, const char *desc) {
    cli_add_opt((StrandCli *)p, lname, sname, "", desc, 0, 1);
}

bool strand_cli_parse_argv(void *p) {
    StrandCli *c = (StrandCli *)p;
    int64_t argc = strand_arg_count();
    int n = (argc > 1) ? (int)(argc - 1) : 0;
    const char **toks = (const char **)calloc((size_t)(n > 0 ? n : 1), sizeof(char *));
    char **owned = (char **)calloc((size_t)(n > 0 ? n : 1), sizeof(char *));
    for (int i = 0; i < n; i++) {
        owned[i] = strand_arg(i + 1);
        toks[i] = owned[i] ? owned[i] : "";
    }
    bool ok = cli_parse_tokens(c, toks, n);
    for (int i = 0; i < n; i++) strand_data_free(owned[i]);
    free(owned);
    free(toks);
    return ok;
}

bool strand_cli_parse(void *p, const void *args_list) {
    StrandCli *c = (StrandCli *)p;
    int64_t n = strand_list_len(args_list);
    const char **toks = (const char **)calloc((size_t)(n > 0 ? n : 1), sizeof(char *));
    for (int64_t i = 0; i < n; i++) toks[i] = strand_list_get(args_list, i);
    bool ok = cli_parse_tokens(c, toks, (int)n);
    free(toks);
    return ok;
}

bool strand_cli_parse_str(void *p, const char *cmdline) {
    StrandCli *c = (StrandCli *)p;
    cmdline = cli_cstr(cmdline);
    char **toks = NULL;
    int ntoks = 0, cap = 0;
    const char *s = cmdline;
    while (*s) {
        while (*s && isspace((unsigned char)*s)) s++;
        if (!*s) break;
        CliBuf b = {NULL, 0, 0};
        while (*s && !isspace((unsigned char)*s)) {
            if (*s == '"' || *s == '\'') {
                char q = *s++;
                while (*s && *s != q) {
                    if (*s == '\\' && s[1] == q) { s++; }
                    cbuf_putc(&b, *s++);
                }
                if (*s == q) s++;
            } else {
                cbuf_putc(&b, *s++);
            }
        }
        if (ntoks >= cap) {
            cap = cap ? cap * 2 : 16;
            toks = (char **)realloc(toks, (size_t)cap * sizeof(char *));
        }
        toks[ntoks++] = b.data ? b.data : cli_c_strdup("");
    }
    bool ok = cli_parse_tokens(c, (const char **)toks, ntoks);
    for (int i = 0; i < ntoks; i++) free(toks[i]);
    free(toks);
    return ok;
}

bool strand_cli_has(const void *p, const char *name) {
    if (!p || !name) return false;
    StrandCli *c = (StrandCli *)p;
    CliOpt *o = cli_find_long(c, name);
    if (!o) o = cli_find_short(c, name);
    return o ? (o->seen != 0) : false;
}

char *strand_cli_get(const void *p, const char *name) {
    if (!p || !name) return cli_text_dup("");
    StrandCli *c = (StrandCli *)p;
    CliOpt *o = cli_find_long(c, name);
    if (!o) o = cli_find_short(c, name);
    return cli_text_dup(o && o->value ? o->value : "");
}

int64_t strand_cli_get_int(const void *p, const char *name) {
    char *v = strand_cli_get(p, name);
    int64_t out = strtoll(v ? v : "0", NULL, 10);
    strand_data_free(v);
    return out;
}

double strand_cli_get_float(const void *p, const char *name) {
    char *v = strand_cli_get(p, name);
    double out = strtod(v ? v : "0", NULL);
    strand_data_free(v);
    return out;
}

void *strand_cli_positionals(const void *p) {
    void *lst = strand_list_new();
    if (!p) return lst;
    const StrandCli *c = (const StrandCli *)p;
    for (int i = 0; i < c->npos; i++) strand_list_push(lst, c->pos[i]);
    return lst;
}

char *strand_cli_error(const void *p) {
    if (!p) return cli_text_dup("");
    const StrandCli *c = (const StrandCli *)p;
    return cli_text_dup(c->err);
}

char *strand_cli_help(const void *p) {
    if (!p) return cli_text_dup("");
    const StrandCli *c = (const StrandCli *)p;
    CliBuf b = {NULL, 0, 0};
    cbuf_puts(&b, "Usage: ");
    cbuf_puts(&b, c->name);
    cbuf_puts(&b, " [OPTIONS] [ARGS...]\n");
    if (c->desc && *c->desc) {
        cbuf_puts(&b, "  ");
        cbuf_puts(&b, c->desc);
        cbuf_puts(&b, "\n");
    }
    if (c->nopts > 0) {
        cbuf_puts(&b, "\nOptions:\n");
        for (int i = 0; i < c->nopts; i++) {
            const CliOpt *o = &c->opts[i];
            char spec[128];
            if (o->short_name[0]) {
                snprintf(spec, sizeof(spec), "  -%s, --%s%s",
                         o->short_name, o->long_name, o->is_flag ? "" : " <val>");
            } else {
                snprintf(spec, sizeof(spec), "      --%s%s",
                         o->long_name, o->is_flag ? "" : " <val>");
            }
            cbuf_puts(&b, spec);
            int pad = 28 - (int)strlen(spec);
            if (pad < 2) pad = 2;
            cbuf_repeat(&b, ' ', pad);
            cbuf_puts(&b, o->desc);
            if (o->required) {
                cbuf_puts(&b, " (required)");
            } else if (!o->is_flag && o->def_val[0]) {
                cbuf_puts(&b, " [default: ");
                cbuf_puts(&b, o->def_val);
                cbuf_puts(&b, "]");
            }
            cbuf_putc(&b, '\n');
        }
    }
    char *out = cli_text_dup(b.data ? b.data : "");
    free(b.data);
    return out;
}

void strand_cli_free(void *p) {
    if (!p) return;
    StrandCli *c = (StrandCli *)p;
    free(c->name);
    free(c->desc);
    free(c->err);
    for (int i = 0; i < c->nopts; i++) {
        free(c->opts[i].long_name);
        free(c->opts[i].short_name);
        free(c->opts[i].def_val);
        free(c->opts[i].desc);
        free(c->opts[i].value);
    }
    free(c->opts);
    for (int i = 0; i < c->npos; i++) free(c->pos[i]);
    free(c->pos);
    free(c);
}

/* ============================================================================
 * 2. Terminal Formatting & TUI Helpers (term.*)
 * ============================================================================ */

static int g_term_color = 1;

void strand_term_set_color(bool enabled) {
    g_term_color = enabled ? 1 : 0;
}

static char *term_wrap(const char *code, const char *s) {
    s = cli_cstr(s);
    if (!g_term_color) return cli_text_dup(s);
    CliBuf b = {NULL, 0, 0};
    cbuf_puts(&b, "\x1b[");
    cbuf_puts(&b, code);
    cbuf_putc(&b, 'm');
    cbuf_puts(&b, s);
    cbuf_puts(&b, "\x1b[0m");
    char *out = cli_text_dup(b.data);
    free(b.data);
    return out;
}

char *strand_term_bold(const char *s) { return term_wrap("1", s); }
char *strand_term_dim(const char *s) { return term_wrap("2", s); }
char *strand_term_underline(const char *s) { return term_wrap("4", s); }
char *strand_term_red(const char *s) { return term_wrap("31", s); }
char *strand_term_green(const char *s) { return term_wrap("32", s); }
char *strand_term_yellow(const char *s) { return term_wrap("33", s); }
char *strand_term_blue(const char *s) { return term_wrap("34", s); }
char *strand_term_magenta(const char *s) { return term_wrap("35", s); }
char *strand_term_cyan(const char *s) { return term_wrap("36", s); }
char *strand_term_gray(const char *s) { return term_wrap("90", s); }

char *strand_term_badge(const char *label, const char *color) {
    label = cli_cstr(label);
    color = cli_cstr(color);
    char inner[128];
    snprintf(inner, sizeof(inner), "[%s]", label);
    if (!g_term_color) return cli_text_dup(inner);
    const char *code = "1;37";
    if (strcmp(color, "green") == 0) code = "1;32";
    else if (strcmp(color, "red") == 0) code = "1;31";
    else if (strcmp(color, "yellow") == 0) code = "1;33";
    else if (strcmp(color, "blue") == 0) code = "1;34";
    else if (strcmp(color, "cyan") == 0) code = "1;36";
    else if (strcmp(color, "magenta") == 0) code = "1;35";
    return term_wrap(code, inner);
}

char *strand_term_strip(const char *s) {
    s = cli_cstr(s);
    CliBuf b = {NULL, 0, 0};
    for (const char *p = s; *p; p++) {
        if (*p == '\x1b' && p[1] == '[') {
            p += 2;
            while (*p && !((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))) p++;
            if (!*p) break;
            continue;
        }
        cbuf_putc(&b, *p);
    }
    char *out = cli_text_dup(b.data ? b.data : "");
    free(b.data);
    return out;
}

static size_t term_visible_len(const char *s) {
    char *plain = strand_term_strip(s);
    size_t n = plain ? strlen(plain) : 0;
    strand_data_free(plain);
    return n;
}

char *strand_term_rule(const char *title, int64_t width) {
    title = cli_cstr(title);
    int w = (int)(width > 10 ? width : 60);
    CliBuf b = {NULL, 0, 0};
    if (!*title) {
        cbuf_repeat(&b, '-', w);
    } else {
        cbuf_puts(&b, "-- ");
        cbuf_puts(&b, title);
        cbuf_putc(&b, ' ');
        int rem = w - (int)strlen(title) - 4;
        if (rem < 2) rem = 2;
        cbuf_repeat(&b, '-', rem);
    }
    char *out = cli_text_dup(b.data);
    free(b.data);
    return out;
}

char *strand_term_box(const char *title, const char *body, int64_t width) {
    title = cli_cstr(title);
    body = cli_cstr(body);
    int inner = (int)(width > 16 ? width - 4 : 56);
    CliBuf b = {NULL, 0, 0};

    /* Top border */
    cbuf_putc(&b, '+');
    if (*title) {
        cbuf_puts(&b, "- ");
        cbuf_puts(&b, title);
        cbuf_putc(&b, ' ');
        int rem = inner + 2 - (int)strlen(title) - 3;
        if (rem < 1) rem = 1;
        cbuf_repeat(&b, '-', rem);
    } else {
        cbuf_repeat(&b, '-', inner + 2);
    }
    cbuf_puts(&b, "+\n");

    /* Body lines */
    const char *p = body;
    do {
        const char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        char *line = (char *)malloc(l + 1);
        memcpy(line, p, l);
        line[l] = '\0';
        size_t vis = term_visible_len(line);
        cbuf_puts(&b, "| ");
        cbuf_puts(&b, line);
        if ((int)vis < inner) cbuf_repeat(&b, ' ', inner - (int)vis);
        cbuf_puts(&b, " |\n");
        free(line);
        if (!nl) break;
        p = nl + 1;
    } while (*p);

    /* Bottom border */
    cbuf_putc(&b, '+');
    cbuf_repeat(&b, '-', inner + 2);
    cbuf_putc(&b, '+');

    char *out = cli_text_dup(b.data);
    free(b.data);
    return out;
}

static int term_is_number(const char *s) {
    if (!s || !*s) return 0;
    char *end = NULL;
    double v = strtod(s, &end);
    (void)v;
    return end != s && *end == '\0';
}

char *strand_term_table(const void *tbl) {
    int64_t nrows = strand_csv_rows(tbl);
    int64_t ncols = strand_csv_cols(tbl);
    if (nrows <= 0 || ncols <= 0) return cli_text_dup("(empty table)");

    int *widths = (int *)calloc((size_t)ncols, sizeof(int));
    int *is_num = (int *)calloc((size_t)ncols, sizeof(int));
    for (int64_t c = 0; c < ncols; c++) {
        is_num[c] = (nrows > 1) ? 1 : 0;
        for (int64_t r = 0; r < nrows; r++) {
            const char *v = cli_cstr(strand_csv_at(tbl, r, c));
            int l = (int)strlen(v);
            if (l > widths[c]) widths[c] = l;
            if (r > 0 && *v && !term_is_number(v)) is_num[c] = 0;
        }
        if (widths[c] < 1) widths[c] = 1;
    }

    CliBuf b = {NULL, 0, 0};
    /* Helper lambda via macro for horizontal border */
    #define EMIT_BORDER(ch) do { \
        cbuf_putc(&b, '+'); \
        for (int64_t _c = 0; _c < ncols; _c++) { \
            cbuf_repeat(&b, (ch), widths[_c] + 2); \
            cbuf_putc(&b, '+'); \
        } \
        cbuf_putc(&b, '\n'); \
    } while (0)

    EMIT_BORDER('-');
    for (int64_t r = 0; r < nrows; r++) {
        cbuf_putc(&b, '|');
        for (int64_t c = 0; c < ncols; c++) {
            const char *v = cli_cstr(strand_csv_at(tbl, r, c));
            int pad = widths[c] - (int)strlen(v);
            cbuf_putc(&b, ' ');
            if (r > 0 && is_num[c]) {
                cbuf_repeat(&b, ' ', pad);
                cbuf_puts(&b, v);
            } else {
                cbuf_puts(&b, v);
                cbuf_repeat(&b, ' ', pad);
            }
            cbuf_puts(&b, " |");
        }
        cbuf_putc(&b, '\n');
        if (r == 0) EMIT_BORDER('=');
    }
    EMIT_BORDER('-');
    #undef EMIT_BORDER

    free(widths);
    free(is_num);
    char *out = cli_text_dup(b.data);
    free(b.data);
    return out;
}

char *strand_term_progress(int64_t current, int64_t total, int64_t width, const char *label) {
    label = cli_cstr(label);
    int w = (int)(width > 4 ? width : 30);
    double pct = (total > 0) ? ((double)current / (double)total) : 0.0;
    if (pct < 0.0) pct = 0.0;
    if (pct > 1.0) pct = 1.0;
    int filled = (int)floor(pct * (double)w + 0.5);
    if (filled > w) filled = w;

    CliBuf b = {NULL, 0, 0};
    cbuf_putc(&b, '[');
    cbuf_repeat(&b, '#', filled);
    cbuf_repeat(&b, '-', w - filled);
    cbuf_putc(&b, ']');
    char tail[128];
    snprintf(tail, sizeof(tail), " %5.1f%% (%lld/%lld)", pct * 100.0, (long long)current, (long long)total);
    cbuf_puts(&b, tail);
    if (*label) {
        cbuf_putc(&b, ' ');
        cbuf_puts(&b, label);
    }
    char *out = cli_text_dup(b.data);
    free(b.data);
    return out;
}

char *strand_term_kv(const void *map_ptr) {
    if (!map_ptr) return cli_text_dup("");
    void *keys = strand_map_keys(map_ptr);
    int64_t n = strand_list_len(keys);
    int maxk = 0;
    for (int64_t i = 0; i < n; i++) {
        int l = (int)strlen(cli_cstr(strand_list_get(keys, i)));
        if (l > maxk) maxk = l;
    }
    CliBuf b = {NULL, 0, 0};
    for (int64_t i = 0; i < n; i++) {
        const char *k = cli_cstr(strand_list_get(keys, i));
        const char *v = cli_cstr(strand_map_get(map_ptr, k));
        cbuf_puts(&b, k);
        cbuf_repeat(&b, ' ', maxk - (int)strlen(k));
        cbuf_puts(&b, " : ");
        cbuf_puts(&b, v);
        if (i + 1 < n) cbuf_putc(&b, '\n');
    }
    strand_list_free(keys);
    char *out = cli_text_dup(b.data ? b.data : "");
    free(b.data);
    return out;
}

/* ============================================================================
 * 3. Native Test Runner (testing.*)
 * ============================================================================ */

typedef struct {
    char *case_name;
    int passed;
    char *msg;
    char *detail;
} TestCheck;

typedef struct {
    char *name;
    char *cur_case;
    TestCheck *checks;
    int nchecks;
    int cap_checks;
    int passed;
    int failed;
    int64_t start_ns;
} StrandSuite;

static bool suite_record(StrandSuite *s, int ok, const char *msg, const char *detail) {
    if (!s) return ok != 0;
    if (s->nchecks >= s->cap_checks) {
        int cap = s->cap_checks ? s->cap_checks * 2 : 32;
        TestCheck *nc = (TestCheck *)realloc(s->checks, (size_t)cap * sizeof(TestCheck));
        if (!nc) return ok != 0;
        s->checks = nc;
        s->cap_checks = cap;
    }
    TestCheck *c = &s->checks[s->nchecks++];
    c->case_name = cli_c_strdup(s->cur_case);
    c->passed = ok ? 1 : 0;
    c->msg = cli_c_strdup(msg ? msg : "");
    c->detail = cli_c_strdup(detail ? detail : "");
    if (ok) s->passed++;
    else s->failed++;
    return ok != 0;
}

void *strand_suite_new(const char *name) {
    StrandSuite *s = (StrandSuite *)calloc(1, sizeof(StrandSuite));
    if (!s) return NULL;
    s->name = cli_c_strdup(name && *name ? name : "test suite");
    s->cur_case = cli_c_strdup("default");
    s->start_ns = strand_clock_ns();
    return s;
}

void strand_suite_case(void *p, const char *case_name) {
    if (!p) return;
    StrandSuite *s = (StrandSuite *)p;
    free(s->cur_case);
    s->cur_case = cli_c_strdup(case_name && *case_name ? case_name : "default");
}

bool strand_suite_assert_true(void *p, bool cond, const char *msg) {
    return suite_record((StrandSuite *)p, cond ? 1 : 0, msg, cond ? "true" : "expected true, got false");
}

bool strand_suite_assert_false(void *p, bool cond, const char *msg) {
    return suite_record((StrandSuite *)p, !cond ? 1 : 0, msg, !cond ? "false" : "expected false, got true");
}

bool strand_suite_assert_eq_i64(void *p, int64_t actual, int64_t expected, const char *msg) {
    char d[128];
    if (actual == expected) {
        snprintf(d, sizeof(d), "%lld == %lld", (long long)actual, (long long)expected);
        return suite_record((StrandSuite *)p, 1, msg, d);
    }
    snprintf(d, sizeof(d), "got %lld, expected %lld", (long long)actual, (long long)expected);
    return suite_record((StrandSuite *)p, 0, msg, d);
}

bool strand_suite_assert_eq_bool(void *p, bool actual, bool expected, const char *msg) {
    char d[64];
    if (actual == expected) {
        snprintf(d, sizeof(d), "%s == %s", actual ? "true" : "false", expected ? "true" : "false");
        return suite_record((StrandSuite *)p, 1, msg, d);
    }
    snprintf(d, sizeof(d), "got %s, expected %s", actual ? "true" : "false", expected ? "true" : "false");
    return suite_record((StrandSuite *)p, 0, msg, d);
}

bool strand_suite_assert_eq_str(void *p, const char *actual, const char *expected, const char *msg) {
    actual = cli_cstr(actual);
    expected = cli_cstr(expected);
    char d[256];
    if (strcmp(actual, expected) == 0) {
        snprintf(d, sizeof(d), "'%s' == '%s'", actual, expected);
        return suite_record((StrandSuite *)p, 1, msg, d);
    }
    snprintf(d, sizeof(d), "got '%s', expected '%s'", actual, expected);
    return suite_record((StrandSuite *)p, 0, msg, d);
}

bool strand_suite_assert_near(void *p, double actual, double expected, double tol, const char *msg) {
    double diff = fabs(actual - expected);
    int ok = isfinite(actual) && isfinite(expected) && diff <= fabs(tol);
    char d[160];
    if (ok) {
        snprintf(d, sizeof(d), "%.6g ~= %.6g (tol=%.3g)", actual, expected, tol);
    } else {
        snprintf(d, sizeof(d), "got %.6g, expected %.6g (diff=%.6g > tol=%.3g)", actual, expected, diff, tol);
    }
    return suite_record((StrandSuite *)p, ok, msg, d);
}

bool strand_suite_assert_contains(void *p, const char *haystack, const char *needle, const char *msg) {
    haystack = cli_cstr(haystack);
    needle = cli_cstr(needle);
    int ok = (strstr(haystack, needle) != NULL);
    char d[256];
    if (ok) snprintf(d, sizeof(d), "contains '%s'", needle);
    else snprintf(d, sizeof(d), "'%s' not found in text", needle);
    return suite_record((StrandSuite *)p, ok, msg, d);
}

bool strand_suite_assert_gt(void *p, double actual, double threshold, const char *msg) {
    int ok = actual > threshold;
    char d[128];
    snprintf(d, sizeof(d), "%.6g %s %.6g", actual, ok ? ">" : "<=", threshold);
    return suite_record((StrandSuite *)p, ok, msg, d);
}

bool strand_suite_assert_lt(void *p, double actual, double threshold, const char *msg) {
    int ok = actual < threshold;
    char d[128];
    snprintf(d, sizeof(d), "%.6g %s %.6g", actual, ok ? "<" : ">=", threshold);
    return suite_record((StrandSuite *)p, ok, msg, d);
}

int64_t strand_suite_passed(const void *p) { return p ? ((const StrandSuite *)p)->passed : 0; }
int64_t strand_suite_failed(const void *p) { return p ? ((const StrandSuite *)p)->failed : 0; }
int64_t strand_suite_total(const void *p) { return p ? ((const StrandSuite *)p)->nchecks : 0; }
bool strand_suite_ok(const void *p) {
    if (!p) return false;
    const StrandSuite *s = (const StrandSuite *)p;
    return s->failed == 0 && s->nchecks > 0;
}

void *strand_suite_results(const void *p) {
    if (!p) return strand_table_parse("", 0, ',');
    const StrandSuite *s = (const StrandSuite *)p;
    int64_t rows = 1 + s->nchecks;
    int64_t cols = 4;
    char **cells = (char **)calloc((size_t)(rows * cols), sizeof(char *));
    cells[0] = cli_text_dup("case");
    cells[1] = cli_text_dup("status");
    cells[2] = cli_text_dup("assertion");
    cells[3] = cli_text_dup("detail");
    for (int i = 0; i < s->nchecks; i++) {
        int64_t base = (int64_t)(i + 1) * cols;
        cells[base + 0] = cli_text_dup(s->checks[i].case_name);
        cells[base + 1] = cli_text_dup(s->checks[i].passed ? "PASS" : "FAIL");
        cells[base + 2] = cli_text_dup(s->checks[i].msg);
        cells[base + 3] = cli_text_dup(s->checks[i].detail);
    }
    return strand_csv_from_grid(cells, rows, cols);
}

char *strand_suite_report(const void *p) {
    if (!p) return cli_text_dup("");
    const StrandSuite *s = (const StrandSuite *)p;
    double elapsed_ms = (double)(strand_clock_ns() - s->start_ns) / 1e6;
    CliBuf b = {NULL, 0, 0};

    char *rule = strand_term_rule(s->name, 64);
    cbuf_puts(&b, rule);
    cbuf_putc(&b, '\n');
    strand_data_free(rule);

    const char *prev_case = NULL;
    for (int i = 0; i < s->nchecks; i++) {
        const TestCheck *c = &s->checks[i];
        if (!prev_case || strcmp(prev_case, c->case_name) != 0) {
            cbuf_puts(&b, "  Case: ");
            cbuf_puts(&b, c->case_name);
            cbuf_putc(&b, '\n');
            prev_case = c->case_name;
        }
        char *badge = strand_term_badge(c->passed ? "PASS" : "FAIL", c->passed ? "green" : "red");
        cbuf_puts(&b, "    ");
        cbuf_puts(&b, badge);
        cbuf_putc(&b, ' ');
        cbuf_puts(&b, c->msg);
        if (!c->passed && c->detail[0]) {
            cbuf_puts(&b, " -- ");
            cbuf_puts(&b, c->detail);
        }
        cbuf_putc(&b, '\n');
        strand_data_free(badge);
    }

    char summary[256];
    snprintf(summary, sizeof(summary), "Result: %d/%d passed, %d failed (%.2f ms)",
             s->passed, s->nchecks, s->failed, elapsed_ms);
    char *colored = (s->failed == 0) ? strand_term_green(summary) : strand_term_red(summary);
    cbuf_puts(&b, colored);
    strand_data_free(colored);

    char *out = cli_text_dup(b.data);
    free(b.data);
    return out;
}

void strand_suite_print(const void *p) {
    char *r = strand_suite_report(p);
    printf("%s\n", r ? r : "");
    strand_data_free(r);
}

void strand_suite_free(void *p) {
    if (!p) return;
    StrandSuite *s = (StrandSuite *)p;
    free(s->name);
    free(s->cur_case);
    for (int i = 0; i < s->nchecks; i++) {
        free(s->checks[i].case_name);
        free(s->checks[i].msg);
        free(s->checks[i].detail);
    }
    free(s->checks);
    free(s);
}
