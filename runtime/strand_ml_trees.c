#include "strand_ml_int.h"

/* ============================================================================
 * Strand Native CART Decision Trees, Random Forests & Gradient Boosted Trees
 * ============================================================================ */

void ml_tree_free(MlTree *t) {
    if (!t) return;
    if (t->nodes) {
        for (int32_t i = 0; i < t->count; i++) free(t->nodes[i].probs);
        free(t->nodes);
    }
    free(t->importances);
    memset(t, 0, sizeof(*t));
}

static int32_t tree_add_node(MlTree *t) {
    if (t->count >= t->cap) {
        int32_t ncap = t->cap ? t->cap * 2 : 64;
        MlTreeNode *nn = (MlTreeNode *)realloc(t->nodes, (size_t)ncap * sizeof(MlTreeNode));
        if (!nn) return -1;
        t->nodes = nn;
        t->cap = ncap;
    }
    int32_t idx = t->count++;
    memset(&t->nodes[idx], 0, sizeof(MlTreeNode));
    t->nodes[idx].feature = -1;
    t->nodes[idx].left = -1;
    t->nodes[idx].right = -1;
    return idx;
}

typedef struct { double val; int32_t row; } SplitPair;
static int cmp_sp(const void *a, const void *b) {
    double x = ((const SplitPair *)a)->val, y = ((const SplitPair *)b)->val;
    return (x > y) - (x < y);
}

/* ============================================================================
 * CART Classification Tree Builder (Gini Impurity)
 * ============================================================================ */

static int32_t build_clf_rec(MlTree *t, const double *X, const int32_t *y_idx,
                             const double *classes, int32_t d, int32_t K,
                             const int32_t *rows, int32_t n, int32_t depth,
                             int32_t max_feat, uint64_t *rng) {
    int32_t nid = tree_add_node(t);
    if (nid < 0) return -1;

    int32_t *counts = (int32_t *)calloc((size_t)K, sizeof(int32_t));
    for (int32_t i = 0; i < n; i++) counts[y_idx[rows[i]]]++;
    int32_t best_c = 0;
    double gini = 1.0;
    for (int32_t c = 0; c < K; c++) {
        if (counts[c] > counts[best_c]) best_c = c;
        double p = (double)counts[c] / (double)n;
        gini -= p * p;
    }

    t->nodes[nid].value = classes[best_c];
    t->nodes[nid].n_classes = K;
    t->nodes[nid].probs = (double *)malloc((size_t)K * sizeof(double));
    for (int32_t c = 0; c < K; c++) t->nodes[nid].probs[c] = (double)counts[c] / (double)n;

    if (depth >= t->max_depth || n < t->min_samples_split || gini <= 1e-12) {
        free(counts);
        return nid;
    }

    /* Feature subset selection */
    int32_t *feats = (int32_t *)malloc((size_t)d * sizeof(int32_t));
    for (int32_t f = 0; f < d; f++) feats[f] = f;
    int32_t nf = d;
    if (max_feat > 0 && max_feat < d) {
        for (int32_t i = 0; i < max_feat; i++) {
            int32_t j = i + (int32_t)(ml_rng_next(rng) % (uint64_t)(d - i));
            int32_t tmp = feats[i]; feats[i] = feats[j]; feats[j] = tmp;
        }
        nf = max_feat;
    }

    SplitPair *pairs = (SplitPair *)malloc((size_t)n * sizeof(SplitPair));
    int32_t *lcnt = (int32_t *)malloc((size_t)K * sizeof(int32_t));
    int32_t best_feat = -1;
    double best_thresh = 0.0;
    double best_gain = 1e-12;

    for (int32_t fi = 0; fi < nf; fi++) {
        int32_t f = feats[fi];
        for (int32_t i = 0; i < n; i++) {
            pairs[i].val = X[(int64_t)rows[i] * d + f];
            pairs[i].row = rows[i];
        }
        qsort(pairs, (size_t)n, sizeof(SplitPair), cmp_sp);
        memset(lcnt, 0, (size_t)K * sizeof(int32_t));

        for (int32_t i = 0; i < n - 1; i++) {
            lcnt[y_idx[pairs[i].row]]++;
            if (pairs[i].val >= pairs[i + 1].val - 1e-15) continue;
            int32_t nl = i + 1, nr = n - nl;
            double gl = 1.0, gr = 1.0;
            for (int32_t c = 0; c < K; c++) {
                double pl = (double)lcnt[c] / (double)nl;
                double pr = (double)(counts[c] - lcnt[c]) / (double)nr;
                gl -= pl * pl;
                gr -= pr * pr;
            }
            double w_gini = ((double)nl * gl + (double)nr * gr) / (double)n;
            double gain = gini - w_gini;
            if (gain > best_gain) {
                best_gain = gain;
                best_feat = f;
                best_thresh = 0.5 * (pairs[i].val + pairs[i + 1].val);
            }
        }
    }

    free(counts); free(feats); free(pairs); free(lcnt);
    if (best_feat < 0) return nid;

    int32_t *lrows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int32_t *rrows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int32_t nl = 0, nr = 0;
    for (int32_t i = 0; i < n; i++) {
        if (X[(int64_t)rows[i] * d + best_feat] <= best_thresh) lrows[nl++] = rows[i];
        else rrows[nr++] = rows[i];
    }
    if (nl == 0 || nr == 0) { free(lrows); free(rrows); return nid; }

    t->importances[best_feat] += best_gain * (double)n;
    t->nodes[nid].feature = best_feat;
    t->nodes[nid].threshold = best_thresh;
    int32_t lid = build_clf_rec(t, X, y_idx, classes, d, K, lrows, nl, depth + 1, max_feat, rng);
    int32_t rid = build_clf_rec(t, X, y_idx, classes, d, K, rrows, nr, depth + 1, max_feat, rng);
    t->nodes[nid].left = lid;
    t->nodes[nid].right = rid;
    free(lrows); free(rrows);
    return nid;
}

