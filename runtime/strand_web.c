#include "strand_rt.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET WebSock;
#define WEB_INVALID_SOCK INVALID_SOCKET
#define web_close_sock(s) closesocket(s)
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
typedef int WebSock;
#define WEB_INVALID_SOCK (-1)
#define web_close_sock(s) close(s)
#endif

#define STRAND_WEB_APP_MAGIC 0x57415050
#define STRAND_WEB_CTX_MAGIC 0x57435458
#define STRAND_WS_MAGIC      0x5753434E
#define STRAND_TASK_MAGIC    0x5754534B

/* ============================================================================
 * Helpers & Dynamic Byte Buffer
 * ============================================================================ */

static const char *w_cstr(const char *s) { return s ? s : ""; }

static int w_strcasecmp(const char *a, const char *b) {
    a = w_cstr(a); b = w_cstr(b);
    while (*a && *b) {
        int ca = tolower((unsigned char)*a++);
        int cb = tolower((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int w_strncasecmp(const char *a, const char *b, size_t n) {
    a = w_cstr(a); b = w_cstr(b);
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        int da = tolower(ca), db = tolower(cb);
        if (da != db) return da - db;
        if (!ca) return 0;
    }
    return 0;
}

static char *w_strdup(const char *s) {
    s = w_cstr(s);
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

static char *w_strndup(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (p) {
        if (s && n) memcpy(p, s, n);
        p[n] = '\0';
    }
    return p;
}

static char *w_text_new(const char *s, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (s && len > 0) memcpy(out, s, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

static char *w_text_dup(const char *s) {
    s = w_cstr(s);
    return w_text_new(s, (int64_t)strlen(s));
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} WBuf;

static bool wb_grow(WBuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return true;
    size_t cap = b->cap ? b->cap * 2 : 256;
    while (cap < b->len + extra + 1) cap *= 2;
    char *p = (char *)realloc(b->data, cap);
    if (!p) return false;
    b->data = p;
    b->cap = cap;
    return true;
}

static void wb_ch(WBuf *b, char c) {
    if (!wb_grow(b, 1)) return;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void wb_add(WBuf *b, const char *s, size_t n) {
    if (!s || n == 0) return;
    if (!wb_grow(b, n)) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void wb_str(WBuf *b, const char *s) {
    if (s) wb_add(b, s, strlen(s));
}

static void wb_free(WBuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void w_net_init(void) {
#ifdef _WIN32
    static int inited = 0;
    if (!inited) {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        inited = 1;
    }
#endif
}

/* ============================================================================
 * App & Context Structs
 * ============================================================================ */

typedef struct {
    char *method;
    char *pattern;
    StrandWebHandler handler;
    char *summary;
    char *tag;
    bool auth_required;
    char *req_schema_json;
} WebRoute;

typedef struct {
    char *pattern;
    StrandWsHandler handler;
} WebWsRoute;

typedef struct StrandWebApp StrandWebApp;

typedef struct {
    int64_t magic;
    StrandWebApp *app;
    char *id;
    char *name;
    char *payload;
    char *status;
    char *result;
    StrandTaskHandler fn;
#ifdef _WIN32
    HANDLE th;
#else
    pthread_t th;
    bool has_th;
#endif
    bool joined;
} WebTaskRec;

typedef struct StrandWsConn {
    int64_t magic;
    StrandWebApp *app;
    WebSock sock;
    bool is_client;
    volatile int open;
    char *path;
    void *params;
    void *queries;
    void *headers;
    char *room;
#ifdef _WIN32
    CRITICAL_SECTION write_lock;
#else
    pthread_mutex_t write_lock;
#endif
} StrandWsConn;

typedef struct {
    char *prefix;
    char *dir;
} WebStaticMount;

typedef struct {
    int64_t status;
    StrandWebHandler handler;
} WebErrorRoute;

typedef struct {
    char *key;
    char *val;
} WebHeader;

struct StrandWebApp {
    int64_t magic;
    WebRoute *routes;
    int64_t nroutes;
    WebWsRoute *ws_routes;
    int64_t nws_routes;
    StrandWebHandler *before_mw;
    int64_t nbefore;
    StrandWebHandler *after_mw;
    int64_t nafter;
    WebErrorRoute *errors;
    int64_t nerrors;
    WebStaticMount *statics;
    int64_t nstatics;
    char *template_dir;
    char *secret;
    void *config; /* StrandMap */
    void *attached_db;
    char *api_title;
    char *api_version;
    char *api_desc;
    char *openapi_path;
    char *docs_path;
    WebTaskRec **tasks;
    int64_t ntasks;
    StrandWsConn **active_ws;
    int64_t nactive_ws;
    volatile int running;
    int64_t bound_port;
    WebSock listen_sock;
#ifdef _WIN32
    CRITICAL_SECTION lock;
    HANDLE thread_handle;
    HANDLE *ws_threads;
#else
    pthread_mutex_t lock;
    pthread_t thread_handle;
    bool has_thread;
    pthread_t *ws_threads;
#endif
    int64_t nws_threads;
};

static void app_lock(StrandWebApp *app) {
    if (!app) return;
#ifdef _WIN32
    EnterCriticalSection(&app->lock);
#else
    pthread_mutex_lock(&app->lock);
#endif
}

static void app_unlock(StrandWebApp *app) {
    if (!app) return;
#ifdef _WIN32
    LeaveCriticalSection(&app->lock);
#else
    pthread_mutex_unlock(&app->lock);
#endif
}

typedef struct StrandWebCtx {
    int64_t magic;
    StrandWebApp *app;
    char *method;
    char *path;
    char *raw_query;
    char *body;
    size_t body_len;
    char *remote_addr;
    void *params;   /* StrandMap */
    void *queries;  /* StrandMap */
    void *headers;  /* StrandMap (lowercase keys) */
    void *forms;    /* StrandMap */
    void *cookies;  /* StrandMap */
    void *session;  /* StrandMap */
    void *locals;   /* StrandMap */
    bool session_dirty;
    bool session_cleared;

    /* Response state */
    int64_t status;
    char *content_type;
    WBuf resp_body;
    WebHeader *resp_headers;
    int64_t nresp_headers;
    char **set_cookies;
    int64_t nset_cookies;
    bool sent;
    bool aborted;
    char *abort_msg;
} StrandWebCtx;

static StrandWebApp *as_app(const void *p) {
    if (!p) return NULL;
    const StrandWebApp *a = (const StrandWebApp *)p;
    return a->magic == STRAND_WEB_APP_MAGIC ? (StrandWebApp *)a : NULL;
}

static StrandWebCtx *as_ctx(const void *p) {
    if (!p) return NULL;
    const StrandWebCtx *c = (const StrandWebCtx *)p;
    return c->magic == STRAND_WEB_CTX_MAGIC ? (StrandWebCtx *)c : NULL;
}

static WebTaskRec *as_task(const void *p) {
    if (!p) return NULL;
    const WebTaskRec *t = (const WebTaskRec *)p;
    return t->magic == STRAND_TASK_MAGIC ? (WebTaskRec *)t : NULL;
}

static StrandWsConn *as_ws(const void *p) {
    if (!p) return NULL;
    const StrandWsConn *w = (const StrandWsConn *)p;
    return w->magic == STRAND_WS_MAGIC ? (StrandWsConn *)w : NULL;
}

static bool try_serve_docs(StrandWebCtx *ctx);
static bool try_handle_ws_upgrade(StrandWebApp *app, StrandWebCtx *ctx, WebSock client);
static void ws_close_all_and_join(StrandWebApp *app);

/* ============================================================================
 * HTML Escaping & Template Engine
 * ============================================================================ */

static void html_escape_into(WBuf *out, const char *s) {
    s = w_cstr(s);
    for (const char *p = s; *p; p++) {
        switch (*p) {
            case '&': wb_str(out, "&amp;"); break;
            case '<': wb_str(out, "&lt;"); break;
            case '>': wb_str(out, "&gt;"); break;
            case '"': wb_str(out, "&quot;"); break;
            case '\'': wb_str(out, "&#39;"); break;
            default: wb_ch(out, *p); break;
        }
    }
}

char *strand_web_html_escape(const char *s) {
    WBuf b = {0};
    html_escape_into(&b, s);
    char *out = w_text_new(b.data ? b.data : "", (int64_t)b.len);
    wb_free(&b);
    return out;
}

static char *trim_span(const char *start, const char *end) {
    while (start < end && isspace((unsigned char)*start)) start++;
    while (end > start && isspace((unsigned char)end[-1])) end--;
    return w_strndup(start, (size_t)(end - start));
}

static bool tmpl_truthy(const char *v) {
    if (!v || !v[0]) return false;
    if (w_strcasecmp(v, "false") == 0 || strcmp(v, "0") == 0) return false;
    return true;
}

static char *read_file_raw(const char *path, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!path || !path[0]) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    if (sz < 0) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return NULL; }
    size_t got = sz > 0 ? fread(buf, 1, (size_t)sz, fp) : 0;
    buf[got] = '\0';
    fclose(fp);
    if (out_len) *out_len = got;
    return buf;
}

static const char *find_matching_tag(const char *p, const char *open_kw, const char *end_kw, const char **else_pos) {
    int depth = 1;
    if (else_pos) *else_pos = NULL;
    while (*p) {
        const char *tag = strstr(p, "{%");
        if (!tag) return NULL;
        const char *close = strstr(tag + 2, "%}");
        if (!close) return NULL;
        char *inner = trim_span(tag + 2, close);
        if (w_strncasecmp(inner, open_kw, strlen(open_kw)) == 0 &&
            (inner[strlen(open_kw)] == '\0' || isspace((unsigned char)inner[strlen(open_kw)]))) {
            depth++;
        } else if (depth == 1 && else_pos && !*else_pos && w_strcasecmp(inner, "else") == 0) {
            *else_pos = tag;
        } else if (w_strcasecmp(inner, end_kw) == 0) {
            depth--;
            if (depth == 0) {
                free(inner);
                return tag;
            }
        }
        free(inner);
        p = close + 2;
    }
    return NULL;
}

static void render_tmpl_rec(const char *src, size_t len, const void *data_map,
                            const char *base_dir, int depth, WBuf *out) {
    if (!src || depth > 8) return;
    const char *p = src;
    const char *end = src + len;
    while (p < end) {
        const char *next = p;
        while (next + 1 < end && !(next[0] == '{' && (next[1] == '{' || next[1] == '%'))) next++;
        if (next > p) wb_add(out, p, (size_t)(next - p));
        if (next + 1 >= end) {
            if (next < end) wb_add(out, next, (size_t)(end - next));
            break;
        }
        p = next;
        if (p + 2 < end && p[0] == '{' && p[1] == '{' && p[2] == '{') {
            const char *cl = strstr(p + 3, "}}}");
            if (!cl || cl > end) { wb_add(out, p, (size_t)(end - p)); break; }
            char *key = trim_span(p + 3, cl);
            if (data_map) wb_str(out, strand_map_get(data_map, key));
            free(key);
            p = cl + 3;
            continue;
        }
        if (p[0] == '{' && p[1] == '{') {
            const char *cl = strstr(p + 2, "}}");
            if (!cl || cl > end) { wb_add(out, p, (size_t)(end - p)); break; }
            char *key = trim_span(p + 2, cl);
            if (data_map) html_escape_into(out, strand_map_get(data_map, key));
            free(key);
            p = cl + 2;
            continue;
        }
        if (p[0] == '{' && p[1] == '%') {
            const char *cl = strstr(p + 2, "%}");
            if (!cl || cl > end) { wb_add(out, p, (size_t)(end - p)); break; }
            char *stmt = trim_span(p + 2, cl);
            const char *after = cl + 2;
            if (w_strncasecmp(stmt, "if ", 3) == 0) {
                char *var = trim_span(stmt + 3, stmt + strlen(stmt));
                bool neg = false;
                const char *vname = var;
                if (w_strncasecmp(vname, "not ", 4) == 0) {
                    neg = true;
                    vname += 4;
                    while (isspace((unsigned char)*vname)) vname++;
                }
                const char *else_tag = NULL;
                const char *end_tag = find_matching_tag(after, "if", "endif", &else_tag);
                if (!end_tag || end_tag > end) {
                    free(var); free(stmt); p = after; continue;
                }
                const char *end_close = strstr(end_tag + 2, "%}");
                bool cond = data_map ? tmpl_truthy(strand_map_get(data_map, vname)) : false;
                if (neg) cond = !cond;
                if (cond) {
                    const char *stop = (else_tag && else_tag < end_tag) ? else_tag : end_tag;
                    render_tmpl_rec(after, (size_t)(stop - after), data_map, base_dir, depth + 1, out);
                } else if (else_tag && else_tag < end_tag) {
                    const char *else_close = strstr(else_tag + 2, "%}");
                    if (else_close && else_close + 2 <= end_tag) {
                        render_tmpl_rec(else_close + 2, (size_t)(end_tag - (else_close + 2)), data_map, base_dir, depth + 1, out);
                    }
                }
                free(var);
                free(stmt);
                p = end_close ? end_close + 2 : end;
                continue;
            }
            if (w_strncasecmp(stmt, "for ", 4) == 0) {
                const char *in_kw = strstr(stmt + 4, " in ");
                const char *end_tag = find_matching_tag(after, "for", "endfor", NULL);
                if (!in_kw || !end_tag || end_tag > end) {
                    free(stmt); p = after; continue;
                }
                const char *end_close = strstr(end_tag + 2, "%}");
                char *var = trim_span(stmt + 4, in_kw);
                char *coll = trim_span(in_kw + 4, stmt + strlen(stmt));
                const char *raw = data_map ? strand_map_get(data_map, coll) : "";
                void *items = NULL;
                if (raw && raw[0] == '[') {
                    items = strand_list_parse_json(raw);
                } else {
                    items = strand_list_new();
                    if (raw && raw[0]) {
                        char sep = strchr(raw, '\n') ? '\n' : ',';
                        const char *q = raw;
                        while (*q) {
                            const char *hit = strchr(q, sep);
                            const char *seg_end = hit ? hit : q + strlen(q);
                            char *it = trim_span(q, seg_end);
                            if (it[0]) strand_list_push(items, it);
                            free(it);
                            if (!hit) break;
                            q = hit + 1;
                        }
                    }
                }
                /* Clone data_map into child map with loop variable */
                void *child = strand_map_new();
                if (data_map) {
                    void *ks = strand_map_keys(data_map);
                    int64_t nk = strand_list_len(ks);
                    for (int64_t i = 0; i < nk; i++) {
                        const char *k = strand_list_get(ks, i);
                        strand_map_set(child, k, strand_map_get(data_map, k));
                    }
                    strand_list_free(ks);
                }
                int64_t nitems = strand_list_len(items);
                for (int64_t i = 0; i < nitems; i++) {
                    strand_map_set(child, var, strand_list_get(items, i));
                    strand_map_set_i64(child, "loop_index", i);
                    strand_map_set_i64(child, "loop_index1", i + 1);
                    render_tmpl_rec(after, (size_t)(end_tag - after), child, base_dir, depth + 1, out);
                }
                strand_map_free(child);
                strand_list_free(items);
                free(var); free(coll); free(stmt);
                p = end_close ? end_close + 2 : end;
                continue;
            }
            if (w_strncasecmp(stmt, "include ", 8) == 0) {
                char *inc = trim_span(stmt + 8, stmt + strlen(stmt));
                size_t ilen = strlen(inc);
                if (ilen >= 2 && ((inc[0] == '\'' && inc[ilen - 1] == '\'') ||
                                  (inc[0] == '"' && inc[ilen - 1] == '"'))) {
                    memmove(inc, inc + 1, ilen - 2);
                    inc[ilen - 2] = '\0';
                }
                if (inc[0] && !strstr(inc, "..")) {
                    WBuf fpath = {0};
                    if (base_dir && base_dir[0]) {
                        wb_str(&fpath, base_dir);
                        wb_ch(&fpath, '/');
                    }
                    wb_str(&fpath, inc);
                    size_t flen = 0;
                    char *fsrc = read_file_raw(fpath.data, &flen);
                    if (fsrc) {
                        render_tmpl_rec(fsrc, flen, data_map, base_dir, depth + 1, out);
                        free(fsrc);
                    }
                    wb_free(&fpath);
                }
                free(inc); free(stmt);
                p = after;
                continue;
            }
            free(stmt);
            p = after;
        }
    }
}

char *strand_web_render_string(const char *tmpl, const void *data_map) {
    WBuf out = {0};
    tmpl = w_cstr(tmpl);
    render_tmpl_rec(tmpl, strlen(tmpl), data_map, "", 0, &out);
    char *res = w_text_new(out.data ? out.data : "", (int64_t)out.len);
    wb_free(&out);
    return res;
}

char *strand_web_render_file(const char *path, const void *data_map) {
    size_t len = 0;
    char *src = read_file_raw(path, &len);
    if (!src) return w_text_dup("");
    /* Base dir from path */
    char *dir = w_strdup("");
    const char *sl = strrchr(path ? path : "", '/');
    const char *bs = strrchr(path ? path : "", '\\');
    const char *cut = (sl && bs) ? (sl > bs ? sl : bs) : (sl ? sl : bs);
    if (cut && cut > path) {
        free(dir);
        dir = w_strndup(path, (size_t)(cut - path));
    }
    WBuf out = {0};
    render_tmpl_rec(src, len, data_map, dir, 0, &out);
    free(src);
    free(dir);
    char *res = w_text_new(out.data ? out.data : "", (int64_t)out.len);
    wb_free(&out);
    return res;
}

/* ============================================================================
 * HTTP Parsing, MIME Types, Route Matching & Signed Sessions
 * ============================================================================ */

static const char *status_reason(int64_t code) {
    switch (code) {
        case 200: return "OK";
        case 201: return "Created";
        case 202: return "Accepted";
        case 204: return "No Content";
        case 301: return "Moved Permanently";
        case 302: return "Found";
        case 304: return "Not Modified";
        case 307: return "Temporary Redirect";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 415: return "Unsupported Media Type";
        case 422: return "Unprocessable Entity";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        default: return "OK";
    }
}

static const char *mime_for_path(const char *path) {
    const char *dot = strrchr(w_cstr(path), '.');
    if (!dot) return "application/octet-stream";
    if (w_strcasecmp(dot, ".html") == 0 || w_strcasecmp(dot, ".htm") == 0) return "text/html; charset=utf-8";
    if (w_strcasecmp(dot, ".css") == 0) return "text/css; charset=utf-8";
    if (w_strcasecmp(dot, ".js") == 0 || w_strcasecmp(dot, ".mjs") == 0) return "application/javascript; charset=utf-8";
    if (w_strcasecmp(dot, ".json") == 0) return "application/json; charset=utf-8";
    if (w_strcasecmp(dot, ".svg") == 0) return "image/svg+xml";
    if (w_strcasecmp(dot, ".png") == 0) return "image/png";
    if (w_strcasecmp(dot, ".jpg") == 0 || w_strcasecmp(dot, ".jpeg") == 0) return "image/jpeg";
    if (w_strcasecmp(dot, ".gif") == 0) return "image/gif";
    if (w_strcasecmp(dot, ".webp") == 0) return "image/webp";
    if (w_strcasecmp(dot, ".ico") == 0) return "image/x-icon";
    if (w_strcasecmp(dot, ".txt") == 0) return "text/plain; charset=utf-8";
    if (w_strcasecmp(dot, ".csv") == 0) return "text/csv; charset=utf-8";
    if (w_strcasecmp(dot, ".xml") == 0) return "application/xml; charset=utf-8";
    if (w_strcasecmp(dot, ".wasm") == 0) return "application/wasm";
    if (w_strcasecmp(dot, ".woff2") == 0) return "font/woff2";
    return "application/octet-stream";
}

static void parse_urlencoded_into(const char *src, void *map) {
    if (!src || !src[0] || !map) return;
    const char *p = src;
    while (*p) {
        const char *amp = strchr(p, '&');
        const char *seg_end = amp ? amp : p + strlen(p);
        const char *eq = NULL;
        for (const char *q = p; q < seg_end; q++) {
            if (*q == '=') { eq = q; break; }
        }
        char *rk = eq ? w_strndup(p, (size_t)(eq - p)) : w_strndup(p, (size_t)(seg_end - p));
        char *rv = eq ? w_strndup(eq + 1, (size_t)(seg_end - (eq + 1))) : w_strdup("");
        char *dk = strand_crypto_url_dec(rk);
        char *dv = strand_crypto_url_dec(rv);
        if (dk && dk[0]) strand_map_set(map, dk, dv ? dv : "");
        strand_data_free(dk);
        strand_data_free(dv);
        free(rk);
        free(rv);
        if (!amp) break;
        p = amp + 1;
    }
}

static void parse_cookies_into(const char *hdr, void *map) {
    if (!hdr || !hdr[0] || !map) return;
    const char *p = hdr;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ';') p++;
        if (!*p) break;
        const char *semi = strchr(p, ';');
        const char *seg_end = semi ? semi : p + strlen(p);
        const char *eq = NULL;
        for (const char *q = p; q < seg_end; q++) {
            if (*q == '=') { eq = q; break; }
        }
        if (eq && eq > p) {
            char *k = trim_span(p, eq);
            char *v = trim_span(eq + 1, seg_end);
            if (k[0]) strand_map_set(map, k, v);
            free(k); free(v);
        }
        if (!semi) break;
        p = semi + 1;
    }
}

static void parse_multipart_into(const char *ct, const char *body, size_t body_len, void *map) {
    const char *bpos = strstr(ct, "boundary=");
    if (!bpos || !body || body_len == 0) return;
    bpos += 9;
    if (*bpos == '"') bpos++;
    const char *bend = bpos;
    while (*bend && *bend != ';' && *bend != '"' && !isspace((unsigned char)*bend)) bend++;
    char *boundary = w_strndup(bpos, (size_t)(bend - bpos));
    WBuf delim = {0};
    wb_str(&delim, "--");
    wb_str(&delim, boundary);
    free(boundary);
    if (!delim.data || delim.len <= 2) { wb_free(&delim); return; }

    const char *p = strstr(body, delim.data);
    while (p) {
        p += delim.len;
        if (p[0] == '-' && p[1] == '-') break;
        if (p[0] == '\r' && p[1] == '\n') p += 2;
        const char *hdr_end = strstr(p, "\r\n\r\n");
        if (!hdr_end) break;
        const char *val_start = hdr_end + 4;
        const char *next = strstr(val_start, delim.data);
        if (!next) break;
        const char *val_end = next;
        if (val_end >= val_start + 2 && val_end[-2] == '\r' && val_end[-1] == '\n') val_end -= 2;
        /* Extract name="..." from part headers */
        char *phdr = w_strndup(p, (size_t)(hdr_end - p));
        const char *nm = strstr(phdr, "name=\"");
        if (nm) {
            nm += 6;
            const char *nm_end = strchr(nm, '"');
            if (nm_end) {
                char *key = w_strndup(nm, (size_t)(nm_end - nm));
                char *val = w_strndup(val_start, (size_t)(val_end - val_start));
                strand_map_set(map, key, val);
                free(key); free(val);
            }
        }
        free(phdr);
        p = next;
    }
    wb_free(&delim);
}

static bool method_matches(const char *route_method, const char *req_method) {
    if (w_strcasecmp(route_method, "ANY") == 0 || strcmp(route_method, "*") == 0) return true;
    if (w_strcasecmp(route_method, req_method) == 0) return true;
    if (w_strcasecmp(req_method, "HEAD") == 0 && w_strcasecmp(route_method, "GET") == 0) return true;
    /* Comma-separated methods e.g. "GET,POST" */
    const char *p = route_method;
    while (*p) {
        const char *c = strchr(p, ',');
        size_t n = c ? (size_t)(c - p) : strlen(p);
        if (n == strlen(req_method) && w_strncasecmp(p, req_method, n) == 0) return true;
        if (!c) break;
        p = c + 1;
    }
    return false;
}

static bool match_route_pattern(const char *pattern, const char *path, void *params_map) {
    const char *pp = pattern;
    const char *rp = path;
    if (params_map) strand_map_clear(params_map);
    if (*pp == '/') pp++;
    if (*rp == '/') rp++;

    while (*pp || *rp) {
        if (*pp == '*') {
            const char *pname = pp + 1;
            if (params_map && pname[0]) {
                char *dec = strand_crypto_url_dec(rp);
                strand_map_set(params_map, pname, dec ? dec : rp);
                strand_data_free(dec);
            }
            return true;
        }
        if (!*pp || !*rp) return false;
        const char *p_sl = strchr(pp, '/');
        const char *r_sl = strchr(rp, '/');
        size_t plen = p_sl ? (size_t)(p_sl - pp) : strlen(pp);
        size_t rlen = r_sl ? (size_t)(r_sl - rp) : strlen(rp);

        if (plen > 1 && pp[0] == ':') {
            if (params_map) {
                char *k = w_strndup(pp + 1, plen - 1);
                char *rawv = w_strndup(rp, rlen);
                char *dec = strand_crypto_url_dec(rawv);
                strand_map_set(params_map, k, dec ? dec : rawv);
                strand_data_free(dec);
                free(k); free(rawv);
            }
        } else if (plen > 2 && pp[0] == '<' && pp[plen - 1] == '>') {
            /* Supports <id>, <int:id>, <float:val>, <str:name> */
            const char *colon = NULL;
            for (size_t i = 1; i + 1 < plen; i++) {
                if (pp[i] == ':') { colon = pp + i; break; }
            }
            if (colon) {
                size_t tlen = (size_t)(colon - (pp + 1));
                if (tlen == 3 && w_strncasecmp(pp + 1, "int", 3) == 0) {
                    size_t si = 0;
                    if (rlen == 0) return false;
                    if (rp[0] == '-') { si = 1; if (rlen == 1) return false; }
                    for (; si < rlen; si++) {
                        if (!isdigit((unsigned char)rp[si])) return false;
                    }
                } else if (tlen == 5 && w_strncasecmp(pp + 1, "float", 5) == 0) {
                    size_t si = 0;
                    int dots = 0, digs = 0;
                    if (rlen == 0) return false;
                    if (rp[0] == '-') si = 1;
                    for (; si < rlen; si++) {
                        if (isdigit((unsigned char)rp[si])) digs++;
                        else if (rp[si] == '.' && dots == 0) dots++;
                        else return false;
                    }
                    if (digs == 0) return false;
                }
            }
            if (params_map) {
                char *k = colon ? w_strndup(colon + 1, (size_t)((pp + plen - 1) - (colon + 1)))
                                : w_strndup(pp + 1, plen - 2);
                char *rawv = w_strndup(rp, rlen);
                char *dec = strand_crypto_url_dec(rawv);
                strand_map_set(params_map, k, dec ? dec : rawv);
                strand_data_free(dec);
                free(k); free(rawv);
            }
        } else {
            if (plen != rlen || memcmp(pp, rp, plen) != 0) return false;
        }
        pp = p_sl ? p_sl + 1 : pp + plen;
        rp = r_sl ? r_sl + 1 : rp + rlen;
    }
    return true;
}

static void load_signed_session(StrandWebCtx *ctx) {
    const char *cookie = strand_map_get(ctx->cookies, "strand_session");
    if (!cookie || !cookie[0] || !ctx->app || !ctx->app->secret || !ctx->app->secret[0]) return;
    const char *dot = strchr(cookie, '.');
    if (!dot || dot == cookie || !dot[1]) return;
    char *payload = w_strndup(cookie, (size_t)(dot - cookie));
    const char *sig = dot + 1;
    char *expected = strand_crypto_hmac_sha256_b64url(ctx->app->secret, payload);
    if (expected && strand_crypto_eq(sig, expected)) {
        char *json = strand_crypto_b64url_dec(payload);
        if (json && json[0] == '{') {
            void *parsed = strand_map_parse_json(json);
            strand_map_free(ctx->session);
            ctx->session = parsed;
        }
        strand_data_free(json);
    }
    strand_data_free(expected);
    free(payload);
}

static void flush_signed_session(StrandWebCtx *ctx) {
    if (!ctx->app || !ctx->app->secret || !ctx->app->secret[0]) return;
    if (ctx->session_cleared) {
        strand_web_set_cookie_opts(ctx, "strand_session", "", 0, true, "/");
        return;
    }
    if (!ctx->session_dirty) return;
    char *json = strand_map_json(ctx->session);
    char *payload = strand_crypto_b64url_enc(json ? json : "{}");
    char *sig = strand_crypto_hmac_sha256_b64url(ctx->app->secret, payload ? payload : "");
    WBuf val = {0};
    wb_str(&val, payload ? payload : "");
    wb_ch(&val, '.');
    wb_str(&val, sig ? sig : "");
    strand_web_set_cookie_opts(ctx, "strand_session", val.data ? val.data : "", 86400, true, "/");
    wb_free(&val);
    strand_data_free(json);
    strand_data_free(payload);
    strand_data_free(sig);
}

static bool try_serve_static(StrandWebCtx *ctx) {
    StrandWebApp *app = ctx->app;
    if (w_strcasecmp(ctx->method, "GET") != 0 && w_strcasecmp(ctx->method, "HEAD") != 0) return false;
    for (int64_t i = 0; i < app->nstatics; i++) {
        const char *pfx = app->statics[i].prefix;
        size_t plen = strlen(pfx);
        if (strncmp(ctx->path, pfx, plen) != 0) continue;
        if (ctx->path[plen] != '\0' && ctx->path[plen] != '/') continue;
        const char *rel = ctx->path + plen;
        while (*rel == '/') rel++;
        if (!rel[0]) rel = "index.html";
        /* Strict path traversal check */
        if (strstr(rel, "..") || strchr(rel, '\\')) {
            ctx->status = 403;
            strand_web_resp_text(ctx, "Forbidden");
            return true;
        }
        WBuf full = {0};
        wb_str(&full, app->statics[i].dir);
        wb_ch(&full, '/');
        wb_str(&full, rel);
        size_t flen = 0;
        char *data = read_file_raw(full.data, &flen);
        wb_free(&full);
        if (data) {
            ctx->status = 200;
            free(ctx->content_type);
            ctx->content_type = w_strdup(mime_for_path(rel));
            wb_free(&ctx->resp_body);
            wb_add(&ctx->resp_body, data, flen);
            ctx->sent = true;
            free(data);
            return true;
        }
    }
    return false;
}

static void invoke_error_handler(StrandWebCtx *ctx, int64_t status, const char *fallback_msg) {
    ctx->status = status;
    StrandWebHandler eh = NULL;
    StrandWebHandler fallback_eh = NULL;
    for (int64_t i = 0; i < ctx->app->nerrors; i++) {
        if (ctx->app->errors[i].status == status) { eh = ctx->app->errors[i].handler; break; }
        if (ctx->app->errors[i].status == 0) fallback_eh = ctx->app->errors[i].handler;
    }
    if (!eh) eh = fallback_eh;
    if (eh) {
        ctx->sent = false;
        wb_free(&ctx->resp_body);
        eh(ctx);
        if (!ctx->sent) {
            strand_web_resp_text(ctx, fallback_msg ? fallback_msg : status_reason(status));
        }
    } else {
        strand_web_resp_text(ctx, fallback_msg ? fallback_msg : status_reason(status));
    }
}

static void dispatch_ctx(StrandWebCtx *ctx) {
    StrandWebApp *app = ctx->app;
    load_signed_session(ctx);

    /* 1. Before middleware */
    for (int64_t i = 0; i < app->nbefore; i++) {
        app->before_mw[i](ctx);
        if (ctx->aborted) {
            if (!ctx->sent) invoke_error_handler(ctx, ctx->status, ctx->abort_msg);
            goto run_after;
        }
        if (ctx->sent) goto run_after;
    }

    /* 2. OpenAPI spec / interactive docs */
    if (try_serve_docs(ctx)) goto run_after;

    /* 3. Static files */
    if (try_serve_static(ctx)) goto run_after;

    /* 4. Route match */
    {
        bool path_matched_other = false;
        WBuf allow = {0};
        for (int64_t i = 0; i < app->nroutes; i++) {
            if (match_route_pattern(app->routes[i].pattern, ctx->path, ctx->params)) {
                if (method_matches(app->routes[i].method, ctx->method)) {
                    app->routes[i].handler(ctx);
                    if (ctx->aborted) {
                        if (!ctx->sent) invoke_error_handler(ctx, ctx->status, ctx->abort_msg);
                    } else if (!ctx->sent) {
                        ctx->sent = true;
                    }
                    wb_free(&allow);
                    goto run_after;
                } else {
                    path_matched_other = true;
                    if (allow.len > 0) wb_str(&allow, ", ");
                    wb_str(&allow, app->routes[i].method);
                }
            }
        }
        if (path_matched_other) {
            strand_web_set_header(ctx, "Allow", allow.data ? allow.data : "GET");
            wb_free(&allow);
            invoke_error_handler(ctx, 405, "Method Not Allowed");
            goto run_after;
        }
        wb_free(&allow);
        invoke_error_handler(ctx, 404, "Not Found");
    }

run_after:
    flush_signed_session(ctx);
    for (int64_t i = 0; i < app->nafter; i++) {
        app->after_mw[i](ctx);
    }
}

static StrandWebCtx *ctx_create(StrandWebApp *app, const char *method, const char *target,
                                const char *raw_headers, const char *body, size_t body_len,
                                const char *remote_addr) {
    StrandWebCtx *ctx = (StrandWebCtx *)calloc(1, sizeof(StrandWebCtx));
    if (!ctx) return NULL;
    ctx->magic = STRAND_WEB_CTX_MAGIC;
    ctx->app = app;
    ctx->method = w_strdup(method ? method : "GET");
    ctx->remote_addr = w_strdup(remote_addr ? remote_addr : "127.0.0.1");
    ctx->status = 200;
    ctx->content_type = w_strdup("text/plain; charset=utf-8");

    const char *q = strchr(w_cstr(target), '?');
    if (q) {
        ctx->path = w_strndup(target, (size_t)(q - target));
        ctx->raw_query = w_strdup(q + 1);
    } else {
        ctx->path = w_strdup(target && target[0] ? target : "/");
        ctx->raw_query = w_strdup("");
    }

    ctx->body = (char *)malloc(body_len + 1);
    if (body && body_len > 0) memcpy(ctx->body, body, body_len);
    ctx->body[body_len] = '\0';
    ctx->body_len = body_len;

    ctx->params = strand_map_new();
    ctx->queries = strand_map_new();
    ctx->headers = strand_map_new();
    ctx->forms = strand_map_new();
    ctx->cookies = strand_map_new();
    ctx->session = strand_map_new();
    ctx->locals = strand_map_new();

    parse_urlencoded_into(ctx->raw_query, ctx->queries);

    /* Parse raw headers (one Header: Value per line) */
    const char *hp = w_cstr(raw_headers);
    while (*hp) {
        const char *nl = strchr(hp, '\n');
        const char *line_end = nl ? nl : hp + strlen(hp);
        if (line_end > hp && line_end[-1] == '\r') line_end--;
        const char *colon = NULL;
        for (const char *p = hp; p < line_end; p++) {
            if (*p == ':') { colon = p; break; }
        }
        if (colon && colon > hp) {
            char *k = trim_span(hp, colon);
            char *v = trim_span(colon + 1, line_end);
            for (char *c = k; *c; c++) *c = (char)tolower((unsigned char)*c);
            strand_map_set(ctx->headers, k, v);
            free(k); free(v);
        }
        if (!nl) break;
        hp = nl + 1;
    }

    parse_cookies_into(strand_map_get(ctx->headers, "cookie"), ctx->cookies);

    const char *ct = strand_map_get(ctx->headers, "content-type");
    if (ct && w_strncasecmp(ct, "application/x-www-form-urlencoded", 33) == 0) {
        parse_urlencoded_into(ctx->body, ctx->forms);
    } else if (ct && w_strncasecmp(ct, "multipart/form-data", 19) == 0) {
        parse_multipart_into(ct, ctx->body, ctx->body_len, ctx->forms);
    }
    return ctx;
}

static void ctx_destroy(StrandWebCtx *ctx) {
    if (!ctx) return;
    free(ctx->method);
    free(ctx->path);
    free(ctx->raw_query);
    free(ctx->body);
    free(ctx->remote_addr);
    strand_map_free(ctx->params);
    strand_map_free(ctx->queries);
    strand_map_free(ctx->headers);
    strand_map_free(ctx->forms);
    strand_map_free(ctx->cookies);
    strand_map_free(ctx->session);
    strand_map_free(ctx->locals);
    free(ctx->content_type);
    wb_free(&ctx->resp_body);
    for (int64_t i = 0; i < ctx->nresp_headers; i++) {
        free(ctx->resp_headers[i].key);
        free(ctx->resp_headers[i].val);
    }
    free(ctx->resp_headers);
    for (int64_t i = 0; i < ctx->nset_cookies; i++) free(ctx->set_cookies[i]);
    free(ctx->set_cookies);
    free(ctx->abort_msg);
    ctx->magic = 0;
    free(ctx);
}

/* ============================================================================
 * TCP HTTP/1.1 Connection Handling & Server Loop
 * ============================================================================ */

static void send_all(WebSock s, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        size_t chunk = len - sent;
        if (chunk > 65536) chunk = 65536;
#ifdef _WIN32
        int n = send(s, data + sent, (int)chunk, 0);
#else
        ssize_t n = send(s, data + sent, chunk, 0);
#endif
        if (n <= 0) break;
        sent += (size_t)n;
    }
}

static char *decode_chunked(const char *raw, size_t raw_len, size_t *out_len) {
    WBuf b = {0};
    const char *p = raw;
    const char *end = raw + raw_len;
    while (p < end) {
        const char *crlf = strstr(p, "\r\n");
        if (!crlf || crlf >= end) break;
        unsigned long sz = strtoul(p, NULL, 16);
        p = crlf + 2;
        if (sz == 0) break;
        if (p + sz > end) sz = (unsigned long)(end - p);
        wb_add(&b, p, sz);
        p += sz;
        if (p + 2 <= end && p[0] == '\r' && p[1] == '\n') p += 2;
    }
    if (out_len) *out_len = b.len;
    return b.data ? b.data : w_strdup("");
}

static void handle_client(StrandWebApp *app, WebSock client, const char *remote_ip) {
    /* Read headers + body cleanly */
    WBuf raw = {0};
    char tmp[4096];
    const char *hdr_end = NULL;
    size_t hdr_len = 0;
    size_t content_len = 0;
    bool chunked = false;
    bool parsed_hdr = false;

    for (;;) {
#ifdef _WIN32
        int got = recv(client, tmp, (int)sizeof(tmp), 0);
#else
        ssize_t got = recv(client, tmp, sizeof(tmp), 0);
#endif
        if (got <= 0) break;
        wb_add(&raw, tmp, (size_t)got);
        if (raw.len > 16u * 1024u * 1024u) break;
        if (!parsed_hdr && raw.data) {
            hdr_end = strstr(raw.data, "\r\n\r\n");
            if (hdr_end) {
                parsed_hdr = true;
                hdr_len = (size_t)(hdr_end - raw.data) + 4;
                /* Scan Content-Length / Transfer-Encoding */
                const char *p = raw.data;
                while (p < hdr_end) {
                    const char *nl = strchr(p, '\n');
                    if (!nl || nl > hdr_end) nl = hdr_end;
                    if (w_strncasecmp(p, "content-length:", 15) == 0) {
                        content_len = (size_t)strtoull(p + 15, NULL, 10);
                    } else if (w_strncasecmp(p, "transfer-encoding:", 18) == 0 && strstr(p, "chunked")) {
                        chunked = true;
                    }
                    p = nl + 1;
                }
            }
        }
        if (parsed_hdr) {
            if (chunked) {
                if (raw.len >= hdr_len && strstr(raw.data + hdr_len, "0\r\n\r\n")) break;
            } else {
                if (raw.len >= hdr_len + content_len) break;
            }
        }
    }

    if (!parsed_hdr || !raw.data) {
        wb_free(&raw);
        web_close_sock(client);
        return;
    }

    /* Parse request line: METHOD TARGET HTTP/1.1 */
    const char *line_end = strstr(raw.data, "\r\n");
    if (!line_end) { wb_free(&raw); web_close_sock(client); return; }
    char *req_line = w_strndup(raw.data, (size_t)(line_end - raw.data));
    char *sp1 = strchr(req_line, ' ');
    char *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;
    char *method = sp1 ? w_strndup(req_line, (size_t)(sp1 - req_line)) : w_strdup("GET");
    char *target = (sp1 && sp2) ? w_strndup(sp1 + 1, (size_t)(sp2 - (sp1 + 1)))
                                : (sp1 ? w_strdup(sp1 + 1) : w_strdup("/"));
    free(req_line);

    const char *hdr_start = line_end + 2;
    size_t hdr_block_len = (hdr_end >= hdr_start) ? (size_t)(hdr_end - hdr_start) : 0;
    char *hdr_block = w_strndup(hdr_start, hdr_block_len);

    size_t body_len = raw.len > hdr_len ? raw.len - hdr_len : 0;
    char *decoded_body = NULL;
    const char *body_ptr = raw.data + hdr_len;
    if (chunked) {
        decoded_body = decode_chunked(body_ptr, body_len, &body_len);
        body_ptr = decoded_body;
    } else if (content_len > 0 && body_len > content_len) {
        body_len = content_len;
    }

    StrandWebCtx *ctx = ctx_create(app, method, target, hdr_block, body_ptr, body_len, remote_ip);
    free(method);
    free(target);
    free(hdr_block);
    free(decoded_body);
    wb_free(&raw);

    if (ctx) {
        if (try_handle_ws_upgrade(app, ctx, client)) {
            ctx_destroy(ctx);
            return;
        }
        dispatch_ctx(ctx);

        WBuf resp = {0};
        char st_line[128];
        snprintf(st_line, sizeof(st_line), "HTTP/1.1 %lld %s\r\n",
                 (long long)ctx->status, status_reason(ctx->status));
        wb_str(&resp, st_line);
        wb_str(&resp, "Content-Type: ");
        wb_str(&resp, ctx->content_type ? ctx->content_type : "text/plain; charset=utf-8");
        wb_str(&resp, "\r\n");

        bool has_conn = false;
        for (int64_t i = 0; i < ctx->nresp_headers; i++) {
            if (w_strcasecmp(ctx->resp_headers[i].key, "content-type") == 0 ||
                w_strcasecmp(ctx->resp_headers[i].key, "content-length") == 0) continue;
            if (w_strcasecmp(ctx->resp_headers[i].key, "connection") == 0) has_conn = true;
            wb_str(&resp, ctx->resp_headers[i].key);
            wb_str(&resp, ": ");
            wb_str(&resp, ctx->resp_headers[i].val);
            wb_str(&resp, "\r\n");
        }
        for (int64_t i = 0; i < ctx->nset_cookies; i++) {
            wb_str(&resp, "Set-Cookie: ");
            wb_str(&resp, ctx->set_cookies[i]);
            wb_str(&resp, "\r\n");
        }
        char cl[64];
        snprintf(cl, sizeof(cl), "Content-Length: %zu\r\n", ctx->resp_body.len);
        wb_str(&resp, cl);
        if (!has_conn) wb_str(&resp, "Connection: close\r\n");
        wb_str(&resp, "\r\n");

        send_all(client, resp.data, resp.len);
        if (w_strcasecmp(ctx->method, "HEAD") != 0 && ctx->status != 204 && ctx->resp_body.len > 0) {
            send_all(client, ctx->resp_body.data, ctx->resp_body.len);
        }
        wb_free(&resp);
        ctx_destroy(ctx);
    }
    web_close_sock(client);
}

static bool bind_listener(StrandWebApp *app, const char *host, int64_t port) {
    w_net_init();
    if (port < 0 || port > 65535) return false;
    WebSock s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == WEB_INVALID_SOCK) return false;
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    if (!host || !host[0] || strcmp(host, "127.0.0.1") == 0 || w_strcasecmp(host, "localhost") == 0) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    } else if (strcmp(host, "0.0.0.0") == 0) {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    } else {
        if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        }
    }
    addr.sin_port = htons((unsigned short)port);
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(s, 64) != 0) {
        web_close_sock(s);
        return false;
    }
    struct sockaddr_in bound;
#ifdef _WIN32
    int blen = (int)sizeof(bound);
#else
    socklen_t blen = (socklen_t)sizeof(bound);
#endif
    if (getsockname(s, (struct sockaddr *)&bound, &blen) == 0) {
        app->bound_port = (int64_t)ntohs(bound.sin_port);
    } else {
        app->bound_port = port;
    }
    app->listen_sock = s;
    app->running = 1;
    return true;
}

