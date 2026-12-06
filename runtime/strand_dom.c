/*
 * Strand Native XML Parser & HTML DOM + CSS-Selector Engine (strand_dom.c)
 *
 * Pure C11, zero third-party dependencies, GCC & MSVC compatible:
 *   - Unified XML & lenient HTML5 DOM tree parser (entities, CDATA, comments,
 *     DOCTYPE, void HTML elements, raw script/style blocks)
 *   - CSS selector matcher: tag, *, #id, .class, [attr], [attr=v], [attr*=v],
 *     [attr^=v], [attr$=v], descendant (A B), direct child (A > B), union (A, B),
 *     :first-child, :last-child, :nth-child(n)
 *   - Table scraper (d.table) & structured record extractor (d.extract with
 *     "selector@attr" syntax)
 */

#include "strand_rt.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Helpers & String Buffer
 * ============================================================================ */

static const char *dom_cstr(const char *s) {
    return s ? s : "";
}

static char *dom_text_new(const char *data, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (data && len > 0) memcpy(out, data, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

static char *dom_text_dup(const char *s) {
    s = dom_cstr(s);
    return dom_text_new(s, (int64_t)strlen(s));
}

static char *dom_c_strdup(const char *s) {
    s = dom_cstr(s);
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

static char *dom_c_strndup(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    if (n > 0) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static int dom_strcasecmp(const char *a, const char *b) {
    a = dom_cstr(a);
    b = dom_cstr(b);
    while (*a && *b) {
        int da = tolower((unsigned char)*a++);
        int db = tolower((unsigned char)*b++);
        if (da != db) return da - db;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} DomBuf;

static int dbuf_grow(DomBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 1;
    size_t cap = b->cap ? b->cap * 2 : 64;
    while (cap < b->len + extra + 1) cap *= 2;
    char *n = (char *)realloc(b->data, cap);
    if (!n) return 0;
    b->data = n;
    b->cap = cap;
    return 1;
}

static void dbuf_putc(DomBuf *b, char c) {
    if (!dbuf_grow(b, 1)) return;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void dbuf_puts(DomBuf *b, const char *s) {
    if (!s || !*s) return;
    size_t n = strlen(s);
    if (!dbuf_grow(b, n)) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void dbuf_put_utf8(DomBuf *b, uint32_t cp) {
    if (cp < 0x80) {
        dbuf_putc(b, (char)cp);
    } else if (cp < 0x800) {
        dbuf_putc(b, (char)(0xC0 | (cp >> 6)));
        dbuf_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        dbuf_putc(b, (char)(0xE0 | (cp >> 12)));
        dbuf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        dbuf_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        dbuf_putc(b, (char)(0xF0 | (cp >> 18)));
        dbuf_putc(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
        dbuf_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        dbuf_putc(b, (char)(0x80 | (cp & 0x3F)));
    }
}

static char *decode_entities(const char *s, size_t len) {
    DomBuf b = {NULL, 0, 0};
    size_t i = 0;
    while (i < len) {
        if (s[i] == '&') {
            size_t j = i + 1;
            while (j < len && j - i < 12 && s[j] != ';' && s[j] != '&' && !isspace((unsigned char)s[j])) j++;
            if (j < len && s[j] == ';') {
                size_t elen = j - (i + 1);
                const char *e = s + i + 1;
                if (elen == 3 && memcmp(e, "amp", 3) == 0) { dbuf_putc(&b, '&'); i = j + 1; continue; }
                if (elen == 2 && memcmp(e, "lt", 2) == 0) { dbuf_putc(&b, '<'); i = j + 1; continue; }
                if (elen == 2 && memcmp(e, "gt", 2) == 0) { dbuf_putc(&b, '>'); i = j + 1; continue; }
                if (elen == 4 && memcmp(e, "quot", 4) == 0) { dbuf_putc(&b, '"'); i = j + 1; continue; }
                if (elen == 4 && memcmp(e, "apos", 4) == 0) { dbuf_putc(&b, '\''); i = j + 1; continue; }
                if (elen == 4 && memcmp(e, "nbsp", 4) == 0) { dbuf_putc(&b, ' '); i = j + 1; continue; }
                if (elen >= 2 && e[0] == '#') {
                    uint32_t cp = 0;
                    if (e[1] == 'x' || e[1] == 'X') {
                        for (size_t k = 2; k < elen; k++) {
                            char ch = e[k];
                            cp *= 16;
                            if (ch >= '0' && ch <= '9') cp += (uint32_t)(ch - '0');
                            else if (ch >= 'a' && ch <= 'f') cp += (uint32_t)(10 + ch - 'a');
                            else if (ch >= 'A' && ch <= 'F') cp += (uint32_t)(10 + ch - 'A');
                        }
                    } else {
                        for (size_t k = 1; k < elen; k++) {
                            if (isdigit((unsigned char)e[k])) cp = cp * 10 + (uint32_t)(e[k] - '0');
                        }
                    }
                    if (cp > 0) { dbuf_put_utf8(&b, cp); i = j + 1; continue; }
                }
            }
        }
        dbuf_putc(&b, s[i++]);
    }
    return b.data ? b.data : dom_c_strdup("");
}

/* ============================================================================
 * DOM Tree Data Structures
 * ============================================================================ */

typedef struct {
    char *name;
    char *value;
} DomAttr;

typedef struct DomNode {
    int is_text; /* 0 = element/root, 1 = text */
    char *tag;   /* element name (NULL for document root / text) */
    char *text;  /* text content if is_text == 1 */
    DomAttr *attrs;
    int nattrs;
    int cap_attrs;
    struct DomNode *parent;
    struct DomNode **children;
    int nchildren;
    int cap_children;
} DomNode;

typedef struct {
    DomNode *root;
    int is_html;
} StrandDom;

static DomNode *node_new(int is_text, const char *tag_or_text) {
    DomNode *n = (DomNode *)calloc(1, sizeof(DomNode));
    if (!n) return NULL;
    n->is_text = is_text;
    if (is_text) n->text = dom_c_strdup(tag_or_text);
    else if (tag_or_text) n->tag = dom_c_strdup(tag_or_text);
    return n;
}

static void node_add_child(DomNode *parent, DomNode *child) {
    if (!parent || !child) return;
    if (parent->nchildren >= parent->cap_children) {
        int cap = parent->cap_children ? parent->cap_children * 2 : 8;
        DomNode **nc = (DomNode **)realloc(parent->children, (size_t)cap * sizeof(DomNode *));
        if (!nc) return;
        parent->children = nc;
        parent->cap_children = cap;
    }
    child->parent = parent;
    parent->children[parent->nchildren++] = child;
}

static void node_add_attr(DomNode *node, char *name, char *value) {
    if (!node) { free(name); free(value); return; }
    if (node->nattrs >= node->cap_attrs) {
        int cap = node->cap_attrs ? node->cap_attrs * 2 : 4;
        DomAttr *na = (DomAttr *)realloc(node->attrs, (size_t)cap * sizeof(DomAttr));
        if (!na) { free(name); free(value); return; }
        node->attrs = na;
        node->cap_attrs = cap;
    }
    node->attrs[node->nattrs].name = name;
    node->attrs[node->nattrs].value = value;
    node->nattrs++;
}

static const char *node_get_attr(const DomNode *node, const char *name, int case_insensitive) {
    if (!node || !name) return NULL;
    for (int i = 0; i < node->nattrs; i++) {
        int eq = case_insensitive
            ? (dom_strcasecmp(node->attrs[i].name, name) == 0)
            : (strcmp(node->attrs[i].name, name) == 0);
        if (eq) return node->attrs[i].value;
    }
    return NULL;
}

static void node_free(DomNode *n) {
    if (!n) return;
    free(n->tag);
    free(n->text);
    for (int i = 0; i < n->nattrs; i++) {
        free(n->attrs[i].name);
        free(n->attrs[i].value);
    }
    free(n->attrs);
    for (int i = 0; i < n->nchildren; i++) node_free(n->children[i]);
    free(n->children);
    free(n);
}

static int is_html_void_tag(const char *tag) {
    static const char *voids[] = {
        "area", "base", "br", "col", "embed", "hr", "img",
        "input", "link", "meta", "param", "source", "track", "wbr", NULL
    };
    for (int i = 0; voids[i]; i++) {
        if (dom_strcasecmp(tag, voids[i]) == 0) return 1;
    }
    return 0;
}

static int is_name_char(char c) {
    unsigned char u = (unsigned char)c;
    return isalnum(u) || c == '_' || c == '-' || c == ':' || c == '.';
}

/* ============================================================================
 * XML / HTML5 Parser
 * ============================================================================ */

static StrandDom *dom_parse_impl(const char *src, int is_html) {
    StrandDom *dom = (StrandDom *)calloc(1, sizeof(StrandDom));
    if (!dom) return NULL;
    dom->root = node_new(0, NULL);
    dom->is_html = is_html;

    src = dom_cstr(src);
    size_t len = strlen(src);
    size_t pos = 0;
    DomNode *cur = dom->root;

    while (pos < len) {
        if (src[pos] != '<') {
            size_t start = pos;
            while (pos < len && src[pos] != '<') pos++;
            char *txt = decode_entities(src + start, pos - start);
            DomNode *tn = node_new(1, txt);
            free(txt);
            node_add_child(cur, tn);
            continue;
        }

        /* Comments <!-- ... --> */
        if (pos + 4 <= len && memcmp(src + pos, "<!--", 4) == 0) {
            const char *end = strstr(src + pos + 4, "-->");
            pos = end ? (size_t)(end - src) + 3 : len;
            continue;
        }

        /* CDATA <![CDATA[ ... ]]> */
        if (pos + 9 <= len && memcmp(src + pos, "<![CDATA[", 9) == 0) {
            const char *end = strstr(src + pos + 9, "]]>");
            size_t cend = end ? (size_t)(end - src) : len;
            char *txt = dom_c_strndup(src + pos + 9, cend - (pos + 9));
            DomNode *tn = node_new(1, txt);
            free(txt);
            node_add_child(cur, tn);
            pos = end ? cend + 3 : len;
            continue;
        }

        /* Processing instruction <? ... ?> */
        if (pos + 2 <= len && src[pos + 1] == '?') {
            const char *end = strstr(src + pos + 2, "?>");
            pos = end ? (size_t)(end - src) + 2 : len;
            continue;
        }

        /* Declaration <!DOCTYPE ...> etc. */
        if (pos + 2 <= len && src[pos + 1] == '!') {
            size_t p = pos + 2;
            while (p < len && src[p] != '>') p++;
            pos = (p < len) ? p + 1 : len;
            continue;
        }

        /* Closing tag </name> */
        if (pos + 2 <= len && src[pos + 1] == '/') {
            pos += 2;
            while (pos < len && isspace((unsigned char)src[pos])) pos++;
            size_t tstart = pos;
            while (pos < len && is_name_char(src[pos])) pos++;
            char *cname = dom_c_strndup(src + tstart, pos - tstart);
            while (pos < len && src[pos] != '>') pos++;
            if (pos < len && src[pos] == '>') pos++;

            /* Walk up until matching open tag */
            DomNode *walk = cur;
            while (walk && walk != dom->root) {
                int match = is_html
                    ? (dom_strcasecmp(walk->tag, cname) == 0)
                    : (strcmp(walk->tag, cname) == 0);
                if (match) {
                    cur = walk->parent ? walk->parent : dom->root;
                    break;
                }
                walk = walk->parent;
            }
            free(cname);
            continue;
        }

        /* Opening tag <name attrs... [/]> */
        pos++; /* skip '<' */
        if (pos >= len || (!isalpha((unsigned char)src[pos]) && src[pos] != '_')) {
            /* Stray '<', treat as text */
            DomNode *tn = node_new(1, "<");
            node_add_child(cur, tn);
            continue;
        }
        size_t tstart = pos;
        while (pos < len && is_name_char(src[pos])) pos++;
        char *tname = dom_c_strndup(src + tstart, pos - tstart);
        if (is_html) {
            for (char *q = tname; *q; q++) *q = (char)tolower((unsigned char)*q);
        }

        DomNode *el = node_new(0, tname);
        free(tname);
        int self_close = 0;

        while (pos < len) {
            while (pos < len && isspace((unsigned char)src[pos])) pos++;
            if (pos >= len) break;
            if (src[pos] == '>') { pos++; break; }
            if (src[pos] == '/' && pos + 1 < len && src[pos + 1] == '>') {
                self_close = 1;
                pos += 2;
                break;
            }
            /* Parse attribute name */
            size_t astart = pos;
            while (pos < len && !isspace((unsigned char)src[pos]) && src[pos] != '=' && src[pos] != '>' && src[pos] != '/') pos++;
            if (pos == astart) { pos++; continue; }
            char *aname = dom_c_strndup(src + astart, pos - astart);
            if (is_html) {
                for (char *q = aname; *q; q++) *q = (char)tolower((unsigned char)*q);
            }
            while (pos < len && isspace((unsigned char)src[pos])) pos++;
            char *aval = NULL;
            if (pos < len && src[pos] == '=') {
                pos++;
                while (pos < len && isspace((unsigned char)src[pos])) pos++;
                if (pos < len && (src[pos] == '"' || src[pos] == '\'')) {
                    char qch = src[pos++];
                    size_t vstart = pos;
                    while (pos < len && src[pos] != qch) pos++;
                    aval = decode_entities(src + vstart, pos - vstart);
                    if (pos < len && src[pos] == qch) pos++;
                } else {
                    size_t vstart = pos;
                    while (pos < len && !isspace((unsigned char)src[pos]) && src[pos] != '>') pos++;
                    aval = decode_entities(src + vstart, pos - vstart);
                }
            } else {
                aval = dom_c_strdup("");
            }
            node_add_attr(el, aname, aval);
        }

        node_add_child(cur, el);

        if (is_html && (dom_strcasecmp(el->tag, "script") == 0 || dom_strcasecmp(el->tag, "style") == 0) && !self_close) {
            /* Consume raw text until matching </script> or </style> */
            size_t rstart = pos;
            size_t tlen = strlen(el->tag);
            while (pos < len) {
                if (src[pos] == '<' && pos + 2 + tlen < len && src[pos + 1] == '/') {
                    int eq = 1;
                    for (size_t k = 0; k < tlen; k++) {
                        if (tolower((unsigned char)src[pos + 2 + k]) != tolower((unsigned char)el->tag[k])) { eq = 0; break; }
                    }
                    if (eq && (src[pos + 2 + tlen] == '>' || isspace((unsigned char)src[pos + 2 + tlen]))) {
                        char *raw = dom_c_strndup(src + rstart, pos - rstart);
                        node_add_child(el, node_new(1, raw));
                        free(raw);
                        while (pos < len && src[pos] != '>') pos++;
                        if (pos < len) pos++;
                        break;
                    }
                }
                pos++;
            }
        } else if (!self_close && !(is_html && is_html_void_tag(el->tag))) {
            cur = el;
        }
    }

    return dom;
}

void *strand_xml_parse(const char *text) {
    return dom_parse_impl(text, 0);
}

void *strand_xml_open(const char *path) {
    char *txt = strand_open_text(path);
    void *d = dom_parse_impl(txt ? txt : "", 0);
    strand_data_free(txt);
    return d;
}

void *strand_html_parse(const char *text) {
    return dom_parse_impl(text, 1);
}

void *strand_html_open(const char *path) {
    char *txt = strand_open_text(path);
    void *d = dom_parse_impl(txt ? txt : "", 1);
    strand_data_free(txt);
    return d;
}

void strand_dom_free(void *d) {
    if (!d) return;
    StrandDom *dom = (StrandDom *)d;
    node_free(dom->root);
    free(dom);
}

/* ============================================================================
 * Node Text & Serialization
 * ============================================================================ */

static void collect_text_rec(const DomNode *n, DomBuf *b) {
    if (!n) return;
    if (n->is_text) {
        dbuf_puts(b, n->text);
        return;
    }
    for (int i = 0; i < n->nchildren; i++) {
        collect_text_rec(n->children[i], b);
    }
}

static char *node_trimmed_text(const DomNode *n) {
    DomBuf b = {NULL, 0, 0};
    collect_text_rec(n, &b);
    if (!b.data) return dom_c_strdup("");
    /* Collapse runs of whitespace and trim edges */
    DomBuf out = {NULL, 0, 0};
    const char *p = b.data;
    while (*p && isspace((unsigned char)*p)) p++;
    int in_ws = 0;
    while (*p) {
        if (isspace((unsigned char)*p)) {
            in_ws = 1;
        } else {
            if (in_ws && out.len > 0) dbuf_putc(&out, ' ');
            in_ws = 0;
            dbuf_putc(&out, *p);
        }
        p++;
    }
    free(b.data);
    return out.data ? out.data : dom_c_strdup("");
}

static void serialize_escaped(DomBuf *b, const char *s, int for_attr) {
    for (const char *p = dom_cstr(s); *p; p++) {
        if (*p == '&') dbuf_puts(b, "&amp;");
        else if (*p == '<') dbuf_puts(b, "&lt;");
        else if (*p == '>') dbuf_puts(b, "&gt;");
        else if (for_attr && *p == '"') dbuf_puts(b, "&quot;");
        else dbuf_putc(b, *p);
    }
}

static void serialize_node(const DomNode *n, DomBuf *b) {
    if (!n) return;
    if (n->is_text) {
        serialize_escaped(b, n->text, 0);
        return;
    }
    if (!n->tag) {
        for (int i = 0; i < n->nchildren; i++) serialize_node(n->children[i], b);
        return;
    }
    dbuf_putc(b, '<');
    dbuf_puts(b, n->tag);
    for (int i = 0; i < n->nattrs; i++) {
        dbuf_putc(b, ' ');
        dbuf_puts(b, n->attrs[i].name);
        dbuf_puts(b, "=\"");
        serialize_escaped(b, n->attrs[i].value, 1);
        dbuf_putc(b, '"');
    }
    if (n->nchildren == 0) {
        dbuf_puts(b, "/>");
        return;
    }
    dbuf_putc(b, '>');
    for (int i = 0; i < n->nchildren; i++) serialize_node(n->children[i], b);
    dbuf_puts(b, "</");
    dbuf_puts(b, n->tag);
    dbuf_putc(b, '>');
}

/* ============================================================================
 * CSS Selector Engine
 * ============================================================================ */

typedef struct {
    char attr[64];
    char op[4]; /* "", "=", "*=", "^=", "$=" */
    char val[128];
} SelAttr;

typedef struct {
    char tag[64];         /* "" or "*" means any */
    char id[64];
    char classes[8][64];
    int nclasses;
    SelAttr attrs[8];
    int nattrs;
    int pseudo_first;
    int pseudo_last;
    int pseudo_nth;       /* 1-based, 0 if unused */
    int direct_child;     /* combinator from previous step: 1 = '>', 0 = ' ' */
} SelPart;

typedef struct {
    SelPart parts[16];
    int nparts;
} SelChain;

static int is_css_ident_char(char c) {
    unsigned char u = (unsigned char)c;
    return isalnum(u) || c == '_' || c == '-';
}

static void parse_sel_part(const char *s, size_t len, SelPart *p) {
    memset(p, 0, sizeof(*p));
    size_t i = 0;
    /* Optional tag */
    if (i < len && (isalpha((unsigned char)s[i]) || s[i] == '_' || s[i] == '*')) {
        size_t st = i;
        while (i < len && (is_css_ident_char(s[i]) || s[i] == '*')) i++;
        size_t n = i - st;
        if (n >= sizeof(p->tag)) n = sizeof(p->tag) - 1;
        memcpy(p->tag, s + st, n);
        p->tag[n] = '\0';
    }
    while (i < len) {
        if (s[i] == '#') {
            i++;
            size_t st = i;
            while (i < len && is_css_ident_char(s[i])) i++;
            size_t n = i - st;
            if (n >= sizeof(p->id)) n = sizeof(p->id) - 1;
            memcpy(p->id, s + st, n);
            p->id[n] = '\0';
        } else if (s[i] == '.') {
            i++;
            size_t st = i;
            while (i < len && is_css_ident_char(s[i])) i++;
            if (p->nclasses < 8) {
                size_t n = i - st;
                if (n >= 63) n = 63;
                memcpy(p->classes[p->nclasses], s + st, n);
                p->classes[p->nclasses][n] = '\0';
                p->nclasses++;
            }
        } else if (s[i] == '[') {
            i++;
            while (i < len && isspace((unsigned char)s[i])) i++;
            size_t st = i;
            while (i < len && is_name_char(s[i])) i++;
            SelAttr sa;
            memset(&sa, 0, sizeof(sa));
            size_t n = i - st;
            if (n >= sizeof(sa.attr)) n = sizeof(sa.attr) - 1;
            memcpy(sa.attr, s + st, n);
            while (i < len && isspace((unsigned char)s[i])) i++;
            if (i < len && (s[i] == '=' || ((s[i] == '*' || s[i] == '^' || s[i] == '$') && i + 1 < len && s[i + 1] == '='))) {
                if (s[i] == '=') { strcpy(sa.op, "="); i++; }
                else { sa.op[0] = s[i]; sa.op[1] = '='; sa.op[2] = '\0'; i += 2; }
                while (i < len && isspace((unsigned char)s[i])) i++;
                char q = 0;
                if (i < len && (s[i] == '"' || s[i] == '\'')) q = s[i++];
                size_t vst = i;
                while (i < len && (q ? s[i] != q : (s[i] != ']' && !isspace((unsigned char)s[i])))) i++;
                size_t vn = i - vst;
                if (vn >= sizeof(sa.val)) vn = sizeof(sa.val) - 1;
                memcpy(sa.val, s + vst, vn);
                if (q && i < len && s[i] == q) i++;
            }
            while (i < len && s[i] != ']') i++;
            if (i < len && s[i] == ']') i++;
            if (p->nattrs < 8 && sa.attr[0]) p->attrs[p->nattrs++] = sa;
        } else if (s[i] == ':') {
            i++;
            size_t st = i;
            while (i < len && (is_css_ident_char(s[i]) || s[i] == '(' || s[i] == ')')) i++;
            size_t n = i - st;
            if (n == 11 && memcmp(s + st, "first-child", 11) == 0) p->pseudo_first = 1;
            else if (n == 10 && memcmp(s + st, "last-child", 10) == 0) p->pseudo_last = 1;
            else if (n > 11 && memcmp(s + st, "nth-child(", 10) == 0) {
                p->pseudo_nth = (int)strtol(s + st + 10, NULL, 10);
            }
        } else {
            i++;
        }
    }
}

static void parse_sel_chain(const char *s, size_t len, SelChain *chain) {
    memset(chain, 0, sizeof(*chain));
    size_t i = 0;
    int next_direct = 0;
    while (i < len && chain->nparts < 16) {
        while (i < len && isspace((unsigned char)s[i])) i++;
        if (i >= len) break;
        if (s[i] == '>') {
            next_direct = 1;
            i++;
            continue;
        }
        size_t st = i;
        int in_br = 0;
        while (i < len) {
            if (s[i] == '[') in_br = 1;
            else if (s[i] == ']') in_br = 0;
            else if (!in_br && (isspace((unsigned char)s[i]) || s[i] == '>')) break;
            i++;
        }
        if (i > st) {
            parse_sel_part(s + st, i - st, &chain->parts[chain->nparts]);
            chain->parts[chain->nparts].direct_child = (chain->nparts > 0) ? next_direct : 0;
            chain->nparts++;
            next_direct = 0;
        }
    }
}

static int has_class(const char *cls_attr, const char *needle) {
    if (!cls_attr || !needle || !*needle) return 0;
    size_t nlen = strlen(needle);
    const char *p = cls_attr;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        const char *st = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        if ((size_t)(p - st) == nlen && memcmp(st, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int node_matches_part(const DomNode *n, const SelPart *p, int is_html) {
    if (!n || n->is_text || !n->tag) return 0;
    if (p->tag[0] && strcmp(p->tag, "*") != 0) {
        int eq = is_html ? (dom_strcasecmp(n->tag, p->tag) == 0) : (strcmp(n->tag, p->tag) == 0);
        if (!eq) return 0;
    }
    if (p->id[0]) {
        const char *idv = node_get_attr(n, "id", is_html);
        if (!idv || strcmp(idv, p->id) != 0) return 0;
    }
    for (int i = 0; i < p->nclasses; i++) {
        const char *clv = node_get_attr(n, "class", is_html);
        if (!has_class(clv, p->classes[i])) return 0;
    }
    for (int i = 0; i < p->nattrs; i++) {
        const char *av = node_get_attr(n, p->attrs[i].attr, is_html);
        if (!av) return 0;
        const char *op = p->attrs[i].op;
        const char *ev = p->attrs[i].val;
        if (strcmp(op, "=") == 0) {
            if (strcmp(av, ev) != 0) return 0;
        } else if (strcmp(op, "*=") == 0) {
            if (!strstr(av, ev)) return 0;
        } else if (strcmp(op, "^=") == 0) {
            if (strncmp(av, ev, strlen(ev)) != 0) return 0;
        } else if (strcmp(op, "$=") == 0) {
            size_t al = strlen(av), el = strlen(ev);
            if (al < el || strcmp(av + al - el, ev) != 0) return 0;
        }
    }
    if (p->pseudo_first || p->pseudo_last || p->pseudo_nth > 0) {
        if (!n->parent) return 0;
        int idx = 0, total = 0, my_idx = 0;
        for (int i = 0; i < n->parent->nchildren; i++) {
            if (!n->parent->children[i]->is_text && n->parent->children[i]->tag) {
                idx++;
                total = idx;
                if (n->parent->children[i] == n) my_idx = idx;
            }
        }
        if (p->pseudo_first && my_idx != 1) return 0;
        if (p->pseudo_last && my_idx != total) return 0;
        if (p->pseudo_nth > 0 && my_idx != p->pseudo_nth) return 0;
    }
    return 1;
}

static int node_matches_chain_rec(const DomNode *n, const DomNode *scope, const SelChain *c, int part_idx, int is_html) {
    if (!n || part_idx < 0) return 0;
    if (!node_matches_part(n, &c->parts[part_idx], is_html)) return 0;
    if (part_idx == 0) return 1;
    if (c->parts[part_idx].direct_child) {
        if (!n->parent || n->parent == scope) return 0;
        return node_matches_chain_rec(n->parent, scope, c, part_idx - 1, is_html);
    }
    const DomNode *anc = n->parent;
    while (anc && anc != scope) {
        if (node_matches_chain_rec(anc, scope, c, part_idx - 1, is_html)) return 1;
        anc = anc->parent;
    }
    return 0;
}

typedef struct {
    const DomNode **items;
    int len;
    int cap;
} NodeVec;

static void nvec_push(NodeVec *v, const DomNode *n) {
    for (int i = 0; i < v->len; i++) if (v->items[i] == n) return;
    if (v->len >= v->cap) {
        int cap = v->cap ? v->cap * 2 : 16;
        const DomNode **ni = (const DomNode **)realloc(v->items, (size_t)cap * sizeof(DomNode *));
        if (!ni) return;
        v->items = ni;
        v->cap = cap;
    }
    v->items[v->len++] = n;
}

static void query_rec(const DomNode *cur, const DomNode *scope, const SelChain *chains, int nchains, int is_html, NodeVec *out) {
    if (!cur) return;
    if (cur != scope && !cur->is_text && cur->tag) {
        for (int c = 0; c < nchains; c++) {
            if (chains[c].nparts > 0 &&
                node_matches_chain_rec(cur, scope, &chains[c], chains[c].nparts - 1, is_html)) {
                nvec_push(out, cur);
                break;
            }
        }
    }
    for (int i = 0; i < cur->nchildren; i++) {
        query_rec(cur->children[i], scope, chains, nchains, is_html, out);
    }
}

static void dom_query_nodes(const DomNode *scope, const char *selector, int is_html, NodeVec *out) {
    memset(out, 0, sizeof(*out));
    selector = dom_cstr(selector);
    while (*selector && isspace((unsigned char)*selector)) selector++;
    if (!*selector) return;

    SelChain chains[16];
    int nchains = 0;
    const char *p = selector;
    while (*p && nchains < 16) {
        const char *st = p;
        int in_br = 0;
        while (*p) {
            if (*p == '[') in_br = 1;
            else if (*p == ']') in_br = 0;
            else if (!in_br && *p == ',') break;
            p++;
        }
        parse_sel_chain(st, (size_t)(p - st), &chains[nchains]);
        if (chains[nchains].nparts > 0) nchains++;
        if (*p == ',') p++;
    }
    if (nchains > 0) query_rec(scope, scope, chains, nchains, is_html, out);
}

/* ============================================================================
 * Public DOM Query & Extraction API
 * ============================================================================ */

void *strand_dom_select(const void *d, const char *selector) {
    void *lst = strand_list_new();
    if (!d) return lst;
    const StrandDom *dom = (const StrandDom *)d;
    NodeVec v;
    dom_query_nodes(dom->root, selector, dom->is_html, &v);
    for (int i = 0; i < v.len; i++) {
        char *txt = node_trimmed_text(v.items[i]);
        strand_list_push(lst, txt);
        free(txt);
    }
    free(v.items);
    return lst;
}

char *strand_dom_select_one(const void *d, const char *selector) {
    if (!d) return dom_text_dup("");
    const StrandDom *dom = (const StrandDom *)d;
    NodeVec v;
    dom_query_nodes(dom->root, selector, dom->is_html, &v);
    char *res = NULL;
    if (v.len > 0) {
        char *txt = node_trimmed_text(v.items[0]);
        res = dom_text_dup(txt);
        free(txt);
    } else {
        res = dom_text_dup("");
    }
    free(v.items);
    return res;
}

void *strand_dom_select_attr(const void *d, const char *selector, const char *attr) {
    void *lst = strand_list_new();
    if (!d) return lst;
    const StrandDom *dom = (const StrandDom *)d;
    NodeVec v;
    dom_query_nodes(dom->root, selector, dom->is_html, &v);
    for (int i = 0; i < v.len; i++) {
        const char *av = node_get_attr(v.items[i], attr, dom->is_html);
        strand_list_push(lst, av ? av : "");
    }
    free(v.items);
    return lst;
}

char *strand_dom_select_one_attr(const void *d, const char *selector, const char *attr) {
    if (!d) return dom_text_dup("");
    const StrandDom *dom = (const StrandDom *)d;
    NodeVec v;
    dom_query_nodes(dom->root, selector, dom->is_html, &v);
    const char *av = (v.len > 0) ? node_get_attr(v.items[0], attr, dom->is_html) : NULL;
    char *out = dom_text_dup(av ? av : "");
    free(v.items);
    return out;
}

void *strand_dom_select_html(const void *d, const char *selector) {
    void *lst = strand_list_new();
    if (!d) return lst;
    const StrandDom *dom = (const StrandDom *)d;
    NodeVec v;
    dom_query_nodes(dom->root, selector, dom->is_html, &v);
    for (int i = 0; i < v.len; i++) {
        DomBuf b = {NULL, 0, 0};
        serialize_node(v.items[i], &b);
        strand_list_push(lst, b.data ? b.data : "");
        free(b.data);
    }
    free(v.items);
    return lst;
}

int64_t strand_dom_count(const void *d, const char *selector) {
    if (!d) return 0;
    const StrandDom *dom = (const StrandDom *)d;
    NodeVec v;
    dom_query_nodes(dom->root, selector, dom->is_html, &v);
    int64_t n = v.len;
    free(v.items);
    return n;
}

void *strand_dom_table(const void *d, const char *selector) {
    if (!d) return strand_table_parse("", 0, ',');
    const StrandDom *dom = (const StrandDom *)d;
    const char *sel = (selector && *selector) ? selector : "table";
    NodeVec tbls;
    dom_query_nodes(dom->root, sel, dom->is_html, &tbls);
    if (tbls.len == 0) {
        free(tbls.items);
        return strand_table_parse("", 0, ',');
    }
    const DomNode *tbl = tbls.items[0];
    free(tbls.items);

    NodeVec trs;
    dom_query_nodes(tbl, "tr", dom->is_html, &trs);
    if (trs.len == 0) {
        free(trs.items);
        return strand_table_parse("", 0, ',');
    }

    int64_t max_cols = 0;
    for (int r = 0; r < trs.len; r++) {
        int64_t c = 0;
        for (int k = 0; k < trs.items[r]->nchildren; k++) {
            const DomNode *ch = trs.items[r]->children[k];
            if (!ch->is_text && ch->tag && (dom_strcasecmp(ch->tag, "td") == 0 || dom_strcasecmp(ch->tag, "th") == 0)) c++;
        }
        if (c > max_cols) max_cols = c;
    }
    if (max_cols <= 0) {
        free(trs.items);
        return strand_table_parse("", 0, ',');
    }

    int64_t nrows = trs.len;
    char **cells = (char **)calloc((size_t)(nrows * max_cols), sizeof(char *));
    for (int r = 0; r < trs.len; r++) {
        int64_t c = 0;
        for (int k = 0; k < trs.items[r]->nchildren && c < max_cols; k++) {
            const DomNode *ch = trs.items[r]->children[k];
            if (!ch->is_text && ch->tag && (dom_strcasecmp(ch->tag, "td") == 0 || dom_strcasecmp(ch->tag, "th") == 0)) {
                char *txt = node_trimmed_text(ch);
                cells[r * max_cols + c] = dom_text_dup(txt);
                free(txt);
                c++;
            }
        }
        while (c < max_cols) {
            cells[r * max_cols + c] = dom_text_dup("");
            c++;
        }
    }
    free(trs.items);
    return strand_csv_from_grid(cells, nrows, max_cols);
}

void *strand_dom_extract(const void *d, const char *row_selector, const void *fields_map) {
    if (!d || !fields_map) return strand_table_parse("", 0, ',');
    const StrandDom *dom = (const StrandDom *)d;

    void *keys = strand_map_keys(fields_map);
    int64_t ncols = strand_list_len(keys);
    if (ncols <= 0) {
        strand_list_free(keys);
        return strand_table_parse("", 0, ',');
    }

    NodeVec rows;
    dom_query_nodes(dom->root, row_selector, dom->is_html, &rows);
    int64_t out_rows = 1 + rows.len;
    char **cells = (char **)calloc((size_t)(out_rows * ncols), sizeof(char *));

    for (int64_t c = 0; c < ncols; c++) {
        cells[c] = dom_text_dup(strand_list_get(keys, c));
    }

    for (int r = 0; r < rows.len; r++) {
        const DomNode *rn = rows.items[r];
        for (int64_t c = 0; c < ncols; c++) {
            const char *col = strand_list_get(keys, c);
            const char *spec = dom_cstr(strand_map_get(fields_map, col));
            const char *at = strchr(spec, '@');
            if (at) {
                char sub_sel[256];
                size_t slen = (size_t)(at - spec);
                if (slen >= sizeof(sub_sel)) slen = sizeof(sub_sel) - 1;
                memcpy(sub_sel, spec, slen);
                sub_sel[slen] = '\0';
                const char *aname = at + 1;
                if (slen == 0) {
                    const char *av = node_get_attr(rn, aname, dom->is_html);
                    cells[(r + 1) * ncols + c] = dom_text_dup(av ? av : "");
                } else {
                    NodeVec mv;
                    dom_query_nodes(rn, sub_sel, dom->is_html, &mv);
                    const char *av = (mv.len > 0) ? node_get_attr(mv.items[0], aname, dom->is_html) : NULL;
                    cells[(r + 1) * ncols + c] = dom_text_dup(av ? av : "");
                    free(mv.items);
                }
            } else if (!*spec || strcmp(spec, ".") == 0) {
                char *txt = node_trimmed_text(rn);
                cells[(r + 1) * ncols + c] = dom_text_dup(txt);
                free(txt);
            } else {
                NodeVec mv;
                dom_query_nodes(rn, spec, dom->is_html, &mv);
                if (mv.len > 0) {
                    char *txt = node_trimmed_text(mv.items[0]);
                    cells[(r + 1) * ncols + c] = dom_text_dup(txt);
                    free(txt);
                } else {
                    cells[(r + 1) * ncols + c] = dom_text_dup("");
                }
                free(mv.items);
            }
        }
    }

    free(rows.items);
    strand_list_free(keys);
    return strand_csv_from_grid(cells, out_rows, ncols);
}

char *strand_dom_text(const void *d) {
    if (!d) return dom_text_dup("");
    const StrandDom *dom = (const StrandDom *)d;
    char *txt = node_trimmed_text(dom->root);
    char *out = dom_text_dup(txt);
    free(txt);
    return out;
}

char *strand_dom_to_xml(const void *d) {
    if (!d) return dom_text_dup("");
    const StrandDom *dom = (const StrandDom *)d;
    DomBuf b = {NULL, 0, 0};
    serialize_node(dom->root, &b);
    char *out = dom_text_dup(b.data ? b.data : "");
    free(b.data);
    return out;
}