/* ============================================================================
 * CART Regression Tree Builder (Variance / MSE Reduction + Optional GBDT Newton)
 * ============================================================================ */

static int32_t build_reg_rec(MlTree *t, const double *X, const double *y,
                             const double *hess, int32_t d,
                             const int32_t *rows, int32_t n, int32_t depth,
                             int32_t max_feat, uint64_t *rng) {
    int32_t nid = tree_add_node(t);
    if (nid < 0) return -1;

    double sum = 0.0, sum2 = 0.0, hsum = 0.0;
    for (int32_t i = 0; i < n; i++) {
        double v = y[rows[i]];
        sum += v; sum2 += v * v;
        if (hess) hsum += hess[rows[i]];
    }
    double mean = sum / (double)n;
    double var = (sum2 / (double)n) - mean * mean;
    if (var < 0.0) var = 0.0;

    t->nodes[nid].value = (hess && hsum > 1e-12) ? (sum / hsum) : mean;
    if (depth >= t->max_depth || n < t->min_samples_split || var <= 1e-12) return nid;

    int32_t *feats = (int32_t *)malloc((size_t)d * sizeof(int32_t));
    for (int32_t f = 0; f < d; f++) feats[f] = f;
    int32_t nf = d;
    if (max_feat > 0 && max_feat < d) {
        for (int32_t i = 0; i < max_feat; i++) {
            int32_t j = i + (int32_t)(ml_rng_next(rng) % (uint64_t)(d - i));
            int32_t tmp = feats[i]; feats[i] = feats[j]; feats[j] = tmp;
        }
        nf = max_feat;
    }

    SplitPair *pairs = (SplitPair *)malloc((size_t)n * sizeof(SplitPair));
    int32_t best_feat = -1;
    double best_thresh = 0.0;
    double best_gain = 1e-12;

    for (int32_t fi = 0; fi < nf; fi++) {
        int32_t f = feats[fi];
        for (int32_t i = 0; i < n; i++) {
            pairs[i].val = X[(int64_t)rows[i] * d + f];
            pairs[i].row = rows[i];
        }
        qsort(pairs, (size_t)n, sizeof(SplitPair), cmp_sp);
        double lsum = 0.0, lsum2 = 0.0;
        for (int32_t i = 0; i < n - 1; i++) {
            double yv = y[pairs[i].row];
            lsum += yv; lsum2 += yv * yv;
            if (pairs[i].val >= pairs[i + 1].val - 1e-15) continue;
            int32_t nl = i + 1, nr = n - nl;
            double rsum = sum - lsum, rsum2 = sum2 - lsum2;
            double vl = lsum2 / (double)nl - (lsum / (double)nl) * (lsum / (double)nl);
            double vr = rsum2 / (double)nr - (rsum / (double)nr) * (rsum / (double)nr);
            double w_var = ((double)nl * vl + (double)nr * vr) / (double)n;
            double gain = var - w_var;
            if (gain > best_gain) {
                best_gain = gain;
                best_feat = f;
                best_thresh = 0.5 * (pairs[i].val + pairs[i + 1].val);
            }
        }
    }

    free(feats); free(pairs);
    if (best_feat < 0) return nid;

    int32_t *lrows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int32_t *rrows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int32_t nl = 0, nr = 0;
    for (int32_t i = 0; i < n; i++) {
        if (X[(int64_t)rows[i] * d + best_feat] <= best_thresh) lrows[nl++] = rows[i];
        else rrows[nr++] = rows[i];
    }
    if (nl == 0 || nr == 0) { free(lrows); free(rrows); return nid; }

    t->importances[best_feat] += best_gain * (double)n;
    t->nodes[nid].feature = best_feat;
    t->nodes[nid].threshold = best_thresh;
    int32_t lid = build_reg_rec(t, X, y, hess, d, lrows, nl, depth + 1, max_feat, rng);
    int32_t rid = build_reg_rec(t, X, y, hess, d, rrows, nr, depth + 1, max_feat, rng);
    t->nodes[nid].left = lid;
    t->nodes[nid].right = rid;
    free(lrows); free(rrows);
    return nid;
}

