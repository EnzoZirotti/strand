#include "strand_db_int.h"

/* ============================================================================
 * SQL Lexer
 * ============================================================================ */

typedef enum {
    TK_EOF = 0,
    TK_IDENT,
    TK_STR,
    TK_INT,
    TK_REAL,
    TK_PARAM,
    TK_STAR,
    TK_COMMA,
    TK_SEMI,
    TK_DOT,
    TK_LP,
    TK_RP,
    TK_PLUS,
    TK_MINUS,
    TK_SLASH,
    TK_PCT,
    TK_CONCAT,
    TK_EQ,
    TK_NE,
    TK_LT,
    TK_LE,
    TK_GT,
    TK_GE
} TokKind;

typedef struct {
    TokKind kind;
    const char *start;
    size_t len;
    char *text;
    int64_t ival;
    double dval;
} Tok;

typedef struct {
    Tok *toks;
    int64_t n;
    int64_t cap;
    int64_t pos;
    int64_t next_param;
    StrandDb *db;
    bool err;
} Parser;

static void p_push(Parser *p, Tok t) {
    if (p->n == p->cap) {
        int64_t cap = p->cap ? p->cap * 2 : 64;
        Tok *arr = (Tok *)realloc(p->toks, (size_t)cap * sizeof(Tok));
        if (!arr) return;
        p->toks = arr;
        p->cap = cap;
    }
    p->toks[p->n++] = t;
}

static void parser_free(Parser *p) {
    for (int64_t i = 0; i < p->n; i++) free(p->toks[i].text);
    free(p->toks);
    memset(p, 0, sizeof(*p));
}

static bool sql_lex(Parser *p, const char *src) {
    const char *s = src ? src : "";
    while (*s) {
        if (isspace((unsigned char)*s)) { s++; continue; }
        if (s[0] == '-' && s[1] == '-') {
            while (*s && *s != '\n') s++;
            continue;
        }
        if (s[0] == '/' && s[1] == '*') {
            s += 2;
            while (*s && !(s[0] == '*' && s[1] == '/')) s++;
            if (*s) s += 2;
            continue;
        }
        Tok t = {0};
        t.start = s;
        if (*s == '\'') {
            s++;
            DbBuf b = {0};
            while (*s) {
                if (*s == '\'' && s[1] == '\'') {
                    db_buf_ch(&b, '\'');
                    s += 2;
                } else if (*s == '\'') {
                    s++;
                    break;
                } else {
                    db_buf_ch(&b, *s++);
                }
            }
            t.kind = TK_STR;
            t.text = b.data ? b.data : db_strdup("");
            t.len = (size_t)(s - t.start);
            p_push(p, t);
            continue;
        }
        if (*s == '"' || *s == '`' || *s == '[') {
            char close = (*s == '[') ? ']' : *s;
            s++;
            DbBuf b = {0};
            while (*s && *s != close) {
                if (*s == close && s[1] == close) {
                    db_buf_ch(&b, close);
                    s += 2;
                } else {
                    db_buf_ch(&b, *s++);
                }
            }
            if (*s == close) s++;
            t.kind = TK_IDENT;
            t.text = b.data ? b.data : db_strdup("");
            t.len = (size_t)(s - t.start);
            p_push(p, t);
            continue;
        }
        if (isdigit((unsigned char)*s) || (*s == '.' && isdigit((unsigned char)s[1]))) {
            const char *start = s;
            bool is_real = false;
            while (isdigit((unsigned char)*s)) s++;
            if (*s == '.') {
                is_real = true;
                s++;
                while (isdigit((unsigned char)*s)) s++;
            }
            if (*s == 'e' || *s == 'E') {
                is_real = true;
                s++;
                if (*s == '+' || *s == '-') s++;
                while (isdigit((unsigned char)*s)) s++;
            }
            char *tmp = db_strndup(start, (size_t)(s - start));
            if (is_real) {
                t.kind = TK_REAL;
                t.dval = strtod(tmp, NULL);
            } else {
                t.kind = TK_INT;
                t.ival = (int64_t)strtoll(tmp, NULL, 10);
            }
            t.text = tmp;
            t.len = (size_t)(s - start);
            p_push(p, t);
            continue;
        }
        if (isalpha((unsigned char)*s) || *s == '_') {
            const char *start = s;
            while (isalnum((unsigned char)*s) || *s == '_') s++;
            t.kind = TK_IDENT;
            t.text = db_strndup(start, (size_t)(s - start));
            t.len = (size_t)(s - start);
            p_push(p, t);
            continue;
        }
        if (*s == '?' || (*s == '$' && isdigit((unsigned char)s[1]))) {
            s++;
            int64_t idx = -1;
            if (isdigit((unsigned char)*s)) {
                idx = 0;
                while (isdigit((unsigned char)*s)) {
                    idx = idx * 10 + (*s - '0');
                    s++;
                }
                idx = idx - 1;
            }
            t.kind = TK_PARAM;
            t.ival = idx;
            t.len = (size_t)(s - t.start);
            p_push(p, t);
            continue;
        }
        if (s[0] == '|' && s[1] == '|') { t.kind = TK_CONCAT; s += 2; p_push(p, t); continue; }
        if (s[0] == '=' && s[1] == '=') { t.kind = TK_EQ; s += 2; p_push(p, t); continue; }
        if ((s[0] == '!' && s[1] == '=') || (s[0] == '<' && s[1] == '>')) { t.kind = TK_NE; s += 2; p_push(p, t); continue; }
        if (s[0] == '<' && s[1] == '=') { t.kind = TK_LE; s += 2; p_push(p, t); continue; }
        if (s[0] == '>' && s[1] == '=') { t.kind = TK_GE; s += 2; p_push(p, t); continue; }
        char c = *s++;
        switch (c) {
            case '*': t.kind = TK_STAR; break;
            case ',': t.kind = TK_COMMA; break;
            case ';': t.kind = TK_SEMI; break;
            case '.': t.kind = TK_DOT; break;
            case '(': t.kind = TK_LP; break;
            case ')': t.kind = TK_RP; break;
            case '+': t.kind = TK_PLUS; break;
            case '-': t.kind = TK_MINUS; break;
            case '/': t.kind = TK_SLASH; break;
            case '%': t.kind = TK_PCT; break;
            case '=': t.kind = TK_EQ; break;
            case '<': t.kind = TK_LT; break;
            case '>': t.kind = TK_GT; break;
            default:
                db_set_error(p->db, "unexpected character '%c' in SQL", c);
                p->err = true;
                return false;
        }
        p_push(p, t);
    }
    Tok eof = {0};
    eof.kind = TK_EOF;
    p_push(p, eof);
    return true;
}

static const Tok *p_cur(const Parser *p) { return &p->toks[p->pos < p->n ? p->pos : p->n - 1]; }
static const Tok *p_peek(const Parser *p, int64_t off) {
    int64_t i = p->pos + off;
    if (i < 0) i = 0;
    if (i >= p->n) i = p->n - 1;
    return &p->toks[i];
}
static void p_adv(Parser *p) { if (p->pos + 1 < p->n) p->pos++; }

static bool p_is_kw(const Parser *p, const char *kw) {
    const Tok *t = p_cur(p);
    return t->kind == TK_IDENT && t->text && db_strcasecmp(t->text, kw) == 0;
}

static bool p_eat_kw(Parser *p, const char *kw) {
    if (p_is_kw(p, kw)) { p_adv(p); return true; }
    return false;
}

static bool p_eat(Parser *p, TokKind k) {
    if (p_cur(p)->kind == k) { p_adv(p); return true; }
    return false;
}

static bool p_expect(Parser *p, TokKind k, const char *what) {
    if (p_cur(p)->kind == k) { p_adv(p); return true; }
    db_set_error(p->db, "expected %s in SQL", what);
    p->err = true;
    return false;
}

static bool p_expect_kw(Parser *p, const char *kw) {
    if (p_eat_kw(p, kw)) return true;
    db_set_error(p->db, "expected %s in SQL", kw);
    p->err = true;
    return false;
}

static char *p_expect_ident(Parser *p, const char *what) {
    const Tok *t = p_cur(p);
    if (t->kind == TK_IDENT && t->text) {
        char *out = db_strdup(t->text);
        p_adv(p);
        return out;
    }
    db_set_error(p->db, "expected %s in SQL", what);
    p->err = true;
    return NULL;
}

/* ============================================================================
 * Expression AST
 * ============================================================================ */

typedef enum {
    E_VAL = 0,
    E_PARAM,
    E_COL,
    E_STAR,
    E_UNARY,
    E_BIN,
    E_ISNULL,
    E_IN,
    E_BETWEEN,
    E_CASE,
    E_CAST,
    E_FUNC
} ExprKind;

typedef enum {
    OP_ADD = 1, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_CONCAT,
    OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_AND, OP_OR, OP_LIKE, OP_NOT_LIKE,
    OP_NEG, OP_NOT
} ExprOp;

typedef struct DbExpr DbExpr;
struct DbExpr {
    ExprKind kind;
    ExprOp op;
    DbVal val;
    int64_t param_idx;
    char *table_name;
    char *name;
    DbColType cast_type;
    bool flag; /* NOT for ISNULL/IN/BETWEEN, DISTINCT for FUNC */
    DbExpr *left;
    DbExpr *right;
    DbExpr *third;
    DbExpr **args;
    int64_t nargs;
};

static DbExpr *expr_new(ExprKind k) {
    DbExpr *e = (DbExpr *)calloc(1, sizeof(DbExpr));
    if (e) e->kind = k;
    return e;
}

static void expr_free(DbExpr *e) {
    if (!e) return;
    db_val_free(&e->val);
    free(e->table_name);
    free(e->name);
    expr_free(e->left);
    expr_free(e->right);
    expr_free(e->third);
    for (int64_t i = 0; i < e->nargs; i++) expr_free(e->args[i]);
    free(e->args);
    free(e);
}

static void expr_add_arg(DbExpr *e, DbExpr *arg) {
    DbExpr **p = (DbExpr **)realloc(e->args, (size_t)(e->nargs + 1) * sizeof(DbExpr *));
    if (!p) return;
    e->args = p;
    e->args[e->nargs++] = arg;
}

static DbColType parse_col_type_name(const char *s) {
    if (!s) return COL_ANY;
    if (db_strncasecmp(s, "INT", 3) == 0 || db_strcasecmp(s, "BIGINT") == 0 ||
        db_strcasecmp(s, "SMALLINT") == 0 || db_strcasecmp(s, "TINYINT") == 0 ||
        db_strncasecmp(s, "BOOL", 4) == 0) return COL_INT;
    if (db_strcasecmp(s, "REAL") == 0 || db_strcasecmp(s, "FLOAT") == 0 ||
        db_strcasecmp(s, "DOUBLE") == 0 || db_strcasecmp(s, "NUMERIC") == 0 ||
        db_strcasecmp(s, "DECIMAL") == 0) return COL_REAL;
    if (db_strcasecmp(s, "TEXT") == 0 || db_strncasecmp(s, "VARCHAR", 7) == 0 ||
        db_strncasecmp(s, "CHAR", 4) == 0 || db_strcasecmp(s, "DATE") == 0 ||
        db_strcasecmp(s, "TIMESTAMP") == 0 || db_strcasecmp(s, "BLOB") == 0) return COL_TEXT;
    return COL_ANY;
}

static DbExpr *parse_expr(Parser *p);

