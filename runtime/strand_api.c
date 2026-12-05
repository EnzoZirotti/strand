#include "strand_rt.h"

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ============================================================================
 * Helpers & Dynamic Buffer
 * ============================================================================ */

static const char *a_cstr(const char *s) { return s ? s : ""; }

static int a_strcasecmp(const char *a, const char *b) {
    a = a_cstr(a); b = a_cstr(b);
    while (*a && *b) {
        int ca = tolower((unsigned char)*a++);
        int cb = tolower((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int a_strncasecmp(const char *a, const char *b, size_t n) {
    a = a_cstr(a); b = a_cstr(b);
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        int da = tolower(ca), db = tolower(cb);
        if (da != db) return da - db;
        if (!ca) return 0;
    }
    return 0;
}

static char *a_text_new(const char *s, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (s && len > 0) memcpy(out, s, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

static char *a_text_dup(const char *s) {
    s = a_cstr(s);
    return a_text_new(s, (int64_t)strlen(s));
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} ABuf;

static bool ab_grow(ABuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return true;
    size_t cap = b->cap ? b->cap * 2 : 256;
    while (cap < b->len + extra + 1) cap *= 2;
    char *p = (char *)realloc(b->data, cap);
    if (!p) return false;
    b->data = p;
    b->cap = cap;
    return true;
}

static void ab_add(ABuf *b, const char *s, size_t n) {
    if (!s || n == 0) return;
    if (!ab_grow(b, n)) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void ab_str(ABuf *b, const char *s) {
    if (s) ab_add(b, s, strlen(s));
}

static void ab_ch(ABuf *b, char c) {
    if (!ab_grow(b, 1)) return;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

static void ab_free(ABuf *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static void ab_json_str(ABuf *b, const char *s) {
    char *q = strand_json_quote(a_cstr(s));
    if (q) {
        ab_str(b, q);
        strand_data_free(q);
    } else {
        ab_str(b, "\"\"");
    }
}

static bool is_strict_int(const char *s, int64_t *out) {
    if (!s || !s[0]) return false;
    const char *p = s;
    if (*p == '-') p++;
    if (!isdigit((unsigned char)*p)) return false;
    /* Reject leading zeros like "007" when checking auto-typed JSON (handled by callers) */
    while (*p) {
        if (!isdigit((unsigned char)*p)) return false;
        p++;
    }
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (!end || *end != '\0') return false;
    if (out) *out = (int64_t)v;
    return true;
}

static bool is_strict_float(const char *s, double *out) {
    if (!s || !s[0]) return false;
    const char *p = s;
    if (*p == '-' || *p == '+') p++;
    int digs = 0, dots = 0;
    while (*p && *p != 'e' && *p != 'E') {
        if (isdigit((unsigned char)*p)) digs++;
        else if (*p == '.' && dots == 0) dots++;
        else return false;
        p++;
    }
    if (digs == 0) return false;
    if (*p == 'e' || *p == 'E') {
        p++;
        if (*p == '+' || *p == '-') p++;
        int edigs = 0;
        while (*p) {
            if (!isdigit((unsigned char)*p)) return false;
            edigs++;
            p++;
        }
        if (edigs == 0) return false;
    }
    char *end = NULL;
    double v = strtod(s, &end);
    if (!end || *end != '\0' || !isfinite(v)) return false;
    if (out) *out = v;
    return true;
}

static bool is_valid_bool(const char *s, bool *out) {
    if (!s || !s[0]) return false;
    if (a_strcasecmp(s, "true") == 0 || strcmp(s, "1") == 0) {
        if (out) *out = true;
        return true;
    }
    if (a_strcasecmp(s, "false") == 0 || strcmp(s, "0") == 0) {
        if (out) *out = false;
        return true;
    }
    return false;
}

static bool is_valid_email(const char *s) {
    if (!s || !s[0]) return false;
    const char *at = strchr(s, '@');
    if (!at || at == s || strchr(at + 1, '@')) return false;
    for (const char *p = s; *p; p++) {
        if (isspace((unsigned char)*p)) return false;
    }
    const char *dom = at + 1;
    const char *dot = strchr(dom, '.');
    if (!dot || dot == dom || !dot[1]) return false;
    if (dom[strlen(dom) - 1] == '.') return false;
    return true;
}

static bool is_valid_uuid(const char *s) {
    if (!s || strlen(s) != 36) return false;
    for (int i = 0; i < 36; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return false;
        } else {
            if (!isxdigit((unsigned char)s[i])) return false;
        }
    }
    return true;
}

static bool is_valid_url(const char *s) {
    if (!s) return false;
    if (a_strncasecmp(s, "http://", 7) == 0 && s[7] != '\0') return true;
    if (a_strncasecmp(s, "https://", 8) == 0 && s[8] != '\0') return true;
    return false;
}

static bool is_json_array_str(const char *s) {
    if (!s) return false;
    while (*s && isspace((unsigned char)*s)) s++;
    if (*s != '[') return false;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    return len >= 2 && s[len - 1] == ']';
}

static bool is_json_object_str(const char *s) {
    if (!s) return false;
    while (*s && isspace((unsigned char)*s)) s++;
    if (*s != '{') return false;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    return len >= 2 && s[len - 1] == '}';
}

static void ab_smart_json_val(ABuf *b, const char *val) {
    val = a_cstr(val);
    if (strcmp(val, "true") == 0 || strcmp(val, "false") == 0) {
        ab_str(b, val);
        return;
    }
    if (is_json_array_str(val) || is_json_object_str(val)) {
        ab_str(b, val);
        return;
    }
    /* Avoid turning leading-zero identifiers like "007" into numbers */
    bool lead_zero = (val[0] == '0' && isdigit((unsigned char)val[1])) ||
                     (val[0] == '-' && val[1] == '0' && isdigit((unsigned char)val[2]));
    int64_t iv = 0;
    double dv = 0.0;
    if (!lead_zero && is_strict_int(val, &iv)) {
        ab_str(b, val);
        return;
    }
    if (!lead_zero && strchr(val, '.') && is_strict_float(val, &dv)) {
        ab_str(b, val);
        return;
    }
    ab_json_str(b, val);
}

/* ============================================================================
 * Auth: Password Hashing (PBKDF2-HMAC-SHA256)
 * Format: pbkdf2_sha256$<iterations>$<salt_hex>$<hash_hex>
 * ============================================================================ */

char *strand_auth_hash_password_iters(const char *password, int64_t iterations) {
    password = a_cstr(password);
    if (iterations < 1000) iterations = 1000;
    if (iterations > 2000000) iterations = 2000000;
    char *salt = strand_crypto_random_hex(16);
    char *hash = strand_crypto_pbkdf2(password, salt ? salt : "", iterations);
    ABuf out = {0};
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "pbkdf2_sha256$%lld$", (long long)iterations);
    ab_str(&out, hdr);
    ab_str(&out, salt ? salt : "");
    ab_ch(&out, '$');
    ab_str(&out, hash ? hash : "");
    strand_data_free(salt);
    strand_data_free(hash);
    char *res = a_text_new(out.data ? out.data : "", (int64_t)out.len);
    ab_free(&out);
    return res;
}

char *strand_auth_hash_password(const char *password) {
    return strand_auth_hash_password_iters(password, 60000);
}

bool strand_auth_verify_password(const char *password, const char *encoded) {
    if (!password || !encoded) return false;
    if (strncmp(encoded, "pbkdf2_sha256$", 14) != 0) return false;
    const char *p1 = encoded + 14;
    const char *d1 = strchr(p1, '$');
    if (!d1 || d1 == p1) return false;
    const char *p2 = d1 + 1;
    const char *d2 = strchr(p2, '$');
    if (!d2 || d2 == p2) return false;
    const char *stored_hash = d2 + 1;
    if (!stored_hash[0]) return false;

    char ibuf[32];
    size_t ilen = (size_t)(d1 - p1);
    if (ilen >= sizeof(ibuf)) return false;
    memcpy(ibuf, p1, ilen);
    ibuf[ilen] = '\0';
    int64_t iters = 0;
    if (!is_strict_int(ibuf, &iters) || iters < 1 || iters > 2000000) return false;

    size_t slen = (size_t)(d2 - p2);
    char *salt = (char *)malloc(slen + 1);
    if (!salt) return false;
    memcpy(salt, p2, slen);
    salt[slen] = '\0';

    char *computed = strand_crypto_pbkdf2(password, salt, iters);
    free(salt);
    bool ok = computed ? strand_crypto_eq(computed, stored_hash) : false;
    strand_data_free(computed);
    return ok;
}

/* ============================================================================
 * Auth: JWT (RFC 7519 HS256)
 * ============================================================================ */

char *strand_auth_jwt_sign(const void *claims_map, const char *secret, int64_t ttl_seconds) {
    secret = a_cstr(secret);
    const char *hdr_json = "{\"alg\":\"HS256\",\"typ\":\"JWT\"}";
    char *hdr_b64 = strand_crypto_b64url_enc(hdr_json);

    int64_t now = (int64_t)time(NULL);
    bool has_iat = claims_map ? strand_map_has(claims_map, "iat") : false;
    bool has_exp = claims_map ? strand_map_has(claims_map, "exp") : false;

    ABuf pay = {0};
    ab_ch(&pay, '{');
    bool first = true;
    if (claims_map) {
        void *keys = strand_map_keys(claims_map);
        int64_t n = strand_list_len(keys);
        for (int64_t i = 0; i < n; i++) {
            const char *k = strand_list_get(keys, i);
            const char *v = strand_map_get(claims_map, k);
            if (!first) ab_ch(&pay, ',');
            first = false;
            ab_json_str(&pay, k);
            ab_ch(&pay, ':');
            if (strcmp(k, "iat") == 0 || strcmp(k, "exp") == 0 || strcmp(k, "nbf") == 0) {
                int64_t iv = 0;
                if (is_strict_int(v, &iv)) ab_str(&pay, v);
                else ab_json_str(&pay, v);
            } else {
                ab_smart_json_val(&pay, v);
            }
        }
        strand_list_free(keys);
    }
    if (!has_iat) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%s\"iat\":%lld", first ? "" : ",", (long long)now);
        ab_str(&pay, buf);
        first = false;
    }
    if (!has_exp && ttl_seconds > 0) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%s\"exp\":%lld", first ? "" : ",", (long long)(now + ttl_seconds));
        ab_str(&pay, buf);
        first = false;
    }
    ab_ch(&pay, '}');

    char *pay_b64 = strand_crypto_b64url_enc(pay.data ? pay.data : "{}");
    ab_free(&pay);

    ABuf signing = {0};
    ab_str(&signing, hdr_b64 ? hdr_b64 : "");
    ab_ch(&signing, '.');
    ab_str(&signing, pay_b64 ? pay_b64 : "");
    char *sig_b64 = strand_crypto_hmac_sha256_b64url(secret, signing.data ? signing.data : "");

    ab_ch(&signing, '.');
    ab_str(&signing, sig_b64 ? sig_b64 : "");

    char *res = a_text_new(signing.data ? signing.data : "", (int64_t)signing.len);
    ab_free(&signing);
    strand_data_free(hdr_b64);
    strand_data_free(pay_b64);
    strand_data_free(sig_b64);
    return res;
}

void *strand_auth_jwt_decode(const char *token) {
    token = a_cstr(token);
    const char *d1 = strchr(token, '.');
    if (!d1) return strand_map_new();
    const char *d2 = strchr(d1 + 1, '.');
    if (!d2) return strand_map_new();
    size_t plen = (size_t)(d2 - (d1 + 1));
    char *pb64 = (char *)malloc(plen + 1);
    if (!pb64) return strand_map_new();
    memcpy(pb64, d1 + 1, plen);
    pb64[plen] = '\0';
    char *pjson = strand_crypto_b64url_dec(pb64);
    free(pb64);
    void *m = strand_map_parse_json(pjson ? pjson : "{}");
    strand_data_free(pjson);
    return m;
}

void *strand_auth_jwt_verify(const char *token, const char *secret) {
    void *err_map = strand_map_new();
    strand_map_set(err_map, "_valid", "0");
    token = a_cstr(token);
    secret = a_cstr(secret);

    const char *d1 = strchr(token, '.');
    const char *d2 = d1 ? strchr(d1 + 1, '.') : NULL;
    if (!d1 || !d2 || strchr(d2 + 1, '.') != NULL) {
        strand_map_set(err_map, "_error", "malformed");
        return err_map;
    }

    /* Decode header and enforce HS256 (blocks alg=none downgrade attacks) */
    size_t hlen = (size_t)(d1 - token);
    char *hb64 = (char *)malloc(hlen + 1);
    if (!hb64) { strand_map_set(err_map, "_error", "oom"); return err_map; }
    memcpy(hb64, token, hlen);
    hb64[hlen] = '\0';
    char *hjson = strand_crypto_b64url_dec(hb64);
    free(hb64);
    void *hmap = strand_map_parse_json(hjson ? hjson : "{}");
    strand_data_free(hjson);
    const char *alg = strand_map_get(hmap, "alg");
    bool alg_ok = (strcmp(alg, "HS256") == 0);
    strand_map_free(hmap);
    if (!alg_ok) {
        strand_map_set(err_map, "_error", "unsupported_alg");
        return err_map;
    }

    /* Verify HMAC-SHA256 signature in constant time */
    size_t slen = (size_t)(d2 - token);
    char *signing = (char *)malloc(slen + 1);
    if (!signing) { strand_map_set(err_map, "_error", "oom"); return err_map; }
    memcpy(signing, token, slen);
    signing[slen] = '\0';
    char *expected_sig = strand_crypto_hmac_sha256_b64url(secret, signing);
    free(signing);
    const char *given_sig = d2 + 1;
    bool sig_ok = expected_sig ? strand_crypto_eq(expected_sig, given_sig) : false;
    strand_data_free(expected_sig);
    if (!sig_ok) {
        strand_map_set(err_map, "_error", "invalid_signature");
        return err_map;
    }

    /* Decode payload claims */
    size_t plen = (size_t)(d2 - (d1 + 1));
    char *pb64 = (char *)malloc(plen + 1);
    if (!pb64) { strand_map_set(err_map, "_error", "oom"); return err_map; }
    memcpy(pb64, d1 + 1, plen);
    pb64[plen] = '\0';
    char *pjson = strand_crypto_b64url_dec(pb64);
    free(pb64);
    void *claims = strand_map_parse_json(pjson ? pjson : "{}");
    strand_data_free(pjson);
    strand_map_free(err_map);

    int64_t now = (int64_t)time(NULL);
    if (strand_map_has(claims, "exp")) {
        int64_t exp_ts = 0;
        if (is_strict_int(strand_map_get(claims, "exp"), &exp_ts) && now > exp_ts) {
            strand_map_set(claims, "_valid", "0");
            strand_map_set(claims, "_error", "expired");
            return claims;
        }
    }
    if (strand_map_has(claims, "nbf")) {
        int64_t nbf_ts = 0;
        if (is_strict_int(strand_map_get(claims, "nbf"), &nbf_ts) && now < nbf_ts) {
            strand_map_set(claims, "_valid", "0");
            strand_map_set(claims, "_error", "not_yet_valid");
            return claims;
        }
    }

    strand_map_set(claims, "_valid", "1");
    strand_map_set(claims, "_error", "");
    return claims;
}

bool strand_auth_jwt_valid(const char *token, const char *secret) {
    void *claims = strand_auth_jwt_verify(token, secret);
    bool ok = strcmp(strand_map_get(claims, "_valid"), "1") == 0;
    strand_map_free(claims);
    return ok;
}

char *strand_auth_bearer(const char *auth_header) {
    auth_header = a_cstr(auth_header);
    while (*auth_header && isspace((unsigned char)*auth_header)) auth_header++;
    if (a_strncasecmp(auth_header, "bearer ", 7) != 0) return a_text_dup("");
    const char *p = auth_header + 7;
    while (*p && isspace((unsigned char)*p)) p++;
    size_t len = strlen(p);
    while (len > 0 && isspace((unsigned char)p[len - 1])) len--;
    return a_text_new(p, (int64_t)len);
}

/* ============================================================================
 * Auth: RBAC Role Matching
 * Supports comma/space lists ("admin,editor") AND JSON arrays ('["admin","editor"]')
 * ============================================================================ */

static void parse_roles_into_list(const char *raw, void *out_list) {
    raw = a_cstr(raw);
    while (*raw && isspace((unsigned char)*raw)) raw++;
    if (*raw == '[') {
        void *parsed = strand_list_parse_json(raw);
        int64_t n = strand_list_len(parsed);
        for (int64_t i = 0; i < n; i++) {
            const char *r = strand_list_get(parsed, i);
            if (r && r[0]) strand_list_push(out_list, r);
        }
        strand_list_free(parsed);
        return;
    }
    const char *p = raw;
    while (*p) {
        while (*p && (*p == ',' || isspace((unsigned char)*p))) p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',' && !isspace((unsigned char)*p)) p++;
        size_t len = (size_t)(p - start);
        if (len > 0) {
            char *tok = (char *)malloc(len + 1);
            if (tok) {
                memcpy(tok, start, len);
                tok[len] = '\0';
                strand_list_push(out_list, tok);
                free(tok);
            }
        }
    }
}

bool strand_auth_has_role(const char *user_roles, const char *required_role) {
    required_role = a_cstr(required_role);
    if (!required_role[0]) return true;
    void *roles = strand_list_new();
    parse_roles_into_list(user_roles, roles);
    int64_t n = strand_list_len(roles);
    bool match = false;
    for (int64_t i = 0; i < n; i++) {
        const char *r = strand_list_get(roles, i);
        if (strcmp(r, "*") == 0 || a_strcasecmp(r, required_role) == 0) {
            match = true;
            break;
        }
    }
    strand_list_free(roles);
    return match;
}

bool strand_auth_has_any_role(const char *user_roles, const char *allowed_roles) {
    allowed_roles = a_cstr(allowed_roles);
    if (!allowed_roles[0]) return true;
    void *allowed = strand_list_new();
    parse_roles_into_list(allowed_roles, allowed);
    int64_t n = strand_list_len(allowed);
    bool match = (n == 0);
    for (int64_t i = 0; i < n; i++) {
        if (strand_auth_has_role(user_roles, strand_list_get(allowed, i))) {
            match = true;
            break;
        }
    }
    strand_list_free(allowed);
    return match;
}

/* ============================================================================
 * Schema Validation & OpenAPI JSON Schema Generation
 * Rule format:
 *   "type[:required|:optional][:min=N][:max=N][:minlen=N][:maxlen=N][:enum=a|b|c][:default=VAL]"
 * ============================================================================ */

typedef struct {
    char type[32];
    bool required;
    bool has_min;
    double min_val;
    bool has_max;
    double max_val;
    bool has_minlen;
    int64_t minlen;
    bool has_maxlen;
    int64_t maxlen;
    bool has_enum;
    char enum_raw[512];
    bool has_default;
    char def_val[256];
} FieldRule;

static void parse_field_rule(const char *spec, FieldRule *r) {
    memset(r, 0, sizeof(*r));
    snprintf(r->type, sizeof(r->type), "string");
    if (!spec || !spec[0]) return;

    const char *p = spec;
    int part = 0;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        char tok[512];
        if (len >= sizeof(tok)) len = sizeof(tok) - 1;
        memcpy(tok, p, len);
        tok[len] = '\0';

        if (part == 0 && len > 0) {
            snprintf(r->type, sizeof(r->type), "%s", tok);
        } else if (a_strcasecmp(tok, "required") == 0) {
            r->required = true;
        } else if (a_strcasecmp(tok, "optional") == 0) {
            r->required = false;
        } else if (a_strncasecmp(tok, "min=", 4) == 0) {
            r->has_min = true;
            r->min_val = strtod(tok + 4, NULL);
        } else if (a_strncasecmp(tok, "max=", 4) == 0) {
            r->has_max = true;
            r->max_val = strtod(tok + 4, NULL);
        } else if (a_strncasecmp(tok, "minlen=", 7) == 0) {
            r->has_minlen = true;
            r->minlen = (int64_t)strtoll(tok + 7, NULL, 10);
        } else if (a_strncasecmp(tok, "maxlen=", 7) == 0) {
            r->has_maxlen = true;
            r->maxlen = (int64_t)strtoll(tok + 7, NULL, 10);
        } else if (a_strncasecmp(tok, "enum=", 5) == 0) {
            r->has_enum = true;
            snprintf(r->enum_raw, sizeof(r->enum_raw), "%s", tok + 5);
        } else if (a_strncasecmp(tok, "default=", 8) == 0) {
            r->has_default = true;
            snprintf(r->def_val, sizeof(r->def_val), "%s", tok + 8);
        }

        part++;
        if (!colon) break;
        p = colon + 1;
    }
}