static void serve_loop(StrandWebApp *app) {
    while (app->running && app->listen_sock != WEB_INVALID_SOCK) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(app->listen_sock, &rfds);
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 50000; /* 50 ms so app.stop() is responsive */
#ifdef _WIN32
        int ready = select(0, &rfds, NULL, NULL, &tv);
#else
        int ready = select(app->listen_sock + 1, &rfds, NULL, NULL, &tv);
#endif
        if (ready <= 0) continue;
        struct sockaddr_in peer;
#ifdef _WIN32
        int plen = (int)sizeof(peer);
#else
        socklen_t plen = (socklen_t)sizeof(peer);
#endif
        WebSock client = accept(app->listen_sock, (struct sockaddr *)&peer, &plen);
        if (client == WEB_INVALID_SOCK) continue;
        char ip[64] = "127.0.0.1";
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
        handle_client(app, client, ip);
    }
    if (app->listen_sock != WEB_INVALID_SOCK) {
        web_close_sock(app->listen_sock);
        app->listen_sock = WEB_INVALID_SOCK;
    }
}

#ifdef _WIN32
static DWORD WINAPI bg_server_thread(LPVOID arg) {
    serve_loop((StrandWebApp *)arg);
    return 0;
}
#else
static void *bg_server_thread(void *arg) {
    serve_loop((StrandWebApp *)arg);
    return NULL;
}
#endif