static const MlTreeNode *tree_traverse(const MlTree *t, const double *row) {
    if (!t || t->count == 0) return NULL;
    int32_t idx = 0;
    while (t->nodes[idx].feature >= 0) {
        int32_t f = t->nodes[idx].feature;
        int32_t next = (row[f] <= t->nodes[idx].threshold) ? t->nodes[idx].left : t->nodes[idx].right;
        if (next < 0 || next >= t->count) break;
        idx = next;
    }
    return &t->nodes[idx];
}

static void normalize_importances(StrandModel *m) {
    int32_t d = m->n_features;
    free(m->feat_imp);
    m->feat_imp = (double *)calloc((size_t)d, sizeof(double));
    double total = 0.0;
    for (int32_t ti = 0; ti < m->n_trees_fitted; ti++) {
        if (!m->trees[ti].importances) continue;
        for (int32_t f = 0; f < d; f++) {
            m->feat_imp[f] += m->trees[ti].importances[f];
            total += m->trees[ti].importances[f];
        }
    }
    if (total > 1e-15) {
        for (int32_t f = 0; f < d; f++) m->feat_imp[f] /= total;
    }
}

/* ============================================================================
 * Public Tree / Ensemble Fitters
 * ============================================================================ */

void ml_fit_tree_clf(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int32_t n = (int32_t)X->shape[0], d = (int32_t)X->shape[1];
    m->n_features = d;
    m->n_classes = ml_extract_classes(y, &m->classes);
    int32_t *y_idx = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int32_t *rows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    for (int32_t i = 0; i < n; i++) {
        y_idx[i] = ml_class_index(m->classes, m->n_classes, y->data[i]);
        rows[i] = i;
    }
    m->trees = (MlTree *)calloc(1, sizeof(MlTree));
    m->n_trees_fitted = 1;
    m->trees[0].max_depth = m->hp_max_depth > 0 ? m->hp_max_depth : 12;
    m->trees[0].min_samples_split = m->hp_min_split >= 2 ? m->hp_min_split : 2;
    m->trees[0].n_features = d;
    m->trees[0].n_classes = m->n_classes;
    m->trees[0].importances = (double *)calloc((size_t)d, sizeof(double));
    uint64_t rng = m->hp_seed ? m->hp_seed : 42;
    build_clf_rec(&m->trees[0], X->data, y_idx, m->classes, d, m->n_classes, rows, n, 0, d, &rng);
    normalize_importances(m);
    m->fitted = 1;
    free(y_idx); free(rows);
}