static DbExpr *parse_primary(Parser *p) {
    if (p->err) return NULL;
    const Tok *t = p_cur(p);
    if (t->kind == TK_INT) {
        DbExpr *e = expr_new(E_VAL);
        e->val = db_val_int(t->ival);
        p_adv(p);
        return e;
    }
    if (t->kind == TK_REAL) {
        DbExpr *e = expr_new(E_VAL);
        e->val = db_val_real(t->dval);
        p_adv(p);
        return e;
    }
    if (t->kind == TK_STR) {
        DbExpr *e = expr_new(E_VAL);
        e->val = db_val_text(t->text);
        p_adv(p);
        return e;
    }
    if (t->kind == TK_PARAM) {
        DbExpr *e = expr_new(E_PARAM);
        e->param_idx = (t->ival >= 0) ? t->ival : p->next_param++;
        p_adv(p);
        return e;
    }
    if (t->kind == TK_STAR) {
        DbExpr *e = expr_new(E_STAR);
        p_adv(p);
        return e;
    }
    if (p_eat(p, TK_LP)) {
        DbExpr *e = parse_expr(p);
        p_expect(p, TK_RP, "')'");
        return e;
    }
    if (p_eat_kw(p, "NULL")) {
        DbExpr *e = expr_new(E_VAL);
        e->val = db_val_null();
        return e;
    }
    if (p_eat_kw(p, "TRUE")) {
        DbExpr *e = expr_new(E_VAL);
        e->val = db_val_int(1);
        return e;
    }
    if (p_eat_kw(p, "FALSE")) {
        DbExpr *e = expr_new(E_VAL);
        e->val = db_val_int(0);
        return e;
    }
    if (p_eat_kw(p, "CASE")) {
        DbExpr *e = expr_new(E_CASE);
        if (!p_is_kw(p, "WHEN")) {
            e->left = parse_expr(p);
        }
        while (p_eat_kw(p, "WHEN")) {
            DbExpr *cond = parse_expr(p);
            p_expect_kw(p, "THEN");
            DbExpr *then_e = parse_expr(p);
            expr_add_arg(e, cond);
            expr_add_arg(e, then_e);
        }
        if (p_eat_kw(p, "ELSE")) {
            e->right = parse_expr(p);
        }
        p_expect_kw(p, "END");
        return e;
    }
    if (p_eat_kw(p, "CAST")) {
        p_expect(p, TK_LP, "'('");
        DbExpr *inner = parse_expr(p);
        p_expect_kw(p, "AS");
        char *tname = p_expect_ident(p, "type name");
        if (p_eat(p, TK_LP)) {
            while (p_cur(p)->kind != TK_RP && p_cur(p)->kind != TK_EOF) p_adv(p);
            p_eat(p, TK_RP);
        }
        p_expect(p, TK_RP, "')'");
        DbExpr *e = expr_new(E_CAST);
        e->left = inner;
        e->cast_type = parse_col_type_name(tname);
        free(tname);
        return e;
    }
    if (t->kind == TK_IDENT) {
        char *id = db_strdup(t->text);
        p_adv(p);
        if (p_eat(p, TK_LP)) {
            DbExpr *e = expr_new(E_FUNC);
            e->name = id;
            if (p_eat_kw(p, "DISTINCT")) e->flag = true;
            if (!p_eat(p, TK_RP)) {
                do {
                    expr_add_arg(e, parse_expr(p));
                } while (!p->err && p_eat(p, TK_COMMA));
                p_expect(p, TK_RP, "')'");
            }
            return e;
        }
        if (p_eat(p, TK_DOT)) {
            if (p_eat(p, TK_STAR)) {
                DbExpr *e = expr_new(E_STAR);
                e->table_name = id;
                return e;
            }
            char *col = p_expect_ident(p, "column name");
            DbExpr *e = expr_new(E_COL);
            e->table_name = id;
            e->name = col;
            return e;
        }
        DbExpr *e = expr_new(E_COL);
        e->name = id;
        return e;
    }
    db_set_error(p->db, "unexpected token in SQL expression");
    p->err = true;
    return NULL;
}

static DbExpr *parse_unary(Parser *p) {
    if (p_eat(p, TK_MINUS)) {
        DbExpr *e = expr_new(E_UNARY);
        e->op = OP_NEG;
        e->left = parse_unary(p);
        return e;
    }
    if (p_eat(p, TK_PLUS)) return parse_unary(p);
    return parse_primary(p);
}

static DbExpr *parse_mul(Parser *p) {
    DbExpr *left = parse_unary(p);
    while (!p->err) {
        ExprOp op = 0;
        if (p_eat(p, TK_STAR)) op = OP_MUL;
        else if (p_eat(p, TK_SLASH)) op = OP_DIV;
        else if (p_eat(p, TK_PCT)) op = OP_MOD;
        else break;
        DbExpr *e = expr_new(E_BIN);
        e->op = op;
        e->left = left;
        e->right = parse_unary(p);
        left = e;
    }
    return left;
}

static DbExpr *parse_add(Parser *p) {
    DbExpr *left = parse_mul(p);
    while (!p->err) {
        ExprOp op = 0;
        if (p_eat(p, TK_PLUS)) op = OP_ADD;
        else if (p_eat(p, TK_MINUS)) op = OP_SUB;
        else if (p_eat(p, TK_CONCAT)) op = OP_CONCAT;
        else break;
        DbExpr *e = expr_new(E_BIN);
        e->op = op;
        e->left = left;
        e->right = parse_mul(p);
        left = e;
    }
    return left;
}

static DbExpr *parse_cmp(Parser *p) {
    DbExpr *left = parse_add(p);
    if (p->err) return left;
    if (p_eat_kw(p, "IS")) {
        bool neg = p_eat_kw(p, "NOT");
        p_expect_kw(p, "NULL");
        DbExpr *e = expr_new(E_ISNULL);
        e->left = left;
        e->flag = neg;
        return e;
    }
    bool neg = false;
    if (p_is_kw(p, "NOT")) {
        const Tok *nxt = p_peek(p, 1);
        if (nxt->kind == TK_IDENT && nxt->text &&
            (db_strcasecmp(nxt->text, "IN") == 0 ||
             db_strcasecmp(nxt->text, "LIKE") == 0 ||
             db_strcasecmp(nxt->text, "BETWEEN") == 0)) {
            p_adv(p);
            neg = true;
        }
    }
    if (p_eat_kw(p, "LIKE")) {
        DbExpr *e = expr_new(E_BIN);
        e->op = neg ? OP_NOT_LIKE : OP_LIKE;
        e->left = left;
        e->right = parse_add(p);
        return e;
    }
    if (p_eat_kw(p, "IN")) {
        p_expect(p, TK_LP, "'('");
        DbExpr *e = expr_new(E_IN);
        e->left = left;
        e->flag = neg;
        if (!p_eat(p, TK_RP)) {
            do {
                expr_add_arg(e, parse_expr(p));
            } while (!p->err && p_eat(p, TK_COMMA));
            p_expect(p, TK_RP, "')'");
        }
        return e;
    }
    if (p_eat_kw(p, "BETWEEN")) {
        DbExpr *lo = parse_add(p);
        p_expect_kw(p, "AND");
        DbExpr *hi = parse_add(p);
        DbExpr *e = expr_new(E_BETWEEN);
        e->left = left;
        e->right = lo;
        e->third = hi;
        e->flag = neg;
        return e;
    }
    ExprOp op = 0;
    if (p_eat(p, TK_EQ)) op = OP_EQ;
    else if (p_eat(p, TK_NE)) op = OP_NE;
    else if (p_eat(p, TK_LT)) op = OP_LT;
    else if (p_eat(p, TK_LE)) op = OP_LE;
    else if (p_eat(p, TK_GT)) op = OP_GT;
    else if (p_eat(p, TK_GE)) op = OP_GE;
    if (op) {
        DbExpr *e = expr_new(E_BIN);
        e->op = op;
        e->left = left;
        e->right = parse_add(p);
        return e;
    }
    return left;
}

static DbExpr *parse_not(Parser *p) {
    if (p_eat_kw(p, "NOT")) {
        DbExpr *e = expr_new(E_UNARY);
        e->op = OP_NOT;
        e->left = parse_not(p);
        return e;
    }
    return parse_cmp(p);
}

static DbExpr *parse_and(Parser *p) {
    DbExpr *left = parse_not(p);
    while (!p->err && p_eat_kw(p, "AND")) {
        DbExpr *e = expr_new(E_BIN);
        e->op = OP_AND;
        e->left = left;
        e->right = parse_not(p);
        left = e;
    }
    return left;
}

static DbExpr *parse_expr(Parser *p) {
    DbExpr *left = parse_and(p);
    while (!p->err && p_eat_kw(p, "OR")) {
        DbExpr *e = expr_new(E_BIN);
        e->op = OP_OR;
        e->left = left;
        e->right = parse_and(p);
        left = e;
    }
    return left;
}

/* ============================================================================
 * Expression Evaluator (Row + Aggregate Context)
 * ============================================================================ */

#define MAX_JOIN_SRCS 16

typedef struct {
    const DbTable *tbl;
    char *alias;
} JoinSrc;

typedef struct {
    const DbRow *rows[MAX_JOIN_SRCS];
} JoinTuple;

typedef struct {
    const JoinSrc *srcs;
    int64_t nsrcs;
    const JoinTuple *tuple;        /* Single row context */
    const JoinTuple *group_tuples; /* Group rows for aggregates */
    const int64_t *group_idxs;
    int64_t group_n;
    const void *params;
    /* Optional alias values for HAVING / ORDER BY */
    char **aliases;
    const DbVal *alias_vals;
    int64_t naliases;
} EvalCtx;

static bool is_agg_name(const char *name) {
    if (!name) return false;
    return db_strcasecmp(name, "COUNT") == 0 ||
           db_strcasecmp(name, "SUM") == 0 ||
           db_strcasecmp(name, "AVG") == 0 ||
           db_strcasecmp(name, "MIN") == 0 ||
           db_strcasecmp(name, "MAX") == 0 ||
           db_strcasecmp(name, "GROUP_CONCAT") == 0;
}

static bool expr_has_agg(const DbExpr *e) {
    if (!e) return false;
    if (e->kind == E_FUNC && is_agg_name(e->name)) return true;
    if (expr_has_agg(e->left) || expr_has_agg(e->right) || expr_has_agg(e->third)) return true;
    for (int64_t i = 0; i < e->nargs; i++) {
        if (expr_has_agg(e->args[i])) return true;
    }
    return false;
}

static bool sql_like_match(const char *pat, const char *str) {
    if (!pat || !str) return false;
    while (*pat) {
        if (*pat == '%') {
            while (*pat == '%') pat++;
            if (!*pat) return true;
            while (*str) {
                if (sql_like_match(pat, str)) return true;
                str++;
            }
            return false;
        } else if (*pat == '_') {
            if (!*str) return false;
            pat++; str++;
        } else {
            if (tolower((unsigned char)*pat) != tolower((unsigned char)*str)) return false;
            pat++; str++;
        }
    }
    return *str == '\0';
}

static DbVal eval_expr(const DbExpr *e, const EvalCtx *ctx);

