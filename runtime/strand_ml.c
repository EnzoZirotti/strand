#include "strand_ml_int.h"

/* ============================================================================
 * Strand Native Classical Machine Learning Engine (Pure C11, Scikit-learn-style)
 * ============================================================================ */

static StrandModel *ml_new_model(MlKind kind) {
    StrandModel *m = (StrandModel *)calloc(1, sizeof(StrandModel));
    if (!m) return NULL;
    m->magic = STRAND_ML_MAGIC;
    m->kind = (int32_t)kind;
    return m;
}

static void ml_clear_fitted(StrandModel *m) {
    if (!m) return;
    free(m->classes); m->classes = NULL; m->n_classes = 0;
    free(m->weights); m->weights = NULL;
    free(m->intercepts); m->intercepts = NULL; m->n_weight_rows = 0;
    if (m->trees) {
        for (int32_t i = 0; i < m->n_trees_fitted; i++) ml_tree_free(&m->trees[i]);
        free(m->trees); m->trees = NULL;
    }
    m->n_trees_fitted = 0;
    free(m->feat_imp); m->feat_imp = NULL;
    free(m->knn_x); m->knn_x = NULL;
    free(m->knn_y); m->knn_y = NULL; m->knn_n = 0;
    free(m->nb_priors); m->nb_priors = NULL;
    free(m->nb_means); m->nb_means = NULL;
    free(m->nb_vars); m->nb_vars = NULL;
    free(m->centers); m->centers = NULL;
    free(m->labels); m->labels = NULL; m->n_labels = 0; m->inertia = 0.0;
    free(m->pca_mean); m->pca_mean = NULL;
    free(m->pca_comps); m->pca_comps = NULL;
    free(m->pca_var_ratio); m->pca_var_ratio = NULL; m->pca_k = 0;
    free(m->sc_a); m->sc_a = NULL;
    free(m->sc_b); m->sc_b = NULL;
    m->fitted = 0;
}

void strand_ml_free(void *p) {
    StrandModel *m = ml_check(p);
    if (!m) return;
    ml_clear_fitted(m);
    m->magic = 0;
    free(m);
}