void ml_fit_tree_reg(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int32_t n = (int32_t)X->shape[0], d = (int32_t)X->shape[1];
    m->n_features = d;
    int32_t *rows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    for (int32_t i = 0; i < n; i++) rows[i] = i;
    m->trees = (MlTree *)calloc(1, sizeof(MlTree));
    m->n_trees_fitted = 1;
    m->trees[0].max_depth = m->hp_max_depth > 0 ? m->hp_max_depth : 12;
    m->trees[0].min_samples_split = m->hp_min_split >= 2 ? m->hp_min_split : 2;
    m->trees[0].n_features = d;
    m->trees[0].importances = (double *)calloc((size_t)d, sizeof(double));
    uint64_t rng = m->hp_seed ? m->hp_seed : 42;
    build_reg_rec(&m->trees[0], X->data, y->data, NULL, d, rows, n, 0, d, &rng);
    normalize_importances(m);
    m->fitted = 1;
    free(rows);
}

void ml_fit_rf_clf(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int32_t n = (int32_t)X->shape[0], d = (int32_t)X->shape[1];
    int32_t nt = m->hp_n_trees > 0 ? m->hp_n_trees : 30;
    int32_t mf = (int32_t)sqrt((double)d);
    if (mf < 1) mf = 1;
    m->n_features = d;
    m->n_classes = ml_extract_classes(y, &m->classes);
    int32_t *y_idx = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int32_t *boot = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    for (int32_t i = 0; i < n; i++) y_idx[i] = ml_class_index(m->classes, m->n_classes, y->data[i]);

    m->trees = (MlTree *)calloc((size_t)nt, sizeof(MlTree));
    m->n_trees_fitted = nt;
    uint64_t rng = m->hp_seed ? m->hp_seed : 42;
    for (int32_t ti = 0; ti < nt; ti++) {
        for (int32_t i = 0; i < n; i++) boot[i] = (int32_t)(ml_rng_next(&rng) % (uint64_t)n);
        m->trees[ti].max_depth = m->hp_max_depth > 0 ? m->hp_max_depth : 10;
        m->trees[ti].min_samples_split = 2;
        m->trees[ti].n_features = d;
        m->trees[ti].n_classes = m->n_classes;
        m->trees[ti].importances = (double *)calloc((size_t)d, sizeof(double));
        build_clf_rec(&m->trees[ti], X->data, y_idx, m->classes, d, m->n_classes, boot, n, 0, mf, &rng);
    }
    normalize_importances(m);
    m->fitted = 1;
    free(y_idx); free(boot);
}

void ml_fit_rf_reg(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int32_t n = (int32_t)X->shape[0], d = (int32_t)X->shape[1];
    int32_t nt = m->hp_n_trees > 0 ? m->hp_n_trees : 30;
    int32_t mf = d; /* matches scikit-learn RandomForestRegressor default max_features=1.0 */
    if (mf < 1) mf = 1;
    m->n_features = d;
    int32_t *boot = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    m->trees = (MlTree *)calloc((size_t)nt, sizeof(MlTree));
    m->n_trees_fitted = nt;
    uint64_t rng = m->hp_seed ? m->hp_seed : 42;
    for (int32_t ti = 0; ti < nt; ti++) {
        for (int32_t i = 0; i < n; i++) boot[i] = (int32_t)(ml_rng_next(&rng) % (uint64_t)n);
        m->trees[ti].max_depth = m->hp_max_depth > 0 ? m->hp_max_depth : 10;
        m->trees[ti].min_samples_split = 2;
        m->trees[ti].n_features = d;
        m->trees[ti].importances = (double *)calloc((size_t)d, sizeof(double));
        build_reg_rec(&m->trees[ti], X->data, y->data, NULL, d, boot, n, 0, mf, &rng);
    }
    normalize_importances(m);
    m->fitted = 1;
    free(boot);
}