/* ============================================================================
 * Public App API
 * ============================================================================ */

void *strand_web_app(void) {
    StrandWebApp *app = (StrandWebApp *)calloc(1, sizeof(StrandWebApp));
    if (!app) return NULL;
    app->magic = STRAND_WEB_APP_MAGIC;
    app->listen_sock = WEB_INVALID_SOCK;
    app->template_dir = w_strdup("templates");
    app->secret = w_strdup("strand-default-secret");
    app->config = strand_map_new();
    app->api_title = w_strdup("Strand API");
    app->api_version = w_strdup("1.0.0");
    app->api_desc = w_strdup("Native HTTP/1.1 REST API built with Strand");
#ifdef _WIN32
    InitializeCriticalSection(&app->lock);
#else
    pthread_mutex_init(&app->lock, NULL);
#endif
    return app;
}

void strand_web_route(void *handle, const char *method, const char *pattern, StrandWebHandler handler) {
    StrandWebApp *app = as_app(handle);
    if (!app || !handler) return;
    app->routes = (WebRoute *)realloc(app->routes, (size_t)(app->nroutes + 1) * sizeof(WebRoute));
    WebRoute *r = &app->routes[app->nroutes++];
    memset(r, 0, sizeof(*r));
    r->method = w_strdup(method && method[0] ? method : "GET");
    r->pattern = w_strdup(pattern && pattern[0] ? pattern : "/");
    r->handler = handler;
}