static int cmp_dbl_ml(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int ml_extract_classes(const StrandArray *y, double **out_classes) {
    int64_t n = y->size;
    if (n <= 0) { *out_classes = NULL; return 0; }
    double *tmp = (double *)malloc((size_t)n * sizeof(double));
    memcpy(tmp, y->data, (size_t)n * sizeof(double));
    qsort(tmp, (size_t)n, sizeof(double), cmp_dbl_ml);
    int k = 0;
    for (int64_t i = 0; i < n; i++) {
        if (k == 0 || fabs(tmp[i] - tmp[k - 1]) > 1e-9) tmp[k++] = tmp[i];
    }
    double *cls = (double *)malloc((size_t)k * sizeof(double));
    memcpy(cls, tmp, (size_t)k * sizeof(double));
    free(tmp);
    *out_classes = cls;
    return k;
}

int ml_class_index(const double *classes, int n_classes, double val) {
    int best = 0;
    double best_d = fabs(val - classes[0]);
    for (int i = 1; i < n_classes; i++) {
        double d = fabs(val - classes[i]);
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static bool ml_is_classifier(int32_t kind) {
    return kind == ML_LOGISTIC_REG || kind == ML_TREE_CLF || kind == ML_RF_CLF
        || kind == ML_GBDT_CLF || kind == ML_KNN_CLF || kind == ML_SVM_CLF
        || kind == ML_NAIVE_BAYES;
}

/* ============================================================================
 * Constructors (ml.*)
 * ============================================================================ */

void *strand_ml_linear_reg(void) { return ml_new_model(ML_LINEAR_REG); }

void *strand_ml_ridge(double alpha) {
    StrandModel *m = ml_new_model(ML_RIDGE_REG);
    if (m) m->hp_alpha = alpha >= 0.0 ? alpha : 1.0;
    return m;
}

void *strand_ml_lasso(double alpha, int64_t max_iter) {
    StrandModel *m = ml_new_model(ML_LASSO_REG);
    if (m) { m->hp_alpha = alpha >= 0.0 ? alpha : 0.1; m->hp_max_iter = max_iter > 0 ? (int32_t)max_iter : 1000; }
    return m;
}

void *strand_ml_logistic_reg(double lr, int64_t max_iter, double l2) {
    StrandModel *m = ml_new_model(ML_LOGISTIC_REG);
    if (m) {
        m->hp_lr = lr > 0.0 ? lr : 0.1;
        m->hp_max_iter = max_iter > 0 ? (int32_t)max_iter : 1000;
        m->hp_alpha = l2 >= 0.0 ? l2 : 0.01;
    }
    return m;
}

void *strand_ml_tree_clf(int64_t max_depth, int64_t min_split) {
    StrandModel *m = ml_new_model(ML_TREE_CLF);
    if (m) { m->hp_max_depth = (int32_t)max_depth; m->hp_min_split = (int32_t)min_split; }
    return m;
}

void *strand_ml_tree_reg(int64_t max_depth, int64_t min_split) {
    StrandModel *m = ml_new_model(ML_TREE_REG);
    if (m) { m->hp_max_depth = (int32_t)max_depth; m->hp_min_split = (int32_t)min_split; }
    return m;
}

void *strand_ml_rf_clf(int64_t n_trees, int64_t max_depth, int64_t seed) {
    StrandModel *m = ml_new_model(ML_RF_CLF);
    if (m) { m->hp_n_trees = (int32_t)n_trees; m->hp_max_depth = (int32_t)max_depth; m->hp_seed = (uint64_t)seed; }
    return m;
}

void *strand_ml_rf_reg(int64_t n_trees, int64_t max_depth, int64_t seed) {
    StrandModel *m = ml_new_model(ML_RF_REG);
    if (m) { m->hp_n_trees = (int32_t)n_trees; m->hp_max_depth = (int32_t)max_depth; m->hp_seed = (uint64_t)seed; }
    return m;
}

void *strand_ml_gbdt_reg(int64_t n_est, double lr, int64_t max_depth) {
    StrandModel *m = ml_new_model(ML_GBDT_REG);
    if (m) { m->hp_n_trees = (int32_t)n_est; m->hp_lr = lr; m->hp_max_depth = (int32_t)max_depth; }
    return m;
}

void *strand_ml_gbdt_clf(int64_t n_est, double lr, int64_t max_depth) {
    StrandModel *m = ml_new_model(ML_GBDT_CLF);
    if (m) { m->hp_n_trees = (int32_t)n_est; m->hp_lr = lr; m->hp_max_depth = (int32_t)max_depth; }
    return m;
}

void *strand_ml_knn_clf(int64_t k) {
    StrandModel *m = ml_new_model(ML_KNN_CLF);
    if (m) m->hp_k = k > 0 ? (int32_t)k : 5;
    return m;
}

void *strand_ml_knn_reg(int64_t k) {
    StrandModel *m = ml_new_model(ML_KNN_REG);
    if (m) m->hp_k = k > 0 ? (int32_t)k : 5;
    return m;
}

void *strand_ml_svm_clf(double c_param, double lr, int64_t max_iter) {
    StrandModel *m = ml_new_model(ML_SVM_CLF);
    if (m) {
        m->hp_alpha = c_param > 0.0 ? c_param : 1.0;
        m->hp_lr = lr > 0.0 ? lr : 0.05;
        m->hp_max_iter = max_iter > 0 ? (int32_t)max_iter : 1000;
    }
    return m;
}

void *strand_ml_naive_bayes(void) { return ml_new_model(ML_NAIVE_BAYES); }

void *strand_ml_kmeans(int64_t k, int64_t max_iter, int64_t seed) {
    StrandModel *m = ml_new_model(ML_KMEANS);
    if (m) {
        m->hp_k = k > 0 ? (int32_t)k : 3;
        m->hp_max_iter = max_iter > 0 ? (int32_t)max_iter : 300;
        m->hp_seed = (uint64_t)(seed ? seed : 42);
    }
    return m;
}

void *strand_ml_dbscan(double eps, int64_t min_pts) {
    StrandModel *m = ml_new_model(ML_DBSCAN);
    if (m) { m->hp_alpha = eps > 0.0 ? eps : 0.5; m->hp_k = min_pts > 0 ? (int32_t)min_pts : 5; }
    return m;
}

void *strand_ml_pca(int64_t n_components) {
    StrandModel *m = ml_new_model(ML_PCA);
    if (m) m->hp_k = n_components > 0 ? (int32_t)n_components : 2;
    return m;
}

void *strand_ml_standard_scaler(void) { return ml_new_model(ML_STANDARD_SCALER); }
void *strand_ml_minmax_scaler(void) { return ml_new_model(ML_MINMAX_SCALER); }

/* ============================================================================
 * Fitters: Linear, Ridge, Lasso, Logistic, SVM, KNN, Naive Bayes
 * ============================================================================ */

static void compute_col_stats(const StrandArray *X, double *mu, double *sd) {
    int64_t n = X->shape[0], d = X->shape[1];
    for (int64_t j = 0; j < d; j++) {
        double s = 0.0;
        for (int64_t i = 0; i < n; i++) s += X->data[i * d + j];
        mu[j] = s / (double)n;
        double v = 0.0;
        for (int64_t i = 0; i < n; i++) { double del = X->data[i * d + j] - mu[j]; v += del * del; }
        double std = sqrt(v / (double)n);
        sd[j] = (std > 1e-12) ? std : 1.0;
    }
}

static void fit_ols(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    m->n_features = d;
    StrandArray *Xa = nd_alloc_2d(n, d + 1);
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < d; j++) Xa->data[i * (d + 1) + j] = X->data[i * d + j];
        Xa->data[i * (d + 1) + d] = 1.0;
    }
    StrandArray *coef = (StrandArray *)strand_linalg_lstsq(Xa, y);
    m->weights = (double *)calloc((size_t)d, sizeof(double));
    m->intercepts = (double *)calloc(1, sizeof(double));
    m->n_weight_rows = 1;
    if (coef && coef->size >= d + 1) {
        for (int j = 0; j < d; j++) m->weights[j] = coef->data[j];
        m->intercepts[0] = coef->data[d];
    }
    strand_nd_free(Xa);
    strand_nd_free(coef);
    m->fitted = 1;
}

static void fit_ridge(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    m->n_features = d;
    double *xm = (double *)calloc((size_t)d, sizeof(double));
    double ym = 0.0;
    for (int i = 0; i < n; i++) {
        ym += y->data[i];
        for (int j = 0; j < d; j++) xm[j] += X->data[i * d + j];
    }
    ym /= (double)n;
    for (int j = 0; j < d; j++) xm[j] /= (double)n;

    double *XtX = (double *)calloc((size_t)d * (size_t)d, sizeof(double));
    double *Xty = (double *)calloc((size_t)d, sizeof(double));
    for (int i = 0; i < n; i++) {
        double yc = y->data[i] - ym;
        for (int j = 0; j < d; j++) {
            double xij = X->data[i * d + j] - xm[j];
            Xty[j] += xij * yc;
            for (int k = j; k < d; k++) {
                XtX[j * d + k] += xij * (X->data[i * d + k] - xm[k]);
            }
        }
    }
    for (int j = 0; j < d; j++) {
        XtX[j * d + j] += m->hp_alpha;
        for (int k = j + 1; k < d; k++) XtX[k * d + j] = XtX[j * d + k];
    }

    m->weights = (double *)calloc((size_t)d, sizeof(double));
    m->intercepts = (double *)calloc(1, sizeof(double));
    m->n_weight_rows = 1;
    linalg_solve_raw(XtX, Xty, m->weights, d);
    double dot = 0.0;
    for (int j = 0; j < d; j++) dot += m->weights[j] * xm[j];
    m->intercepts[0] = ym - dot;
    free(xm); free(XtX); free(Xty);
    m->fitted = 1;
}

static void fit_lasso(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    m->n_features = d;
    double *xm = (double *)calloc((size_t)d, sizeof(double));
    double ym = 0.0;
    for (int i = 0; i < n; i++) {
        ym += y->data[i];
        for (int j = 0; j < d; j++) xm[j] += X->data[i * d + j];
    }
    ym /= (double)n;
    for (int j = 0; j < d; j++) xm[j] /= (double)n;

    double *Xc = (double *)malloc((size_t)n * (size_t)d * sizeof(double));
    double *yc = (double *)malloc((size_t)n * sizeof(double));
    double *z = (double *)calloc((size_t)d, sizeof(double));
    for (int i = 0; i < n; i++) {
        yc[i] = y->data[i] - ym;
        for (int j = 0; j < d; j++) {
            double v = X->data[i * d + j] - xm[j];
            Xc[i * d + j] = v;
            z[j] += v * v;
        }
    }
    double *w = (double *)calloc((size_t)d, sizeof(double));
    double *res = (double *)malloc((size_t)n * sizeof(double));
    memcpy(res, yc, (size_t)n * sizeof(double));
    double thresh = (double)n * m->hp_alpha;

    for (int iter = 0; iter < m->hp_max_iter; iter++) {
        double max_chg = 0.0;
        for (int j = 0; j < d; j++) {
            if (z[j] < 1e-15) continue;
            double old_wj = w[j];
            double rho = 0.0;
            for (int i = 0; i < n; i++) {
                double xij = Xc[i * d + j];
                rho += xij * (res[i] + xij * old_wj);
            }
            double nw = 0.0;
            if (rho > thresh) nw = (rho - thresh) / z[j];
            else if (rho < -thresh) nw = (rho + thresh) / z[j];
            double diff = nw - old_wj;
            if (fabs(diff) > 1e-15) {
                w[j] = nw;
                for (int i = 0; i < n; i++) res[i] -= Xc[i * d + j] * diff;
                if (fabs(diff) > max_chg) max_chg = fabs(diff);
            }
        }
        if (max_chg < 1e-8) break;
    }

    m->weights = w;
    m->intercepts = (double *)calloc(1, sizeof(double));
    m->n_weight_rows = 1;
    double dot = 0.0;
    for (int j = 0; j < d; j++) dot += w[j] * xm[j];
    m->intercepts[0] = ym - dot;
    free(xm); free(Xc); free(yc); free(z); free(res);
    m->fitted = 1;
}

static void fit_logistic(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    m->n_features = d;
    m->n_classes = ml_extract_classes(y, &m->classes);
    int K = m->n_classes;

    double *mu = (double *)malloc((size_t)d * sizeof(double));
    double *sd = (double *)malloc((size_t)d * sizeof(double));
    compute_col_stats(X, mu, sd);
    double *Xs = (double *)malloc((size_t)n * (size_t)d * sizeof(double));
    for (int i = 0; i < n; i++)
        for (int j = 0; j < d; j++) Xs[i * d + j] = (X->data[i * d + j] - mu[j]) / sd[j];

    double lr = m->hp_lr > 0.0 ? m->hp_lr : 0.1;
    double l2 = m->hp_alpha >= 0.0 ? m->hp_alpha : 0.01;
    int max_it = m->hp_max_iter > 0 ? m->hp_max_iter : 1000;

    if (K <= 2) {
        double *ws = (double *)calloc((size_t)d, sizeof(double));
        double bs = 0.0;
        double *gw = (double *)malloc((size_t)d * sizeof(double));
        double *yb = (double *)malloc((size_t)n * sizeof(double));
        for (int i = 0; i < n; i++) yb[i] = (ml_class_index(m->classes, K, y->data[i]) > 0) ? 1.0 : 0.0;

        for (int it = 0; it < max_it; it++) {
            memset(gw, 0, (size_t)d * sizeof(double));
            double gb = 0.0;
            for (int i = 0; i < n; i++) {
                double z = bs;
                for (int j = 0; j < d; j++) z += ws[j] * Xs[i * d + j];
                if (z > 30.0) z = 30.0; else if (z < -30.0) z = -30.0;
                double err = (1.0 / (1.0 + exp(-z))) - yb[i];
                gb += err;
                for (int j = 0; j < d; j++) gw[j] += err * Xs[i * d + j];
            }
            double gnorm = fabs(gb) / (double)n;
            bs -= lr * (gb / (double)n);
            for (int j = 0; j < d; j++) {
                double g = gw[j] / (double)n + l2 * ws[j];
                ws[j] -= lr * g;
                gnorm += fabs(g);
            }
            if (gnorm < 1e-8) break;
        }

        m->n_weight_rows = 1;
        m->weights = (double *)calloc((size_t)d, sizeof(double));
        m->intercepts = (double *)calloc(1, sizeof(double));
        double shift = 0.0;
        for (int j = 0; j < d; j++) {
            m->weights[j] = ws[j] / sd[j];
            shift += m->weights[j] * mu[j];
        }
        m->intercepts[0] = bs - shift;
        free(ws); free(gw); free(yb);
    } else {
        /* Multi-class Softmax Logistic Regression */
        double *W = (double *)calloc((size_t)K * (size_t)d, sizeof(double));
        double *B = (double *)calloc((size_t)K, sizeof(double));
        double *gW = (double *)malloc((size_t)K * (size_t)d * sizeof(double));
        double *gB = (double *)malloc((size_t)K * sizeof(double));
        double *logits = (double *)malloc((size_t)K * sizeof(double));
        int *yi = (int *)malloc((size_t)n * sizeof(int));
        for (int i = 0; i < n; i++) yi[i] = ml_class_index(m->classes, K, y->data[i]);

        for (int it = 0; it < max_it; it++) {
            memset(gW, 0, (size_t)K * (size_t)d * sizeof(double));
            memset(gB, 0, (size_t)K * sizeof(double));
            for (int i = 0; i < n; i++) {
                double mx = -1e300;
                for (int c = 0; c < K; c++) {
                    double z = B[c];
                    for (int j = 0; j < d; j++) z += W[c * d + j] * Xs[i * d + j];
                    logits[c] = z;
                    if (z > mx) mx = z;
                }
                double esum = 0.0;
                for (int c = 0; c < K; c++) { logits[c] = exp(logits[c] - mx); esum += logits[c]; }
                for (int c = 0; c < K; c++) {
                    double err = (logits[c] / esum) - (yi[i] == c ? 1.0 : 0.0);
                    gB[c] += err;
                    for (int j = 0; j < d; j++) gW[c * d + j] += err * Xs[i * d + j];
                }
            }
            for (int c = 0; c < K; c++) {
                B[c] -= lr * (gB[c] / (double)n);
                for (int j = 0; j < d; j++) {
                    W[c * d + j] -= lr * (gW[c * d + j] / (double)n + l2 * W[c * d + j]);
                }
            }
        }
        m->n_weight_rows = K;
        m->weights = (double *)calloc((size_t)K * (size_t)d, sizeof(double));
        m->intercepts = (double *)calloc((size_t)K, sizeof(double));
        for (int c = 0; c < K; c++) {
            double shift = 0.0;
            for (int j = 0; j < d; j++) {
                m->weights[c * d + j] = W[c * d + j] / sd[j];
                shift += m->weights[c * d + j] * mu[j];
            }
            m->intercepts[c] = B[c] - shift;
        }
        free(W); free(B); free(gW); free(gB); free(logits); free(yi);
    }
    free(mu); free(sd); free(Xs);
    m->fitted = 1;
}

static void fit_svm(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    m->n_features = d;
    m->n_classes = ml_extract_classes(y, &m->classes);
    int K = m->n_classes;
    int n_models = (K <= 2) ? 1 : K;

    double *mu = (double *)malloc((size_t)d * sizeof(double));
    double *sd = (double *)malloc((size_t)d * sizeof(double));
    compute_col_stats(X, mu, sd);
    double *Xs = (double *)malloc((size_t)n * (size_t)d * sizeof(double));
    for (int i = 0; i < n; i++)
        for (int j = 0; j < d; j++) Xs[i * d + j] = (X->data[i * d + j] - mu[j]) / sd[j];

    double C = m->hp_alpha > 0.0 ? m->hp_alpha : 1.0;
    double lr0 = m->hp_lr > 0.0 ? m->hp_lr : 0.05;
    int max_it = m->hp_max_iter > 0 ? m->hp_max_iter : 1000;
    double lam = 1.0 / (C * (double)n);

    m->n_weight_rows = n_models;
    m->weights = (double *)calloc((size_t)n_models * (size_t)d, sizeof(double));
    m->intercepts = (double *)calloc((size_t)n_models, sizeof(double));
    double *ws = (double *)malloc((size_t)d * sizeof(double));
    double *gw = (double *)malloc((size_t)d * sizeof(double));

    for (int c = 0; c < n_models; c++) {
        int pos_cls = (K <= 2) ? (K - 1) : c;
        memset(ws, 0, (size_t)d * sizeof(double));
        double bs = 0.0;
        for (int it = 0; it < max_it; it++) {
            double lr = lr0 / (1.0 + 0.002 * (double)it);
            memset(gw, 0, (size_t)d * sizeof(double));
            double gb = 0.0;
            for (int i = 0; i < n; i++) {
                double yi = (ml_class_index(m->classes, K, y->data[i]) == pos_cls) ? 1.0 : -1.0;
                double score = bs;
                for (int j = 0; j < d; j++) score += ws[j] * Xs[i * d + j];
                if (yi * score < 1.0) {
                    gb -= yi;
                    for (int j = 0; j < d; j++) gw[j] -= yi * Xs[i * d + j];
                }
            }
            bs -= lr * (gb / (double)n);
            for (int j = 0; j < d; j++) {
                ws[j] -= lr * (lam * ws[j] + gw[j] / (double)n);
            }
        }
        double shift = 0.0;
        for (int j = 0; j < d; j++) {
            m->weights[c * d + j] = ws[j] / sd[j];
            shift += m->weights[c * d + j] * mu[j];
        }
        m->intercepts[c] = bs - shift;
    }

    free(ws); free(gw); free(mu); free(sd); free(Xs);
    m->fitted = 1;
}

static void fit_knn(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int32_t n = (int32_t)X->shape[0], d = (int32_t)X->shape[1];
    m->n_features = d;
    m->knn_n = n;
    m->knn_x = (double *)malloc((size_t)n * (size_t)d * sizeof(double));
    m->knn_y = (double *)malloc((size_t)n * sizeof(double));
    memcpy(m->knn_x, X->data, (size_t)n * (size_t)d * sizeof(double));
    memcpy(m->knn_y, y->data, (size_t)n * sizeof(double));
    if (m->kind == ML_KNN_CLF) m->n_classes = ml_extract_classes(y, &m->classes);
    m->fitted = 1;
}

static void fit_naive_bayes(StrandModel *m, const StrandArray *X, const StrandArray *y) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    m->n_features = d;
    m->n_classes = ml_extract_classes(y, &m->classes);
    int K = m->n_classes;
    m->nb_priors = (double *)calloc((size_t)K, sizeof(double));
    m->nb_means = (double *)calloc((size_t)K * (size_t)d, sizeof(double));
    m->nb_vars = (double *)calloc((size_t)K * (size_t)d, sizeof(double));
    int *cnt = (int *)calloc((size_t)K, sizeof(int));

    for (int i = 0; i < n; i++) {
        int c = ml_class_index(m->classes, K, y->data[i]);
        cnt[c]++;
        for (int j = 0; j < d; j++) m->nb_means[c * d + j] += X->data[i * d + j];
    }
    for (int c = 0; c < K; c++) {
        m->nb_priors[c] = (double)cnt[c] / (double)n;
        if (cnt[c] > 0) {
            for (int j = 0; j < d; j++) m->nb_means[c * d + j] /= (double)cnt[c];
        }
    }
    double max_v = 1.0;
    for (int i = 0; i < n; i++) {
        int c = ml_class_index(m->classes, K, y->data[i]);
        for (int j = 0; j < d; j++) {
            double del = X->data[i * d + j] - m->nb_means[c * d + j];
            m->nb_vars[c * d + j] += del * del;
        }
    }
    for (int c = 0; c < K; c++) {
        for (int j = 0; j < d; j++) {
            double v = (cnt[c] > 0) ? (m->nb_vars[c * d + j] / (double)cnt[c]) : 1.0;
            m->nb_vars[c * d + j] = v;
            if (v > max_v) max_v = v;
        }
    }
    double eps = 1e-9 * max_v;
    for (int c = 0; c < K * d; c++) m->nb_vars[c] += eps;
    free(cnt);
    m->fitted = 1;
}