void ml_fit_gbdt_reg(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int32_t n = (int32_t)X->shape[0], d = (int32_t)X->shape[1];
    int32_t nt = m->hp_n_trees > 0 ? m->hp_n_trees : 50;
    double lr = m->hp_lr > 0.0 ? m->hp_lr : 0.1;
    m->n_features = d;

    double mean = 0.0;
    for (int32_t i = 0; i < n; i++) mean += y->data[i];
    mean /= (double)n;
    m->base_pred = mean;

    double *pred = (double *)malloc((size_t)n * sizeof(double));
    double *res = (double *)malloc((size_t)n * sizeof(double));
    int32_t *rows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    for (int32_t i = 0; i < n; i++) { pred[i] = mean; rows[i] = i; }

    m->trees = (MlTree *)calloc((size_t)nt, sizeof(MlTree));
    m->n_trees_fitted = nt;
    uint64_t rng = 12345;
    for (int32_t ti = 0; ti < nt; ti++) {
        for (int32_t i = 0; i < n; i++) res[i] = y->data[i] - pred[i];
        m->trees[ti].max_depth = m->hp_max_depth > 0 ? m->hp_max_depth : 3;
        m->trees[ti].min_samples_split = 2;
        m->trees[ti].n_features = d;
        m->trees[ti].importances = (double *)calloc((size_t)d, sizeof(double));
        build_reg_rec(&m->trees[ti], X->data, res, NULL, d, rows, n, 0, d, &rng);
        for (int32_t i = 0; i < n; i++) {
            const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
            if (leaf) pred[i] += lr * leaf->value;
        }
    }
    normalize_importances(m);
    m->fitted = 1;
    free(pred); free(res); free(rows);
}

void ml_fit_gbdt_clf(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int32_t n = (int32_t)X->shape[0], d = (int32_t)X->shape[1];
    int32_t nt = m->hp_n_trees > 0 ? m->hp_n_trees : 50;
    double lr = m->hp_lr > 0.0 ? m->hp_lr : 0.1;
    m->n_features = d;
    m->n_classes = ml_extract_classes(y, &m->classes);

    double pos = 0.0;
    double *yb = (double *)malloc((size_t)n * sizeof(double));
    for (int32_t i = 0; i < n; i++) {
        yb[i] = (ml_class_index(m->classes, m->n_classes, y->data[i]) > 0) ? 1.0 : 0.0;
        pos += yb[i];
    }
    double p0 = (pos + 1.0) / ((double)n + 2.0);
    m->base_pred = log(p0 / (1.0 - p0));

    double *F = (double *)malloc((size_t)n * sizeof(double));
    double *grad = (double *)malloc((size_t)n * sizeof(double));
    double *hess = (double *)malloc((size_t)n * sizeof(double));
    int32_t *rows = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    for (int32_t i = 0; i < n; i++) { F[i] = m->base_pred; rows[i] = i; }

    m->trees = (MlTree *)calloc((size_t)nt, sizeof(MlTree));
    m->n_trees_fitted = nt;
    uint64_t rng = 54321;
    for (int32_t ti = 0; ti < nt; ti++) {
        for (int32_t i = 0; i < n; i++) {
            double pr = 1.0 / (1.0 + exp(-F[i]));
            grad[i] = yb[i] - pr;
            hess[i] = pr * (1.0 - pr);
            if (hess[i] < 1e-6) hess[i] = 1e-6;
        }
        m->trees[ti].max_depth = m->hp_max_depth > 0 ? m->hp_max_depth : 3;
        m->trees[ti].min_samples_split = 2;
        m->trees[ti].n_features = d;
        m->trees[ti].importances = (double *)calloc((size_t)d, sizeof(double));
        build_reg_rec(&m->trees[ti], X->data, grad, hess, d, rows, n, 0, d, &rng);
        for (int32_t i = 0; i < n; i++) {
            const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
            if (leaf) F[i] += lr * leaf->value;
        }
    }
    normalize_importances(m);
    m->fitted = 1;
    free(yb); free(F); free(grad); free(hess); free(rows);
}