void strand_web_use(void *handle, StrandWebHandler handler) {
    StrandWebApp *app = as_app(handle);
    if (!app || !handler) return;
    app->before_mw = (StrandWebHandler *)realloc(app->before_mw, (size_t)(app->nbefore + 1) * sizeof(StrandWebHandler));
    app->before_mw[app->nbefore++] = handler;
}

void strand_web_after(void *handle, StrandWebHandler handler) {
    StrandWebApp *app = as_app(handle);
    if (!app || !handler) return;
    app->after_mw = (StrandWebHandler *)realloc(app->after_mw, (size_t)(app->nafter + 1) * sizeof(StrandWebHandler));
    app->after_mw[app->nafter++] = handler;
}

void strand_web_on_error(void *handle, int64_t status, StrandWebHandler handler) {
    StrandWebApp *app = as_app(handle);
    if (!app || !handler) return;
    for (int64_t i = 0; i < app->nerrors; i++) {
        if (app->errors[i].status == status) {
            app->errors[i].handler = handler;
            return;
        }
    }
    app->errors = (WebErrorRoute *)realloc(app->errors, (size_t)(app->nerrors + 1) * sizeof(WebErrorRoute));
    app->errors[app->nerrors].status = status;
    app->errors[app->nerrors].handler = handler;
    app->nerrors++;
}

void strand_web_static(void *handle, const char *prefix, const char *dir) {
    StrandWebApp *app = as_app(handle);
    if (!app || !prefix || !dir) return;
    app->statics = (WebStaticMount *)realloc(app->statics, (size_t)(app->nstatics + 1) * sizeof(WebStaticMount));
    app->statics[app->nstatics].prefix = w_strdup(prefix);
    app->statics[app->nstatics].dir = w_strdup(dir);
    app->nstatics++;
}

void strand_web_templates(void *handle, const char *dir) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    free(app->template_dir);
    app->template_dir = w_strdup(dir && dir[0] ? dir : "templates");
}

void strand_web_secret(void *handle, const char *secret) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    free(app->secret);
    app->secret = w_strdup(secret ? secret : "");
}

void strand_web_set_config(void *handle, const char *key, const char *val) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    strand_map_set(app->config, key, val);
}

const char *strand_web_get_config(const void *handle, const char *key) {
    StrandWebApp *app = as_app(handle);
    return app ? strand_map_get(app->config, key) : "";
}

int64_t strand_web_listen_host(void *handle, const char *host, int64_t port) {
    StrandWebApp *app = as_app(handle);
    if (!app) return 0;
    if (!bind_listener(app, host, port)) return 0;
    serve_loop(app);
    return 1;
}

int64_t strand_web_listen(void *handle, int64_t port) {
    return strand_web_listen_host(handle, "127.0.0.1", port);
}

int64_t strand_web_start(void *handle, int64_t port) {
    StrandWebApp *app = as_app(handle);
    if (!app) return 0;
    if (!bind_listener(app, "127.0.0.1", port)) return 0;
#ifdef _WIN32
    app->thread_handle = CreateThread(NULL, 0, bg_server_thread, app, 0, NULL);
    if (!app->thread_handle) {
        app->running = 0;
        web_close_sock(app->listen_sock);
        app->listen_sock = WEB_INVALID_SOCK;
        return 0;
    }
#else
    if (pthread_create(&app->thread_handle, NULL, bg_server_thread, app) != 0) {
        app->running = 0;
        web_close_sock(app->listen_sock);
        app->listen_sock = WEB_INVALID_SOCK;
        return 0;
    }
    app->has_thread = true;
#endif
    return app->bound_port;
}

int64_t strand_web_port(const void *handle) {
    StrandWebApp *app = as_app(handle);
    return app ? app->bound_port : 0;
}

void strand_web_stop(void *handle) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    app->running = 0;
#ifdef _WIN32
    if (app->thread_handle) {
        WaitForSingleObject(app->thread_handle, 3000);
        CloseHandle(app->thread_handle);
        app->thread_handle = NULL;
    }
#else
    if (app->has_thread) {
        pthread_join(app->thread_handle, NULL);
        app->has_thread = false;
    }
#endif
    if (app->listen_sock != WEB_INVALID_SOCK) {
        web_close_sock(app->listen_sock);
        app->listen_sock = WEB_INVALID_SOCK;
    }
}

void *strand_web_dispatch(void *handle, const char *method, const char *target,
                          const char *headers, const char *body) {
    void *res = strand_map_new();
    StrandWebApp *app = as_app(handle);
    if (!app) return res;
    body = w_cstr(body);
    StrandWebCtx *ctx = ctx_create(app, method, target, headers, body, strlen(body), "127.0.0.1");
    if (!ctx) return res;
    dispatch_ctx(ctx);
    strand_map_set_i64(res, "status", ctx->status);
    strand_map_set(res, "content_type", ctx->content_type ? ctx->content_type : "");
    bool omit_body = (w_strcasecmp(ctx->method, "HEAD") == 0 || ctx->status == 204);
    strand_map_set(res, "body", (!omit_body && ctx->resp_body.data) ? ctx->resp_body.data : "");
    WBuf hb = {0};
    for (int64_t i = 0; i < ctx->nresp_headers; i++) {
        wb_str(&hb, ctx->resp_headers[i].key);
        wb_str(&hb, ": ");
        wb_str(&hb, ctx->resp_headers[i].val);
        wb_ch(&hb, '\n');
    }
    strand_map_set(res, "headers", hb.data ? hb.data : "");
    wb_free(&hb);
    WBuf cb = {0};
    for (int64_t i = 0; i < ctx->nset_cookies; i++) {
        if (i > 0) wb_ch(&cb, '\n');
        wb_str(&cb, ctx->set_cookies[i]);
    }
    strand_map_set(res, "set_cookie", cb.data ? cb.data : "");
    wb_free(&cb);
    ctx_destroy(ctx);
    return res;
}

void strand_web_free(void *handle) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    strand_web_stop(app);
    ws_close_all_and_join(app);
    strand_web_wait_tasks(app);
    for (int64_t i = 0; i < app->nroutes; i++) {
        free(app->routes[i].method);
        free(app->routes[i].pattern);
        free(app->routes[i].summary);
        free(app->routes[i].tag);
        free(app->routes[i].req_schema_json);
    }
    free(app->routes);
    for (int64_t i = 0; i < app->nws_routes; i++) {
        free(app->ws_routes[i].pattern);
    }
    free(app->ws_routes);
    for (int64_t i = 0; i < app->ntasks; i++) {
        WebTaskRec *t = app->tasks[i];
        if (t) {
            free(t->id); free(t->name); free(t->payload);
            free(t->status); free(t->result);
            t->magic = 0;
            free(t);
        }
    }
    free(app->tasks);
    free(app->active_ws);
    free(app->ws_threads);
    free(app->before_mw);
    free(app->after_mw);
    free(app->errors);
    for (int64_t i = 0; i < app->nstatics; i++) {
        free(app->statics[i].prefix);
        free(app->statics[i].dir);
    }
    free(app->statics);
    free(app->template_dir);
    free(app->secret);
    free(app->api_title);
    free(app->api_version);
    free(app->api_desc);
    free(app->openapi_path);
    free(app->docs_path);
    strand_map_free(app->config);
#ifdef _WIN32
    DeleteCriticalSection(&app->lock);
#else
    pthread_mutex_destroy(&app->lock);
#endif
    app->magic = 0;
    free(app);
}

/* ============================================================================
 * Public Context (Request / Response / Cookies / Session / Render) API
 * ============================================================================ */