static DbVal eval_agg(const DbExpr *e, const EvalCtx *ctx) {
    int64_t gn = ctx->group_n;
    if (db_strcasecmp(e->name, "COUNT") == 0) {
        if (e->nargs == 0 || (e->nargs == 1 && e->args[0]->kind == E_STAR)) {
            return db_val_int(gn);
        }
        if (!e->flag) {
            int64_t cnt = 0;
            for (int64_t i = 0; i < gn; i++) {
                EvalCtx rc = *ctx;
                rc.tuple = &ctx->group_tuples[ctx->group_idxs[i]];
                rc.group_n = 0;
                DbVal v = eval_expr(e->args[0], &rc);
                if (v.kind != DB_NULL) cnt++;
                db_val_free(&v);
            }
            return db_val_int(cnt);
        } else {
            DbVal *seen = NULL;
            int64_t nseen = 0;
            for (int64_t i = 0; i < gn; i++) {
                EvalCtx rc = *ctx;
                rc.tuple = &ctx->group_tuples[ctx->group_idxs[i]];
                rc.group_n = 0;
                DbVal v = eval_expr(e->args[0], &rc);
                if (v.kind == DB_NULL) continue;
                bool dup = false;
                for (int64_t j = 0; j < nseen; j++) {
                    if (db_val_cmp(&seen[j], &v) == 0) { dup = true; break; }
                }
                if (!dup) {
                    seen = (DbVal *)realloc(seen, (size_t)(nseen + 1) * sizeof(DbVal));
                    seen[nseen++] = v;
                } else {
                    db_val_free(&v);
                }
            }
            for (int64_t j = 0; j < nseen; j++) db_val_free(&seen[j]);
            free(seen);
            return db_val_int(nseen);
        }
    }
    if (db_strcasecmp(e->name, "SUM") == 0 || db_strcasecmp(e->name, "AVG") == 0) {
        if (e->nargs < 1) return db_val_null();
        bool is_avg = db_strcasecmp(e->name, "AVG") == 0;
        double sum = 0.0;
        int64_t isum = 0;
        bool all_int = !is_avg;
        int64_t cnt = 0;
        for (int64_t i = 0; i < gn; i++) {
            EvalCtx rc = *ctx;
            rc.tuple = &ctx->group_tuples[ctx->group_idxs[i]];
            rc.group_n = 0;
            DbVal v = eval_expr(e->args[0], &rc);
            if (v.kind != DB_NULL) {
                cnt++;
                if (v.kind == DB_INT && all_int) {
                    isum += v.i;
                    sum += (double)v.i;
                } else {
                    all_int = false;
                    sum += db_val_as_real(&v);
                }
            }
            db_val_free(&v);
        }
        if (cnt == 0) return db_val_null();
        if (is_avg) return db_val_real(sum / (double)cnt);
        return all_int ? db_val_int(isum) : db_val_real(sum);
    }
    if (db_strcasecmp(e->name, "MIN") == 0 || db_strcasecmp(e->name, "MAX") == 0) {
        if (e->nargs < 1) return db_val_null();
        bool is_min = db_strcasecmp(e->name, "MIN") == 0;
        DbVal best = db_val_null();
        bool have = false;
        for (int64_t i = 0; i < gn; i++) {
            EvalCtx rc = *ctx;
            rc.tuple = &ctx->group_tuples[ctx->group_idxs[i]];
            rc.group_n = 0;
            DbVal v = eval_expr(e->args[0], &rc);
            if (v.kind != DB_NULL) {
                if (!have || (is_min ? db_val_cmp(&v, &best) < 0 : db_val_cmp(&v, &best) > 0)) {
                    db_val_free(&best);
                    best = v;
                    have = true;
                } else {
                    db_val_free(&v);
                }
            }
        }
        return best;
    }
    if (db_strcasecmp(e->name, "GROUP_CONCAT") == 0) {
        if (e->nargs < 1) return db_val_null();
        char *sep = db_strdup(",");
        if (e->nargs >= 2 && gn > 0) {
            EvalCtx rc = *ctx;
            rc.tuple = &ctx->group_tuples[ctx->group_idxs[0]];
            rc.group_n = 0;
            DbVal sv = eval_expr(e->args[1], &rc);
            free(sep);
            sep = db_val_to_cstr(&sv);
            db_val_free(&sv);
        }
        DbBuf out = {0};
        int64_t cnt = 0;
        for (int64_t i = 0; i < gn; i++) {
            EvalCtx rc = *ctx;
            rc.tuple = &ctx->group_tuples[ctx->group_idxs[i]];
            rc.group_n = 0;
            DbVal v = eval_expr(e->args[0], &rc);
            if (v.kind != DB_NULL) {
                if (cnt > 0) db_buf_str(&out, sep);
                db_val_format(&v, &out);
                cnt++;
            }
            db_val_free(&v);
        }
        free(sep);
        if (cnt == 0) { db_buf_free(&out); return db_val_null(); }
        DbVal res = {DB_TEXT, 0, 0.0, out.data ? out.data : db_strdup("")};
        return res;
    }
    return db_val_null();
}

static DbVal eval_col(const char *tname, const char *cname, const EvalCtx *ctx) {
    if (!tname && ctx->aliases && ctx->alias_vals) {
        for (int64_t i = 0; i < ctx->naliases; i++) {
            if (ctx->aliases[i] && db_strcasecmp(ctx->aliases[i], cname) == 0) {
                return db_val_clone(&ctx->alias_vals[i]);
            }
        }
    }
    const JoinTuple *tup = ctx->tuple;
    if (!tup && ctx->group_n > 0) tup = &ctx->group_tuples[ctx->group_idxs[0]];
    if (!tup) return db_val_null();
    for (int64_t s = 0; s < ctx->nsrcs; s++) {
        const DbTable *tbl = ctx->srcs[s].tbl;
        if (!tbl) continue;
        if (tname && db_strcasecmp(ctx->srcs[s].alias, tname) != 0 &&
            db_strcasecmp(tbl->name, tname) != 0) {
            continue;
        }
        int64_t ci = db_find_col(tbl, cname);
        if (ci >= 0) {
            if (!tup->rows[s]) return db_val_null();
            return db_val_clone(&tup->rows[s]->cells[ci]);
        }
    }
    return db_val_null();
}

static DbVal eval_scalar_func(const DbExpr *e, const EvalCtx *ctx) {
    const char *fn = e->name;
    if (db_strcasecmp(fn, "COALESCE") == 0 || db_strcasecmp(fn, "IFNULL") == 0) {
        for (int64_t i = 0; i < e->nargs; i++) {
            DbVal v = eval_expr(e->args[i], ctx);
            if (v.kind != DB_NULL) return v;
        }
        return db_val_null();
    }
    if (db_strcasecmp(fn, "NULLIF") == 0 && e->nargs >= 2) {
        DbVal a = eval_expr(e->args[0], ctx);
        DbVal b = eval_expr(e->args[1], ctx);
        bool eq = (a.kind != DB_NULL && b.kind != DB_NULL && db_val_cmp(&a, &b) == 0);
        db_val_free(&b);
        if (eq) { db_val_free(&a); return db_val_null(); }
        return a;
    }
    if (e->nargs < 1) return db_val_null();
    DbVal a = eval_expr(e->args[0], ctx);
    if (db_strcasecmp(fn, "TYPEOF") == 0) {
        const char *tn = a.kind == DB_NULL ? "null" : a.kind == DB_INT ? "integer" : a.kind == DB_REAL ? "real" : "text";
        db_val_free(&a);
        return db_val_text(tn);
    }
    if (a.kind == DB_NULL) return a;
    if (db_strcasecmp(fn, "LOWER") == 0 || db_strcasecmp(fn, "UPPER") == 0) {
        bool lo = db_strcasecmp(fn, "LOWER") == 0;
        char *s = db_val_to_cstr(&a);
        db_val_free(&a);
        for (char *q = s; *q; q++) *q = (char)(lo ? tolower((unsigned char)*q) : toupper((unsigned char)*q));
        DbVal out = {DB_TEXT, 0, 0.0, s};
        return out;
    }
    if (db_strcasecmp(fn, "LENGTH") == 0) {
        char *s = db_val_to_cstr(&a);
        int64_t n = (int64_t)strlen(s);
        free(s);
        db_val_free(&a);
        return db_val_int(n);
    }
    if (db_strcasecmp(fn, "TRIM") == 0) {
        char *s = db_val_to_cstr(&a);
        db_val_free(&a);
        char *p = s;
        while (*p && isspace((unsigned char)*p)) p++;
        char *end = p + strlen(p);
        while (end > p && isspace((unsigned char)end[-1])) end--;
        DbVal out = db_val_text_n(p, (size_t)(end - p));
        free(s);
        return out;
    }
    if ((db_strcasecmp(fn, "SUBSTR") == 0 || db_strcasecmp(fn, "SUBSTRING") == 0) && e->nargs >= 2) {
        char *s = db_val_to_cstr(&a);
        db_val_free(&a);
        int64_t len = (int64_t)strlen(s);
        DbVal pv = eval_expr(e->args[1], ctx);
        int64_t pos = db_val_as_int(&pv);
        db_val_free(&pv);
        int64_t start = (pos > 0) ? pos - 1 : (pos < 0 ? len + pos : 0);
        if (start < 0) start = 0;
        if (start > len) start = len;
        int64_t take = len - start;
        if (e->nargs >= 3) {
            DbVal lv = eval_expr(e->args[2], ctx);
            take = db_val_as_int(&lv);
            db_val_free(&lv);
            if (take < 0) take = 0;
            if (start + take > len) take = len - start;
        }
        DbVal out = db_val_text_n(s + start, (size_t)take);
        free(s);
        return out;
    }
    if (db_strcasecmp(fn, "REPLACE") == 0 && e->nargs >= 3) {
        char *s = db_val_to_cstr(&a);
        db_val_free(&a);
        DbVal fv = eval_expr(e->args[1], ctx);
        DbVal tv = eval_expr(e->args[2], ctx);
        char *from = db_val_to_cstr(&fv);
        char *to = db_val_to_cstr(&tv);
        db_val_free(&fv); db_val_free(&tv);
        size_t fl = strlen(from);
        DbBuf out = {0};
        if (fl == 0) {
            db_buf_str(&out, s);
        } else {
            const char *p = s;
            while (*p) {
                const char *hit = strstr(p, from);
                if (!hit) { db_buf_str(&out, p); break; }
                db_buf_add(&out, p, (size_t)(hit - p));
                db_buf_str(&out, to);
                p = hit + fl;
            }
        }
        free(s); free(from); free(to);
        DbVal res = {DB_TEXT, 0, 0.0, out.data ? out.data : db_strdup("")};
        return res;
    }
    if (db_strcasecmp(fn, "ABS") == 0) {
        if (a.kind == DB_INT) { int64_t x = a.i < 0 ? -a.i : a.i; return db_val_int(x); }
        double d = fabs(db_val_as_real(&a));
        db_val_free(&a);
        return db_val_real(d);
    }
    if (db_strcasecmp(fn, "ROUND") == 0) {
        double d = db_val_as_real(&a);
        db_val_free(&a);
        int64_t digits = 0;
        if (e->nargs >= 2) {
            DbVal dv = eval_expr(e->args[1], ctx);
            digits = db_val_as_int(&dv);
            db_val_free(&dv);
        }
        double p10 = pow(10.0, (double)digits);
        return db_val_real(round(d * p10) / p10);
    }
    if (db_strcasecmp(fn, "FLOOR") == 0) {
        double d = floor(db_val_as_real(&a));
        db_val_free(&a);
        return db_val_int((int64_t)d);
    }
    if (db_strcasecmp(fn, "CEIL") == 0 || db_strcasecmp(fn, "CEILING") == 0) {
        double d = ceil(db_val_as_real(&a));
        db_val_free(&a);
        return db_val_int((int64_t)d);
    }
    db_val_free(&a);
    return db_val_null();
}