/* ============================================================================
 * Unsupervised Fitters: K-Means++, DBSCAN, PCA, StandardScaler, MinMaxScaler
 * ============================================================================ */

static void fit_kmeans(StrandModel *m, const StrandArray *X) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    int K = m->hp_k;
    if (K < 1) K = 1;
    if (K > n) K = n;
    m->n_features = d;
    m->hp_k = K;
    m->centers = (double *)calloc((size_t)K * (size_t)d, sizeof(double));
    m->labels = (double *)calloc((size_t)n, sizeof(double));
    m->n_labels = n;

    uint64_t rng = m->hp_seed ? m->hp_seed : 42;
    /* K-Means++ initialization */
    int first = (int)(ml_rng_next(&rng) % (uint64_t)n);
    memcpy(m->centers, X->data + (int64_t)first * d, (size_t)d * sizeof(double));
    double *min_d2 = (double *)malloc((size_t)n * sizeof(double));
    for (int i = 0; i < n; i++) min_d2[i] = DBL_MAX;

    for (int c = 1; c < K; c++) {
        double sum_d2 = 0.0;
        for (int i = 0; i < n; i++) {
            double d2 = 0.0;
            for (int j = 0; j < d; j++) {
                double del = X->data[i * d + j] - m->centers[(c - 1) * d + j];
                d2 += del * del;
            }
            if (d2 < min_d2[i]) min_d2[i] = d2;
            sum_d2 += min_d2[i];
        }
        double target = ((double)(ml_rng_next(&rng) >> 11) / 9007199254740992.0) * sum_d2;
        int chosen = n - 1;
        double acc = 0.0;
        for (int i = 0; i < n; i++) {
            acc += min_d2[i];
            if (acc >= target) { chosen = i; break; }
        }
        memcpy(m->centers + (int64_t)c * d, X->data + (int64_t)chosen * d, (size_t)d * sizeof(double));
    }
    free(min_d2);

    int *cnt = (int *)malloc((size_t)K * sizeof(int));
    double *new_c = (double *)malloc((size_t)K * (size_t)d * sizeof(double));
    for (int it = 0; it < m->hp_max_iter; it++) {
        int changed = 0;
        double inertia = 0.0;
        memset(cnt, 0, (size_t)K * sizeof(int));
        memset(new_c, 0, (size_t)K * (size_t)d * sizeof(double));
        for (int i = 0; i < n; i++) {
            int best = 0;
            double best_d2 = DBL_MAX;
            for (int c = 0; c < K; c++) {
                double d2 = 0.0;
                for (int j = 0; j < d; j++) {
                    double del = X->data[i * d + j] - m->centers[c * d + j];
                    d2 += del * del;
                }
                if (d2 < best_d2) { best_d2 = d2; best = c; }
            }
            if ((int)m->labels[i] != best) { m->labels[i] = (double)best; changed = 1; }
            inertia += best_d2;
            cnt[best]++;
            for (int j = 0; j < d; j++) new_c[best * d + j] += X->data[i * d + j];
        }
        m->inertia = inertia;
        for (int c = 0; c < K; c++) {
            if (cnt[c] > 0) {
                for (int j = 0; j < d; j++) m->centers[c * d + j] = new_c[c * d + j] / (double)cnt[c];
            } else {
                int ridx = (int)(ml_rng_next(&rng) % (uint64_t)n);
                memcpy(m->centers + c * d, X->data + ridx * d, (size_t)d * sizeof(double));
            }
        }
        if (!changed && it > 0) break;
    }
    free(cnt); free(new_c);
    m->fitted = 1;
}