static bool enum_contains(const char *enum_raw, const char *val) {
    const char *p = enum_raw;
    while (*p) {
        const char *bar = strchr(p, '|');
        size_t len = bar ? (size_t)(bar - p) : strlen(p);
        if (strlen(val) == len && memcmp(p, val, len) == 0) return true;
        if (!bar) break;
        p = bar + 1;
    }
    return false;
}

void *strand_api_validate(void *data_map, const void *rules_map) {
    void *errors = strand_list_new();
    if (!rules_map) return errors;
    void *keys = strand_map_keys(rules_map);
    int64_t n = strand_list_len(keys);

    for (int64_t i = 0; i < n; i++) {
        const char *field = strand_list_get(keys, i);
        const char *spec = strand_map_get(rules_map, field);
        FieldRule rule;
        parse_field_rule(spec, &rule);

        bool present = data_map ? strand_map_has(data_map, field) : false;
        const char *val = present ? strand_map_get(data_map, field) : "";
        bool empty = (!present || !val || !val[0]);

        if (empty) {
            if (rule.has_default && data_map) {
                strand_map_set(data_map, field, rule.def_val);
                continue;
            }
            if (rule.required) {
                char msg[256];
                snprintf(msg, sizeof(msg), "%s: is required", field);
                strand_list_push(errors, msg);
            }
            continue;
        }

        /* Type validation */
        char msg[256];
        if (a_strcasecmp(rule.type, "int") == 0 || a_strcasecmp(rule.type, "integer") == 0) {
            int64_t iv = 0;
            if (!is_strict_int(val, &iv)) {
                snprintf(msg, sizeof(msg), "%s: must be an integer", field);
                strand_list_push(errors, msg);
                continue;
            }
            if (rule.has_min && (double)iv < rule.min_val) {
                snprintf(msg, sizeof(msg), "%s: must be >= %g", field, rule.min_val);
                strand_list_push(errors, msg);
            }
            if (rule.has_max && (double)iv > rule.max_val) {
                snprintf(msg, sizeof(msg), "%s: must be <= %g", field, rule.max_val);
                strand_list_push(errors, msg);
            }
        } else if (a_strcasecmp(rule.type, "float") == 0 || a_strcasecmp(rule.type, "number") == 0) {
            double dv = 0.0;
            if (!is_strict_float(val, &dv)) {
                snprintf(msg, sizeof(msg), "%s: must be a number", field);
                strand_list_push(errors, msg);
                continue;
            }
            if (rule.has_min && dv < rule.min_val) {
                snprintf(msg, sizeof(msg), "%s: must be >= %g", field, rule.min_val);
                strand_list_push(errors, msg);
            }
            if (rule.has_max && dv > rule.max_val) {
                snprintf(msg, sizeof(msg), "%s: must be <= %g", field, rule.max_val);
                strand_list_push(errors, msg);
            }
        } else if (a_strcasecmp(rule.type, "bool") == 0 || a_strcasecmp(rule.type, "boolean") == 0) {
            bool bv = false;
            if (!is_valid_bool(val, &bv)) {
                snprintf(msg, sizeof(msg), "%s: must be a boolean", field);
                strand_list_push(errors, msg);
                continue;
            }
        } else if (a_strcasecmp(rule.type, "email") == 0) {
            if (!is_valid_email(val)) {
                snprintf(msg, sizeof(msg), "%s: invalid email format", field);
                strand_list_push(errors, msg);
                continue;
            }
        } else if (a_strcasecmp(rule.type, "uuid") == 0) {
            if (!is_valid_uuid(val)) {
                snprintf(msg, sizeof(msg), "%s: invalid UUID format", field);
                strand_list_push(errors, msg);
                continue;
            }
        } else if (a_strcasecmp(rule.type, "url") == 0) {
            if (!is_valid_url(val)) {
                snprintf(msg, sizeof(msg), "%s: must be an http(s) URL", field);
                strand_list_push(errors, msg);
                continue;
            }
        } else if (a_strcasecmp(rule.type, "array") == 0 || a_strcasecmp(rule.type, "list") == 0) {
            if (!is_json_array_str(val)) {
                snprintf(msg, sizeof(msg), "%s: must be a JSON array", field);
                strand_list_push(errors, msg);
                continue;
            }
        } else if (a_strcasecmp(rule.type, "object") == 0 || a_strcasecmp(rule.type, "map") == 0) {
            if (!is_json_object_str(val)) {
                snprintf(msg, sizeof(msg), "%s: must be a JSON object", field);
                strand_list_push(errors, msg);
                continue;
            }
        }

        /* String length & enum checks */
        int64_t vlen = (int64_t)strlen(val);
        if (rule.has_minlen && vlen < rule.minlen) {
            snprintf(msg, sizeof(msg), "%s: length must be >= %lld", field, (long long)rule.minlen);
            strand_list_push(errors, msg);
        }
        if (rule.has_maxlen && vlen > rule.maxlen) {
            snprintf(msg, sizeof(msg), "%s: length must be <= %lld", field, (long long)rule.maxlen);
            strand_list_push(errors, msg);
        }
        if (rule.has_enum && !enum_contains(rule.enum_raw, val)) {
            snprintf(msg, sizeof(msg), "%s: must be one of [%s]", field, rule.enum_raw);
            strand_list_push(errors, msg);
        }
    }

    strand_list_free(keys);
    return errors;
}