static DbVal eval_expr(const DbExpr *e, const EvalCtx *ctx) {
    if (!e) return db_val_null();
    switch (e->kind) {
        case E_VAL:
            return db_val_clone(&e->val);
        case E_PARAM: {
            if (!ctx || !ctx->params) return db_val_null();
            int64_t n = strand_list_len(ctx->params);
            if (e->param_idx < 0 || e->param_idx >= n) return db_val_null();
            return db_val_text(strand_list_get(ctx->params, e->param_idx));
        }
        case E_COL:
            return eval_col(e->table_name, e->name, ctx);
        case E_CAST: {
            DbVal v = eval_expr(e->left, ctx);
            DbVal out = db_val_coerce(&v, e->cast_type);
            db_val_free(&v);
            return out;
        }
        case E_UNARY: {
            DbVal v = eval_expr(e->left, ctx);
            if (e->op == OP_NOT) {
                if (v.kind == DB_NULL) return db_val_null();
                bool t = db_val_truthy(&v);
                db_val_free(&v);
                return db_val_int(t ? 0 : 1);
            }
            if (v.kind == DB_NULL) return v;
            if (v.kind == DB_INT) return db_val_int(-v.i);
            double d = -db_val_as_real(&v);
            db_val_free(&v);
            return db_val_real(d);
        }
        case E_ISNULL: {
            DbVal v = eval_expr(e->left, ctx);
            bool is_n = (v.kind == DB_NULL);
            db_val_free(&v);
            return db_val_int((e->flag ? !is_n : is_n) ? 1 : 0);
        }
        case E_IN: {
            DbVal lv = eval_expr(e->left, ctx);
            if (lv.kind == DB_NULL) return db_val_null();
            bool matched = false;
            for (int64_t i = 0; i < e->nargs; i++) {
                DbVal rv = eval_expr(e->args[i], ctx);
                if (rv.kind != DB_NULL && db_val_cmp(&lv, &rv) == 0) matched = true;
                db_val_free(&rv);
                if (matched) break;
            }
            db_val_free(&lv);
            return db_val_int((e->flag ? !matched : matched) ? 1 : 0);
        }
        case E_BETWEEN: {
            DbVal v = eval_expr(e->left, ctx);
            DbVal lo = eval_expr(e->right, ctx);
            DbVal hi = eval_expr(e->third, ctx);
            if (v.kind == DB_NULL || lo.kind == DB_NULL || hi.kind == DB_NULL) {
                db_val_free(&v); db_val_free(&lo); db_val_free(&hi);
                return db_val_null();
            }
            bool ok = db_val_cmp(&v, &lo) >= 0 && db_val_cmp(&v, &hi) <= 0;
            db_val_free(&v); db_val_free(&lo); db_val_free(&hi);
            return db_val_int((e->flag ? !ok : ok) ? 1 : 0);
        }
        case E_CASE: {
            DbVal base = e->left ? eval_expr(e->left, ctx) : db_val_null();
            for (int64_t i = 0; i + 1 < e->nargs; i += 2) {
                DbVal cond = eval_expr(e->args[i], ctx);
                bool hit = false;
                if (e->left) {
                    hit = (base.kind != DB_NULL && cond.kind != DB_NULL && db_val_cmp(&base, &cond) == 0);
                } else {
                    hit = db_val_truthy(&cond);
                }
                db_val_free(&cond);
                if (hit) {
                    db_val_free(&base);
                    return eval_expr(e->args[i + 1], ctx);
                }
            }
            db_val_free(&base);
            return e->right ? eval_expr(e->right, ctx) : db_val_null();
        }
        case E_FUNC:
            if (is_agg_name(e->name)) return eval_agg(e, ctx);
            return eval_scalar_func(e, ctx);
        case E_BIN: {
            if (e->op == OP_AND) {
                DbVal a = eval_expr(e->left, ctx);
                if (!db_val_truthy(&a)) { db_val_free(&a); return db_val_int(0); }
                db_val_free(&a);
                DbVal b = eval_expr(e->right, ctx);
                bool ok = db_val_truthy(&b);
                db_val_free(&b);
                return db_val_int(ok ? 1 : 0);
            }
            if (e->op == OP_OR) {
                DbVal a = eval_expr(e->left, ctx);
                if (db_val_truthy(&a)) { db_val_free(&a); return db_val_int(1); }
                db_val_free(&a);
                DbVal b = eval_expr(e->right, ctx);
                bool ok = db_val_truthy(&b);
                db_val_free(&b);
                return db_val_int(ok ? 1 : 0);
            }
            DbVal a = eval_expr(e->left, ctx);
            DbVal b = eval_expr(e->right, ctx);
            if (e->op == OP_CONCAT) {
                if (a.kind == DB_NULL || b.kind == DB_NULL) {
                    db_val_free(&a); db_val_free(&b);
                    return db_val_null();
                }
                DbBuf buf = {0};
                db_val_format(&a, &buf);
                db_val_format(&b, &buf);
                db_val_free(&a); db_val_free(&b);
                DbVal res = {DB_TEXT, 0, 0.0, buf.data ? buf.data : db_strdup("")};
                return res;
            }
            if (a.kind == DB_NULL || b.kind == DB_NULL) {
                db_val_free(&a); db_val_free(&b);
                return db_val_null();
            }
            if (e->op == OP_LIKE || e->op == OP_NOT_LIKE) {
                char *sa = db_val_to_cstr(&a);
                char *sb = db_val_to_cstr(&b);
                bool m = sql_like_match(sb, sa);
                free(sa); free(sb);
                db_val_free(&a); db_val_free(&b);
                return db_val_int((e->op == OP_NOT_LIKE ? !m : m) ? 1 : 0);
            }
            if (e->op >= OP_EQ && e->op <= OP_GE) {
                int c = db_val_cmp(&a, &b);
                db_val_free(&a); db_val_free(&b);
                bool ok = (e->op == OP_EQ) ? (c == 0) :
                          (e->op == OP_NE) ? (c != 0) :
                          (e->op == OP_LT) ? (c < 0) :
                          (e->op == OP_LE) ? (c <= 0) :
                          (e->op == OP_GT) ? (c > 0) : (c >= 0);
                return db_val_int(ok ? 1 : 0);
            }
            bool both_int = (a.kind == DB_INT && b.kind == DB_INT);
            double da = db_val_as_real(&a), db = db_val_as_real(&b);
            int64_t ia = a.i, ib = b.i;
            db_val_free(&a); db_val_free(&b);
            if (e->op == OP_ADD) return both_int ? db_val_int(ia + ib) : db_val_real(da + db);
            if (e->op == OP_SUB) return both_int ? db_val_int(ia - ib) : db_val_real(da - db);
            if (e->op == OP_MUL) return both_int ? db_val_int(ia * ib) : db_val_real(da * db);
            if (e->op == OP_DIV) {
                if (db == 0.0) return db_val_null();
                return (both_int && ib != 0 && ia % ib == 0) ? db_val_int(ia / ib) : db_val_real(da / db);
            }
            if (e->op == OP_MOD) {
                if (ib == 0) return db_val_null();
                return db_val_int(ia % ib);
            }
            return db_val_null();
        }
        default:
            return db_val_null();
    }
}

/* ============================================================================
 * DDL & DML Execution
 * ============================================================================ */

static bool exec_create_table(Parser *p, StrandDb *db) {
    bool if_not_exists = false;
    if (p_eat_kw(p, "IF")) {
        p_expect_kw(p, "NOT");
        p_expect_kw(p, "EXISTS");
        if_not_exists = true;
    }
    char *tname = p_expect_ident(p, "table name");
    if (!tname || p->err) { free(tname); return false; }
    if (!p_expect(p, TK_LP, "'('")) { free(tname); return false; }

    DbTable t = {0};
    t.name = tname;
    t.next_rowid = 1;

    while (!p->err && p_cur(p)->kind != TK_RP && p_cur(p)->kind != TK_EOF) {
        if (p_eat_kw(p, "PRIMARY") || p_eat_kw(p, "UNIQUE") || p_eat_kw(p, "FOREIGN") || p_eat_kw(p, "CHECK") || p_eat_kw(p, "CONSTRAINT")) {
            /* Table-level constraint */
            bool is_pk = db_strcasecmp(p_peek(p, -1)->text, "PRIMARY") == 0;
            bool is_uq = db_strcasecmp(p_peek(p, -1)->text, "UNIQUE") == 0;
            if (is_pk) p_eat_kw(p, "KEY");
            if ((is_pk || is_uq) && p_eat(p, TK_LP)) {
                while (!p->err && p_cur(p)->kind != TK_RP && p_cur(p)->kind != TK_EOF) {
                    if (p_cur(p)->kind == TK_IDENT) {
                        int64_t ci = db_find_col(&t, p_cur(p)->text);
                        if (ci >= 0) {
                            if (is_pk) t.cols[ci].primary_key = true;
                            if (is_uq) t.cols[ci].unique = true;
                        }
                    }
                    p_adv(p);
                }
                p_eat(p, TK_RP);
            } else {
                int depth = 0;
                while (p_cur(p)->kind != TK_EOF && !(depth == 0 && (p_cur(p)->kind == TK_COMMA || p_cur(p)->kind == TK_RP))) {
                    if (p_cur(p)->kind == TK_LP) depth++;
                    else if (p_cur(p)->kind == TK_RP) depth--;
                    p_adv(p);
                }
            }
            if (!p_eat(p, TK_COMMA)) break;
            continue;
        }
        DbColDef col = {0};
        col.name = p_expect_ident(p, "column name");
        if (!col.name || p->err) break;
        if (p_cur(p)->kind == TK_IDENT &&
            !p_is_kw(p, "PRIMARY") && !p_is_kw(p, "NOT") && !p_is_kw(p, "NULL") &&
            !p_is_kw(p, "UNIQUE") && !p_is_kw(p, "DEFAULT") && !p_is_kw(p, "AUTOINCREMENT") &&
            !p_is_kw(p, "REFERENCES")) {
            col.type = parse_col_type_name(p_cur(p)->text);
            p_adv(p);
            if (p_eat(p, TK_LP)) {
                while (p_cur(p)->kind != TK_RP && p_cur(p)->kind != TK_EOF) p_adv(p);
                p_eat(p, TK_RP);
            }
        }
        while (!p->err && p_cur(p)->kind != TK_COMMA && p_cur(p)->kind != TK_RP && p_cur(p)->kind != TK_EOF) {
            if (p_eat_kw(p, "PRIMARY")) {
                p_expect_kw(p, "KEY");
                col.primary_key = true;
                if (p_eat_kw(p, "AUTOINCREMENT")) col.autoinc = true;
            } else if (p_eat_kw(p, "AUTOINCREMENT")) {
                col.autoinc = true;
            } else if (p_eat_kw(p, "NOT")) {
                p_expect_kw(p, "NULL");
                col.not_null = true;
            } else if (p_eat_kw(p, "NULL")) {
                col.not_null = false;
            } else if (p_eat_kw(p, "UNIQUE")) {
                col.unique = true;
            } else if (p_eat_kw(p, "DEFAULT")) {
                DbExpr *de = parse_primary(p);
                EvalCtx empty = {0};
                col.default_val = eval_expr(de, &empty);
                col.has_default = true;
                expr_free(de);
            } else if (p_eat_kw(p, "REFERENCES")) {
                p_adv(p);
                if (p_eat(p, TK_LP)) {
                    while (p_cur(p)->kind != TK_RP && p_cur(p)->kind != TK_EOF) p_adv(p);
                    p_eat(p, TK_RP);
                }
            } else {
                p_adv(p);
            }
        }
        db_table_add_col(&t, col);
        if (!p_eat(p, TK_COMMA)) break;
    }
    p_expect(p, TK_RP, "')'");
    if (p->err) { db_table_free(&t); return false; }

    if (db_find_table(db, t.name)) {
        db_table_free(&t);
        if (if_not_exists) return true;
        db_set_error(db, "table already exists");
        return false;
    }
    if (db->ntables == db->table_cap) {
        int64_t cap = db->table_cap ? db->table_cap * 2 : 8;
        DbTable *arr = (DbTable *)realloc(db->tables, (size_t)cap * sizeof(DbTable));
        if (!arr) { db_table_free(&t); return false; }
        db->tables = arr;
        db->table_cap = cap;
    }
    db->tables[db->ntables++] = t;
    db->changes = 0;
    return db_auto_persist(db);
}

static bool exec_create_index(Parser *p, StrandDb *db, bool unique) {
    bool if_not_exists = false;
    if (p_eat_kw(p, "IF")) {
        p_expect_kw(p, "NOT");
        p_expect_kw(p, "EXISTS");
        if_not_exists = true;
    }
    char *iname = p_expect_ident(p, "index name");
    p_expect_kw(p, "ON");
    char *tname = p_expect_ident(p, "table name");
    p_expect(p, TK_LP, "'('");
    char *cname = p_expect_ident(p, "column name");
    while (!p->err && p_cur(p)->kind != TK_RP && p_cur(p)->kind != TK_EOF) p_adv(p);
    p_expect(p, TK_RP, "')'");
    if (p->err) { free(iname); free(tname); free(cname); return false; }
    for (int64_t i = 0; i < db->nindexes; i++) {
        if (db_strcasecmp(db->indexes[i].name, iname) == 0) {
            free(iname); free(tname); free(cname);
            if (if_not_exists) return true;
            db_set_error(db, "index already exists");
            return false;
        }
    }
    if (db->nindexes == db->index_cap) {
        int64_t cap = db->index_cap ? db->index_cap * 2 : 8;
        DbIndex *arr = (DbIndex *)realloc(db->indexes, (size_t)cap * sizeof(DbIndex));
        if (!arr) { free(iname); free(tname); free(cname); return false; }
        db->indexes = arr;
        db->index_cap = cap;
    }
    db->indexes[db->nindexes].name = iname;
    db->indexes[db->nindexes].table_name = tname;
    db->indexes[db->nindexes].col_name = cname;
    db->indexes[db->nindexes].unique = unique;
    db->nindexes++;
    return db_auto_persist(db);
}

