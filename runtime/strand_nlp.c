/* Pure-C11 NLP: Tokenization, N-Grams, Vocabulary, TF-IDF, Embeddings, BM25 & Vector Index */
#include "strand_num_int.h"
#include "strand_rt.h"
#include <ctype.h>

#define STRAND_VOCAB_MAGIC 0x564F4342 /* 'VOCB' */
#define STRAND_VIDX_MAGIC  0x56494458 /* 'VIDX' */

static char *nlp_strdup_data(const char *s) {
    if (!s) s = "";
    size_t len = strlen(s);
    char *out = (char *)strand_data_new((int64_t)(len + 1), 1);
    if (out) { memcpy(out, s, len + 1); strand_data_set_len(out, (int64_t)len); }
    return out;
}

static char *nlp_strdup_c(const char *s, size_t len) {
    char *p = (char *)malloc(len + 1);
    if (p) { memcpy(p, s, len); p[len] = '\0'; }
    return p;
}

static uint64_t fnv1a_hash(const char *s, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)(unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* ============================================================================
 * Tokenization, N-Grams, Word Frequencies
 * ============================================================================ */

typedef struct {
    char **items;
    int32_t len;
    int32_t cap;
} TokVec;

static void tokvec_push(TokVec *tv, const char *s, size_t len) {
    if (tv->len >= tv->cap) {
        int32_t nc = tv->cap ? tv->cap * 2 : 32;
        char **na = (char **)realloc(tv->items, (size_t)nc * sizeof(char *));
        if (!na) return;
        tv->items = na; tv->cap = nc;
    }
    char *copy = (char *)malloc(len + 1);
    for (size_t i = 0; i < len; i++) copy[i] = (char)tolower((unsigned char)s[i]);
    copy[len] = '\0';
    tv->items[tv->len++] = copy;
}

static void tokvec_free(TokVec *tv) {
    for (int32_t i = 0; i < tv->len; i++) free(tv->items[i]);
    free(tv->items);
    tv->items = NULL; tv->len = tv->cap = 0;
}

static void tokenize_raw(const char *text, TokVec *out) {
    if (!text) return;
    const char *p = text;
    while (*p) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        const char *start = p;
        while (*p && (isalnum((unsigned char)*p) || (*p == '\'' && isalpha((unsigned char)p[1])))) p++;
        tokvec_push(out, start, (size_t)(p - start));
    }
}

void *strand_nlp_tokenize(const char *text) {
    void *lst = strand_list_new();
    TokVec tv = {0};
    tokenize_raw(text, &tv);
    for (int32_t i = 0; i < tv.len; i++) strand_list_push(lst, tv.items[i]);
    tokvec_free(&tv);
    return lst;
}

void *strand_nlp_ngrams(const void *tokens_list, int64_t n) {
    void *out = strand_list_new();
    if (!tokens_list || n < 1) return out;
    int64_t len = strand_list_len(tokens_list);
    if (len < n) return out;
    for (int64_t i = 0; i <= len - n; i++) {
        size_t tot = 0;
        for (int64_t j = 0; j < n; j++) {
            const char *t = strand_list_get(tokens_list, i + j);
            tot += (t ? strlen(t) : 0) + (j > 0 ? 1 : 0);
        }
        char *buf = (char *)malloc(tot + 1);
        size_t pos = 0;
        for (int64_t j = 0; j < n; j++) {
            const char *t = strand_list_get(tokens_list, i + j);
            if (!t) t = "";
            if (j > 0) buf[pos++] = ' ';
            size_t tl = strlen(t);
            memcpy(buf + pos, t, tl);
            pos += tl;
        }
        buf[pos] = '\0';
        strand_list_push(out, buf);
        free(buf);
    }
    return out;
}

void *strand_nlp_word_freq(const char *text) {
    void *mp = strand_map_new();
    TokVec tv = {0};
    tokenize_raw(text, &tv);
    for (int32_t i = 0; i < tv.len; i++) {
        int64_t cur = strand_map_has(mp, tv.items[i]) ? (int64_t)llround(strand_map_num(mp, tv.items[i])) : 0;
        strand_map_set_i64(mp, tv.items[i], cur + 1);
    }
    tokvec_free(&tv);
    return mp;
}

/* ============================================================================
 * Similarity Helpers
 * ============================================================================ */