const char *strand_web_method(const void *c) { StrandWebCtx *ctx = as_ctx(c); return ctx ? ctx->method : ""; }
const char *strand_web_path(const void *c) { StrandWebCtx *ctx = as_ctx(c); return ctx ? ctx->path : ""; }
const char *strand_web_raw_query(const void *c) { StrandWebCtx *ctx = as_ctx(c); return ctx ? ctx->raw_query : ""; }
const char *strand_web_body(const void *c) { StrandWebCtx *ctx = as_ctx(c); return ctx ? ctx->body : ""; }
const char *strand_web_remote(const void *c) { StrandWebCtx *ctx = as_ctx(c); return ctx ? ctx->remote_addr : ""; }

const char *strand_web_param(const void *c, const char *name) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? strand_map_get(ctx->params, name) : "";
}

const char *strand_web_query(const void *c, const char *name) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? strand_map_get(ctx->queries, name) : "";
}

const char *strand_web_query_or(const void *c, const char *name, const char *fallback) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? strand_map_get_or(ctx->queries, name, fallback) : w_cstr(fallback);
}

const char *strand_web_header(const void *c, const char *name) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx || !name) return "";
    char *lo = w_strdup(name);
    for (char *p = lo; *p; p++) *p = (char)tolower((unsigned char)*p);
    const char *v = strand_map_get(ctx->headers, lo);
    free(lo);
    return v;
}

const char *strand_web_form(const void *c, const char *name) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? strand_map_get(ctx->forms, name) : "";
}

void *strand_web_json_body(const void *c) {
    StrandWebCtx *ctx = as_ctx(c);
    return strand_map_parse_json(ctx ? ctx->body : "{}");
}

void *strand_web_json_list(const void *c) {
    StrandWebCtx *ctx = as_ctx(c);
    return strand_list_parse_json(ctx ? ctx->body : "[]");
}

const char *strand_web_cookie(const void *c, const char *name) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? strand_map_get(ctx->cookies, name) : "";
}

const char *strand_web_session_get(const void *c, const char *key) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? strand_map_get(ctx->session, key) : "";
}

void strand_web_session_set(void *c, const char *key, const char *val) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    strand_map_set(ctx->session, key, val);
    ctx->session_dirty = true;
    ctx->session_cleared = false;
}

void strand_web_session_del(void *c, const char *key) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    strand_map_del(ctx->session, key);
    ctx->session_dirty = true;
}

void strand_web_session_clear(void *c) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    strand_map_clear(ctx->session);
    ctx->session_dirty = false;
    ctx->session_cleared = true;
}

void strand_web_local_set(void *c, const char *key, const char *val) {
    StrandWebCtx *ctx = as_ctx(c);
    if (ctx) strand_map_set(ctx->locals, key, val);
}

const char *strand_web_local_get(const void *c, const char *key) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? strand_map_get(ctx->locals, key) : "";
}

const char *strand_web_ctx_config(const void *c, const char *key) {
    StrandWebCtx *ctx = as_ctx(c);
    return (ctx && ctx->app) ? strand_map_get(ctx->app->config, key) : "";
}

void strand_web_status(void *c, int64_t code) {
    StrandWebCtx *ctx = as_ctx(c);
    if (ctx && code >= 100 && code <= 599) ctx->status = code;
}

int64_t strand_web_get_status(const void *c) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? ctx->status : 200;
}

void strand_web_set_header(void *c, const char *key, const char *val) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx || !key || !key[0]) return;
    if (w_strcasecmp(key, "content-type") == 0) {
        free(ctx->content_type);
        ctx->content_type = w_strdup(val);
        return;
    }
    for (int64_t i = 0; i < ctx->nresp_headers; i++) {
        if (w_strcasecmp(ctx->resp_headers[i].key, key) == 0) {
            free(ctx->resp_headers[i].val);
            ctx->resp_headers[i].val = w_strdup(val);
            return;
        }
    }
    ctx->resp_headers = (WebHeader *)realloc(ctx->resp_headers, (size_t)(ctx->nresp_headers + 1) * sizeof(WebHeader));
    ctx->resp_headers[ctx->nresp_headers].key = w_strdup(key);
    ctx->resp_headers[ctx->nresp_headers].val = w_strdup(val);
    ctx->nresp_headers++;
}

void strand_web_set_cookie_opts(void *c, const char *name, const char *val,
                                int64_t max_age, bool http_only, const char *path) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx || !name || !name[0]) return;
    WBuf b = {0};
    wb_str(&b, name);
    wb_ch(&b, '=');
    wb_str(&b, w_cstr(val));
    wb_str(&b, "; Path=");
    wb_str(&b, (path && path[0]) ? path : "/");
    if (max_age >= 0) {
        char ma[48];
        snprintf(ma, sizeof(ma), "; Max-Age=%lld", (long long)max_age);
        wb_str(&b, ma);
    }
    if (http_only) wb_str(&b, "; HttpOnly");
    wb_str(&b, "; SameSite=Lax");
    ctx->set_cookies = (char **)realloc(ctx->set_cookies, (size_t)(ctx->nset_cookies + 1) * sizeof(char *));
    ctx->set_cookies[ctx->nset_cookies++] = b.data ? b.data : w_strdup("");
}

void strand_web_set_cookie(void *c, const char *name, const char *val) {
    strand_web_set_cookie_opts(c, name, val, -1, true, "/");
}

void strand_web_clear_cookie(void *c, const char *name) {
    strand_web_set_cookie_opts(c, name, "", 0, true, "/");
}

void strand_web_send(void *c, int64_t status, const char *content_type, const char *body) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    if (status >= 100 && status <= 599) ctx->status = status;
    if (content_type && content_type[0]) {
        free(ctx->content_type);
        ctx->content_type = w_strdup(content_type);
    }
    wb_free(&ctx->resp_body);
    body = w_cstr(body);
    wb_add(&ctx->resp_body, body, strlen(body));
    ctx->sent = true;
}

void strand_web_resp_text(void *c, const char *body) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    strand_web_send(ctx, ctx->status, "text/plain; charset=utf-8", body);
}

void strand_web_resp_html(void *c, const char *body) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    strand_web_send(ctx, ctx->status, "text/html; charset=utf-8", body);
}

void strand_web_resp_json(void *c, const char *json_text) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    strand_web_send(ctx, ctx->status, "application/json; charset=utf-8", json_text);
}

void strand_web_resp_json_map(void *c, const void *map) {
    char *j = strand_map_json(map);
    strand_web_resp_json(c, j ? j : "{}");
    strand_data_free(j);
}

void strand_web_resp_json_list(void *c, const void *list) {
    char *j = strand_list_json(list);
    strand_web_resp_json(c, j ? j : "[]");
    strand_data_free(j);
}

void strand_web_redirect(void *c, const char *location) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    ctx->status = 302;
    strand_web_set_header(ctx, "Location", w_cstr(location));
    strand_web_resp_text(ctx, "");
}

void strand_web_send_file(void *c, const char *path) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    size_t len = 0;
    char *data = read_file_raw(path, &len);
    if (!data) {
        strand_web_abort(ctx, 404, "File Not Found");
        return;
    }
    free(ctx->content_type);
    ctx->content_type = w_strdup(mime_for_path(path));
    wb_free(&ctx->resp_body);
    wb_add(&ctx->resp_body, data, len);
    free(data);
    ctx->sent = true;
}

void strand_web_render(void *c, const char *template_name, const void *data_map) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    WBuf full = {0};
    if (template_name && template_name[0] != '/' && !strchr(template_name, ':') &&
        ctx->app && ctx->app->template_dir && ctx->app->template_dir[0]) {
        wb_str(&full, ctx->app->template_dir);
        wb_ch(&full, '/');
    }
    wb_str(&full, w_cstr(template_name));
    char *html = strand_web_render_file(full.data ? full.data : "", data_map);
    wb_free(&full);
    strand_web_resp_html(ctx, html ? html : "");
    strand_data_free(html);
}

void strand_web_abort(void *c, int64_t status, const char *msg) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    ctx->status = (status >= 100 && status <= 599) ? status : 500;
    free(ctx->abort_msg);
    ctx->abort_msg = w_strdup(msg ? msg : status_reason(ctx->status));
    ctx->aborted = true;
}

/* ============================================================================
 * FastAPI-Style Extensions: DB Attachment, Validation, Auth & Typed Responses
 * ============================================================================ */

void strand_web_attach_db(void *handle, void *db) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    app_lock(app);
    app->attached_db = db;
    app_unlock(app);
}

void *strand_web_ctx_db(const void *c) {
    StrandWebCtx *ctx = as_ctx(c);
    return (ctx && ctx->app) ? ctx->app->attached_db : NULL;
}

bool strand_web_is_aborted(const void *c) {
    StrandWebCtx *ctx = as_ctx(c);
    return ctx ? ctx->aborted : true;
}

void strand_web_json_error(void *c, int64_t status, const char *detail) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    char *q = strand_json_quote(w_cstr(detail));
    WBuf b = {0};
    wb_str(&b, "{\"detail\":");
    wb_str(&b, q ? q : "\"error\"");
    wb_ch(&b, '}');
    strand_data_free(q);
    strand_web_send(ctx, status, "application/json; charset=utf-8", b.data ? b.data : "{\"detail\":\"error\"}");
    wb_free(&b);
}

void strand_web_resp_json_table(void *c, const void *table) {
    char *j = strand_api_table_json(table);
    strand_web_resp_json(c, j ? j : "[]");
    strand_data_free(j);
}

void strand_web_resp_json_row(void *c, const void *table, int64_t row_idx) {
    char *j = strand_api_row_json(table, row_idx);
    strand_web_resp_json(c, j ? j : "{}");
    strand_data_free(j);
}

void *strand_web_validate(void *c, const void *rules_map) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return strand_map_new();
    const char *raw = ctx->body ? ctx->body : "";
    while (*raw && isspace((unsigned char)*raw)) raw++;
    if (raw[0] != '\0' && raw[0] != '{') {
        strand_web_send(ctx, 422, "application/json; charset=utf-8",
                        "{\"detail\":[\"request body must be a JSON object\"]}");
        ctx->aborted = true;
        return strand_map_new();
    }
    void *data = strand_map_parse_json(raw[0] ? raw : "{}");
    void *errs = strand_api_validate(data, rules_map);
    if (strand_list_len(errs) > 0) {
        char *el = strand_list_json(errs);
        WBuf b = {0};
        wb_str(&b, "{\"detail\":");
        wb_str(&b, el ? el : "[]");
        wb_ch(&b, '}');
        strand_data_free(el);
        strand_web_send(ctx, 422, "application/json; charset=utf-8", b.data ? b.data : "{\"detail\":[]}");
        wb_free(&b);
        ctx->aborted = true;
    }
    strand_list_free(errs);
    return data;
}

char *strand_web_bearer(const void *c) {
    const char *h = strand_web_header(c, "authorization");
    return strand_auth_bearer(h);
}

void *strand_web_require_jwt(void *c, const char *secret) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return strand_map_new();
    char *tok = strand_web_bearer(ctx);
    if (!tok || !tok[0]) {
        strand_data_free(tok);
        strand_web_json_error(ctx, 401, "Missing bearer token");
        ctx->aborted = true;
        return strand_map_new();
    }
    const char *sec = (secret && secret[0]) ? secret : (ctx->app ? ctx->app->secret : "");
    void *claims = strand_auth_jwt_verify(tok, sec);
    strand_data_free(tok);
    if (strcmp(strand_map_get(claims, "_valid"), "1") != 0) {
        const char *err = strand_map_get(claims, "_error");
        WBuf msg = {0};
        wb_str(&msg, "Invalid token: ");
        wb_str(&msg, (err && err[0]) ? err : "unauthorized");
        strand_web_json_error(ctx, 401, msg.data ? msg.data : "Invalid token");
        wb_free(&msg);
        ctx->aborted = true;
        return claims;
    }
    /* Copy key identity/RBAC claims into request locals */
    if (strand_map_has(claims, "sub")) strand_map_set(ctx->locals, "sub", strand_map_get(claims, "sub"));
    if (strand_map_has(claims, "user")) strand_map_set(ctx->locals, "user", strand_map_get(claims, "user"));
    if (strand_map_has(claims, "role")) strand_map_set(ctx->locals, "role", strand_map_get(claims, "role"));
    if (strand_map_has(claims, "roles")) strand_map_set(ctx->locals, "roles", strand_map_get(claims, "roles"));
    return claims;
}

bool strand_web_require_role(void *c, const char *allowed_roles) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return false;
    const char *roles = strand_map_get(ctx->locals, "roles");
    if (!roles || !roles[0]) roles = strand_map_get(ctx->locals, "role");
    if (!strand_auth_has_any_role(roles, allowed_roles)) {
        strand_web_json_error(ctx, 403, "Insufficient permissions");
        ctx->aborted = true;
        return false;
    }
    return true;
}

/* ============================================================================
 * OpenAPI 3.0.3 Spec Generation & Offline Interactive API Docs UI
 * ============================================================================ */

void strand_web_api_info(void *handle, const char *title, const char *version, const char *desc) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    free(app->api_title); app->api_title = w_strdup(title && title[0] ? title : "Strand API");
    free(app->api_version); app->api_version = w_strdup(version && version[0] ? version : "1.0.0");
    free(app->api_desc); app->api_desc = w_strdup(desc ? desc : "");
}

void strand_web_doc_route(void *handle, const char *method, const char *pattern,
                          const char *summary, const char *tag, bool auth_required,
                          const void *req_rules_map) {
    StrandWebApp *app = as_app(handle);
    if (!app || !method || !pattern) return;
    char *schema = req_rules_map ? strand_api_schema_json(req_rules_map) : NULL;
    for (int64_t i = 0; i < app->nroutes; i++) {
        if (w_strcasecmp(app->routes[i].method, method) == 0 &&
            strcmp(app->routes[i].pattern, pattern) == 0) {
            free(app->routes[i].summary);
            app->routes[i].summary = w_strdup(summary ? summary : "");
            free(app->routes[i].tag);
            app->routes[i].tag = w_strdup(tag ? tag : "default");
            app->routes[i].auth_required = auth_required;
            free(app->routes[i].req_schema_json);
            app->routes[i].req_schema_json = schema ? w_strdup(schema) : NULL;
        }
    }
    strand_data_free(schema);
}