static bool exec_drop(Parser *p, StrandDb *db) {
    if (p_eat_kw(p, "TABLE")) {
        bool if_ex = false;
        if (p_eat_kw(p, "IF")) { p_expect_kw(p, "EXISTS"); if_ex = true; }
        char *tname = p_expect_ident(p, "table name");
        if (!tname || p->err) { free(tname); return false; }
        int64_t idx = db_find_table_idx(db, tname);
        free(tname);
        if (idx < 0) {
            if (if_ex) return true;
            db_set_error(db, "table does not exist");
            return false;
        }
        db_table_free(&db->tables[idx]);
        for (int64_t i = idx; i + 1 < db->ntables; i++) db->tables[i] = db->tables[i + 1];
        db->ntables--;
        return db_auto_persist(db);
    }
    if (p_eat_kw(p, "INDEX")) {
        bool if_ex = false;
        if (p_eat_kw(p, "IF")) { p_expect_kw(p, "EXISTS"); if_ex = true; }
        char *iname = p_expect_ident(p, "index name");
        if (!iname || p->err) { free(iname); return false; }
        for (int64_t i = 0; i < db->nindexes; i++) {
            if (db_strcasecmp(db->indexes[i].name, iname) == 0) {
                free(db->indexes[i].name);
                free(db->indexes[i].table_name);
                free(db->indexes[i].col_name);
                for (int64_t j = i; j + 1 < db->nindexes; j++) db->indexes[j] = db->indexes[j + 1];
                db->nindexes--;
                free(iname);
                return db_auto_persist(db);
            }
        }
        free(iname);
        if (if_ex) return true;
        db_set_error(db, "index does not exist");
        return false;
    }
    db_set_error(db, "expected TABLE or INDEX after DROP");
    return false;
}

static bool exec_alter_table(Parser *p, StrandDb *db) {
    p_expect_kw(p, "TABLE");
    char *tname = p_expect_ident(p, "table name");
    DbTable *t = tname ? db_find_table(db, tname) : NULL;
    free(tname);
    if (!t) { db_set_error(db, "table not found for ALTER TABLE"); return false; }
    if (p_eat_kw(p, "RENAME")) {
        p_expect_kw(p, "TO");
        char *new_name = p_expect_ident(p, "new table name");
        if (!new_name || p->err) { free(new_name); return false; }
        free(t->name);
        t->name = new_name;
        return db_auto_persist(db);
    }
    if (p_eat_kw(p, "ADD")) {
        p_eat_kw(p, "COLUMN");
        DbColDef col = {0};
        col.name = p_expect_ident(p, "column name");
        if (!col.name || p->err) return false;
        if (p_cur(p)->kind == TK_IDENT && !p_is_kw(p, "DEFAULT")) {
            col.type = parse_col_type_name(p_cur(p)->text);
            p_adv(p);
        }
        if (p_eat_kw(p, "DEFAULT")) {
            DbExpr *de = parse_primary(p);
            EvalCtx empty = {0};
            col.default_val = eval_expr(de, &empty);
            col.has_default = true;
            expr_free(de);
        }
        db_table_add_col(t, col);
        for (int64_t r = 0; r < t->nrows; r++) {
            t->rows[r].cells = (DbVal *)realloc(t->rows[r].cells, (size_t)t->ncols * sizeof(DbVal));
            t->rows[r].cells[t->ncols - 1] = col.has_default ? db_val_clone(&col.default_val) : db_val_null();
        }
        return db_auto_persist(db);
    }
    db_set_error(db, "unsupported ALTER TABLE operation");
    return false;
}

static bool exec_insert(Parser *p, StrandDb *db, const void *params) {
    int conflict_mode = 0; /* 0=abort, 1=ignore, 2=replace */
    if (p_eat_kw(p, "OR")) {
        if (p_eat_kw(p, "IGNORE")) conflict_mode = 1;
        else if (p_eat_kw(p, "REPLACE")) conflict_mode = 2;
        else p_adv(p);
    }
    p_expect_kw(p, "INTO");
    char *tname = p_expect_ident(p, "table name");
    DbTable *t = tname ? db_find_table(db, tname) : NULL;
    free(tname);
    if (!t || p->err) {
        if (!p->err) db_set_error(db, "table not found for INSERT");
        return false;
    }

    int64_t *col_idxs = NULL;
    int64_t nspec = 0;
    if (p_eat(p, TK_LP)) {
        do {
            char *cn = p_expect_ident(p, "column name");
            if (!cn || p->err) { free(cn); free(col_idxs); return false; }
            int64_t ci = db_find_col(t, cn);
            free(cn);
            if (ci < 0) {
                free(col_idxs);
                db_set_error(db, "unknown column in INSERT into %s", t->name);
                return false;
            }
            col_idxs = (int64_t *)realloc(col_idxs, (size_t)(nspec + 1) * sizeof(int64_t));
            col_idxs[nspec++] = ci;
        } while (p_eat(p, TK_COMMA));
        p_expect(p, TK_RP, "')'");
    } else {
        nspec = t->ncols;
        col_idxs = (int64_t *)malloc((size_t)nspec * sizeof(int64_t));
        for (int64_t i = 0; i < nspec; i++) col_idxs[i] = i;
    }

    if (!p_expect_kw(p, "VALUES")) { free(col_idxs); return false; }

    int64_t inserted = 0;
    do {
        if (!p_expect(p, TK_LP, "'('")) break;
        DbVal *cells = (DbVal *)calloc((size_t)t->ncols, sizeof(DbVal));
        for (int64_t c = 0; c < t->ncols; c++) {
            cells[c] = t->cols[c].has_default ? db_val_clone(&t->cols[c].default_val) : db_val_null();
        }
        int64_t vi = 0;
        if (!p_eat(p, TK_RP)) {
            do {
                DbExpr *ve = parse_expr(p);
                if (p->err) { expr_free(ve); break; }
                EvalCtx ectx = {0};
                ectx.params = params;
                DbVal v = eval_expr(ve, &ectx);
                expr_free(ve);
                if (vi < nspec) {
                    int64_t dst = col_idxs[vi];
                    db_val_free(&cells[dst]);
                    cells[dst] = db_val_coerce(&v, t->cols[dst].type);
                }
                db_val_free(&v);
                vi++;
            } while (p_eat(p, TK_COMMA));
            p_expect(p, TK_RP, "')'");
        }
        if (p->err || vi != nspec) {
            for (int64_t c = 0; c < t->ncols; c++) db_val_free(&cells[c]);
            free(cells);
            if (!p->err) db_set_error(db, "INSERT value count mismatch");
            free(col_idxs);
            return false;
        }
        for (int64_t c = 0; c < t->ncols; c++) {
            if (t->cols[c].primary_key && t->cols[c].type == COL_INT) {
                if (cells[c].kind == DB_NULL) {
                    cells[c] = db_val_int(t->next_rowid++);
                    db->last_id = cells[c].i;
                } else if (cells[c].kind == DB_INT) {
                    if (cells[c].i >= t->next_rowid) t->next_rowid = cells[c].i + 1;
                    db->last_id = cells[c].i;
                }
            }
        }
        if (conflict_mode == 2) {
            /* OR REPLACE: drop conflicting rows on PK/UNIQUE columns */
            for (int64_t c = 0; c < t->ncols; c++) {
                if ((t->cols[c].primary_key || t->cols[c].unique) && cells[c].kind != DB_NULL) {
                    for (int64_t r = t->nrows - 1; r >= 0; r--) {
                        if (t->rows[r].cells[c].kind != DB_NULL &&
                            db_val_cmp(&t->rows[r].cells[c], &cells[c]) == 0) {
                            for (int64_t k = 0; k < t->ncols; k++) db_val_free(&t->rows[r].cells[k]);
                            free(t->rows[r].cells);
                            for (int64_t j = r; j + 1 < t->nrows; j++) t->rows[j] = t->rows[j + 1];
                            t->nrows--;
                        }
                    }
                }
            }
        }
        if (!db_table_check_constraints(db, t, cells, -1)) {
            for (int64_t c = 0; c < t->ncols; c++) db_val_free(&cells[c]);
            free(cells);
            if (conflict_mode == 1) {
                db_clear_error(db);
                continue;
            }
            free(col_idxs);
            return false;
        }
        db_table_append_row(t, cells);
        inserted++;
    } while (!p->err && p_eat(p, TK_COMMA));

    free(col_idxs);
    if (p->err) return false;
    db->changes = inserted;
    return db_auto_persist(db);
}

static bool exec_update(Parser *p, StrandDb *db, const void *params) {
    char *tname = p_expect_ident(p, "table name");
    DbTable *t = tname ? db_find_table(db, tname) : NULL;
    free(tname);
    if (!t || p->err) {
        if (!p->err) db_set_error(db, "table not found for UPDATE");
        return false;
    }
    if (!p_expect_kw(p, "SET")) return false;
    int64_t *set_cols = NULL;
    DbExpr **set_exprs = NULL;
    int64_t nset = 0;
    do {
        char *cn = p_expect_ident(p, "column name");
        p_expect(p, TK_EQ, "'='");
        DbExpr *ve = parse_expr(p);
        int64_t ci = cn ? db_find_col(t, cn) : -1;
        free(cn);
        if (ci < 0 || p->err) {
            expr_free(ve);
            for (int64_t i = 0; i < nset; i++) expr_free(set_exprs[i]);
            free(set_cols); free(set_exprs);
            if (!p->err) db_set_error(db, "unknown column in UPDATE");
            return false;
        }
        set_cols = (int64_t *)realloc(set_cols, (size_t)(nset + 1) * sizeof(int64_t));
        set_exprs = (DbExpr **)realloc(set_exprs, (size_t)(nset + 1) * sizeof(DbExpr *));
        set_cols[nset] = ci;
        set_exprs[nset] = ve;
        nset++;
    } while (p_eat(p, TK_COMMA));

    DbExpr *where_e = p_eat_kw(p, "WHERE") ? parse_expr(p) : NULL;
    if (p->err) {
        for (int64_t i = 0; i < nset; i++) expr_free(set_exprs[i]);
        free(set_cols); free(set_exprs); expr_free(where_e);
        return false;
    }

    JoinSrc src = { t, t->name };
    int64_t updated = 0;
    for (int64_t r = 0; r < t->nrows; r++) {
        JoinTuple tup = {0};
        tup.rows[0] = &t->rows[r];
        EvalCtx ctx = {0};
        ctx.srcs = &src;
        ctx.nsrcs = 1;
        ctx.tuple = &tup;
        ctx.params = params;
        if (where_e) {
            DbVal wv = eval_expr(where_e, &ctx);
            bool ok = db_val_truthy(&wv);
            db_val_free(&wv);
            if (!ok) continue;
        }
        DbVal *cand = (DbVal *)calloc((size_t)t->ncols, sizeof(DbVal));
        for (int64_t c = 0; c < t->ncols; c++) cand[c] = db_val_clone(&t->rows[r].cells[c]);
        for (int64_t s = 0; s < nset; s++) {
            DbVal nv = eval_expr(set_exprs[s], &ctx);
            int64_t ci = set_cols[s];
            db_val_free(&cand[ci]);
            cand[ci] = db_val_coerce(&nv, t->cols[ci].type);
            db_val_free(&nv);
        }
        if (!db_table_check_constraints(db, t, cand, r)) {
            for (int64_t c = 0; c < t->ncols; c++) db_val_free(&cand[c]);
            free(cand);
            for (int64_t i = 0; i < nset; i++) expr_free(set_exprs[i]);
            free(set_cols); free(set_exprs); expr_free(where_e);
            return false;
        }
        for (int64_t c = 0; c < t->ncols; c++) db_val_free(&t->rows[r].cells[c]);
        free(t->rows[r].cells);
        t->rows[r].cells = cand;
        updated++;
    }
    for (int64_t i = 0; i < nset; i++) expr_free(set_exprs[i]);
    free(set_cols); free(set_exprs); expr_free(where_e);
    db->changes = updated;
    return db_auto_persist(db);
}