static void fit_dbscan(StrandModel *m, const StrandArray *X) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    double eps2 = m->hp_alpha * m->hp_alpha;
    int min_pts = m->hp_k;
    m->n_features = d;
    m->n_labels = n;
    m->labels = (double *)malloc((size_t)n * sizeof(double));
    int *lab = (int *)malloc((size_t)n * sizeof(int));
    int *nbrs = (int *)malloc((size_t)n * sizeof(int));
    int *queue = (int *)malloc((size_t)n * sizeof(int));
    uint8_t *in_q = (uint8_t *)calloc((size_t)n, 1);
    for (int i = 0; i < n; i++) lab[i] = -2; /* unvisited */

    int cid = 0;
    for (int i = 0; i < n; i++) {
        if (lab[i] != -2) continue;
        int nn = 0;
        for (int j = 0; j < n; j++) {
            double d2 = 0.0;
            for (int f = 0; f < d; f++) { double del = X->data[i * d + f] - X->data[j * d + f]; d2 += del * del; }
            if (d2 <= eps2) nbrs[nn++] = j;
        }
        if (nn < min_pts) { lab[i] = -1; continue; } /* noise */
        lab[i] = cid;
        int qh = 0, qt = 0;
        memset(in_q, 0, (size_t)n);
        for (int k = 0; k < nn; k++) { queue[qt++] = nbrs[k]; in_q[nbrs[k]] = 1; }
        while (qh < qt) {
            int p = queue[qh++];
            if (lab[p] == -1) lab[p] = cid;
            if (lab[p] != -2) continue;
            lab[p] = cid;
            int pn = 0;
            for (int j = 0; j < n; j++) {
                double d2 = 0.0;
                for (int f = 0; f < d; f++) { double del = X->data[p * d + f] - X->data[j * d + f]; d2 += del * del; }
                if (d2 <= eps2) nbrs[pn++] = j;
            }
            if (pn >= min_pts) {
                for (int k = 0; k < pn; k++) {
                    if (!in_q[nbrs[k]] && lab[nbrs[k]] < 0) { queue[qt++] = nbrs[k]; in_q[nbrs[k]] = 1; }
                }
            }
        }
        cid++;
    }
    for (int i = 0; i < n; i++) m->labels[i] = (double)lab[i];
    free(lab); free(nbrs); free(queue); free(in_q);
    m->fitted = 1;
}

static void fit_pca(StrandModel *m, const StrandArray *X) {
    int n = (int)X->shape[0], d = (int)X->shape[1];
    int rank = n < d ? n : d;
    int k = m->hp_k;
    if (k < 1) k = 1;
    if (k > rank) k = rank;
    m->n_features = d;
    m->pca_k = k;
    m->pca_mean = (double *)calloc((size_t)d, sizeof(double));
    for (int i = 0; i < n; i++)
        for (int j = 0; j < d; j++) m->pca_mean[j] += X->data[i * d + j];
    for (int j = 0; j < d; j++) m->pca_mean[j] /= (double)n;

    double *Xc = (double *)malloc((size_t)n * (size_t)d * sizeof(double));
    for (int i = 0; i < n; i++)
        for (int j = 0; j < d; j++) Xc[i * d + j] = X->data[i * d + j] - m->pca_mean[j];

    double *S = (double *)calloc((size_t)rank, sizeof(double));
    double *Vt = (double *)calloc((size_t)rank * (size_t)d, sizeof(double));
    linalg_svd_raw(Xc, n, d, NULL, S, Vt);

    double total_var = 0.0;
    for (int i = 0; i < rank; i++) total_var += S[i] * S[i];
    m->pca_comps = (double *)malloc((size_t)k * (size_t)d * sizeof(double));
    m->pca_var_ratio = (double *)calloc((size_t)k, sizeof(double));
    for (int i = 0; i < k; i++) {
        memcpy(m->pca_comps + i * d, Vt + i * d, (size_t)d * sizeof(double));
        m->pca_var_ratio[i] = (total_var > 1e-15) ? (S[i] * S[i] / total_var) : 0.0;
    }
    free(Xc); free(S); free(Vt);
    m->fitted = 1;
}