double strand_nlp_dot_sim(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa), *b = nd_check(pb);
    if (!a || !b || a->size == 0 || a->size != b->size) return 0.0;
    double s = 0.0;
    for (int64_t i = 0; i < a->size; i++) s += a->data[i] * b->data[i];
    return s;
}

double strand_nlp_cosine_sim(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa), *b = nd_check(pb);
    if (!a || !b || a->size == 0 || a->size != b->size) return 0.0;
    double dot = 0.0, na = 0.0, nb = 0.0;
    for (int64_t i = 0; i < a->size; i++) {
        dot += a->data[i] * b->data[i];
        na += a->data[i] * a->data[i];
        nb += b->data[i] * b->data[i];
    }
    double denom = sqrt(na) * sqrt(nb);
    return denom > 1e-15 ? dot / denom : 0.0;
}

double strand_nlp_l2_dist(const void *pa, const void *pb) {
    const StrandArray *a = nd_check(pa), *b = nd_check(pb);
    if (!a || !b || a->size == 0 || a->size != b->size) return 0.0;
    double s = 0.0;
    for (int64_t i = 0; i < a->size; i++) {
        double d = a->data[i] - b->data[i];
        s += d * d;
    }
    return sqrt(s);
}

/* ============================================================================
 * Vocabulary, TF-IDF & Dense Embeddings
 * ============================================================================ */

typedef struct {
    char *word;
    int32_t count;
    int32_t df;
} WordStat;

typedef struct {
    uint32_t magic;
    int32_t size;
    char **words;
    double *idf;
    int32_t n_docs;
    /* Open-addressing hash table for O(1) word -> id lookup */
    int32_t ht_cap;
    int32_t *ht_ids; /* -1 = empty */
} StrandVocab;

static inline StrandVocab *vocab_check(const void *p) {
    if (!p) return NULL;
    const StrandVocab *v = (const StrandVocab *)p;
    if (v->magic != STRAND_VOCAB_MAGIC) return NULL;
    return (StrandVocab *)v;
}

static void vocab_rebuild_ht(StrandVocab *v) {
    free(v->ht_ids);
    int32_t cap = 64;
    while (cap < v->size * 3) cap *= 2;
    v->ht_cap = cap;
    v->ht_ids = (int32_t *)malloc((size_t)cap * sizeof(int32_t));
    for (int32_t i = 0; i < cap; i++) v->ht_ids[i] = -1;
    uint32_t mask = (uint32_t)(cap - 1);
    for (int32_t i = 0; i < v->size; i++) {
        uint32_t slot = (uint32_t)fnv1a_hash(v->words[i], strlen(v->words[i])) & mask;
        while (v->ht_ids[slot] != -1) slot = (slot + 1) & mask;
        v->ht_ids[slot] = i;
    }
}

static int32_t vocab_lookup(const StrandVocab *v, const char *w) {
    if (!v || !w || v->ht_cap == 0) return -1;
    uint32_t mask = (uint32_t)(v->ht_cap - 1);
    uint32_t slot = (uint32_t)fnv1a_hash(w, strlen(w)) & mask;
    while (v->ht_ids[slot] != -1) {
        int32_t id = v->ht_ids[slot];
        if (strcmp(v->words[id], w) == 0) return id;
        slot = (slot + 1) & mask;
    }
    return -1;
}

static int cmp_wordstat(const void *a, const void *b) {
    const WordStat *x = (const WordStat *)a, *y = (const WordStat *)b;
    if (y->count != x->count) return (y->count > x->count) ? 1 : -1;
    return strcmp(x->word, y->word);
}

void *strand_nlp_vocab_new(void) {
    StrandVocab *v = (StrandVocab *)calloc(1, sizeof(StrandVocab));
    if (!v) return NULL;
    v->magic = STRAND_VOCAB_MAGIC;
    return v;
}