static bool exec_delete(Parser *p, StrandDb *db, const void *params) {
    p_expect_kw(p, "FROM");
    char *tname = p_expect_ident(p, "table name");
    DbTable *t = tname ? db_find_table(db, tname) : NULL;
    free(tname);
    if (!t || p->err) {
        if (!p->err) db_set_error(db, "table not found for DELETE");
        return false;
    }
    DbExpr *where_e = p_eat_kw(p, "WHERE") ? parse_expr(p) : NULL;
    if (p->err) { expr_free(where_e); return false; }

    JoinSrc src = { t, t->name };
    int64_t deleted = 0;
    int64_t write_i = 0;
    for (int64_t r = 0; r < t->nrows; r++) {
        bool drop = true;
        if (where_e) {
            JoinTuple tup = {0};
            tup.rows[0] = &t->rows[r];
            EvalCtx ctx = {0};
            ctx.srcs = &src;
            ctx.nsrcs = 1;
            ctx.tuple = &tup;
            ctx.params = params;
            DbVal wv = eval_expr(where_e, &ctx);
            drop = db_val_truthy(&wv);
            db_val_free(&wv);
        }
        if (drop) {
            for (int64_t c = 0; c < t->ncols; c++) db_val_free(&t->rows[r].cells[c]);
            free(t->rows[r].cells);
            deleted++;
        } else {
            t->rows[write_i++] = t->rows[r];
        }
    }
    t->nrows = write_i;
    expr_free(where_e);
    db->changes = deleted;
    return db_auto_persist(db);
}

/* ============================================================================
 * SELECT / JOIN / GROUP BY / HAVING / UNION / ORDER BY / LIMIT / OFFSET
 * ============================================================================ */

typedef struct {
    DbExpr *expr;
    char *alias;
} SelItem;

typedef struct {
    DbExpr *expr;
    bool desc;
} OrderItem;

typedef struct {
    DbVal *cells;
    DbVal *keys;
    int64_t nkeys;
} SortRow;

static const bool *g_sort_desc = NULL;
static int64_t g_sort_nkeys = 0;

static int cmp_sort_row(const void *pa, const void *pb) {
    const SortRow *a = (const SortRow *)pa;
    const SortRow *b = (const SortRow *)pb;
    for (int64_t k = 0; k < g_sort_nkeys; k++) {
        int c = db_val_cmp(&a->keys[k], &b->keys[k]);
        if (c != 0) return g_sort_desc[k] ? -c : c;
    }
    return 0;
}

static bool is_clause_kw(const Parser *p) {
    return p_is_kw(p, "FROM") || p_is_kw(p, "WHERE") || p_is_kw(p, "GROUP") ||
           p_is_kw(p, "HAVING") || p_is_kw(p, "ORDER") || p_is_kw(p, "LIMIT") ||
           p_is_kw(p, "OFFSET") || p_is_kw(p, "UNION") || p_is_kw(p, "JOIN") ||
           p_is_kw(p, "INNER") || p_is_kw(p, "LEFT") || p_is_kw(p, "RIGHT") ||
           p_is_kw(p, "CROSS") || p_is_kw(p, "ON") || p_is_kw(p, "OUTER");
}

static char *default_header_name(const DbExpr *e, int64_t idx) {
    if (e->kind == E_COL && e->name) return db_strdup(e->name);
    if (e->kind == E_FUNC && e->name) {
        DbBuf b = {0};
        db_buf_str(&b, e->name);
        db_buf_ch(&b, '(');
        if (e->nargs == 1 && e->args[0]->kind == E_STAR) db_buf_ch(&b, '*');
        else if (e->nargs >= 1 && e->args[0]->kind == E_COL && e->args[0]->name) db_buf_str(&b, e->args[0]->name);
        db_buf_ch(&b, ')');
        return b.data ? b.data : db_strdup("expr");
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "col_%lld", (long long)(idx + 1));
    return db_strdup(buf);
}