void strand_web_enable_docs(void *handle, const char *spec_path, const char *ui_path) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    free(app->openapi_path);
    free(app->docs_path);
    app->openapi_path = w_strdup((spec_path && spec_path[0]) ? spec_path : "/openapi.json");
    app->docs_path = w_strdup((ui_path && ui_path[0]) ? ui_path : "/docs");
}

static void wb_json_quote(WBuf *b, const char *s) {
    char *q = strand_json_quote(w_cstr(s));
    wb_str(b, q ? q : "\"\"");
    strand_data_free(q);
}

static char *pattern_to_openapi_path(const char *pattern) {
    WBuf out = {0};
    const char *p = w_cstr(pattern);
    if (*p != '/') wb_ch(&out, '/');
    while (*p) {
        if (*p == '/') {
            wb_ch(&out, '/');
            p++;
            continue;
        }
        const char *sl = strchr(p, '/');
        size_t len = sl ? (size_t)(sl - p) : strlen(p);
        if (len > 1 && (p[0] == ':' || p[0] == '*')) {
            wb_ch(&out, '{');
            wb_add(&out, p + 1, len - 1);
            wb_ch(&out, '}');
        } else if (len > 2 && p[0] == '<' && p[len - 1] == '>') {
            const char *colon = NULL;
            for (size_t i = 1; i + 1 < len; i++) {
                if (p[i] == ':') { colon = p + i; break; }
            }
            wb_ch(&out, '{');
            if (colon) wb_add(&out, colon + 1, (size_t)((p + len - 1) - (colon + 1)));
            else wb_add(&out, p + 1, len - 2);
            wb_ch(&out, '}');
        } else {
            wb_add(&out, p, len);
        }
        p = sl ? sl : p + len;
    }
    return out.data ? out.data : w_strdup("/");
}

static void append_path_params_json(WBuf *b, const char *pattern) {
    WBuf params = {0};
    int count = 0;
    const char *p = w_cstr(pattern);
    while (*p) {
        if (*p == '/') { p++; continue; }
        const char *sl = strchr(p, '/');
        size_t len = sl ? (size_t)(sl - p) : strlen(p);
        char name[128] = {0};
        const char *ptype = "string";
        bool is_param = false;
        if (len > 1 && (p[0] == ':' || p[0] == '*')) {
            size_t n = len - 1 < sizeof(name) - 1 ? len - 1 : sizeof(name) - 1;
            memcpy(name, p + 1, n);
            is_param = true;
        } else if (len > 2 && p[0] == '<' && p[len - 1] == '>') {
            const char *colon = NULL;
            for (size_t i = 1; i + 1 < len; i++) {
                if (p[i] == ':') { colon = p + i; break; }
            }
            if (colon) {
                size_t tlen = (size_t)(colon - (p + 1));
                if (tlen == 3 && w_strncasecmp(p + 1, "int", 3) == 0) ptype = "integer";
                else if (tlen == 5 && w_strncasecmp(p + 1, "float", 5) == 0) ptype = "number";
                size_t n = (size_t)((p + len - 1) - (colon + 1));
                if (n >= sizeof(name)) n = sizeof(name) - 1;
                memcpy(name, colon + 1, n);
            } else {
                size_t n = len - 2 < sizeof(name) - 1 ? len - 2 : sizeof(name) - 1;
                memcpy(name, p + 1, n);
            }
            is_param = true;
        }
        if (is_param && name[0]) {
            if (count > 0) wb_ch(&params, ',');
            wb_str(&params, "{\"name\":");
            wb_json_quote(&params, name);
            wb_str(&params, ",\"in\":\"path\",\"required\":true,\"schema\":{\"type\":\"");
            wb_str(&params, ptype);
            wb_str(&params, "\"}}");
            count++;
        }
        p = sl ? sl + 1 : p + len;
    }
    if (count > 0) {
        wb_str(b, ",\"parameters\":[");
        wb_str(b, params.data);
        wb_ch(b, ']');
    }
    wb_free(&params);
}

char *strand_web_openapi_json(const void *handle) {
    StrandWebApp *app = as_app(handle);
    if (!app) return w_text_dup("{}");

    WBuf b = {0};
    wb_str(&b, "{\"openapi\":\"3.0.3\",\"info\":{\"title\":");
    wb_json_quote(&b, app->api_title ? app->api_title : "Strand API");
    wb_str(&b, ",\"version\":");
    wb_json_quote(&b, app->api_version ? app->api_version : "1.0.0");
    wb_str(&b, ",\"description\":");
    wb_json_quote(&b, app->api_desc ? app->api_desc : "");
    wb_str(&b, "},\"paths\":{");

    /* Collect unique normalized paths */
    char **upaths = NULL;
    int64_t nupaths = 0;
    char **norm_for_route = (char **)calloc((size_t)(app->nroutes + 1), sizeof(char *));
    for (int64_t i = 0; i < app->nroutes; i++) {
        norm_for_route[i] = pattern_to_openapi_path(app->routes[i].pattern);
        bool seen = false;
        for (int64_t j = 0; j < nupaths; j++) {
            if (strcmp(upaths[j], norm_for_route[i]) == 0) { seen = true; break; }
        }
        if (!seen) {
            upaths = (char **)realloc(upaths, (size_t)(nupaths + 1) * sizeof(char *));
            upaths[nupaths++] = norm_for_route[i];
        }
    }

    for (int64_t pi = 0; pi < nupaths; pi++) {
        if (pi > 0) wb_ch(&b, ',');
        wb_json_quote(&b, upaths[pi]);
        wb_str(&b, ":{");
        int op_count = 0;
        for (int64_t ri = 0; ri < app->nroutes; ri++) {
            if (strcmp(norm_for_route[ri], upaths[pi]) != 0) continue;
            WebRoute *r = &app->routes[ri];
            char lmeth[32];
            size_t ml = strlen(r->method);
            if (ml >= sizeof(lmeth)) ml = sizeof(lmeth) - 1;
            for (size_t k = 0; k < ml; k++) lmeth[k] = (char)tolower((unsigned char)r->method[k]);
            lmeth[ml] = '\0';
            if (strcmp(lmeth, "any") == 0) snprintf(lmeth, sizeof(lmeth), "get");

            if (op_count > 0) wb_ch(&b, ',');
            op_count++;
            wb_json_quote(&b, lmeth);
            wb_str(&b, ":{\"summary\":");
            wb_json_quote(&b, (r->summary && r->summary[0]) ? r->summary : r->pattern);
            wb_str(&b, ",\"tags\":[");
            wb_json_quote(&b, (r->tag && r->tag[0]) ? r->tag : "api");
            wb_ch(&b, ']');
            append_path_params_json(&b, r->pattern);
            if (r->auth_required) {
                wb_str(&b, ",\"security\":[{\"bearerAuth\":[]}]");
            }
            if (r->req_schema_json && r->req_schema_json[0]) {
                wb_str(&b, ",\"requestBody\":{\"required\":true,\"content\":{\"application/json\":{\"schema\":");
                wb_str(&b, r->req_schema_json);
                wb_str(&b, "}}}");
            }
            wb_str(&b, ",\"responses\":{\"200\":{\"description\":\"Successful Response\"}");
            if (r->req_schema_json && r->req_schema_json[0]) {
                wb_str(&b, ",\"422\":{\"description\":\"Validation Error\"}");
            }
            if (r->auth_required) {
                wb_str(&b, ",\"401\":{\"description\":\"Unauthorized\"},\"403\":{\"description\":\"Forbidden\"}");
            }
            wb_str(&b, "}}");
        }
        wb_ch(&b, '}');
    }

    for (int64_t i = 0; i < app->nroutes; i++) free(norm_for_route[i]);
    free(norm_for_route);
    free(upaths);

    wb_str(&b, "},\"components\":{\"securitySchemes\":{\"bearerAuth\":{\"type\":\"http\",\"scheme\":\"bearer\",\"bearerFormat\":\"JWT\"}}}}");
    char *res = w_text_new(b.data ? b.data : "{}", (int64_t)b.len);
    wb_free(&b);
    return res;
}

static bool try_serve_docs(StrandWebCtx *ctx) {
    StrandWebApp *app = ctx->app;
    if (!app) return false;
    if (w_strcasecmp(ctx->method, "GET") != 0 && w_strcasecmp(ctx->method, "HEAD") != 0) return false;
    if (app->openapi_path && strcmp(ctx->path, app->openapi_path) == 0) {
        char *spec = strand_web_openapi_json(app);
        strand_web_send(ctx, 200, "application/json; charset=utf-8", spec ? spec : "{}");
        strand_data_free(spec);
        return true;
    }
    if (app->docs_path && strcmp(ctx->path, app->docs_path) == 0) {
        WBuf html = {0};
        wb_str(&html,
            "<!doctype html><html><head><meta charset='utf-8'><title>");
        html_escape_into(&html, app->api_title ? app->api_title : "Strand API");
        wb_str(&html,
            " - API Docs</title><style>"
            "body{font-family:system-ui,-apple-system,sans-serif;max-width:960px;margin:2rem auto;padding:0 1rem;background:#0f172a;color:#e2e8f0}"
            "h1{margin:0 0 .25rem;color:#38bdf8}.meta{color:#94a3b8;margin-bottom:1.5rem}"
            ".auth{display:flex;gap:.5rem;margin-bottom:1.5rem}input,textarea{background:#1e293b;color:#f8fafc;border:1px solid #334155;border-radius:6px;padding:.5rem;width:100%}"
            "button{background:#0284c7;color:#fff;border:0;border-radius:6px;padding:.5rem 1rem;cursor:pointer;font-weight:600}"
            ".op{background:#1e293b;border:1px solid #334155;border-radius:10px;padding:1rem;margin-bottom:1rem}"
            ".badge{display:inline-block;padding:.2rem .55rem;border-radius:4px;font-weight:700;font-size:.8rem;margin-right:.6rem;text-transform:uppercase}"
            ".get{background:#0369a1}.post{background:#15803d}.put{background:#b45309}.patch{background:#7e22ce}.delete{background:#b91c1c}"
            "pre{background:#020617;padding:.75rem;border-radius:6px;overflow:auto;font-size:.85rem}"
            "</style></head><body><h1>");
        html_escape_into(&html, app->api_title ? app->api_title : "Strand API");
        wb_str(&html, "</h1><div class='meta'>OpenAPI 3.0.3 &bull; Spec: <a style='color:#38bdf8' href='");
        html_escape_into(&html, app->openapi_path ? app->openapi_path : "/openapi.json");
        wb_str(&html, "'>");
        html_escape_into(&html, app->openapi_path ? app->openapi_path : "/openapi.json");
        wb_str(&html,
            "</a></div><div class='auth'><input id='tok' placeholder='Bearer JWT token (optional)'/></div>"
            "<div id='ops'>Loading OpenAPI spec...</div><script>"
            "fetch('");
        wb_str(&html, app->openapi_path ? app->openapi_path : "/openapi.json");
        wb_str(&html,
            "').then(r=>r.json()).then(spec=>{"
            "const root=document.getElementById('ops');root.innerHTML='';"
            "for(const [path,methods] of Object.entries(spec.paths||{})){"
            "for(const [m,op] of Object.entries(methods)){"
            "const d=document.createElement('div');d.className='op';"
            "const hasBody=!!op.requestBody;"
            "d.innerHTML=`<div><span class='badge ${m}'>${m}</span><b>${path}</b> &mdash; ${op.summary||''}${op.security?' &#128274;':''}</div>`"
            "+(hasBody?`<textarea rows='3' class='bd' placeholder='JSON body'>{}</textarea>`:'')"
            "+`<div style='margin-top:.5rem'><input class='url' value='${path}' style='width:70%'/> <button class='go'>Try</button></div><pre class='out'></pre>`;"
            "d.querySelector('.go').onclick=async()=>{"
            "const hdrs={};const t=document.getElementById('tok').value.trim();if(t)hdrs['Authorization']='Bearer '+t;"
            "const opts={method:m.toUpperCase(),headers:hdrs};"
            "const bd=d.querySelector('.bd');if(bd){hdrs['Content-Type']='application/json';opts.body=bd.value;}"
            "const res=await fetch(d.querySelector('.url').value,opts);"
            "d.querySelector('.out').textContent=res.status+' '+res.statusText+'\\n'+(await res.text());"
            "};root.appendChild(d);}}});</script></body></html>");
        strand_web_send(ctx, 200, "text/html; charset=utf-8", html.data ? html.data : "");
        wb_free(&html);
        return true;
    }
    return false;
}

/* ============================================================================
 * Background Tasks
 * ============================================================================ */