/* ============================================================================
 * Tree & Ensemble Prediction
 * ============================================================================ */

StrandArray *ml_predict_trees(const StrandModel *m, const StrandArray *X, bool proba) {
    int32_t n = (int32_t)X->shape[0], d = m->n_features;
    if (m->kind == ML_TREE_REG || m->kind == ML_RF_REG) {
        StrandArray *out = nd_alloc_1d(n);
        for (int32_t i = 0; i < n; i++) {
            double s = 0.0;
            for (int32_t ti = 0; ti < m->n_trees_fitted; ti++) {
                const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
                if (leaf) s += leaf->value;
            }
            out->data[i] = s / (double)(m->n_trees_fitted > 0 ? m->n_trees_fitted : 1);
        }
        return out;
    }
    if (m->kind == ML_GBDT_REG) {
        double lr = m->hp_lr > 0.0 ? m->hp_lr : 0.1;
        StrandArray *out = nd_alloc_1d(n);
        for (int32_t i = 0; i < n; i++) {
            double s = m->base_pred;
            for (int32_t ti = 0; ti < m->n_trees_fitted; ti++) {
                const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
                if (leaf) s += lr * leaf->value;
            }
            out->data[i] = s;
        }
        return out;
    }
    if (m->kind == ML_GBDT_CLF) {
        double lr = m->hp_lr > 0.0 ? m->hp_lr : 0.1;
        if (proba) {
            StrandArray *out = nd_alloc_2d(n, 2);
            for (int32_t i = 0; i < n; i++) {
                double f = m->base_pred;
                for (int32_t ti = 0; ti < m->n_trees_fitted; ti++) {
                    const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
                    if (leaf) f += lr * leaf->value;
                }
                double p1 = 1.0 / (1.0 + exp(-f));
                out->data[i * 2] = 1.0 - p1;
                out->data[i * 2 + 1] = p1;
            }
            return out;
        }
        StrandArray *out = nd_alloc_1d(n);
        for (int32_t i = 0; i < n; i++) {
            double f = m->base_pred;
            for (int32_t ti = 0; ti < m->n_trees_fitted; ti++) {
                const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
                if (leaf) f += lr * leaf->value;
            }
            double p1 = 1.0 / (1.0 + exp(-f));
            out->data[i] = (p1 >= 0.5 && m->n_classes > 1) ? m->classes[1] : m->classes[0];
        }
        return out;
    }
    /* ML_TREE_CLF / ML_RF_CLF */
    int32_t K = m->n_classes > 0 ? m->n_classes : 1;
    if (proba) {
        StrandArray *out = nd_alloc_2d(n, K);
        for (int32_t i = 0; i < n; i++) {
            for (int32_t ti = 0; ti < m->n_trees_fitted; ti++) {
                const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
                if (leaf && leaf->probs) {
                    for (int32_t c = 0; c < K; c++) out->data[i * K + c] += leaf->probs[c];
                }
            }
            for (int32_t c = 0; c < K; c++) out->data[i * K + c] /= (double)m->n_trees_fitted;
        }
        return out;
    }
    StrandArray *out = nd_alloc_1d(n);
    double *votes = (double *)malloc((size_t)K * sizeof(double));
    for (int32_t i = 0; i < n; i++) {
        memset(votes, 0, (size_t)K * sizeof(double));
        for (int32_t ti = 0; ti < m->n_trees_fitted; ti++) {
            const MlTreeNode *leaf = tree_traverse(&m->trees[ti], X->data + (int64_t)i * d);
            if (leaf && leaf->probs) {
                for (int32_t c = 0; c < K; c++) votes[c] += leaf->probs[c];
            }
        }
        int32_t best = 0;
        for (int32_t c = 1; c < K; c++) if (votes[c] > votes[best]) best = c;
        out->data[i] = m->classes[best];
    }
    free(votes);
    return out;
}