char *strand_api_to_json(const void *data_map, const void *rules_map) {
    if (!data_map) return a_text_dup("{}");
    ABuf out = {0};
    ab_ch(&out, '{');
    void *keys = strand_map_keys(data_map);
    int64_t n = strand_list_len(keys);
    for (int64_t i = 0; i < n; i++) {
        const char *k = strand_list_get(keys, i);
        const char *v = strand_map_get(data_map, k);
        if (i > 0) ab_ch(&out, ',');
        ab_json_str(&out, k);
        ab_ch(&out, ':');

        if (rules_map && strand_map_has(rules_map, k)) {
            FieldRule rule;
            parse_field_rule(strand_map_get(rules_map, k), &rule);
            int64_t iv = 0;
            double dv = 0.0;
            bool bv = false;
            if ((a_strcasecmp(rule.type, "int") == 0 || a_strcasecmp(rule.type, "integer") == 0) && is_strict_int(v, &iv)) {
                char nb[64];
                snprintf(nb, sizeof(nb), "%lld", (long long)iv);
                ab_str(&out, nb);
            } else if ((a_strcasecmp(rule.type, "float") == 0 || a_strcasecmp(rule.type, "number") == 0) && is_strict_float(v, &dv)) {
                ab_str(&out, v);
            } else if ((a_strcasecmp(rule.type, "bool") == 0 || a_strcasecmp(rule.type, "boolean") == 0) && is_valid_bool(v, &bv)) {
                ab_str(&out, bv ? "true" : "false");
            } else if ((a_strcasecmp(rule.type, "array") == 0 || a_strcasecmp(rule.type, "list") == 0) && is_json_array_str(v)) {
                ab_str(&out, v);
            } else if ((a_strcasecmp(rule.type, "object") == 0 || a_strcasecmp(rule.type, "map") == 0) && is_json_object_str(v)) {
                ab_str(&out, v);
            } else {
                ab_json_str(&out, v);
            }
        } else {
            ab_smart_json_val(&out, v);
        }
    }
    strand_list_free(keys);
    ab_ch(&out, '}');
    char *res = a_text_new(out.data ? out.data : "{}", (int64_t)out.len);
    ab_free(&out);
    return res;
}