void strand_vocab_fit(void *pv, const void *docs_list, int64_t max_vocab) {
    StrandVocab *v = vocab_check(pv);
    if (!v || !docs_list) return;
    /* Clear existing */
    for (int32_t i = 0; i < v->size; i++) free(v->words[i]);
    free(v->words); free(v->idf); free(v->ht_ids);
    v->words = NULL; v->idf = NULL; v->ht_ids = NULL; v->size = 0; v->ht_cap = 0;

    int64_t ndocs = strand_list_len(docs_list);
    v->n_docs = (int32_t)ndocs;

    /* Count words + document frequency via dynamic open-addressing map */
    int32_t cap = 256, nwords = 0;
    WordStat *ws = (WordStat *)calloc((size_t)cap, sizeof(WordStat));
    int32_t *seen_doc = (int32_t *)malloc((size_t)cap * sizeof(int32_t));
    for (int32_t i = 0; i < cap; i++) seen_doc[i] = -1;

    for (int64_t d = 0; d < ndocs; d++) {
        const char *doc = strand_list_get(docs_list, d);
        TokVec tv = {0};
        tokenize_raw(doc, &tv);
        for (int32_t i = 0; i < tv.len; i++) {
            const char *w = tv.items[i];
            if (nwords * 2 >= cap) {
                int32_t ncap = cap * 2;
                WordStat *nws = (WordStat *)calloc((size_t)ncap, sizeof(WordStat));
                int32_t *nseen = (int32_t *)malloc((size_t)ncap * sizeof(int32_t));
                for (int32_t k = 0; k < ncap; k++) nseen[k] = -1;
                uint32_t nmask = (uint32_t)(ncap - 1);
                for (int32_t k = 0; k < cap; k++) {
                    if (!ws[k].word) continue;
                    uint32_t s = (uint32_t)fnv1a_hash(ws[k].word, strlen(ws[k].word)) & nmask;
                    while (nws[s].word) s = (s + 1) & nmask;
                    nws[s] = ws[k];
                    nseen[s] = seen_doc[k];
                }
                free(ws); free(seen_doc);
                ws = nws; seen_doc = nseen; cap = ncap;
            }
            uint32_t mask = (uint32_t)(cap - 1);
            uint32_t s = (uint32_t)fnv1a_hash(w, strlen(w)) & mask;
            while (ws[s].word && strcmp(ws[s].word, w) != 0) s = (s + 1) & mask;
            if (!ws[s].word) {
                ws[s].word = nlp_strdup_c(w, strlen(w));
                ws[s].count = 1;
                ws[s].df = 1;
                seen_doc[s] = (int32_t)d;
                nwords++;
            } else {
                ws[s].count++;
                if (seen_doc[s] != (int32_t)d) {
                    ws[s].df++;
                    seen_doc[s] = (int32_t)d;
                }
            }
        }
        tokvec_free(&tv);
    }

    WordStat *flat = (WordStat *)malloc((size_t)(nwords > 0 ? nwords : 1) * sizeof(WordStat));
    int32_t fn = 0;
    for (int32_t i = 0; i < cap; i++) if (ws[i].word) flat[fn++] = ws[i];
    free(ws); free(seen_doc);
    qsort(flat, (size_t)fn, sizeof(WordStat), cmp_wordstat);

    const char *specials[4] = {"<pad>", "<unk>", "<bos>", "<eos>"};
    int32_t lim = (max_vocab > 4 && (int32_t)max_vocab < fn + 4) ? (int32_t)max_vocab : (fn + 4);
    v->size = lim;
    v->words = (char **)malloc((size_t)lim * sizeof(char *));
    v->idf = (double *)malloc((size_t)lim * sizeof(double));
    for (int32_t i = 0; i < 4 && i < lim; i++) {
        v->words[i] = nlp_strdup_c(specials[i], strlen(specials[i]));
        v->idf[i] = 1.0;
    }
    for (int32_t i = 0; i < fn; i++) {
        if (i + 4 < lim) {
            v->words[i + 4] = flat[i].word;
            v->idf[i + 4] = log((1.0 + (double)ndocs) / (1.0 + (double)flat[i].df)) + 1.0;
        } else {
            free(flat[i].word);
        }
    }
    free(flat);
    vocab_rebuild_ht(v);
}

int64_t strand_vocab_size(const void *pv) {
    const StrandVocab *v = vocab_check(pv);
    return v ? v->size : 0;
}

void *strand_vocab_encode(const void *pv, const char *text) {
    const StrandVocab *v = vocab_check(pv);
    if (!v || v->size == 0) return nd_alloc_1d(0);
    TokVec tv = {0};
    tokenize_raw(text, &tv);
    StrandArray *out = nd_alloc_1d(tv.len);
    for (int32_t i = 0; i < tv.len; i++) {
        int32_t id = vocab_lookup(v, tv.items[i]);
        out->data[i] = (double)(id >= 0 ? id : 1); /* 1 = <unk> */
    }
    tokvec_free(&tv);
    return out;
}