static bool exec_select_core(Parser *p, StrandDb *db, const void *params, DbRes *out, bool allow_union_order) {
    bool distinct = p_eat_kw(p, "DISTINCT");
    SelItem *sels = NULL;
    int64_t nsels = 0;
    do {
        DbExpr *e = parse_expr(p);
        if (p->err) { expr_free(e); break; }
        char *alias = NULL;
        if (p_eat_kw(p, "AS")) {
            alias = p_expect_ident(p, "column alias");
        } else if (p_cur(p)->kind == TK_IDENT && !is_clause_kw(p)) {
            alias = p_expect_ident(p, "column alias");
        }
        sels = (SelItem *)realloc(sels, (size_t)(nsels + 1) * sizeof(SelItem));
        sels[nsels].expr = e;
        sels[nsels].alias = alias;
        nsels++;
    } while (!p->err && p_eat(p, TK_COMMA));

    JoinSrc srcs[MAX_JOIN_SRCS];
    int64_t nsrcs = 0;
    int join_types[MAX_JOIN_SRCS]; /* 0=inner, 1=left, 2=right, 3=cross */
    DbExpr *join_ons[MAX_JOIN_SRCS];
    memset(srcs, 0, sizeof(srcs));
    memset(join_types, 0, sizeof(join_types));
    memset(join_ons, 0, sizeof(join_ons));

    if (!p->err && p_eat_kw(p, "FROM")) {
        char *tname = p_expect_ident(p, "table name");
        DbTable *t = tname ? db_find_table(db, tname) : NULL;
        if (!t) {
            db_set_error(db, "table '%s' not found", tname ? tname : "");
            free(tname);
            p->err = true;
        } else {
            char *alias = NULL;
            if (p_eat_kw(p, "AS")) alias = p_expect_ident(p, "table alias");
            else if (p_cur(p)->kind == TK_IDENT && !is_clause_kw(p)) alias = p_expect_ident(p, "table alias");
            srcs[0].tbl = t;
            srcs[0].alias = alias ? alias : tname;
            if (alias) free(tname);
            nsrcs = 1;
        }
        while (!p->err && nsrcs < MAX_JOIN_SRCS) {
            int jtype = -1;
            if (p_eat_kw(p, "INNER")) { p_expect_kw(p, "JOIN"); jtype = 0; }
            else if (p_eat_kw(p, "LEFT")) { p_eat_kw(p, "OUTER"); p_expect_kw(p, "JOIN"); jtype = 1; }
            else if (p_eat_kw(p, "RIGHT")) { p_eat_kw(p, "OUTER"); p_expect_kw(p, "JOIN"); jtype = 2; }
            else if (p_eat_kw(p, "CROSS")) { p_expect_kw(p, "JOIN"); jtype = 3; }
            else if (p_eat_kw(p, "JOIN")) { jtype = 0; }
            else if (p_eat(p, TK_COMMA)) { jtype = 3; }
            else break;

            char *jtname = p_expect_ident(p, "joined table name");
            DbTable *jt = jtname ? db_find_table(db, jtname) : NULL;
            if (!jt) {
                db_set_error(db, "table '%s' not found", jtname ? jtname : "");
                free(jtname);
                p->err = true;
                break;
            }
            char *jalias = NULL;
            if (p_eat_kw(p, "AS")) jalias = p_expect_ident(p, "table alias");
            else if (p_cur(p)->kind == TK_IDENT && !is_clause_kw(p)) jalias = p_expect_ident(p, "table alias");
            srcs[nsrcs].tbl = jt;
            srcs[nsrcs].alias = jalias ? jalias : jtname;
            if (jalias) free(jtname);
            join_types[nsrcs] = jtype;
            if (jtype != 3 && p_eat_kw(p, "ON")) {
                join_ons[nsrcs] = parse_expr(p);
            }
            nsrcs++;
        }
    }

    DbExpr *where_e = (!p->err && p_eat_kw(p, "WHERE")) ? parse_expr(p) : NULL;

    DbExpr **group_exprs = NULL;
    int64_t ngroup = 0;
    if (!p->err && p_eat_kw(p, "GROUP")) {
        p_expect_kw(p, "BY");
        do {
            DbExpr *ge = parse_expr(p);
            group_exprs = (DbExpr **)realloc(group_exprs, (size_t)(ngroup + 1) * sizeof(DbExpr *));
            group_exprs[ngroup++] = ge;
        } while (!p->err && p_eat(p, TK_COMMA));
    }

    DbExpr *having_e = (!p->err && p_eat_kw(p, "HAVING")) ? parse_expr(p) : NULL;

    /* Expand * and table.* in SELECT list */
    SelItem *exp_sels = NULL;
    int64_t nexp = 0;
    if (!p->err) {
        for (int64_t i = 0; i < nsels; i++) {
            if (sels[i].expr->kind == E_STAR) {
                const char *tfilter = sels[i].expr->table_name;
                for (int64_t s = 0; s < nsrcs; s++) {
                    if (tfilter && db_strcasecmp(srcs[s].alias, tfilter) != 0 &&
                        db_strcasecmp(srcs[s].tbl->name, tfilter) != 0) continue;
                    for (int64_t c = 0; c < srcs[s].tbl->ncols; c++) {
                        DbExpr *ce = expr_new(E_COL);
                        ce->table_name = db_strdup(srcs[s].alias);
                        ce->name = db_strdup(srcs[s].tbl->cols[c].name);
                        exp_sels = (SelItem *)realloc(exp_sels, (size_t)(nexp + 1) * sizeof(SelItem));
                        exp_sels[nexp].expr = ce;
                        exp_sels[nexp].alias = db_strdup(srcs[s].tbl->cols[c].name);
                        nexp++;
                    }
                }
            } else {
                exp_sels = (SelItem *)realloc(exp_sels, (size_t)(nexp + 1) * sizeof(SelItem));
                exp_sels[nexp].expr = sels[i].expr;
                exp_sels[nexp].alias = sels[i].alias ? db_strdup(sels[i].alias) : default_header_name(sels[i].expr, nexp);
                sels[i].expr = NULL;
                nexp++;
            }
        }
    }

    /* Build joined tuples */
    JoinTuple *tuples = NULL;
    int64_t ntuples = 0;
    if (!p->err) {
        if (nsrcs == 0) {
            tuples = (JoinTuple *)calloc(1, sizeof(JoinTuple));
            ntuples = 1;
        } else {
            const DbTable *t0 = srcs[0].tbl;
            if (t0->nrows > 0) {
                tuples = (JoinTuple *)calloc((size_t)t0->nrows, sizeof(JoinTuple));
                for (int64_t r = 0; r < t0->nrows; r++) tuples[r].rows[0] = &t0->rows[r];
                ntuples = t0->nrows;
            }
            for (int64_t s = 1; s < nsrcs; s++) {
                const DbTable *rt = srcs[s].tbl;
                JoinTuple *next = NULL;
                int64_t nnext = 0, ncap = 0;
                int jt = join_types[s];
                if (jt == 2) {
                    /* RIGHT JOIN */
                    for (int64_t rr = 0; rr < rt->nrows; rr++) {
                        bool matched = false;
                        for (int64_t lt = 0; lt < ntuples; lt++) {
                            JoinTuple cand = tuples[lt];
                            cand.rows[s] = &rt->rows[rr];
                            bool ok = true;
                            if (join_ons[s]) {
                                EvalCtx ctx = {0};
                                ctx.srcs = srcs; ctx.nsrcs = s + 1; ctx.tuple = &cand; ctx.params = params;
                                DbVal v = eval_expr(join_ons[s], &ctx);
                                ok = db_val_truthy(&v);
                                db_val_free(&v);
                            }
                            if (ok) {
                                if (nnext == ncap) { ncap = ncap ? ncap * 2 : 16; next = (JoinTuple *)realloc(next, (size_t)ncap * sizeof(JoinTuple)); }
                                next[nnext++] = cand;
                                matched = true;
                            }
                        }
                        if (!matched) {
                            JoinTuple cand = {0};
                            cand.rows[s] = &rt->rows[rr];
                            if (nnext == ncap) { ncap = ncap ? ncap * 2 : 16; next = (JoinTuple *)realloc(next, (size_t)ncap * sizeof(JoinTuple)); }
                            next[nnext++] = cand;
                        }
                    }
                } else {
                    /* INNER / LEFT / CROSS */
                    for (int64_t lt = 0; lt < ntuples; lt++) {
                        bool matched = false;
                        for (int64_t rr = 0; rr < rt->nrows; rr++) {
                            JoinTuple cand = tuples[lt];
                            cand.rows[s] = &rt->rows[rr];
                            bool ok = true;
                            if (join_ons[s]) {
                                EvalCtx ctx = {0};
                                ctx.srcs = srcs; ctx.nsrcs = s + 1; ctx.tuple = &cand; ctx.params = params;
                                DbVal v = eval_expr(join_ons[s], &ctx);
                                ok = db_val_truthy(&v);
                                db_val_free(&v);
                            }
                            if (ok) {
                                if (nnext == ncap) { ncap = ncap ? ncap * 2 : 16; next = (JoinTuple *)realloc(next, (size_t)ncap * sizeof(JoinTuple)); }
                                next[nnext++] = cand;
                                matched = true;
                            }
                        }
                        if (!matched && jt == 1) {
                            JoinTuple cand = tuples[lt];
                            cand.rows[s] = NULL;
                            if (nnext == ncap) { ncap = ncap ? ncap * 2 : 16; next = (JoinTuple *)realloc(next, (size_t)ncap * sizeof(JoinTuple)); }
                            next[nnext++] = cand;
                        }
                    }
                }
                free(tuples);
                tuples = next;
                ntuples = nnext;
            }
        }
    }

    /* Filter WHERE */
    JoinTuple *filtered = NULL;
    int64_t nfilt = 0;
    if (!p->err) {
        if (!where_e) {
            filtered = tuples;
            nfilt = ntuples;
            tuples = NULL;
        } else {
            filtered = (JoinTuple *)malloc((size_t)(ntuples ? ntuples : 1) * sizeof(JoinTuple));
            for (int64_t i = 0; i < ntuples; i++) {
                EvalCtx ctx = {0};
                ctx.srcs = srcs; ctx.nsrcs = nsrcs; ctx.tuple = &tuples[i]; ctx.params = params;
                DbVal v = eval_expr(where_e, &ctx);
                if (db_val_truthy(&v)) filtered[nfilt++] = tuples[i];
                db_val_free(&v);
            }
            free(tuples);
            tuples = NULL;
        }
    }

    /* Determine grouped vs ungrouped */
    bool has_agg = (ngroup > 0) || expr_has_agg(having_e);
    for (int64_t i = 0; !has_agg && i < nexp; i++) {
        if (expr_has_agg(exp_sels[i].expr)) has_agg = true;
    }

    /* Build result table rows */
    DbRes res = {0};
    res.has_result = true;
    res.ncols = nexp;
    res.headers = (char **)calloc((size_t)(nexp ? nexp : 1), sizeof(char *));
    for (int64_t c = 0; c < nexp; c++) res.headers[c] = db_strdup(exp_sels[c].alias);

    typedef struct {
        DbVal *keys;
        int64_t *idxs;
        int64_t count;
        int64_t cap;
    } GroupBucket;
    GroupBucket *buckets = NULL;
    int64_t nbuckets = 0;
    int64_t *row_bucket_map = NULL; /* maps result row -> bucket index for ORDER BY */

    if (!p->err) {
        if (has_agg) {
            if (ngroup == 0) {
                buckets = (GroupBucket *)calloc(1, sizeof(GroupBucket));
                nbuckets = 1;
                if (nfilt > 0) {
                    buckets[0].idxs = (int64_t *)malloc((size_t)nfilt * sizeof(int64_t));
                    for (int64_t i = 0; i < nfilt; i++) buckets[0].idxs[i] = i;
                    buckets[0].count = nfilt;
                }
            } else {
                for (int64_t i = 0; i < nfilt; i++) {
                    EvalCtx ctx = {0};
                    ctx.srcs = srcs; ctx.nsrcs = nsrcs; ctx.tuple = &filtered[i]; ctx.params = params;
                    DbVal *gkeys = (DbVal *)calloc((size_t)ngroup, sizeof(DbVal));
                    for (int64_t g = 0; g < ngroup; g++) gkeys[g] = eval_expr(group_exprs[g], &ctx);
                    int64_t found = -1;
                    for (int64_t b = 0; b < nbuckets; b++) {
                        bool eq = true;
                        for (int64_t g = 0; g < ngroup; g++) {
                            if (db_val_cmp(&buckets[b].keys[g], &gkeys[g]) != 0) { eq = false; break; }
                        }
                        if (eq) { found = b; break; }
                    }
                    if (found < 0) {
                        buckets = (GroupBucket *)realloc(buckets, (size_t)(nbuckets + 1) * sizeof(GroupBucket));
                        found = nbuckets++;
                        memset(&buckets[found], 0, sizeof(GroupBucket));
                        buckets[found].keys = gkeys;
                    } else {
                        for (int64_t g = 0; g < ngroup; g++) db_val_free(&gkeys[g]);
                        free(gkeys);
                    }
                    GroupBucket *bk = &buckets[found];
                    if (bk->count == bk->cap) {
                        bk->cap = bk->cap ? bk->cap * 2 : 8;
                        bk->idxs = (int64_t *)realloc(bk->idxs, (size_t)bk->cap * sizeof(int64_t));
                    }
                    bk->idxs[bk->count++] = i;
                }
            }
            for (int64_t b = 0; b < nbuckets; b++) {
                EvalCtx ctx = {0};
                ctx.srcs = srcs; ctx.nsrcs = nsrcs;
                ctx.group_tuples = filtered;
                ctx.group_idxs = buckets[b].idxs;
                ctx.group_n = buckets[b].count;
                ctx.params = params;

                DbVal *cells = (DbVal *)calloc((size_t)(nexp ? nexp : 1), sizeof(DbVal));
                for (int64_t c = 0; c < nexp; c++) cells[c] = eval_expr(exp_sels[c].expr, &ctx);

                bool keep = true;
                if (having_e) {
                    ctx.aliases = res.headers;
                    ctx.alias_vals = cells;
                    ctx.naliases = nexp;
                    DbVal hv = eval_expr(having_e, &ctx);
                    keep = db_val_truthy(&hv);
                    db_val_free(&hv);
                }
                if (keep) {
                    if (res.nrows == res.row_cap) {
                        res.row_cap = res.row_cap ? res.row_cap * 2 : 16;
                        res.rows = (DbRow *)realloc(res.rows, (size_t)res.row_cap * sizeof(DbRow));
                        row_bucket_map = (int64_t *)realloc(row_bucket_map, (size_t)res.row_cap * sizeof(int64_t));
                    }
                    row_bucket_map[res.nrows] = b;
                    res.rows[res.nrows++].cells = cells;
                } else {
                    for (int64_t c = 0; c < nexp; c++) db_val_free(&cells[c]);
                    free(cells);
                }
            }
        } else {
            for (int64_t i = 0; i < nfilt; i++) {
                EvalCtx ctx = {0};
                ctx.srcs = srcs; ctx.nsrcs = nsrcs; ctx.tuple = &filtered[i]; ctx.params = params;
                DbVal *cells = (DbVal *)calloc((size_t)(nexp ? nexp : 1), sizeof(DbVal));
                for (int64_t c = 0; c < nexp; c++) cells[c] = eval_expr(exp_sels[c].expr, &ctx);
                if (res.nrows == res.row_cap) {
                    res.row_cap = res.row_cap ? res.row_cap * 2 : 16;
                    res.rows = (DbRow *)realloc(res.rows, (size_t)res.row_cap * sizeof(DbRow));
                    row_bucket_map = (int64_t *)realloc(row_bucket_map, (size_t)res.row_cap * sizeof(int64_t));
                }
                row_bucket_map[res.nrows] = i;
                res.rows[res.nrows++].cells = cells;
            }
        }

        if (distinct && res.nrows > 1) {
            int64_t w = 0;
            for (int64_t i = 0; i < res.nrows; i++) {
                bool dup = false;
                for (int64_t j = 0; j < w; j++) {
                    bool eq = true;
                    for (int64_t c = 0; c < nexp; c++) {
                        if (db_val_cmp(&res.rows[i].cells[c], &res.rows[j].cells[c]) != 0) { eq = false; break; }
                    }
                    if (eq) { dup = true; break; }
                }
                if (!dup) {
                    res.rows[w] = res.rows[i];
                    if (row_bucket_map) row_bucket_map[w] = row_bucket_map[i];
                    w++;
                } else {
                    for (int64_t c = 0; c < nexp; c++) db_val_free(&res.rows[i].cells[c]);
                    free(res.rows[i].cells);
                }
            }
            res.nrows = w;
        }
    }

    /* Optional UNION [ALL] */
    bool unioned = false;
    while (!p->err && allow_union_order && p_eat_kw(p, "UNION")) {
        bool union_all = p_eat_kw(p, "ALL");
        p_expect_kw(p, "SELECT");
        DbRes rhs = {0};
        if (!exec_select_core(p, db, params, &rhs, false)) { db_res_free(&rhs); break; }
        if (rhs.ncols != res.ncols) {
            db_set_error(db, "UNION column count mismatch");
            db_res_free(&rhs);
            p->err = true;
            break;
        }
        unioned = true;
        for (int64_t r = 0; r < rhs.nrows; r++) {
            bool dup = false;
            if (!union_all) {
                for (int64_t j = 0; j < res.nrows; j++) {
                    bool eq = true;
                    for (int64_t c = 0; c < res.ncols; c++) {
                        if (db_val_cmp(&rhs.rows[r].cells[c], &res.rows[j].cells[c]) != 0) { eq = false; break; }
                    }
                    if (eq) { dup = true; break; }
                }
            }
            if (!dup) {
                if (res.nrows == res.row_cap) {
                    res.row_cap = res.row_cap ? res.row_cap * 2 : 16;
                    res.rows = (DbRow *)realloc(res.rows, (size_t)res.row_cap * sizeof(DbRow));
                }
                res.rows[res.nrows++] = rhs.rows[r];
                rhs.rows[r].cells = NULL;
            }
        }
        for (int64_t r = 0; r < rhs.nrows; r++) {
            if (rhs.rows[r].cells) {
                for (int64_t c = 0; c < rhs.ncols; c++) db_val_free(&rhs.rows[r].cells[c]);
                free(rhs.rows[r].cells);
            }
        }
        free(rhs.rows);
        rhs.rows = NULL;
        rhs.nrows = 0;
        db_res_free(&rhs);
        if (!union_all && res.nrows > 1) {
            int64_t w = 0;
            for (int64_t i = 0; i < res.nrows; i++) {
                bool dup = false;
                for (int64_t j = 0; j < w; j++) {
                    bool eq = true;
                    for (int64_t c = 0; c < res.ncols; c++) {
                        if (db_val_cmp(&res.rows[i].cells[c], &res.rows[j].cells[c]) != 0) { eq = false; break; }
                    }
                    if (eq) { dup = true; break; }
                }
                if (!dup) {
                    res.rows[w++] = res.rows[i];
                } else {
                    for (int64_t c = 0; c < res.ncols; c++) db_val_free(&res.rows[i].cells[c]);
                    free(res.rows[i].cells);
                }
            }
            res.nrows = w;
        }
    }

    /* ORDER BY */
    OrderItem *orders = NULL;
    int64_t norders = 0;
    if (!p->err && allow_union_order && p_eat_kw(p, "ORDER")) {
        p_expect_kw(p, "BY");
        do {
            DbExpr *oe = parse_expr(p);
            bool desc = false;
            if (p_eat_kw(p, "DESC")) desc = true;
            else p_eat_kw(p, "ASC");
            orders = (OrderItem *)realloc(orders, (size_t)(norders + 1) * sizeof(OrderItem));
            orders[norders].expr = oe;
            orders[norders].desc = desc;
            norders++;
        } while (!p->err && p_eat(p, TK_COMMA));
    }

    if (!p->err && norders > 0 && res.nrows > 1) {
        SortRow *srows = (SortRow *)calloc((size_t)res.nrows, sizeof(SortRow));
        bool *desc_flags = (bool *)calloc((size_t)norders, sizeof(bool));
        for (int64_t k = 0; k < norders; k++) desc_flags[k] = orders[k].desc;
        for (int64_t i = 0; i < res.nrows; i++) {
            srows[i].cells = res.rows[i].cells;
            srows[i].nkeys = norders;
            srows[i].keys = (DbVal *)calloc((size_t)norders, sizeof(DbVal));
            EvalCtx ctx = {0};
            ctx.srcs = srcs; ctx.nsrcs = nsrcs; ctx.params = params;
            ctx.aliases = res.headers; ctx.alias_vals = res.rows[i].cells; ctx.naliases = res.ncols;
            if (!unioned && row_bucket_map) {
                int64_t ref = row_bucket_map[i];
                if (has_agg && ref >= 0 && ref < nbuckets) {
                    ctx.group_tuples = filtered;
                    ctx.group_idxs = buckets[ref].idxs;
                    ctx.group_n = buckets[ref].count;
                } else if (!has_agg && ref >= 0 && ref < nfilt) {
                    ctx.tuple = &filtered[ref];
                }
            }
            for (int64_t k = 0; k < norders; k++) {
                DbExpr *oe = orders[k].expr;
                if (oe->kind == E_VAL && oe->val.kind == DB_INT && oe->val.i >= 1 && oe->val.i <= res.ncols) {
                    srows[i].keys[k] = db_val_clone(&res.rows[i].cells[oe->val.i - 1]);
                } else {
                    srows[i].keys[k] = eval_expr(oe, &ctx);
                }
            }
        }
        g_sort_desc = desc_flags;
        g_sort_nkeys = norders;
        qsort(srows, (size_t)res.nrows, sizeof(SortRow), cmp_sort_row);
        for (int64_t i = 0; i < res.nrows; i++) {
            res.rows[i].cells = srows[i].cells;
            for (int64_t k = 0; k < norders; k++) db_val_free(&srows[i].keys[k]);
            free(srows[i].keys);
        }
        free(srows);
        free(desc_flags);
    }

    /* LIMIT / OFFSET */
    int64_t limit_n = -1, offset_n = 0;
    if (!p->err && allow_union_order && p_eat_kw(p, "LIMIT")) {
        DbExpr *le = parse_expr(p);
        EvalCtx ctx = {0}; ctx.params = params;
        DbVal lv = eval_expr(le, &ctx);
        limit_n = db_val_as_int(&lv);
        db_val_free(&lv); expr_free(le);
        if (p_eat_kw(p, "OFFSET")) {
            DbExpr *oe = parse_expr(p);
            DbVal ov = eval_expr(oe, &ctx);
            offset_n = db_val_as_int(&ov);
            db_val_free(&ov); expr_free(oe);
        } else if (p_eat(p, TK_COMMA)) {
            /* SQLite/MySQL LIMIT offset, count */
            offset_n = limit_n;
            DbExpr *ce = parse_expr(p);
            DbVal cv = eval_expr(ce, &ctx);
            limit_n = db_val_as_int(&cv);
            db_val_free(&cv); expr_free(ce);
        }
    }
    if (!p->err && (limit_n >= 0 || offset_n > 0)) {
        if (offset_n < 0) offset_n = 0;
        int64_t start = offset_n > res.nrows ? res.nrows : offset_n;
        int64_t end = (limit_n >= 0 && start + limit_n < res.nrows) ? start + limit_n : res.nrows;
        for (int64_t i = 0; i < start; i++) {
            for (int64_t c = 0; c < res.ncols; c++) db_val_free(&res.rows[i].cells[c]);
            free(res.rows[i].cells);
        }
        for (int64_t i = end; i < res.nrows; i++) {
            for (int64_t c = 0; c < res.ncols; c++) db_val_free(&res.rows[i].cells[c]);
            free(res.rows[i].cells);
        }
        int64_t kept = end - start;
        for (int64_t i = 0; i < kept; i++) res.rows[i] = res.rows[start + i];
        res.nrows = kept;
    }

    /* Cleanup */
    for (int64_t i = 0; i < nsels; i++) { expr_free(sels[i].expr); free(sels[i].alias); }
    free(sels);
    for (int64_t i = 0; i < nexp; i++) { expr_free(exp_sels[i].expr); free(exp_sels[i].alias); }
    free(exp_sels);
    for (int64_t s = 0; s < nsrcs; s++) { free(srcs[s].alias); expr_free(join_ons[s]); }
    expr_free(where_e);
    for (int64_t g = 0; g < ngroup; g++) expr_free(group_exprs[g]);
    free(group_exprs);
    expr_free(having_e);
    for (int64_t i = 0; i < norders; i++) expr_free(orders[i].expr);
    free(orders);
    for (int64_t b = 0; b < nbuckets; b++) {
        if (buckets[b].keys) {
            for (int64_t g = 0; g < ngroup; g++) db_val_free(&buckets[b].keys[g]);
            free(buckets[b].keys);
        }
        free(buckets[b].idxs);
    }
    free(buckets);
    free(row_bucket_map);
    free(filtered);
    free(tuples);

    if (p->err) {
        db_res_free(&res);
        return false;
    }
    *out = res;
    return true;
}