char *strand_api_schema_json(const void *rules_map) {
    if (!rules_map) return a_text_dup("{\"type\":\"object\",\"properties\":{}}");
    ABuf out = {0};
    ABuf req = {0};
    int req_count = 0;

    ab_str(&out, "{\"type\":\"object\",\"properties\":{");
    void *keys = strand_map_keys(rules_map);
    int64_t n = strand_list_len(keys);
    for (int64_t i = 0; i < n; i++) {
        const char *k = strand_list_get(keys, i);
        FieldRule r;
        parse_field_rule(strand_map_get(rules_map, k), &r);
        if (r.required) {
            if (req_count > 0) ab_ch(&req, ',');
            ab_json_str(&req, k);
            req_count++;
        }
        if (i > 0) ab_ch(&out, ',');
        ab_json_str(&out, k);
        ab_str(&out, ":{");

        const char *js_type = "string";
        const char *js_fmt = NULL;
        if (a_strcasecmp(r.type, "int") == 0 || a_strcasecmp(r.type, "integer") == 0) js_type = "integer";
        else if (a_strcasecmp(r.type, "float") == 0 || a_strcasecmp(r.type, "number") == 0) js_type = "number";
        else if (a_strcasecmp(r.type, "bool") == 0 || a_strcasecmp(r.type, "boolean") == 0) js_type = "boolean";
        else if (a_strcasecmp(r.type, "array") == 0 || a_strcasecmp(r.type, "list") == 0) js_type = "array";
        else if (a_strcasecmp(r.type, "object") == 0 || a_strcasecmp(r.type, "map") == 0) js_type = "object";
        else if (a_strcasecmp(r.type, "email") == 0) { js_type = "string"; js_fmt = "email"; }
        else if (a_strcasecmp(r.type, "uuid") == 0) { js_type = "string"; js_fmt = "uuid"; }
        else if (a_strcasecmp(r.type, "url") == 0) { js_type = "string"; js_fmt = "uri"; }

        ab_str(&out, "\"type\":\"");
        ab_str(&out, js_type);
        ab_ch(&out, '"');
        if (js_fmt) {
            ab_str(&out, ",\"format\":\"");
            ab_str(&out, js_fmt);
            ab_ch(&out, '"');
        }
        if (r.has_min) {
            char nb[64]; snprintf(nb, sizeof(nb), ",\"minimum\":%g", r.min_val);
            ab_str(&out, nb);
        }
        if (r.has_max) {
            char nb[64]; snprintf(nb, sizeof(nb), ",\"maximum\":%g", r.max_val);
            ab_str(&out, nb);
        }
        if (r.has_minlen) {
            char nb[64]; snprintf(nb, sizeof(nb), ",\"minLength\":%lld", (long long)r.minlen);
            ab_str(&out, nb);
        }
        if (r.has_maxlen) {
            char nb[64]; snprintf(nb, sizeof(nb), ",\"maxLength\":%lld", (long long)r.maxlen);
            ab_str(&out, nb);
        }
        if (r.has_enum) {
            ab_str(&out, ",\"enum\":[");
            const char *p = r.enum_raw;
            int ei = 0;
            while (*p) {
                const char *bar = strchr(p, '|');
                size_t len = bar ? (size_t)(bar - p) : strlen(p);
                char ev[128];
                if (len >= sizeof(ev)) len = sizeof(ev) - 1;
                memcpy(ev, p, len); ev[len] = '\0';
                if (ei > 0) ab_ch(&out, ',');
                ab_json_str(&out, ev);
                ei++;
                if (!bar) break;
                p = bar + 1;
            }
            ab_ch(&out, ']');
        }
        if (r.has_default) {
            ab_str(&out, ",\"default\":");
            ab_smart_json_val(&out, r.def_val);
        }
        ab_ch(&out, '}');
    }
    strand_list_free(keys);
    ab_ch(&out, '}');
    if (req_count > 0) {
        ab_str(&out, ",\"required\":[");
        ab_str(&out, req.data ? req.data : "");
        ab_ch(&out, ']');
    }
    ab_ch(&out, '}');
    ab_free(&req);
    char *res = a_text_new(out.data ? out.data : "{}", (int64_t)out.len);
    ab_free(&out);
    return res;
}