/* ============================================================================
 * Tree Binary Serialization
 * ============================================================================ */

bool ml_tree_write(FILE *f, const MlTree *t) {
    if (fwrite(&t->count, sizeof(int32_t), 1, f) != 1) return false;
    if (fwrite(&t->max_depth, sizeof(int32_t), 1, f) != 1) return false;
    if (fwrite(&t->min_samples_split, sizeof(int32_t), 1, f) != 1) return false;
    if (fwrite(&t->n_features, sizeof(int32_t), 1, f) != 1) return false;
    if (fwrite(&t->n_classes, sizeof(int32_t), 1, f) != 1) return false;
    for (int32_t i = 0; i < t->count; i++) {
        const MlTreeNode *nd = &t->nodes[i];
        if (fwrite(&nd->feature, sizeof(int32_t), 1, f) != 1) return false;
        if (fwrite(&nd->threshold, sizeof(double), 1, f) != 1) return false;
        if (fwrite(&nd->value, sizeof(double), 1, f) != 1) return false;
        if (fwrite(&nd->left, sizeof(int32_t), 1, f) != 1) return false;
        if (fwrite(&nd->right, sizeof(int32_t), 1, f) != 1) return false;
        if (fwrite(&nd->n_classes, sizeof(int32_t), 1, f) != 1) return false;
        if (nd->n_classes > 0 && nd->probs) {
            if (fwrite(nd->probs, sizeof(double), (size_t)nd->n_classes, f) != (size_t)nd->n_classes) return false;
        }
    }
    int32_t has_imp = t->importances ? t->n_features : 0;
    if (fwrite(&has_imp, sizeof(int32_t), 1, f) != 1) return false;
    if (has_imp > 0) {
        if (fwrite(t->importances, sizeof(double), (size_t)has_imp, f) != (size_t)has_imp) return false;
    }
    return true;
}

bool ml_tree_read(FILE *f, MlTree *t) {
    memset(t, 0, sizeof(*t));
    if (fread(&t->count, sizeof(int32_t), 1, f) != 1) return false;
    if (fread(&t->max_depth, sizeof(int32_t), 1, f) != 1) return false;
    if (fread(&t->min_samples_split, sizeof(int32_t), 1, f) != 1) return false;
    if (fread(&t->n_features, sizeof(int32_t), 1, f) != 1) return false;
    if (fread(&t->n_classes, sizeof(int32_t), 1, f) != 1) return false;
    if (t->count < 0 || t->count > 10000000) return false;
    t->cap = t->count;
    if (t->count > 0) {
        t->nodes = (MlTreeNode *)calloc((size_t)t->count, sizeof(MlTreeNode));
        if (!t->nodes) return false;
        for (int32_t i = 0; i < t->count; i++) {
            MlTreeNode *nd = &t->nodes[i];
            if (fread(&nd->feature, sizeof(int32_t), 1, f) != 1) return false;
            if (fread(&nd->threshold, sizeof(double), 1, f) != 1) return false;
            if (fread(&nd->value, sizeof(double), 1, f) != 1) return false;
            if (fread(&nd->left, sizeof(int32_t), 1, f) != 1) return false;
            if (fread(&nd->right, sizeof(int32_t), 1, f) != 1) return false;
            if (fread(&nd->n_classes, sizeof(int32_t), 1, f) != 1) return false;
            if (nd->n_classes > 0) {
                nd->probs = (double *)malloc((size_t)nd->n_classes * sizeof(double));
                if (!nd->probs) return false;
                if (fread(nd->probs, sizeof(double), (size_t)nd->n_classes, f) != (size_t)nd->n_classes) return false;
            }
        }
    }
    int32_t has_imp = 0;
    if (fread(&has_imp, sizeof(int32_t), 1, f) != 1) return false;
    if (has_imp > 0) {
        t->importances = (double *)malloc((size_t)has_imp * sizeof(double));
        if (!t->importances) return false;
        if (fread(t->importances, sizeof(double), (size_t)has_imp, f) != (size_t)has_imp) return false;
    }
    return true;
}