/* ============================================================================
 * Top-Level SQL Dispatcher & Public API
 * ============================================================================ */

bool db_run_sql(StrandDb *db, const char *sql, const void *params_list, DbRes *out_res) {
    if (!db) return false;
    db_clear_error(db);
    if (out_res) memset(out_res, 0, sizeof(*out_res));

    Parser p = {0};
    p.db = db;
    if (!sql_lex(&p, sql)) {
        parser_free(&p);
        return false;
    }
    int64_t total_changes = 0;
    bool ok = true;
    while (ok && p_cur(&p)->kind != TK_EOF) {
        if (p_eat(&p, TK_SEMI)) continue;
        if (p_eat_kw(&p, "BEGIN")) {
            p_eat_kw(&p, "TRANSACTION");
            ok = strand_db_begin(db);
        } else if (p_eat_kw(&p, "COMMIT") || p_eat_kw(&p, "END")) {
            p_eat_kw(&p, "TRANSACTION");
            ok = strand_db_commit(db);
        } else if (p_eat_kw(&p, "ROLLBACK")) {
            p_eat_kw(&p, "TRANSACTION");
            ok = strand_db_rollback(db);
        } else if (p_eat_kw(&p, "CREATE")) {
            if (p_eat_kw(&p, "TABLE")) ok = exec_create_table(&p, db);
            else if (p_eat_kw(&p, "UNIQUE")) { p_expect_kw(&p, "INDEX"); ok = !p.err && exec_create_index(&p, db, true); }
            else if (p_eat_kw(&p, "INDEX")) ok = exec_create_index(&p, db, false);
            else { db_set_error(db, "unsupported CREATE statement"); ok = false; }
        } else if (p_eat_kw(&p, "DROP")) {
            ok = exec_drop(&p, db);
        } else if (p_eat_kw(&p, "ALTER")) {
            ok = exec_alter_table(&p, db);
        } else if (p_eat_kw(&p, "INSERT")) {
            ok = exec_insert(&p, db, params_list);
            if (ok) total_changes += db->changes;
        } else if (p_eat_kw(&p, "UPDATE")) {
            ok = exec_update(&p, db, params_list);
            if (ok) total_changes += db->changes;
        } else if (p_eat_kw(&p, "DELETE")) {
            ok = exec_delete(&p, db, params_list);
            if (ok) total_changes += db->changes;
        } else if (p_eat_kw(&p, "SELECT")) {
            DbRes r = {0};
            ok = exec_select_core(&p, db, params_list, &r, true);
            if (ok && out_res) {
                db_res_free(out_res);
                *out_res = r;
            } else {
                db_res_free(&r);
            }
        } else if (p_eat_kw(&p, "PRAGMA")) {
            while (p_cur(&p)->kind != TK_SEMI && p_cur(&p)->kind != TK_EOF) p_adv(&p);
        } else {
            db_set_error(db, "unsupported SQL statement starting with '%s'",
                         p_cur(&p)->text ? p_cur(&p)->text : "?");
            ok = false;
        }
        if (ok) p_eat(&p, TK_SEMI);
    }
    if (ok) db->changes = total_changes;
    parser_free(&p);
    return ok;
}

static StrandDb *as_db_sql(void *p) {
    if (!p) return NULL;
    StrandDb *db = (StrandDb *)p;
    return db->magic == STRAND_DB_MAGIC ? db : NULL;
}

int64_t strand_db_exec_params(void *handle, const char *sql, const void *params_list) {
    StrandDb *db = as_db_sql(handle);
    if (!db) return -1;
    db_lock(db);
    int64_t rc = db_run_sql(db, sql, params_list, NULL) ? db->changes : -1;
    db_unlock(db);
    return rc;
}

int64_t strand_db_exec(void *handle, const char *sql) {
    return strand_db_exec_params(handle, sql, NULL);
}

void *strand_db_query_params(void *handle, const char *sql, const void *params_list) {
    StrandDb *db = as_db_sql(handle);
    if (!db) return db_error_table("invalid database handle");
    db_lock(db);
    DbRes res = {0};
    if (!db_run_sql(db, sql, params_list, &res)) {
        char errbuf[512];
        snprintf(errbuf, sizeof(errbuf), "%s", db->last_error);
        db_res_free(&res);
        db_unlock(db);
        return db_error_table(errbuf);
    }
    void *tbl = res.has_result ? db_res_to_strand_table(&res) : db_ok_table();
    db_res_free(&res);
    db_unlock(db);
    return tbl;
}

void *strand_db_query(void *handle, const char *sql) {
    return strand_db_query_params(handle, sql, NULL);
}

void *strand_db_query_one_params(void *handle, const char *sql, const void *params_list) {
    void *m = strand_map_new();
    StrandDb *db = as_db_sql(handle);
    if (!db) return m;
    db_lock(db);
    DbRes res = {0};
    if (db_run_sql(db, sql, params_list, &res) && res.has_result && res.nrows > 0) {
        for (int64_t c = 0; c < res.ncols; c++) {
            char *v = db_val_to_cstr(&res.rows[0].cells[c]);
            strand_map_set(m, res.headers[c] ? res.headers[c] : "", v);
            free(v);
        }
    }
    db_res_free(&res);
    db_unlock(db);
    return m;
}

void *strand_db_query_one(void *handle, const char *sql) {
    return strand_db_query_one_params(handle, sql, NULL);
}

char *strand_db_scalar_params(void *handle, const char *sql, const void *params_list) {
    StrandDb *db = as_db_sql(handle);
    if (!db) return db_text_dup("");
    db_lock(db);
    DbRes res = {0};
    char *out = NULL;
    if (db_run_sql(db, sql, params_list, &res) && res.has_result && res.nrows > 0 && res.ncols > 0) {
        char *s = db_val_to_cstr(&res.rows[0].cells[0]);
        out = db_text_dup(s);
        free(s);
    } else {
        out = db_text_dup("");
    }
    db_res_free(&res);
    db_unlock(db);
    return out;
}

char *strand_db_scalar(void *handle, const char *sql) {
    return strand_db_scalar_params(handle, sql, NULL);
}

void *strand_db_run_oneshot(const char *path, const char *sql) {
    void *db = strand_db_open(path);
    if (!db) return db_error_table("could not open database");
    StrandDb *sdb = as_db_sql(db);
    if (sdb->last_error[0]) {
        void *err = db_error_table(sdb->last_error);
        strand_db_close(db);
        return err;
    }
    void *tbl = strand_db_query(db, sql);
    strand_db_close(db);
    return tbl;
}