/* ============================================================================
 * Typed Table / Row JSON Serialization
 * ============================================================================ */

static void ab_table_row_obj(ABuf *out, const void *table, int64_t r, int64_t cols) {
    ab_ch(out, '{');
    for (int64_t c = 0; c < cols; c++) {
        if (c > 0) ab_ch(out, ',');
        const char *hdr = strand_csv_at(table, 0, c);
        const char *val = strand_csv_at(table, r, c);
        ab_json_str(out, hdr ? hdr : "");
        ab_ch(out, ':');
        ab_smart_json_val(out, val ? val : "");
    }
    ab_ch(out, '}');
}

char *strand_api_table_json(const void *table) {
    if (!table) return a_text_dup("[]");
    int64_t rows = strand_csv_rows(table);
    int64_t cols = strand_csv_cols(table);
    if (rows <= 1 || cols <= 0) return a_text_dup("[]");
    ABuf out = {0};
    ab_ch(&out, '[');
    for (int64_t r = 1; r < rows; r++) {
        if (r > 1) ab_ch(&out, ',');
        ab_table_row_obj(&out, table, r, cols);
    }
    ab_ch(&out, ']');
    char *res = a_text_new(out.data ? out.data : "[]", (int64_t)out.len);
    ab_free(&out);
    return res;
}

char *strand_api_row_json(const void *table, int64_t row_idx) {
    if (!table || row_idx < 0) return a_text_dup("{}");
    int64_t rows = strand_csv_rows(table);
    int64_t cols = strand_csv_cols(table);
    int64_t r = row_idx + 1; /* row 0 is header */
    if (r >= rows || cols <= 0) return a_text_dup("{}");
    ABuf out = {0};
    ab_table_row_obj(&out, table, r, cols);
    char *res = a_text_new(out.data ? out.data : "{}", (int64_t)out.len);
    ab_free(&out);
    return res;
}