static void fit_scalers(StrandModel *m, const StrandArray *X) {
    int64_t n = X->shape[0], d = X->shape[1];
    m->n_features = (int32_t)d;
    m->sc_a = (double *)calloc((size_t)d, sizeof(double));
    m->sc_b = (double *)calloc((size_t)d, sizeof(double));
    if (m->kind == ML_STANDARD_SCALER) {
        compute_col_stats(X, m->sc_a, m->sc_b);
    } else {
        for (int64_t j = 0; j < d; j++) {
            double mn = X->data[j], mx = X->data[j];
            for (int64_t i = 1; i < n; i++) {
                double v = X->data[i * d + j];
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            m->sc_a[j] = mn;
            m->sc_b[j] = (mx - mn > 1e-12) ? (mx - mn) : 1.0;
        }
    }
    m->fitted = 1;
}

/* ============================================================================
 * Unified Fit / Fit_X / Predict / Predict_Proba / Transform / Inverse_Transform
 * ============================================================================ */

void strand_ml_fit(void *pm, const void *px, const void *py) {
    StrandModel *m = ml_check(pm);
    const StrandArray *X = nd_check(px);
    const StrandArray *y = nd_check(py);
    if (!m || !X || !y || X->ndim != 2 || X->shape[0] < 1 || y->size != X->shape[0]) return;
    ml_clear_fitted(m);
    switch (m->kind) {
        case ML_LINEAR_REG:   fit_ols(m, X, y); break;
        case ML_RIDGE_REG:    fit_ridge(m, X, y); break;
        case ML_LASSO_REG:    fit_lasso(m, X, y); break;
        case ML_LOGISTIC_REG: fit_logistic(m, X, y); break;
        case ML_TREE_CLF:     ml_fit_tree_clf(m, X, y); break;
        case ML_TREE_REG:     ml_fit_tree_reg(m, X, y); break;
        case ML_RF_CLF:       ml_fit_rf_clf(m, X, y); break;
        case ML_RF_REG:       ml_fit_rf_reg(m, X, y); break;
        case ML_GBDT_REG:     ml_fit_gbdt_reg(m, X, y); break;
        case ML_GBDT_CLF:     ml_fit_gbdt_clf(m, X, y); break;
        case ML_KNN_CLF:
        case ML_KNN_REG:      fit_knn(m, X, y); break;
        case ML_SVM_CLF:      fit_svm(m, X, y); break;
        case ML_NAIVE_BAYES:  fit_naive_bayes(m, X, y); break;
        default: break;
    }
}

void strand_ml_fit_x(void *pm, const void *px) {
    StrandModel *m = ml_check(pm);
    const StrandArray *X = nd_check(px);
    if (!m || !X || X->ndim != 2 || X->shape[0] < 1) return;
    ml_clear_fitted(m);
    switch (m->kind) {
        case ML_KMEANS:          fit_kmeans(m, X); break;
        case ML_DBSCAN:          fit_dbscan(m, X); break;
        case ML_PCA:             fit_pca(m, X); break;
        case ML_STANDARD_SCALER:
        case ML_MINMAX_SCALER:   fit_scalers(m, X); break;
        default: break;
    }
}

typedef struct { double dist2; double y; } KnnDist;
static int cmp_knn(const void *a, const void *b) {
    double x = ((const KnnDist *)a)->dist2, y = ((const KnnDist *)b)->dist2;
    return (x > y) - (x < y);
}

static StrandArray *predict_internal(const StrandModel *m, const StrandArray *X, bool proba) {
    if (!m || !m->fitted || !X || X->ndim != 2 || X->shape[1] != m->n_features) return nd_alloc_1d(0);
    int64_t n = X->shape[0];
    int32_t d = m->n_features;

    if (m->kind == ML_TREE_CLF || m->kind == ML_TREE_REG || m->kind == ML_RF_CLF
        || m->kind == ML_RF_REG || m->kind == ML_GBDT_REG || m->kind == ML_GBDT_CLF) {
        return ml_predict_trees(m, X, proba);
    }

    if (m->kind == ML_LINEAR_REG || m->kind == ML_RIDGE_REG || m->kind == ML_LASSO_REG) {
        StrandArray *out = nd_alloc_1d(n);
        for (int64_t i = 0; i < n; i++) {
            double s = m->intercepts[0];
            for (int32_t j = 0; j < d; j++) s += m->weights[j] * X->data[i * d + j];
            out->data[i] = s;
        }
        return out;
    }

    if (m->kind == ML_LOGISTIC_REG || m->kind == ML_SVM_CLF) {
        int32_t K = m->n_classes;
        if (K <= 2) {
            if (proba) {
                StrandArray *out = nd_alloc_2d(n, K > 0 ? K : 2);
                int32_t cols = K > 0 ? K : 2;
                for (int64_t i = 0; i < n; i++) {
                    double z = m->intercepts[0];
                    for (int32_t j = 0; j < d; j++) z += m->weights[j] * X->data[i * d + j];
                    double p1 = 1.0 / (1.0 + exp(-(z > 30.0 ? 30.0 : (z < -30.0 ? -30.0 : z))));
                    if (cols == 2) {
                        out->data[i * 2] = 1.0 - p1;
                        out->data[i * 2 + 1] = p1;
                    } else {
                        out->data[i] = 1.0;
                    }
                }
                return out;
            }
            StrandArray *out = nd_alloc_1d(n);
            for (int64_t i = 0; i < n; i++) {
                double z = m->intercepts[0];
                for (int32_t j = 0; j < d; j++) z += m->weights[j] * X->data[i * d + j];
                out->data[i] = (z >= 0.0 && K > 1) ? m->classes[1] : m->classes[0];
            }
            return out;
        }
        if (proba) {
            StrandArray *out = nd_alloc_2d(n, K);
            for (int64_t i = 0; i < n; i++) {
                double mx = -1e300;
                for (int32_t c = 0; c < K; c++) {
                    double z = m->intercepts[c];
                    for (int32_t j = 0; j < d; j++) z += m->weights[c * d + j] * X->data[i * d + j];
                    out->data[i * K + c] = z;
                    if (z > mx) mx = z;
                }
                double esum = 0.0;
                for (int32_t c = 0; c < K; c++) { out->data[i * K + c] = exp(out->data[i * K + c] - mx); esum += out->data[i * K + c]; }
                for (int32_t c = 0; c < K; c++) out->data[i * K + c] /= esum;
            }
            return out;
        }
        StrandArray *out = nd_alloc_1d(n);
        for (int64_t i = 0; i < n; i++) {
            int32_t best = 0;
            double best_z = -1e300;
            for (int32_t c = 0; c < K; c++) {
                double z = m->intercepts[c];
                for (int32_t j = 0; j < d; j++) z += m->weights[c * d + j] * X->data[i * d + j];
                if (z > best_z) { best_z = z; best = c; }
            }
            out->data[i] = m->classes[best];
        }
        return out;
    }

    if (m->kind == ML_KNN_CLF || m->kind == ML_KNN_REG) {
        int32_t tn = m->knn_n, k = m->hp_k < tn ? m->hp_k : tn;
        KnnDist *kd = (KnnDist *)malloc((size_t)tn * sizeof(KnnDist));
        int32_t K = m->n_classes > 0 ? m->n_classes : 1;
        StrandArray *out = (proba && m->kind == ML_KNN_CLF) ? nd_alloc_2d(n, K) : nd_alloc_1d(n);
        int32_t *votes = (int32_t *)malloc((size_t)K * sizeof(int32_t));
        for (int64_t i = 0; i < n; i++) {
            for (int32_t t = 0; t < tn; t++) {
                double d2 = 0.0;
                for (int32_t j = 0; j < d; j++) {
                    double del = X->data[i * d + j] - m->knn_x[(int64_t)t * d + j];
                    d2 += del * del;
                }
                kd[t].dist2 = d2;
                kd[t].y = m->knn_y[t];
            }
            qsort(kd, (size_t)tn, sizeof(KnnDist), cmp_knn);
            if (m->kind == ML_KNN_REG) {
                double s = 0.0;
                for (int32_t r = 0; r < k; r++) s += kd[r].y;
                out->data[i] = s / (double)k;
            } else {
                memset(votes, 0, (size_t)K * sizeof(int32_t));
                for (int32_t r = 0; r < k; r++) votes[ml_class_index(m->classes, K, kd[r].y)]++;
                if (proba) {
                    for (int32_t c = 0; c < K; c++) out->data[i * K + c] = (double)votes[c] / (double)k;
                } else {
                    int32_t best = 0;
                    for (int32_t c = 1; c < K; c++) if (votes[c] > votes[best]) best = c;
                    out->data[i] = m->classes[best];
                }
            }
        }
        free(kd); free(votes);
        return out;
    }

    if (m->kind == ML_NAIVE_BAYES) {
        int32_t K = m->n_classes;
        double *ll = (double *)malloc((size_t)K * sizeof(double));
        StrandArray *out = proba ? nd_alloc_2d(n, K) : nd_alloc_1d(n);
        for (int64_t i = 0; i < n; i++) {
            double mx = -1e300;
            int32_t best = 0;
            for (int32_t c = 0; c < K; c++) {
                double s = log(m->nb_priors[c] > 1e-300 ? m->nb_priors[c] : 1e-300);
                for (int32_t j = 0; j < d; j++) {
                    double v = m->nb_vars[c * d + j];
                    double del = X->data[i * d + j] - m->nb_means[c * d + j];
                    s -= 0.5 * (log(2.0 * M_PI * v) + (del * del) / v);
                }
                ll[c] = s;
                if (s > mx) { mx = s; best = c; }
            }
            if (proba) {
                double esum = 0.0;
                for (int32_t c = 0; c < K; c++) { ll[c] = exp(ll[c] - mx); esum += ll[c]; }
                for (int32_t c = 0; c < K; c++) out->data[i * K + c] = ll[c] / esum;
            } else {
                out->data[i] = m->classes[best];
            }
        }
        free(ll);
        return out;
    }

    if (m->kind == ML_KMEANS) {
        int32_t K = m->hp_k;
        StrandArray *out = nd_alloc_1d(n);
        for (int64_t i = 0; i < n; i++) {
            int32_t best = 0;
            double best_d2 = DBL_MAX;
            for (int32_t c = 0; c < K; c++) {
                double d2 = 0.0;
                for (int32_t j = 0; j < d; j++) {
                    double del = X->data[i * d + j] - m->centers[c * d + j];
                    d2 += del * del;
                }
                if (d2 < best_d2) { best_d2 = d2; best = c; }
            }
            out->data[i] = (double)best;
        }
        return out;
    }

    return nd_alloc_1d(0);
}

void *strand_ml_predict(const void *pm, const void *px) {
    return predict_internal(ml_check(pm), nd_check(px), false);
}

void *strand_ml_predict_proba(const void *pm, const void *px) {
    return predict_internal(ml_check(pm), nd_check(px), true);
}

void *strand_ml_fit_predict(void *pm, const void *px) {
    strand_ml_fit_x(pm, px);
    StrandModel *m = ml_check(pm);
    if (!m || !m->labels) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(m->n_labels);
    if (out) memcpy(out->data, m->labels, (size_t)m->n_labels * sizeof(double));
    return out;
}

void *strand_ml_transform(const void *pm, const void *px) {
    const StrandModel *m = ml_check(pm);
    const StrandArray *X = nd_check(px);
    if (!m || !m->fitted || !X || X->ndim != 2 || X->shape[1] != m->n_features) return nd_alloc_2d(0, 0);
    int64_t n = X->shape[0];
    int32_t d = m->n_features;
    if (m->kind == ML_STANDARD_SCALER || m->kind == ML_MINMAX_SCALER) {
        StrandArray *out = nd_alloc_2d(n, d);
        for (int64_t i = 0; i < n; i++)
            for (int32_t j = 0; j < d; j++)
                out->data[i * d + j] = (X->data[i * d + j] - m->sc_a[j]) / m->sc_b[j];
        return out;
    }
    if (m->kind == ML_PCA) {
        int32_t k = m->pca_k;
        StrandArray *out = nd_alloc_2d(n, k);
        for (int64_t i = 0; i < n; i++) {
            for (int32_t c = 0; c < k; c++) {
                double s = 0.0;
                for (int32_t j = 0; j < d; j++)
                    s += (X->data[i * d + j] - m->pca_mean[j]) * m->pca_comps[c * d + j];
                out->data[i * k + c] = s;
            }
        }
        return out;
    }
    return nd_clone(X);
}

void *strand_ml_inverse_transform(const void *pm, const void *pz) {
    const StrandModel *m = ml_check(pm);
    const StrandArray *Z = nd_check(pz);
    if (!m || !m->fitted || !Z || Z->ndim != 2) return nd_alloc_2d(0, 0);
    int64_t n = Z->shape[0];
    int32_t d = m->n_features;
    if (m->kind == ML_STANDARD_SCALER || m->kind == ML_MINMAX_SCALER) {
        if (Z->shape[1] != d) return nd_alloc_2d(0, 0);
        StrandArray *out = nd_alloc_2d(n, d);
        for (int64_t i = 0; i < n; i++)
            for (int32_t j = 0; j < d; j++)
                out->data[i * d + j] = Z->data[i * d + j] * m->sc_b[j] + m->sc_a[j];
        return out;
    }
    if (m->kind == ML_PCA) {
        int32_t k = m->pca_k;
        if (Z->shape[1] != k) return nd_alloc_2d(0, 0);
        StrandArray *out = nd_alloc_2d(n, d);
        for (int64_t i = 0; i < n; i++) {
            for (int32_t j = 0; j < d; j++) {
                double s = m->pca_mean[j];
                for (int32_t c = 0; c < k; c++) s += Z->data[i * k + c] * m->pca_comps[c * d + j];
                out->data[i * d + j] = s;
            }
        }
        return out;
    }
    return nd_clone(Z);
}

/* ============================================================================
 * Model Inspection Getters
 * ============================================================================ */

void *strand_ml_weights(const void *pm) {
    const StrandModel *m = ml_check(pm);
    if (!m || !m->weights) return nd_alloc_1d(0);
    if (m->n_weight_rows <= 1) {
        StrandArray *out = nd_alloc_1d(m->n_features);
        memcpy(out->data, m->weights, (size_t)m->n_features * sizeof(double));
        return out;
    }
    StrandArray *out = nd_alloc_2d(m->n_weight_rows, m->n_features);
    memcpy(out->data, m->weights, (size_t)m->n_weight_rows * (size_t)m->n_features * sizeof(double));
    return out;
}

double strand_ml_intercept(const void *pm) {
    const StrandModel *m = ml_check(pm);
    return (m && m->intercepts) ? m->intercepts[0] : 0.0;
}

void *strand_ml_feature_importances(const void *pm) {
    const StrandModel *m = ml_check(pm);
    if (!m || !m->feat_imp) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(m->n_features);
    memcpy(out->data, m->feat_imp, (size_t)m->n_features * sizeof(double));
    return out;
}

void *strand_ml_centers(const void *pm) {
    const StrandModel *m = ml_check(pm);
    if (!m || !m->centers) return nd_alloc_2d(0, 0);
    StrandArray *out = nd_alloc_2d(m->hp_k, m->n_features);
    memcpy(out->data, m->centers, (size_t)m->hp_k * (size_t)m->n_features * sizeof(double));
    return out;
}

void *strand_ml_labels(const void *pm) {
    const StrandModel *m = ml_check(pm);
    if (!m || !m->labels) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(m->n_labels);
    memcpy(out->data, m->labels, (size_t)m->n_labels * sizeof(double));
    return out;
}

double strand_ml_inertia(const void *pm) {
    const StrandModel *m = ml_check(pm);
    return m ? m->inertia : 0.0;
}

void *strand_ml_components(const void *pm) {
    const StrandModel *m = ml_check(pm);
    if (!m || !m->pca_comps) return nd_alloc_2d(0, 0);
    StrandArray *out = nd_alloc_2d(m->pca_k, m->n_features);
    memcpy(out->data, m->pca_comps, (size_t)m->pca_k * (size_t)m->n_features * sizeof(double));
    return out;
}

void *strand_ml_explained_variance_ratio(const void *pm) {
    const StrandModel *m = ml_check(pm);
    if (!m || !m->pca_var_ratio) return nd_alloc_1d(0);
    StrandArray *out = nd_alloc_1d(m->pca_k);
    memcpy(out->data, m->pca_var_ratio, (size_t)m->pca_k * sizeof(double));
    return out;
}

char *strand_ml_summary(const void *pm) {
    const StrandModel *m = ml_check(pm);
    const char *names[] = {
        "Unknown", "LinearRegression", "Ridge", "Lasso", "LogisticRegression",
        "DecisionTreeClassifier", "DecisionTreeRegressor",
        "RandomForestClassifier", "RandomForestRegressor",
        "GradientBoostingRegressor", "GradientBoostingClassifier",
        "KNeighborsClassifier", "KNeighborsRegressor", "LinearSVC",
        "GaussianNB", "KMeans", "DBSCAN", "PCA", "StandardScaler", "MinMaxScaler"
    };
    const char *nm = (m && m->kind >= 1 && m->kind <= ML_MINMAX_SCALER) ? names[m->kind] : "Unknown";
    char buf[256];
    snprintf(buf, sizeof(buf), "%s(fitted=%s, n_features=%d, n_classes=%d)",
             nm, (m && m->fitted) ? "true" : "false", m ? m->n_features : 0, m ? m->n_classes : 0);
    size_t len = strlen(buf);
    char *out = (char *)strand_data_new((int64_t)(len + 1), 1);
    if (out) { memcpy(out, buf, len + 1); strand_data_set_len(out, (int64_t)len); }
    return out;
}

void strand_ml_print(const void *model) {
    char *s = strand_ml_summary(model);
    if (s) {
        printf("%s\n", s);
        strand_data_free(s);
    }
}

/* ============================================================================
 * Metrics: Accuracy, Precision, Recall, F1, ROC/AUC, Confusion Matrix,
 *          MSE, RMSE, MAE, R2, Silhouette
 * ============================================================================ */

double strand_ml_accuracy(const void *pyt, const void *pyp) {
    const StrandArray *yt = nd_check(pyt), *yp = nd_check(pyp);
    if (!yt || !yp || yt->size == 0 || yt->size != yp->size) return 0.0;
    int64_t ok = 0;
    for (int64_t i = 0; i < yt->size; i++) if (fabs(yt->data[i] - yp->data[i]) < 1e-6) ok++;
    return (double)ok / (double)yt->size;
}

static void prf_metrics(const StrandArray *yt, const StrandArray *yp, double *prec, double *rec, double *f1) {
    *prec = *rec = *f1 = 0.0;
    if (!yt || !yp || yt->size == 0 || yt->size != yp->size) return;
    double *cls = NULL;
    int K = ml_extract_classes(yt, &cls);
    if (K <= 0) return;
    if (K == 2 && fabs(cls[0]) < 1e-6 && fabs(cls[1] - 1.0) < 1e-6) {
        double tp = 0, fp = 0, fn = 0;
        for (int64_t i = 0; i < yt->size; i++) {
            int t = yt->data[i] >= 0.5 ? 1 : 0;
            int p = yp->data[i] >= 0.5 ? 1 : 0;
            if (t == 1 && p == 1) tp++;
            else if (t == 0 && p == 1) fp++;
            else if (t == 1 && p == 0) fn++;
        }
        *prec = (tp + fp > 0) ? tp / (tp + fp) : 0.0;
        *rec  = (tp + fn > 0) ? tp / (tp + fn) : 0.0;
        *f1   = (*prec + *rec > 0) ? 2.0 * (*prec) * (*rec) / (*prec + *rec) : 0.0;
    } else {
        /* Macro-averaged precision, recall, F1 */
        double sp = 0, sr = 0, sf = 0;
        for (int c = 0; c < K; c++) {
            double tp = 0, fp = 0, fn = 0;
            for (int64_t i = 0; i < yt->size; i++) {
                int t = fabs(yt->data[i] - cls[c]) < 1e-6;
                int p = fabs(yp->data[i] - cls[c]) < 1e-6;
                if (t && p) tp++; else if (!t && p) fp++; else if (t && !p) fn++;
            }
            double pr = (tp + fp > 0) ? tp / (tp + fp) : 0.0;
            double rc = (tp + fn > 0) ? tp / (tp + fn) : 0.0;
            double f  = (pr + rc > 0) ? 2.0 * pr * rc / (pr + rc) : 0.0;
            sp += pr; sr += rc; sf += f;
        }
        *prec = sp / (double)K; *rec = sr / (double)K; *f1 = sf / (double)K;
    }
    free(cls);
}

double strand_ml_precision(const void *pyt, const void *pyp) {
    double p, r, f; prf_metrics(nd_check(pyt), nd_check(pyp), &p, &r, &f); return p;
}
double strand_ml_recall(const void *pyt, const void *pyp) {
    double p, r, f; prf_metrics(nd_check(pyt), nd_check(pyp), &p, &r, &f); return r;
}
double strand_ml_f1(const void *pyt, const void *pyp) {
    double p, r, f; prf_metrics(nd_check(pyt), nd_check(pyp), &p, &r, &f); return f;
}

typedef struct { double score; int y; } RocItem;
static int cmp_roc_desc(const void *a, const void *b) {
    double x = ((const RocItem *)a)->score, y = ((const RocItem *)b)->score;
    return (y > x) - (y < x);
}

void *strand_ml_roc_curve(const void *pyt, const void *pyscore) {
    const StrandArray *yt = nd_check(pyt), *ys = nd_check(pyscore);
    if (!yt || !ys || yt->size == 0 || yt->size != ys->size) return nd_alloc_2d(0, 3);
    int64_t n = yt->size;
    RocItem *items = (RocItem *)malloc((size_t)n * sizeof(RocItem));
    double P = 0.0, N = 0.0;
    for (int64_t i = 0; i < n; i++) {
        items[i].score = ys->data[i];
        items[i].y = yt->data[i] >= 0.5 ? 1 : 0;
        if (items[i].y) P += 1.0; else N += 1.0;
    }
    if (P == 0.0 || N == 0.0) { free(items); return nd_alloc_2d(0, 3); }
    qsort(items, (size_t)n, sizeof(RocItem), cmp_roc_desc);

    double *fpr = (double *)malloc((size_t)(n + 2) * sizeof(double));
    double *tpr = (double *)malloc((size_t)(n + 2) * sizeof(double));
    double *thr = (double *)malloc((size_t)(n + 2) * sizeof(double));
    int64_t m = 0;
    fpr[m] = 0.0; tpr[m] = 0.0; thr[m] = items[0].score + 1.0; m++;
    double tp = 0.0, fp = 0.0;
    int64_t i = 0;
    while (i < n) {
        double sc = items[i].score;
        while (i < n && fabs(items[i].score - sc) <= 1e-15) {
            if (items[i].y) tp += 1.0; else fp += 1.0;
            i++;
        }
        fpr[m] = fp / N; tpr[m] = tp / P; thr[m] = sc; m++;
    }
    StrandArray *out = nd_alloc_2d(m, 3);
    for (int64_t k = 0; k < m; k++) {
        out->data[k * 3] = fpr[k];
        out->data[k * 3 + 1] = tpr[k];
        out->data[k * 3 + 2] = thr[k];
    }
    free(items); free(fpr); free(tpr); free(thr);
    return out;
}

double strand_ml_roc_auc(const void *pyt, const void *pyscore) {
    StrandArray *rc = (StrandArray *)strand_ml_roc_curve(pyt, pyscore);
    if (!rc || rc->shape[0] < 2) { strand_nd_free(rc); return 0.0; }
    double area = 0.0;
    for (int64_t i = 0; i < rc->shape[0] - 1; i++) {
        double dx = rc->data[(i + 1) * 3] - rc->data[i * 3];
        double avg_y = 0.5 * (rc->data[i * 3 + 1] + rc->data[(i + 1) * 3 + 1]);
        area += dx * avg_y;
    }
    strand_nd_free(rc);
    return area;
}

void *strand_ml_confusion_matrix(const void *pyt, const void *pyp) {
    const StrandArray *yt = nd_check(pyt), *yp = nd_check(pyp);
    if (!yt || !yp || yt->size == 0 || yt->size != yp->size) return nd_alloc_2d(0, 0);
    double *cls = NULL;
    int K = ml_extract_classes(yt, &cls);
    StrandArray *cm = nd_alloc_2d(K, K);
    for (int64_t i = 0; i < yt->size; i++) {
        int r = ml_class_index(cls, K, yt->data[i]);
        int c = ml_class_index(cls, K, yp->data[i]);
        cm->data[r * K + c] += 1.0;
    }
    free(cls);
    return cm;
}

void *strand_ml_classification_report(const void *pyt, const void *pyp) {
    void *m = strand_map_new();
    const StrandArray *yt = nd_check(pyt), *yp = nd_check(pyp);
    double acc = strand_ml_accuracy(pyt, pyp);
    double p, r, f;
    prf_metrics(yt, yp, &p, &r, &f);
    char buf[64];
    snprintf(buf, sizeof(buf), "%.10g", acc); strand_map_set(m, "accuracy", buf);
    snprintf(buf, sizeof(buf), "%.10g", p);   strand_map_set(m, "precision", buf);
    snprintf(buf, sizeof(buf), "%.10g", r);   strand_map_set(m, "recall", buf);
    snprintf(buf, sizeof(buf), "%.10g", f);   strand_map_set(m, "f1", buf);
    snprintf(buf, sizeof(buf), "%lld", (long long)(yt ? yt->size : 0)); strand_map_set(m, "support", buf);
    return m;
}

double strand_ml_mse(const void *pyt, const void *pyp) {
    const StrandArray *yt = nd_check(pyt), *yp = nd_check(pyp);
    if (!yt || !yp || yt->size == 0 || yt->size != yp->size) return 0.0;
    double s = 0.0;
    for (int64_t i = 0; i < yt->size; i++) { double d = yt->data[i] - yp->data[i]; s += d * d; }
    return s / (double)yt->size;
}
double strand_ml_rmse(const void *pyt, const void *pyp) { return sqrt(strand_ml_mse(pyt, pyp)); }

double strand_ml_mae(const void *pyt, const void *pyp) {
    const StrandArray *yt = nd_check(pyt), *yp = nd_check(pyp);
    if (!yt || !yp || yt->size == 0 || yt->size != yp->size) return 0.0;
    double s = 0.0;
    for (int64_t i = 0; i < yt->size; i++) s += fabs(yt->data[i] - yp->data[i]);
    return s / (double)yt->size;
}

double strand_ml_r2(const void *pyt, const void *pyp) {
    const StrandArray *yt = nd_check(pyt), *yp = nd_check(pyp);
    if (!yt || !yp || yt->size == 0 || yt->size != yp->size) return 0.0;
    double mean = strand_nd_mean(pyt);
    double ss_res = 0.0, ss_tot = 0.0;
    for (int64_t i = 0; i < yt->size; i++) {
        double dr = yt->data[i] - yp->data[i];
        double dt = yt->data[i] - mean;
        ss_res += dr * dr; ss_tot += dt * dt;
    }
    return (ss_tot > 1e-15) ? (1.0 - ss_res / ss_tot) : 0.0;
}

double strand_ml_silhouette(const void *px, const void *plab) {
    const StrandArray *X = nd_check(px), *L = nd_check(plab);
    if (!X || !L || X->ndim != 2 || X->shape[0] < 3 || X->shape[0] != L->size) return 0.0;
    int64_t n = X->shape[0], d = X->shape[1];
    double *cls = NULL;
    int K = ml_extract_classes(L, &cls);
    if (K < 2) { free(cls); return 0.0; }
    double sum_s = 0.0;
    int64_t valid = 0;
    for (int64_t i = 0; i < n; i++) {
        double li = L->data[i];
        if (li < 0.0) continue; /* skip DBSCAN noise */
        double a_sum = 0.0; int64_t a_cnt = 0;
        double *b_sum = (double *)calloc((size_t)K, sizeof(double));
        int64_t *b_cnt = (int64_t *)calloc((size_t)K, sizeof(int64_t));
        for (int64_t j = 0; j < n; j++) {
            if (i == j || L->data[j] < 0.0) continue;
            double d2 = 0.0;
            for (int64_t f = 0; f < d; f++) { double del = X->data[i * d + f] - X->data[j * d + f]; d2 += del * del; }
            double dist = sqrt(d2);
            if (fabs(L->data[j] - li) < 1e-6) { a_sum += dist; a_cnt++; }
            else { int ci = ml_class_index(cls, K, L->data[j]); b_sum[ci] += dist; b_cnt[ci]++; }
        }
        double a = a_cnt > 0 ? a_sum / (double)a_cnt : 0.0;
        double b = DBL_MAX;
        for (int c = 0; c < K; c++) {
            if (b_cnt[c] > 0) { double m = b_sum[c] / (double)b_cnt[c]; if (m < b) b = m; }
        }
        if (b < DBL_MAX) {
            double denom = a > b ? a : b;
            sum_s += (denom > 1e-15) ? ((b - a) / denom) : 0.0;
            valid++;
        }
        free(b_sum); free(b_cnt);
    }
    free(cls);
    return valid > 0 ? sum_s / (double)valid : 0.0;
}

double strand_ml_score(const void *pm, const void *px, const void *py) {
    const StrandModel *m = ml_check(pm);
    if (!m || !m->fitted) return 0.0;
    void *pred = strand_ml_predict(pm, px);
    double sc = ml_is_classifier(m->kind) ? strand_ml_accuracy(py, pred) : strand_ml_r2(py, pred);
    strand_nd_free(pred);
    return sc;
}

/* ============================================================================
 * Train/Test Splitting & K-Fold Cross-Validation
 * ============================================================================ */

void *strand_ml_split_mask(int64_t n, double test_ratio, int64_t seed) {
    if (n <= 0) return nd_alloc_1d(0);
    int64_t *idx = (int64_t *)malloc((size_t)n * sizeof(int64_t));
    for (int64_t i = 0; i < n; i++) idx[i] = i;
    uint64_t rng = (uint64_t)(seed ? seed : 42);
    for (int64_t i = n - 1; i > 0; i--) {
        int64_t j = (int64_t)(ml_rng_next(&rng) % (uint64_t)(i + 1));
        int64_t t = idx[i]; idx[i] = idx[j]; idx[j] = t;
    }
    int64_t n_test = (int64_t)llround((double)n * test_ratio);
    if (n_test < 1 && n > 1) n_test = 1;
    if (n_test >= n && n > 1) n_test = n - 1;
    StrandArray *mask = nd_alloc_1d(n);
    for (int64_t i = 0; i < n_test; i++) mask->data[idx[i]] = 1.0;
    free(idx);
    return mask;
}

void *strand_ml_take_rows(const void *pa, const void *pmask, int64_t flag) {
    const StrandArray *a = nd_check(pa), *mask = nd_check(pmask);
    if (!a || !mask || a->shape[0] != mask->size) return nd_alloc_1d(0);
    int64_t n = a->shape[0], cnt = 0;
    for (int64_t i = 0; i < n; i++) if ((int64_t)llround(mask->data[i]) == flag) cnt++;
    if (a->ndim == 1) {
        StrandArray *out = nd_alloc_1d(cnt);
        int64_t k = 0;
        for (int64_t i = 0; i < n; i++) if ((int64_t)llround(mask->data[i]) == flag) out->data[k++] = a->data[i];
        return out;
    }
    int64_t cols = a->shape[1];
    StrandArray *out = nd_alloc_2d(cnt, cols);
    int64_t k = 0;
    for (int64_t i = 0; i < n; i++) {
        if ((int64_t)llround(mask->data[i]) == flag) {
            memcpy(out->data + k * cols, a->data + i * cols, (size_t)cols * sizeof(double));
            k++;
        }
    }
    return out;
}

void *strand_ml_cross_val_score(const void *pm, const void *px, const void *py, int64_t k_folds, int64_t seed) {
    const StrandModel *tmpl = ml_check(pm);
    const StrandArray *X = nd_check(px), *y = nd_check(py);
    if (!tmpl || !X || !y || X->ndim != 2 || X->shape[0] < 2 || k_folds < 2) return nd_alloc_1d(0);
    int64_t n = X->shape[0], d = X->shape[1];
    if (k_folds > n) k_folds = n;

    int64_t *perm = (int64_t *)malloc((size_t)n * sizeof(int64_t));
    for (int64_t i = 0; i < n; i++) perm[i] = i;
    uint64_t rng = (uint64_t)(seed ? seed : 42);
    for (int64_t i = n - 1; i > 0; i--) {
        int64_t j = (int64_t)(ml_rng_next(&rng) % (uint64_t)(i + 1));
        int64_t t = perm[i]; perm[i] = perm[j]; perm[j] = t;
    }

    StrandArray *scores = nd_alloc_1d(k_folds);
    for (int64_t f = 0; f < k_folds; f++) {
        int64_t start = (f * n) / k_folds;
        int64_t end   = ((f + 1) * n) / k_folds;
        int64_t n_val = end - start, n_tr = n - n_val;
        StrandArray *Xtr = nd_alloc_2d(n_tr, d), *ytr = nd_alloc_1d(n_tr);
        StrandArray *Xva = nd_alloc_2d(n_val, d), *yva = nd_alloc_1d(n_val);
        int64_t ti = 0, vi = 0;
        for (int64_t i = 0; i < n; i++) {
            int64_t r = perm[i];
            if (i >= start && i < end) {
                memcpy(Xva->data + vi * d, X->data + r * d, (size_t)d * sizeof(double));
                yva->data[vi++] = y->data[r];
            } else {
                memcpy(Xtr->data + ti * d, X->data + r * d, (size_t)d * sizeof(double));
                ytr->data[ti++] = y->data[r];
            }
        }
        /* Clone hyperparameters into fresh estimator */
        StrandModel *fold_m = ml_new_model((MlKind)tmpl->kind);
        fold_m->hp_alpha = tmpl->hp_alpha;
        fold_m->hp_lr = tmpl->hp_lr;
        fold_m->hp_max_iter = tmpl->hp_max_iter;
        fold_m->hp_k = tmpl->hp_k;
        fold_m->hp_max_depth = tmpl->hp_max_depth;
        fold_m->hp_min_split = tmpl->hp_min_split;
        fold_m->hp_n_trees = tmpl->hp_n_trees;
        fold_m->hp_seed = tmpl->hp_seed + (uint64_t)f;
        strand_ml_fit(fold_m, Xtr, ytr);
        scores->data[f] = strand_ml_score(fold_m, Xva, yva);
        strand_ml_free(fold_m);
        strand_nd_free(Xtr); strand_nd_free(ytr);
        strand_nd_free(Xva); strand_nd_free(yva);
    }
    free(perm);
    return scores;
}

/* ============================================================================
 * Portable Binary Model Serialization (m.save(path) / ml.load(path))
 * ============================================================================ */

static bool wr_blob(FILE *f, const double *arr, int32_t count) {
    int32_t n = arr ? count : 0;
    if (fwrite(&n, sizeof(int32_t), 1, f) != 1) return false;
    if (n > 0 && fwrite(arr, sizeof(double), (size_t)n, f) != (size_t)n) return false;
    return true;
}

static bool rd_blob(FILE *f, double **out) {
    int32_t n = 0;
    if (fread(&n, sizeof(int32_t), 1, f) != 1 || n < 0 || n > 100000000) return false;
    if (n == 0) { *out = NULL; return true; }
    *out = (double *)malloc((size_t)n * sizeof(double));
    if (!*out) return false;
    return fread(*out, sizeof(double), (size_t)n, f) == (size_t)n;
}

bool strand_ml_save(const void *pm, const char *path) {
    const StrandModel *m = ml_check(pm);
    if (!m || !path || !*path) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    uint32_t magic = STRAND_ML_MAGIC, ver = STRAND_ML_FILE_VER;
    bool ok = true;
    ok = ok && fwrite(&magic, 4, 1, f) == 1 && fwrite(&ver, 4, 1, f) == 1;
    ok = ok && fwrite(&m->kind, 4, 1, f) == 1 && fwrite(&m->fitted, 4, 1, f) == 1;
    ok = ok && fwrite(&m->n_features, 4, 1, f) == 1 && fwrite(&m->n_classes, 4, 1, f) == 1;
    ok = ok && fwrite(&m->hp_alpha, 8, 1, f) == 1 && fwrite(&m->hp_lr, 8, 1, f) == 1;
    ok = ok && fwrite(&m->hp_max_iter, 4, 1, f) == 1 && fwrite(&m->hp_k, 4, 1, f) == 1;
    ok = ok && fwrite(&m->hp_max_depth, 4, 1, f) == 1 && fwrite(&m->hp_min_split, 4, 1, f) == 1;
    ok = ok && fwrite(&m->hp_n_trees, 4, 1, f) == 1 && fwrite(&m->hp_seed, 8, 1, f) == 1;
    ok = ok && fwrite(&m->n_weight_rows, 4, 1, f) == 1 && fwrite(&m->base_pred, 8, 1, f) == 1;
    ok = ok && fwrite(&m->knn_n, 4, 1, f) == 1 && fwrite(&m->n_labels, 4, 1, f) == 1;
    ok = ok && fwrite(&m->inertia, 8, 1, f) == 1 && fwrite(&m->pca_k, 4, 1, f) == 1;

    ok = ok && wr_blob(f, m->classes, m->n_classes);
    ok = ok && wr_blob(f, m->weights, m->n_weight_rows * m->n_features);
    ok = ok && wr_blob(f, m->intercepts, m->n_weight_rows);
    ok = ok && wr_blob(f, m->feat_imp, m->n_features);
    ok = ok && wr_blob(f, m->knn_x, m->knn_n * m->n_features);
    ok = ok && wr_blob(f, m->knn_y, m->knn_n);
    ok = ok && wr_blob(f, m->nb_priors, m->n_classes);
    ok = ok && wr_blob(f, m->nb_means, m->n_classes * m->n_features);
    ok = ok && wr_blob(f, m->nb_vars, m->n_classes * m->n_features);
    ok = ok && wr_blob(f, m->centers, m->hp_k * m->n_features);
    ok = ok && wr_blob(f, m->labels, m->n_labels);
    ok = ok && wr_blob(f, m->pca_mean, m->n_features);
    ok = ok && wr_blob(f, m->pca_comps, m->pca_k * m->n_features);
    ok = ok && wr_blob(f, m->pca_var_ratio, m->pca_k);
    ok = ok && wr_blob(f, m->sc_a, m->n_features);
    ok = ok && wr_blob(f, m->sc_b, m->n_features);

    ok = ok && fwrite(&m->n_trees_fitted, 4, 1, f) == 1;
    for (int32_t i = 0; ok && i < m->n_trees_fitted; i++) ok = ml_tree_write(f, &m->trees[i]);
    fclose(f);
    return ok;
}

void *strand_ml_load(const char *path) {
    if (!path || !*path) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint32_t magic = 0, ver = 0;
    if (fread(&magic, 4, 1, f) != 1 || fread(&ver, 4, 1, f) != 1
        || magic != STRAND_ML_MAGIC || ver != STRAND_ML_FILE_VER) {
        fclose(f);
        return NULL;
    }
    StrandModel *m = ml_new_model(ML_LINEAR_REG);
    bool ok = m != NULL;
    ok = ok && fread(&m->kind, 4, 1, f) == 1 && fread(&m->fitted, 4, 1, f) == 1;
    ok = ok && fread(&m->n_features, 4, 1, f) == 1 && fread(&m->n_classes, 4, 1, f) == 1;
    ok = ok && fread(&m->hp_alpha, 8, 1, f) == 1 && fread(&m->hp_lr, 8, 1, f) == 1;
    ok = ok && fread(&m->hp_max_iter, 4, 1, f) == 1 && fread(&m->hp_k, 4, 1, f) == 1;
    ok = ok && fread(&m->hp_max_depth, 4, 1, f) == 1 && fread(&m->hp_min_split, 4, 1, f) == 1;
    ok = ok && fread(&m->hp_n_trees, 4, 1, f) == 1 && fread(&m->hp_seed, 8, 1, f) == 1;
    ok = ok && fread(&m->n_weight_rows, 4, 1, f) == 1 && fread(&m->base_pred, 8, 1, f) == 1;
    ok = ok && fread(&m->knn_n, 4, 1, f) == 1 && fread(&m->n_labels, 4, 1, f) == 1;
    ok = ok && fread(&m->inertia, 8, 1, f) == 1 && fread(&m->pca_k, 4, 1, f) == 1;

    ok = ok && rd_blob(f, &m->classes);
    ok = ok && rd_blob(f, &m->weights);
    ok = ok && rd_blob(f, &m->intercepts);
    ok = ok && rd_blob(f, &m->feat_imp);
    ok = ok && rd_blob(f, &m->knn_x);
    ok = ok && rd_blob(f, &m->knn_y);
    ok = ok && rd_blob(f, &m->nb_priors);
    ok = ok && rd_blob(f, &m->nb_means);
    ok = ok && rd_blob(f, &m->nb_vars);
    ok = ok && rd_blob(f, &m->centers);
    ok = ok && rd_blob(f, &m->labels);
    ok = ok && rd_blob(f, &m->pca_mean);
    ok = ok && rd_blob(f, &m->pca_comps);
    ok = ok && rd_blob(f, &m->pca_var_ratio);
    ok = ok && rd_blob(f, &m->sc_a);
    ok = ok && rd_blob(f, &m->sc_b);

    ok = ok && fread(&m->n_trees_fitted, 4, 1, f) == 1;
    if (ok && m->n_trees_fitted > 0) {
        m->trees = (MlTree *)calloc((size_t)m->n_trees_fitted, sizeof(MlTree));
        if (!m->trees) ok = false;
        for (int32_t i = 0; ok && i < m->n_trees_fitted; i++) ok = ml_tree_read(f, &m->trees[i]);
    }
    fclose(f);
    if (!ok) { strand_ml_free(m); return NULL; }
    return m;
}