char *strand_vocab_decode(const void *pv, const void *pids) {
    const StrandVocab *v = vocab_check(pv);
    const StrandArray *ids = nd_check(pids);
    if (!v || !ids || v->size == 0 || ids->size == 0) return nlp_strdup_data("");
    size_t cap = 128, len = 0;
    char *buf = (char *)malloc(cap);
    buf[0] = '\0';
    for (int64_t i = 0; i < ids->size; i++) {
        int64_t id = (int64_t)llround(ids->data[i]);
        const char *w = (id >= 0 && id < v->size) ? v->words[id] : "<unk>";
        size_t wl = strlen(w);
        if (len + wl + 2 >= cap) {
            cap = (len + wl + 2) * 2;
            buf = (char *)realloc(buf, cap);
        }
        if (i > 0) buf[len++] = ' ';
        memcpy(buf + len, w, wl);
        len += wl;
        buf[len] = '\0';
    }
    char *out = nlp_strdup_data(buf);
    free(buf);
    return out;
}

static void tfidf_fill_row(const StrandVocab *v, const char *doc, double *row) {
    memset(row, 0, (size_t)v->size * sizeof(double));
    TokVec tv = {0};
    tokenize_raw(doc, &tv);
    for (int32_t i = 0; i < tv.len; i++) {
        int32_t id = vocab_lookup(v, tv.items[i]);
        if (id >= 4 && id < v->size) row[id] += 1.0;
    }
    tokvec_free(&tv);
    double nrm = 0.0;
    for (int32_t j = 4; j < v->size; j++) {
        if (row[j] > 0.0) {
            double tf = 1.0 + log(row[j]); /* sublinear TF */
            row[j] = tf * v->idf[j];
            nrm += row[j] * row[j];
        }
    }
    nrm = sqrt(nrm);
    if (nrm > 1e-15) {
        for (int32_t j = 4; j < v->size; j++) row[j] /= nrm;
    }
}

void *strand_vocab_tfidf(const void *pv, const void *docs_list) {
    const StrandVocab *v = vocab_check(pv);
    if (!v || !docs_list || v->size == 0) return nd_alloc_2d(0, 0);
    int64_t ndocs = strand_list_len(docs_list);
    StrandArray *mat = nd_alloc_2d(ndocs, v->size);
    for (int64_t d = 0; d < ndocs; d++) {
        tfidf_fill_row(v, strand_list_get(docs_list, d), mat->data + d * v->size);
    }
    return mat;
}

void *strand_vocab_tfidf_query(const void *pv, const char *text) {
    const StrandVocab *v = vocab_check(pv);
    if (!v || v->size == 0) return nd_alloc_1d(0);
    StrandArray *vec = nd_alloc_1d(v->size);
    tfidf_fill_row(v, text, vec->data);
    return vec;
}

void *strand_vocab_embed(const void *pv, const char *text, int64_t dim) {
    const StrandVocab *v = vocab_check(pv);
    if (dim < 1) dim = 64;
    StrandArray *vec = nd_alloc_1d(dim);
    TokVec tv = {0};
    tokenize_raw(text, &tv);
    /* Signed random-projection / feature-hashing with IDF weighting over unigrams + char trigrams */
    for (int32_t i = 0; i < tv.len; i++) {
        const char *w = tv.items[i];
        size_t wl = strlen(w);
        double weight = 1.0;
        if (v && v->size > 0) {
            int32_t id = vocab_lookup(v, w);
            if (id >= 4) weight = v->idf[id];
        }
        uint64_t h1 = fnv1a_hash(w, wl);
        uint64_t h2 = fnv1a_hash(w, wl) ^ 0x9E3779B97F4A7C15ULL;
        for (int k = 0; k < 4; k++) {
            uint64_t hk = (h1 + (uint64_t)k * 0x517CC1B727220A95ULL) ^ (h2 >> (k * 7));
            int64_t bucket = (int64_t)(hk % (uint64_t)dim);
            double sign = ((hk >> 63) & 1) ? -1.0 : 1.0;
            vec->data[bucket] += sign * weight;
        }
        /* Also hash bigrams for phrase sensitivity */
        if (i + 1 < tv.len) {
            char bg[128];
            snprintf(bg, sizeof(bg), "%s_%s", w, tv.items[i + 1]);
            uint64_t hb = fnv1a_hash(bg, strlen(bg));
            int64_t bucket = (int64_t)(hb % (uint64_t)dim);
            double sign = ((hb >> 62) & 1) ? -1.0 : 1.0;
            vec->data[bucket] += sign * weight * 0.5;
        }
    }
    tokvec_free(&tv);
    double nrm = 0.0;
    for (int64_t j = 0; j < dim; j++) nrm += vec->data[j] * vec->data[j];
    nrm = sqrt(nrm);
    if (nrm > 1e-15) for (int64_t j = 0; j < dim; j++) vec->data[j] /= nrm;
    return vec;
}