#ifdef _WIN32
static DWORD WINAPI bg_task_thread(LPVOID arg) {
#else
static void *bg_task_thread(void *arg) {
#endif
    WebTaskRec *t = (WebTaskRec *)arg;
    if (t && t->app) {
        app_lock(t->app);
        free(t->status);
        t->status = w_strdup("running");
        app_unlock(t->app);

        if (t->fn) t->fn(t);

        app_lock(t->app);
        free(t->status);
        t->status = w_strdup("done");
        app_unlock(t->app);
    }
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

char *strand_web_bg_run(void *handle, const char *name, StrandTaskHandler fn, const char *payload) {
    StrandWebApp *app = as_app(handle);
    if (!app || !fn) return w_text_dup("");

    WebTaskRec *t = (WebTaskRec *)calloc(1, sizeof(WebTaskRec));
    if (!t) return w_text_dup("");
    t->magic = STRAND_TASK_MAGIC;
    t->app = app;
    char *uid = strand_crypto_uuid();
    t->id = w_strdup(uid ? uid : "task");
    strand_data_free(uid);
    t->name = w_strdup(name && name[0] ? name : "task");
    t->payload = w_strdup(payload ? payload : "");
    t->status = w_strdup("queued");
    t->result = w_strdup("");
    t->fn = fn;

    app_lock(app);
    app->tasks = (WebTaskRec **)realloc(app->tasks, (size_t)(app->ntasks + 1) * sizeof(WebTaskRec *));
    app->tasks[app->ntasks++] = t;
    app_unlock(app);

#ifdef _WIN32
    t->th = CreateThread(NULL, 0, bg_task_thread, t, 0, NULL);
    if (!t->th) {
        bg_task_thread(t);
        t->joined = true;
    }
#else
    if (pthread_create(&t->th, NULL, bg_task_thread, t) == 0) {
        t->has_th = true;
    } else {
        bg_task_thread(t);
        t->joined = true;
    }
#endif
    return w_text_dup(t->id);
}

char *strand_web_ctx_bg(void *c, const char *name, StrandTaskHandler fn, const char *payload) {
    StrandWebCtx *ctx = as_ctx(c);
    return (ctx && ctx->app) ? strand_web_bg_run(ctx->app, name, fn, payload) : w_text_dup("");
}

char *strand_web_task_status(void *handle, const char *task_id) {
    StrandWebApp *app = as_app(handle);
    if (!app || !task_id) return w_text_dup("");
    app_lock(app);
    char *res = NULL;
    for (int64_t i = 0; i < app->ntasks; i++) {
        if (strcmp(app->tasks[i]->id, task_id) == 0) {
            res = w_text_dup(app->tasks[i]->status);
            break;
        }
    }
    app_unlock(app);
    return res ? res : w_text_dup("");
}

char *strand_web_task_result(void *handle, const char *task_id) {
    StrandWebApp *app = as_app(handle);
    if (!app || !task_id) return w_text_dup("");
    app_lock(app);
    char *res = NULL;
    for (int64_t i = 0; i < app->ntasks; i++) {
        if (strcmp(app->tasks[i]->id, task_id) == 0) {
            res = w_text_dup(app->tasks[i]->result);
            break;
        }
    }
    app_unlock(app);
    return res ? res : w_text_dup("");
}

void strand_web_wait_tasks(void *handle) {
    StrandWebApp *app = as_app(handle);
    if (!app) return;
    for (int64_t i = 0; ; i++) {
        app_lock(app);
        if (i >= app->ntasks) { app_unlock(app); break; }
        WebTaskRec *t = app->tasks[i];
        bool already = t->joined;
        t->joined = true;
#ifdef _WIN32
        HANDLE th = t->th;
        t->th = NULL;
#else
        pthread_t th = t->th;
        bool has_th = t->has_th;
        t->has_th = false;
#endif
        app_unlock(app);
        if (!already) {
#ifdef _WIN32
            if (th) { WaitForSingleObject(th, 15000); CloseHandle(th); }
#else
            if (has_th) pthread_join(th, NULL);
#endif
        }
    }
}

const char *strand_task_id(const void *p) { WebTaskRec *t = as_task(p); return t ? t->id : ""; }
const char *strand_task_name(const void *p) { WebTaskRec *t = as_task(p); return t ? t->name : ""; }
const char *strand_task_payload(const void *p) { WebTaskRec *t = as_task(p); return t ? t->payload : ""; }
void *strand_task_db(const void *p) { WebTaskRec *t = as_task(p); return (t && t->app) ? t->app->attached_db : NULL; }
const char *strand_task_config(const void *p, const char *key) {
    WebTaskRec *t = as_task(p);
    return (t && t->app) ? strand_map_get(t->app->config, key) : "";
}
void strand_task_set_result(void *p, const char *val) {
    WebTaskRec *t = as_task(p);
    if (!t || !t->app) return;
    app_lock(t->app);
    free(t->result);
    t->result = w_strdup(val ? val : "");
    app_unlock(t->app);
}

/* ============================================================================
 * Native RFC 6455 WebSockets (SHA-1 + Frame Codec + Server & Client + Rooms)
 * ============================================================================ */

static uint32_t sha1_rol(uint32_t v, int bits) { return (v << bits) | (v >> (32 - bits)); }

static void ws_sha1(const uint8_t *msg, size_t len, uint8_t out[20]) {
    uint32_t h0 = 0x67452301u, h1 = 0xEFCDAB89u, h2 = 0x98BADCFEu, h3 = 0x10325476u, h4 = 0xC3D2E1F0u;
    size_t bit_len = len * 8;
    size_t padded_len = ((len + 9 + 63) / 64) * 64;
    uint8_t *buf = (uint8_t *)calloc(padded_len, 1);
    if (!buf) return;
    if (len > 0) memcpy(buf, msg, len);
    buf[len] = 0x80;
    for (int i = 0; i < 8; i++) {
        buf[padded_len - 1 - i] = (uint8_t)((uint64_t)bit_len >> (i * 8));
    }
    for (size_t off = 0; off < padded_len; off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) {
            w[i] = ((uint32_t)buf[off + i * 4] << 24) | ((uint32_t)buf[off + i * 4 + 1] << 16) |
                   ((uint32_t)buf[off + i * 4 + 2] << 8) | ((uint32_t)buf[off + i * 4 + 3]);
        }
        for (int i = 16; i < 80; i++) w[i] = sha1_rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else             { f = b ^ c ^ d;            k = 0xCA62C1D6u; }
            uint32_t tmp = sha1_rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = sha1_rol(b, 30); b = a; a = tmp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }
    free(buf);
    uint32_t hs[5] = { h0, h1, h2, h3, h4 };
    for (int i = 0; i < 5; i++) {
        out[i * 4]     = (uint8_t)(hs[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(hs[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(hs[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(hs[i]);
    }
}

static char *ws_b64_bytes(const uint8_t *in, size_t len) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t olen = ((len + 2) / 3) * 4;
    char *out = (char *)malloc(olen + 1);
    if (!out) return NULL;
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)in[i] << 16) |
                     (i + 1 < len ? ((uint32_t)in[i + 1] << 8) : 0) |
                     (i + 2 < len ? (uint32_t)in[i + 2] : 0);
        out[j++] = tbl[(v >> 18) & 63];
        out[j++] = tbl[(v >> 12) & 63];
        out[j++] = (i + 1 < len) ? tbl[(v >> 6) & 63] : '=';
        out[j++] = (i + 2 < len) ? tbl[v & 63] : '=';
    }
    out[j] = '\0';
    return out;
}

static char *ws_compute_accept(const char *sec_key) {
    const char *guid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    WBuf b = {0};
    wb_str(&b, w_cstr(sec_key));
    wb_str(&b, guid);
    uint8_t digest[20];
    ws_sha1((const uint8_t *)(b.data ? b.data : ""), b.len, digest);
    wb_free(&b);
    return ws_b64_bytes(digest, 20);
}

static bool ws_recv_exact(WebSock s, uint8_t *dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        size_t chunk = n - got;
        if (chunk > 65536) chunk = 65536;
#ifdef _WIN32
        int r = recv(s, (char *)(dst + got), (int)chunk, 0);
#else
        ssize_t r = recv(s, (char *)(dst + got), chunk, 0);
#endif
        if (r <= 0) return false;
        got += (size_t)r;
    }
    return true;
}

static void ws_lock(StrandWsConn *ws) {
#ifdef _WIN32
    EnterCriticalSection(&ws->write_lock);
#else
    pthread_mutex_lock(&ws->write_lock);
#endif
}

static void ws_unlock(StrandWsConn *ws) {
#ifdef _WIN32
    LeaveCriticalSection(&ws->write_lock);
#else
    pthread_mutex_unlock(&ws->write_lock);
#endif
}

static bool ws_send_frame(StrandWsConn *ws, uint8_t opcode, const uint8_t *payload, size_t len) {
    if (!ws || !ws->open || ws->sock == WEB_INVALID_SOCK) return false;
    ws_lock(ws);
    uint8_t hdr[14];
    size_t hlen = 0;
    hdr[hlen++] = (uint8_t)(0x80u | (opcode & 0x0Fu));
    uint8_t mask_bit = ws->is_client ? 0x80u : 0x00u;
    if (len < 126) {
        hdr[hlen++] = (uint8_t)(mask_bit | len);
    } else if (len <= 0xFFFFu) {
        hdr[hlen++] = (uint8_t)(mask_bit | 126u);
        hdr[hlen++] = (uint8_t)((len >> 8) & 0xFFu);
        hdr[hlen++] = (uint8_t)(len & 0xFFu);
    } else {
        hdr[hlen++] = (uint8_t)(mask_bit | 127u);
        uint64_t l64 = (uint64_t)len;
        for (int i = 7; i >= 0; i--) hdr[hlen++] = (uint8_t)((l64 >> (i * 8)) & 0xFFu);
    }

    uint8_t mask[4] = { 0x37, 0xFA, 0x21, 0x3D };
    if (ws->is_client) {
        char *rhex = strand_crypto_random_hex(4);
        if (rhex && strlen(rhex) >= 8) {
            for (int i = 0; i < 4; i++) {
                char pair[3] = { rhex[i * 2], rhex[i * 2 + 1], '\0' };
                mask[i] = (uint8_t)strtoul(pair, NULL, 16);
            }
        }
        strand_data_free(rhex);
        memcpy(hdr + hlen, mask, 4);
        hlen += 4;
    }

    send_all(ws->sock, (const char *)hdr, hlen);
    if (len > 0 && payload) {
        if (ws->is_client) {
            uint8_t *masked = (uint8_t *)malloc(len);
            if (masked) {
                for (size_t i = 0; i < len; i++) masked[i] = (uint8_t)(payload[i] ^ mask[i & 3]);
                send_all(ws->sock, (const char *)masked, len);
                free(masked);
            }
        } else {
            send_all(ws->sock, (const char *)payload, len);
        }
    }
    ws_unlock(ws);
    return true;
}

static StrandWsConn *ws_conn_alloc(StrandWebApp *app, WebSock sock, bool is_client, const char *path) {
    StrandWsConn *ws = (StrandWsConn *)calloc(1, sizeof(StrandWsConn));
    if (!ws) return NULL;
    ws->magic = STRAND_WS_MAGIC;
    ws->app = app;
    ws->sock = sock;
    ws->is_client = is_client;
    ws->open = 1;
    ws->path = w_strdup(path ? path : "/");
    ws->params = strand_map_new();
    ws->queries = strand_map_new();
    ws->headers = strand_map_new();
    ws->room = w_strdup("");
#ifdef _WIN32
    InitializeCriticalSection(&ws->write_lock);
#else
    pthread_mutex_init(&ws->write_lock, NULL);
#endif
    return ws;
}

static void ws_conn_destroy(StrandWsConn *ws) {
    if (!ws) return;
    if (ws->sock != WEB_INVALID_SOCK) {
        web_close_sock(ws->sock);
        ws->sock = WEB_INVALID_SOCK;
    }
    ws->open = 0;
    free(ws->path);
    strand_map_free(ws->params);
    strand_map_free(ws->queries);
    strand_map_free(ws->headers);
    free(ws->room);
#ifdef _WIN32
    DeleteCriticalSection(&ws->write_lock);
#else
    pthread_mutex_destroy(&ws->write_lock);
#endif
    ws->magic = 0;
    free(ws);
}

typedef struct {
    StrandWebApp *app;
    StrandWsConn *ws;
    StrandWsHandler handler;
} WsThreadArg;

#ifdef _WIN32
static DWORD WINAPI ws_worker_thread(LPVOID arg) {
#else
static void *ws_worker_thread(void *arg) {
#endif
    WsThreadArg *ta = (WsThreadArg *)arg;
    if (ta && ta->ws) {
        if (ta->handler) ta->handler(ta->ws);
        strand_ws_close(ta->ws);
        /* Remove from active_ws list */
        if (ta->app) {
            app_lock(ta->app);
            for (int64_t i = 0; i < ta->app->nactive_ws; i++) {
                if (ta->app->active_ws[i] == ta->ws) {
                    ta->app->active_ws[i] = ta->app->active_ws[ta->app->nactive_ws - 1];
                    ta->app->nactive_ws--;
                    break;
                }
            }
            app_unlock(ta->app);
        }
        ws_conn_destroy(ta->ws);
    }
    free(ta);
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static void ws_close_all_and_join(StrandWebApp *app) {
    if (!app) return;
    app_lock(app);
    for (int64_t i = 0; i < app->nactive_ws; i++) {
        StrandWsConn *w = app->active_ws[i];
        if (w && w->sock != WEB_INVALID_SOCK) {
            w->open = 0;
#ifdef _WIN32
            shutdown(w->sock, SD_BOTH);
#else
            shutdown(w->sock, SHUT_RDWR);
#endif
        }
    }
    app_unlock(app);

    for (int64_t i = 0; i < app->nws_threads; i++) {
#ifdef _WIN32
        if (app->ws_threads[i]) {
            WaitForSingleObject(app->ws_threads[i], 5000);
            CloseHandle(app->ws_threads[i]);
            app->ws_threads[i] = NULL;
        }
#else
        pthread_join(app->ws_threads[i], NULL);
#endif
    }
    app->nws_threads = 0;
}

void strand_web_ws_route(void *handle, const char *pattern, StrandWsHandler handler) {
    StrandWebApp *app = as_app(handle);
    if (!app || !handler) return;
    app->ws_routes = (WebWsRoute *)realloc(app->ws_routes, (size_t)(app->nws_routes + 1) * sizeof(WebWsRoute));
    app->ws_routes[app->nws_routes].pattern = w_strdup(pattern && pattern[0] ? pattern : "/ws");
    app->ws_routes[app->nws_routes].handler = handler;
    app->nws_routes++;
}

static bool try_handle_ws_upgrade(StrandWebApp *app, StrandWebCtx *ctx, WebSock client) {
    if (!app || !ctx || app->nws_routes == 0) return false;
    if (w_strcasecmp(ctx->method, "GET") != 0) return false;
    const char *upg = strand_web_header(ctx, "upgrade");
    const char *key = strand_web_header(ctx, "sec-websocket-key");
    if (!upg || w_strcasecmp(upg, "websocket") != 0 || !key || !key[0]) return false;

    StrandWsHandler matched_fn = NULL;
    for (int64_t i = 0; i < app->nws_routes; i++) {
        if (match_route_pattern(app->ws_routes[i].pattern, ctx->path, ctx->params)) {
            matched_fn = app->ws_routes[i].handler;
            break;
        }
    }
    if (!matched_fn) return false;

    char *accept = ws_compute_accept(key);
    WBuf resp = {0};
    wb_str(&resp, "HTTP/1.1 101 Switching Protocols\r\n");
    wb_str(&resp, "Upgrade: websocket\r\n");
    wb_str(&resp, "Connection: Upgrade\r\n");
    wb_str(&resp, "Sec-WebSocket-Accept: ");
    wb_str(&resp, accept ? accept : "");
    wb_str(&resp, "\r\n\r\n");
    send_all(client, resp.data, resp.len);
    wb_free(&resp);
    free(accept);

    StrandWsConn *ws = ws_conn_alloc(app, client, false, ctx->path);
    if (!ws) { web_close_sock(client); return true; }

    /* Copy params, queries, headers into WS connection */
    void *pk = strand_map_keys(ctx->params);
    for (int64_t i = 0; i < strand_list_len(pk); i++) {
        const char *k = strand_list_get(pk, i);
        strand_map_set(ws->params, k, strand_map_get(ctx->params, k));
    }
    strand_list_free(pk);

    void *qk = strand_map_keys(ctx->queries);
    for (int64_t i = 0; i < strand_list_len(qk); i++) {
        const char *k = strand_list_get(qk, i);
        strand_map_set(ws->queries, k, strand_map_get(ctx->queries, k));
    }
    strand_list_free(qk);

    void *hk = strand_map_keys(ctx->headers);
    for (int64_t i = 0; i < strand_list_len(hk); i++) {
        const char *k = strand_list_get(hk, i);
        strand_map_set(ws->headers, k, strand_map_get(ctx->headers, k));
    }
    strand_list_free(hk);

    app_lock(app);
    app->active_ws = (StrandWsConn **)realloc(app->active_ws, (size_t)(app->nactive_ws + 1) * sizeof(StrandWsConn *));
    app->active_ws[app->nactive_ws++] = ws;
    app_unlock(app);

    WsThreadArg *ta = (WsThreadArg *)malloc(sizeof(WsThreadArg));
    ta->app = app;
    ta->ws = ws;
    ta->handler = matched_fn;

#ifdef _WIN32
    HANDLE th = CreateThread(NULL, 0, ws_worker_thread, ta, 0, NULL);
    if (th) {
        app_lock(app);
        app->ws_threads = (HANDLE *)realloc(app->ws_threads, (size_t)(app->nws_threads + 1) * sizeof(HANDLE));
        app->ws_threads[app->nws_threads++] = th;
        app_unlock(app);
    } else {
        ws_worker_thread(ta);
    }
#else
    pthread_t th;
    if (pthread_create(&th, NULL, ws_worker_thread, ta) == 0) {
        app_lock(app);
        app->ws_threads = (pthread_t *)realloc(app->ws_threads, (size_t)(app->nws_threads + 1) * sizeof(pthread_t));
        app->ws_threads[app->nws_threads++] = th;
        app_unlock(app);
    } else {
        ws_worker_thread(ta);
    }
#endif
    return true;
}

/* Pure-C11 RFC 6455 WebSocket Client */
void *strand_ws_connect(const char *url) {
    w_net_init();
    url = w_cstr(url);
    const char *p = url;
    if (w_strncasecmp(p, "ws://", 5) == 0) p += 5;
    else if (w_strncasecmp(p, "http://", 7) == 0) p += 7;

    const char *slash = strchr(p, '/');
    const char *hostport_end = slash ? slash : p + strlen(p);
    const char *path = slash ? slash : "/";

    const char *colon = NULL;
    for (const char *c = p; c < hostport_end; c++) {
        if (*c == ':') { colon = c; break; }
    }
    char host[256] = "127.0.0.1";
    int port = 80;
    if (colon) {
        size_t hl = (size_t)(colon - p);
        if (hl >= sizeof(host)) hl = sizeof(host) - 1;
        memcpy(host, p, hl); host[hl] = '\0';
        port = atoi(colon + 1);
    } else {
        size_t hl = (size_t)(hostport_end - p);
        if (hl > 0) {
            if (hl >= sizeof(host)) hl = sizeof(host) - 1;
            memcpy(host, p, hl); host[hl] = '\0';
        }
    }

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        StrandWsConn *bad = ws_conn_alloc(NULL, WEB_INVALID_SOCK, true, path);
        if (bad) bad->open = 0;
        return bad;
    }

    WebSock sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock == WEB_INVALID_SOCK || connect(sock, res->ai_addr, (int)res->ai_addrlen) != 0) {
        if (sock != WEB_INVALID_SOCK) web_close_sock(sock);
        freeaddrinfo(res);
        StrandWsConn *bad = ws_conn_alloc(NULL, WEB_INVALID_SOCK, true, path);
        if (bad) bad->open = 0;
        return bad;
    }
    freeaddrinfo(res);

    /* Generate 16-byte nonce -> Base64 Sec-WebSocket-Key */
    uint8_t nonce[16];
    char *rhex = strand_crypto_random_hex(16);
    for (int i = 0; i < 16; i++) {
        if (rhex && strlen(rhex) >= 32) {
            char pair[3] = { rhex[i * 2], rhex[i * 2 + 1], '\0' };
            nonce[i] = (uint8_t)strtoul(pair, NULL, 16);
        } else {
            nonce[i] = (uint8_t)(i * 17 + 3);
        }
    }
    strand_data_free(rhex);
    char *sec_key = ws_b64_bytes(nonce, 16);
    char *expected_accept = ws_compute_accept(sec_key);

    WBuf req = {0};
    wb_str(&req, "GET ");
    wb_str(&req, path);
    wb_str(&req, " HTTP/1.1\r\nHost: ");
    wb_str(&req, host);
    wb_ch(&req, ':');
    wb_str(&req, port_str);
    wb_str(&req, "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ");
    wb_str(&req, sec_key ? sec_key : "");
    wb_str(&req, "\r\nSec-WebSocket-Version: 13\r\n\r\n");
    send_all(sock, req.data, req.len);
    wb_free(&req);
    free(sec_key);

    /* Read HTTP 101 response headers byte-by-byte so we don't over-read WS frame bytes */
    WBuf hdr = {0};
    char ch;
    bool ok_hdr = false;
    while (hdr.len < 8192) {
#ifdef _WIN32
        int got = recv(sock, &ch, 1, 0);
#else
        ssize_t got = recv(sock, &ch, 1, 0);
#endif
        if (got <= 0) break;
        wb_ch(&hdr, ch);
        if (hdr.len >= 4 && memcmp(hdr.data + hdr.len - 4, "\r\n\r\n", 4) == 0) {
            ok_hdr = true;
            break;
        }
    }

    bool handshake_ok = false;
    if (ok_hdr && hdr.data && strstr(hdr.data, " 101 ") != NULL &&
        expected_accept && strstr(hdr.data, expected_accept) != NULL) {
        handshake_ok = true;
    }
    wb_free(&hdr);
    free(expected_accept);

    if (!handshake_ok) {
        web_close_sock(sock);
        StrandWsConn *bad = ws_conn_alloc(NULL, WEB_INVALID_SOCK, true, path);
        if (bad) bad->open = 0;
        return bad;
    }
    return ws_conn_alloc(NULL, sock, true, path);
}

bool strand_ws_send(void *p, const char *msg) {
    StrandWsConn *ws = as_ws(p);
    if (!ws || !ws->open) return false;
    msg = w_cstr(msg);
    return ws_send_frame(ws, 0x1, (const uint8_t *)msg, strlen(msg));
}

char *strand_ws_recv(void *p) {
    StrandWsConn *ws = as_ws(p);
    if (!ws || !ws->open || ws->sock == WEB_INVALID_SOCK) return w_text_dup("");

    for (;;) {
        uint8_t h[2];
        if (!ws_recv_exact(ws->sock, h, 2)) {
            ws->open = 0;
            return w_text_dup("");
        }
        uint8_t opcode = (uint8_t)(h[0] & 0x0Fu);
        bool masked = (h[1] & 0x80u) != 0;
        uint64_t plen = (uint64_t)(h[1] & 0x7Fu);
        if (plen == 126) {
            uint8_t ext[2];
            if (!ws_recv_exact(ws->sock, ext, 2)) { ws->open = 0; return w_text_dup(""); }
            plen = ((uint64_t)ext[0] << 8) | (uint64_t)ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (!ws_recv_exact(ws->sock, ext, 8)) { ws->open = 0; return w_text_dup(""); }
            plen = 0;
            for (int i = 0; i < 8; i++) plen = (plen << 8) | (uint64_t)ext[i];
        }
        if (plen > 16u * 1024u * 1024u) {
            ws->open = 0;
            return w_text_dup("");
        }
        uint8_t mask[4] = {0};
        if (masked && !ws_recv_exact(ws->sock, mask, 4)) {
            ws->open = 0;
            return w_text_dup("");
        }
        uint8_t *buf = (uint8_t *)malloc((size_t)plen + 1);
        if (!buf) { ws->open = 0; return w_text_dup(""); }
        if (plen > 0 && !ws_recv_exact(ws->sock, buf, (size_t)plen)) {
            free(buf);
            ws->open = 0;
            return w_text_dup("");
        }
        if (masked) {
            for (uint64_t i = 0; i < plen; i++) buf[i] = (uint8_t)(buf[i] ^ mask[i & 3]);
        }
        buf[plen] = '\0';

        if (opcode == 0x9) { /* PING -> PONG */
            ws_send_frame(ws, 0xA, buf, (size_t)plen);
            free(buf);
            continue;
        }
        if (opcode == 0xA) { /* PONG */
            free(buf);
            continue;
        }
        if (opcode == 0x8) { /* CLOSE */
            free(buf);
            if (ws->open) {
                ws_send_frame(ws, 0x8, NULL, 0);
                ws->open = 0;
            }
            return w_text_dup("");
        }
        char *res = w_text_new((const char *)buf, (int64_t)plen);
        free(buf);
        return res;
    }
}

bool strand_ws_is_open(const void *p) { StrandWsConn *ws = as_ws(p); return ws ? (ws->open != 0) : false; }
const char *strand_ws_path(const void *p) { StrandWsConn *ws = as_ws(p); return ws ? ws->path : ""; }
const char *strand_ws_param(const void *p, const char *name) { StrandWsConn *ws = as_ws(p); return ws ? strand_map_get(ws->params, name) : ""; }
const char *strand_ws_query(const void *p, const char *name) { StrandWsConn *ws = as_ws(p); return ws ? strand_map_get(ws->queries, name) : ""; }
const char *strand_ws_header(const void *p, const char *name) {
    StrandWsConn *ws = as_ws(p);
    if (!ws || !name) return "";
    char *lo = w_strdup(name);
    for (char *c = lo; *c; c++) *c = (char)tolower((unsigned char)*c);
    const char *v = strand_map_get(ws->headers, lo);
    free(lo);
    return v;
}
void *strand_ws_db(const void *p) { StrandWsConn *ws = as_ws(p); return (ws && ws->app) ? ws->app->attached_db : NULL; }
const char *strand_ws_config(const void *p, const char *key) {
    StrandWsConn *ws = as_ws(p);
    return (ws && ws->app) ? strand_map_get(ws->app->config, key) : "";
}

void strand_ws_join(void *p, const char *room) {
    StrandWsConn *ws = as_ws(p);
    if (!ws) return;
    if (ws->app) app_lock(ws->app);
    free(ws->room);
    ws->room = w_strdup(room ? room : "");
    if (ws->app) app_unlock(ws->app);
}

int64_t strand_ws_broadcast(void *p, const char *room, const char *msg) {
    StrandWsConn *ws = as_ws(p);
    if (!ws || !ws->app) return 0;
    room = w_cstr(room);
    int64_t count = 0;
    app_lock(ws->app);
    for (int64_t i = 0; i < ws->app->nactive_ws; i++) {
        StrandWsConn *peer = ws->app->active_ws[i];
        if (!peer || !peer->open) continue;
        if (!room[0] || strcmp(peer->room, room) == 0) {
            if (ws_send_frame(peer, 0x1, (const uint8_t *)w_cstr(msg), strlen(w_cstr(msg)))) {
                count++;
            }
        }
    }
    app_unlock(ws->app);
    return count;
}

void strand_ws_close(void *p) {
    StrandWsConn *ws = as_ws(p);
    if (!ws) return;
    if (ws->open && ws->sock != WEB_INVALID_SOCK) {
        ws_send_frame(ws, 0x8, NULL, 0);
        ws->open = 0;
#ifdef _WIN32
        shutdown(ws->sock, SD_BOTH);
#else
        shutdown(ws->sock, SHUT_RDWR);
#endif
    }
}

void strand_ws_free(void *p) {
    StrandWsConn *ws = as_ws(p);
    if (!ws) return;
    strand_ws_close(ws);
    if (ws->is_client) {
        ws_conn_destroy(ws);
    }
}

void strand_web_send_chart_png(void *c, const void *chart) {
    StrandWebCtx *ctx = as_ctx(c);
    if (!ctx) return;
    size_t len = 0;
    uint8_t *png = strand_viz_chart_png_bytes(chart, &len);
    if (!png || len == 0) {
        free(png);
        strand_web_abort(ctx, 500, "Failed to render PNG chart");
        return;
    }
    ctx->status = 200;
    free(ctx->content_type);
    ctx->content_type = w_strdup("image/png");
    wb_free(&ctx->resp_body);
    wb_add(&ctx->resp_body, (const char *)png, len);
    free(png);
    ctx->sent = true;
}
