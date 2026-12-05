#ifndef STRAND_ML_INT_H
#define STRAND_ML_INT_H

#include "strand_num_int.h"
#include "strand_rt.h"

#define STRAND_ML_MAGIC 0x534D4F44 /* 'SMOD' */
#define STRAND_ML_FILE_VER 1

typedef enum {
    ML_LINEAR_REG = 1,
    ML_RIDGE_REG,
    ML_LASSO_REG,
    ML_LOGISTIC_REG,
    ML_TREE_CLF,
    ML_TREE_REG,
    ML_RF_CLF,
    ML_RF_REG,
    ML_GBDT_REG,
    ML_GBDT_CLF,
    ML_KNN_CLF,
    ML_KNN_REG,
    ML_SVM_CLF,
    ML_NAIVE_BAYES,
    ML_KMEANS,
    ML_DBSCAN,
    ML_PCA,
    ML_STANDARD_SCALER,
    ML_MINMAX_SCALER
} MlKind;

typedef struct {
    int32_t feature;      /* -1 for leaf */
    double threshold;
    double value;         /* leaf prediction (class or regression value) */
    int32_t left;
    int32_t right;
    int32_t n_classes;
    double *probs;        /* leaf class probabilities (for classifier) */
} MlTreeNode;

typedef struct {
    MlTreeNode *nodes;
    int32_t count;
    int32_t cap;
    int32_t max_depth;
    int32_t min_samples_split;
    int32_t n_features;
    int32_t n_classes;
    double *importances;  /* length n_features */
} MlTree;

typedef struct StrandModel {
    uint32_t magic;
    int32_t kind;
    int32_t fitted;
    int32_t n_features;
    int32_t n_classes;
    double *classes;          /* sorted unique class labels [n_classes] */

    /* Hyperparameters */
    double hp_alpha;          /* ridge/lasso/l2/eps */
    double hp_lr;             /* learning rate / C */
    int32_t hp_max_iter;
    int32_t hp_k;             /* k for KNN / K-Means / PCA / min_pts */
    int32_t hp_max_depth;
    int32_t hp_min_split;
    int32_t hp_n_trees;
    uint64_t hp_seed;

    /* Linear / Logistic / SVM weights */
    double *weights;          /* [n_features] or [n_classes * n_features] */
    double *intercepts;       /* [1] or [n_classes] */
    int32_t n_weight_rows;

    /* Tree / Forest / GBDT */
    MlTree *trees;
    int32_t n_trees_fitted;
    double base_pred;         /* GBDT initial prediction / log-odds */
    double *feat_imp;         /* [n_features] */

    /* KNN stored training data */
    double *knn_x;
    double *knn_y;
    int32_t knn_n;

    /* Gaussian Naive Bayes */
    double *nb_priors;        /* [n_classes] */
    double *nb_means;         /* [n_classes * n_features] */
    double *nb_vars;          /* [n_classes * n_features] */

    /* K-Means / DBSCAN */
    double *centers;          /* [k * n_features] */
    double *labels;           /* [n_samples] */
    int32_t n_labels;
    double inertia;

    /* PCA */
    double *pca_mean;         /* [n_features] */
    double *pca_comps;        /* [k * n_features] */
    double *pca_var_ratio;    /* [k] */
    int32_t pca_k;

    /* Scalers */
    double *sc_a;             /* mean or min [n_features] */
    double *sc_b;             /* std or range [n_features] */
} StrandModel;

static inline StrandModel *ml_check(const void *p) {
    if (!p) return NULL;
    const StrandModel *m = (const StrandModel *)p;
    if (m->magic != STRAND_ML_MAGIC) return NULL;
    return (StrandModel *)m;
}

static inline uint64_t ml_rng_next(uint64_t *state) {
    uint64_t x = *state;
    if (x == 0) x = 0x9E3779B97F4A7C15ULL;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *state = x;
    return x;
}

/* Tree & ensemble routines in strand_ml_trees.c */
void ml_tree_free(MlTree *t);
void ml_fit_tree_clf(StrandModel *m, const StrandArray *X, const StrandArray *y);
void ml_fit_tree_reg(StrandModel *m, const StrandArray *X, const StrandArray *y);
void ml_fit_rf_clf(StrandModel *m, const StrandArray *X, const StrandArray *y);
void ml_fit_rf_reg(StrandModel *m, const StrandArray *X, const StrandArray *y);
void ml_fit_gbdt_reg(StrandModel *m, const StrandArray *X, const StrandArray *y);
void ml_fit_gbdt_clf(StrandModel *m, const StrandArray *X, const StrandArray *y);
StrandArray *ml_predict_trees(const StrandModel *m, const StrandArray *X, bool proba);
bool ml_tree_write(FILE *f, const MlTree *t);
bool ml_tree_read(FILE *f, MlTree *t);

/* Shared class discovery helper in strand_ml.c */
int ml_extract_classes(const StrandArray *y, double **out_classes);
int ml_class_index(const double *classes, int n_classes, double val);

#endif /* STRAND_ML_INT_H */