void strand_vocab_free(void *pv) {
    StrandVocab *v = vocab_check(pv);
    if (!v) return;
    for (int32_t i = 0; i < v->size; i++) free(v->words[i]);
    free(v->words);
    free(v->idf);
    free(v->ht_ids);
    v->magic = 0;
    free(v);
}

/* ============================================================================
 * Okapi BM25 Ranked Retrieval
 * ============================================================================ */

typedef struct { int64_t idx; double score; } RankItem;
static int cmp_rank_desc(const void *a, const void *b) {
    double x = ((const RankItem *)a)->score, y = ((const RankItem *)b)->score;
    return (y > x) - (y < x);
}
static int cmp_rank_asc(const void *a, const void *b) {
    double x = ((const RankItem *)a)->score, y = ((const RankItem *)b)->score;
    return (x > y) - (x < y);
}

void *strand_nlp_bm25_search(const void *docs_list, const char *query, int64_t top_k) {
    if (!docs_list) return strand_csv_from_grid(NULL, 0, 0);
    int64_t N = strand_list_len(docs_list);
    if (N <= 0) return strand_csv_from_grid(NULL, 0, 0);
    TokVec qtoks = {0};
    tokenize_raw(query, &qtoks);

    TokVec *dtoks = (TokVec *)calloc((size_t)N, sizeof(TokVec));
    double avgdl = 0.0;
    for (int64_t d = 0; d < N; d++) {
        tokenize_raw(strand_list_get(docs_list, d), &dtoks[d]);
        avgdl += (double)dtoks[d].len;
    }
    avgdl = avgdl > 0.0 ? avgdl / (double)N : 1.0;

    RankItem *ranks = (RankItem *)malloc((size_t)N * sizeof(RankItem));
    const double k1 = 1.5, b = 0.75;
    for (int64_t d = 0; d < N; d++) {
        ranks[d].idx = d;
        ranks[d].score = 0.0;
    }
    for (int32_t qi = 0; qi < qtoks.len; qi++) {
        const char *qt = qtoks.items[qi];
        int64_t df = 0;
        for (int64_t d = 0; d < N; d++) {
            for (int32_t j = 0; j < dtoks[d].len; j++) {
                if (strcmp(dtoks[d].items[j], qt) == 0) { df++; break; }
            }
        }
        double idf = log(((double)N - (double)df + 0.5) / ((double)df + 0.5) + 1.0);
        for (int64_t d = 0; d < N; d++) {
            int32_t tf = 0;
            for (int32_t j = 0; j < dtoks[d].len; j++)
                if (strcmp(dtoks[d].items[j], qt) == 0) tf++;
            if (tf > 0) {
                double dl = (double)dtoks[d].len;
                ranks[d].score += idf * ((double)tf * (k1 + 1.0)) / ((double)tf + k1 * (1.0 - b + b * dl / avgdl));
            }
        }
    }
    qsort(ranks, (size_t)N, sizeof(RankItem), cmp_rank_desc);
    int64_t K = (top_k > 0 && top_k < N) ? top_k : N;

    int64_t rows = K + 1, cols = 4;
    char **cells = (char **)malloc((size_t)(rows * cols) * sizeof(char *));
    cells[0] = nlp_strdup_data("rank");
    cells[1] = nlp_strdup_data("doc_id");
    cells[2] = nlp_strdup_data("score");
    cells[3] = nlp_strdup_data("text");
    for (int64_t r = 0; r < K; r++) {
        char b0[32], b1[32], b2[48];
        snprintf(b0, sizeof(b0), "%lld", (long long)(r + 1));
        snprintf(b1, sizeof(b1), "%lld", (long long)ranks[r].idx);
        snprintf(b2, sizeof(b2), "%.6f", ranks[r].score);
        const char *txt = strand_list_get(docs_list, ranks[r].idx);
        cells[(r + 1) * cols + 0] = nlp_strdup_data(b0);
        cells[(r + 1) * cols + 1] = nlp_strdup_data(b1);
        cells[(r + 1) * cols + 2] = nlp_strdup_data(b2);
        cells[(r + 1) * cols + 3] = nlp_strdup_data(txt ? txt : "");
    }
    for (int64_t d = 0; d < N; d++) tokvec_free(&dtoks[d]);
    free(dtoks); free(ranks); tokvec_free(&qtoks);
    return strand_csv_from_grid(cells, rows, cols);
}

/* ============================================================================
 * Vector Similarity Search Index (Cosine + L2 + Binary Persistence)
 * ============================================================================ */

typedef struct {
    uint32_t magic;
    int32_t dim;
    int32_t count;
    int32_t cap;
    char **labels;
    double *vecs;     /* raw vectors: count * dim */
    double *norm_vecs;/* L2-normalized vectors: count * dim */
} StrandVecIndex;

static inline StrandVecIndex *vidx_check(const void *p) {
    if (!p) return NULL;
    const StrandVecIndex *v = (const StrandVecIndex *)p;
    if (v->magic != STRAND_VIDX_MAGIC) return NULL;
    return (StrandVecIndex *)v;
}

void *strand_nlp_index_new(int64_t dim) {
    StrandVecIndex *idx = (StrandVecIndex *)calloc(1, sizeof(StrandVecIndex));
    if (!idx) return NULL;
    idx->magic = STRAND_VIDX_MAGIC;
    idx->dim = (int32_t)(dim > 0 ? dim : 1);
    return idx;
}

void strand_vidx_add(void *pidx, const char *label, const void *pvec) {
    StrandVecIndex *idx = vidx_check(pidx);
    const StrandArray *vec = nd_check(pvec);
    if (!idx || !vec || vec->size != idx->dim) return;
    if (idx->count >= idx->cap) {
        int32_t nc = idx->cap ? idx->cap * 2 : 32;
        idx->labels = (char **)realloc(idx->labels, (size_t)nc * sizeof(char *));
        idx->vecs = (double *)realloc(idx->vecs, (size_t)nc * (size_t)idx->dim * sizeof(double));
        idx->norm_vecs = (double *)realloc(idx->norm_vecs, (size_t)nc * (size_t)idx->dim * sizeof(double));
        idx->cap = nc;
    }
    int32_t i = idx->count++;
    const char *lb = label ? label : "";
    idx->labels[i] = nlp_strdup_c(lb, strlen(lb));
    double *dst = idx->vecs + (int64_t)i * idx->dim;
    double *ndst = idx->norm_vecs + (int64_t)i * idx->dim;
    double nrm = 0.0;
    for (int32_t j = 0; j < idx->dim; j++) {
        dst[j] = vec->data[j];
        nrm += vec->data[j] * vec->data[j];
    }
    nrm = sqrt(nrm);
    for (int32_t j = 0; j < idx->dim; j++) ndst[j] = nrm > 1e-15 ? dst[j] / nrm : 0.0;
}

int64_t strand_vidx_len(const void *pidx) {
    const StrandVecIndex *idx = vidx_check(pidx);
    return idx ? idx->count : 0;
}

static void *vidx_search_impl(const void *pidx, const void *pq, int64_t top_k, bool use_l2) {
    const StrandVecIndex *idx = vidx_check(pidx);
    const StrandArray *q = nd_check(pq);
    if (!idx || !q || idx->count == 0 || q->size != idx->dim) return strand_csv_from_grid(NULL, 0, 0);

    double *qn = NULL;
    if (!use_l2) {
        qn = (double *)malloc((size_t)idx->dim * sizeof(double));
        double nrm = 0.0;
        for (int32_t j = 0; j < idx->dim; j++) nrm += q->data[j] * q->data[j];
        nrm = sqrt(nrm);
        for (int32_t j = 0; j < idx->dim; j++) qn[j] = nrm > 1e-15 ? q->data[j] / nrm : 0.0;
    }

    RankItem *ranks = (RankItem *)malloc((size_t)idx->count * sizeof(RankItem));
    for (int32_t i = 0; i < idx->count; i++) {
        ranks[i].idx = i;
        if (use_l2) {
            const double *v = idx->vecs + (int64_t)i * idx->dim;
            double s = 0.0;
            for (int32_t j = 0; j < idx->dim; j++) { double d = v[j] - q->data[j]; s += d * d; }
            ranks[i].score = sqrt(s);
        } else {
            const double *v = idx->norm_vecs + (int64_t)i * idx->dim;
            double dot = 0.0;
            for (int32_t j = 0; j < idx->dim; j++) dot += v[j] * qn[j];
            ranks[i].score = dot;
        }
    }
    free(qn);
    qsort(ranks, (size_t)idx->count, sizeof(RankItem), use_l2 ? cmp_rank_asc : cmp_rank_desc);

    int64_t K = (top_k > 0 && top_k < idx->count) ? top_k : idx->count;
    int64_t rows = K + 1, cols = 3;
    char **cells = (char **)malloc((size_t)(rows * cols) * sizeof(char *));
    cells[0] = nlp_strdup_data("rank");
    cells[1] = nlp_strdup_data("label");
    cells[2] = nlp_strdup_data(use_l2 ? "distance" : "score");
    for (int64_t r = 0; r < K; r++) {
        char b0[32], b2[48];
        snprintf(b0, sizeof(b0), "%lld", (long long)(r + 1));
        snprintf(b2, sizeof(b2), "%.6f", ranks[r].score);
        cells[(r + 1) * cols + 0] = nlp_strdup_data(b0);
        cells[(r + 1) * cols + 1] = nlp_strdup_data(idx->labels[ranks[r].idx]);
        cells[(r + 1) * cols + 2] = nlp_strdup_data(b2);
    }
    free(ranks);
    return strand_csv_from_grid(cells, rows, cols);
}

void *strand_vidx_search(const void *pidx, const void *pq, int64_t top_k) {
    return vidx_search_impl(pidx, pq, top_k, false);
}

void *strand_vidx_search_l2(const void *pidx, const void *pq, int64_t top_k) {
    return vidx_search_impl(pidx, pq, top_k, true);
}

bool strand_vidx_save(const void *pidx, const char *path) {
    const StrandVecIndex *idx = vidx_check(pidx);
    if (!idx || !path || !*path) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    const char magic[8] = {'S','V','I','X','0','0','0','1'};
    bool ok = (fwrite(magic, 1, 8, f) == 8)
           && (fwrite(&idx->dim, sizeof(int32_t), 1, f) == 1)
           && (fwrite(&idx->count, sizeof(int32_t), 1, f) == 1);
    for (int32_t i = 0; ok && i < idx->count; i++) {
        int32_t ll = (int32_t)strlen(idx->labels[i]);
        ok = (fwrite(&ll, sizeof(int32_t), 1, f) == 1)
          && (ll == 0 || fwrite(idx->labels[i], 1, (size_t)ll, f) == (size_t)ll)
          && (fwrite(idx->vecs + (int64_t)i * idx->dim, sizeof(double), (size_t)idx->dim, f) == (size_t)idx->dim);
    }
    fclose(f);
    return ok;
}

void *strand_nlp_load_index(const char *path) {
    if (!path || !*path) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char magic[8];
    int32_t dim = 0, cnt = 0;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "SVIX0001", 8) != 0
        || fread(&dim, sizeof(int32_t), 1, f) != 1 || fread(&cnt, sizeof(int32_t), 1, f) != 1
        || dim <= 0 || cnt < 0) {
        fclose(f);
        return NULL;
    }
    StrandVecIndex *idx = (StrandVecIndex *)strand_nlp_index_new(dim);
    StrandArray *tmp = nd_alloc_1d(dim);
    for (int32_t i = 0; i < cnt; i++) {
        int32_t ll = 0;
        if (fread(&ll, sizeof(int32_t), 1, f) != 1 || ll < 0 || ll > 65536) break;
        char *lb = (char *)malloc((size_t)ll + 1);
        if (ll > 0 && fread(lb, 1, (size_t)ll, f) != (size_t)ll) { free(lb); break; }
        lb[ll] = '\0';
        if (fread(tmp->data, sizeof(double), (size_t)dim, f) != (size_t)dim) { free(lb); break; }
        strand_vidx_add(idx, lb, tmp);
        free(lb);
    }
    strand_nd_free(tmp);
    fclose(f);
    return idx;
}

void strand_vidx_free(void *pidx) {
    StrandVecIndex *idx = vidx_check(pidx);
    if (!idx) return;
    for (int32_t i = 0; i < idx->count; i++) free(idx->labels[i]);
    free(idx->labels);
    free(idx->vecs);
    free(idx->norm_vecs);
    idx->magic = 0;
    free(idx);
}
