# Machine Learning in Strand (`ml` & `model`)

Strand includes a **native, zero-Python, Scikit-learn-style classical machine learning library** built directly into its pure-C11 runtime (`runtime/strand_ml.c` and `runtime/strand_ml_trees.c`) on top of `ndarray` (`np.*`) and dense linear algebra (`linalg.*`).

All models share a first-class `model` handle type and a unified **fit / predict / transform / score / save / load** interface — compiled ahead of time to native machine code with zero third-party dependencies.

---

## Quick Start

```strand
fn main() {
    // Load CSV directly into an ndarray feature matrix + label vector
    tbl = open_csv("churn_customers.csv")
    X = np.from_table(tbl, "tenure_months,monthly_spend,support_tickets,weekly_logins,contract_months")
    y = np.from_table(tbl, "churned").flatten()

    // Deterministic 75/25 train-test split
    mask = ml.split_mask(X.len(), 0.25, 42)
    X_train = ml.take_rows(X, mask, 0)
    y_train = ml.take_rows(y, mask, 0)
    X_test  = ml.take_rows(X, mask, 1)
    y_test  = ml.take_rows(y, mask, 1)

    // Fit & evaluate a Random Forest classifier
    rf = ml.random_forest_clf(40, 6, 42)
    rf.fit(X_train, y_train)
    preds = rf.predict(X_test)
    probs = rf.predict_proba(X_test)          // shape (n_test, 2)
    p_churn = probs.slice(":, 1")

    print(format("Accuracy={}  F1={}  ROC-AUC={}",
        ml.accuracy(y_test, preds),
        ml.f1_score(y_test, preds),
        ml.roc_auc(y_test, p_churn)))

    // 5-fold cross-validation
    cv = ml.cross_val_score(rf, X, y, 5, 42)
    print(format("5-Fold CV Mean Accuracy: {}", cv.mean()))

    // Save & reload lossless binary model
    rf.save("churn_model.smod")
    prod = ml.load("churn_model.smod")
    print(format("Reloaded model: {}", prod))
}
```

---

## Preprocessing & Data Splitting

| Function / Method | Signature | Description |
|---|---|---|
| `ml.standard_scaler()` | `() -> model` | Zero-mean, unit-variance feature scaler (\(z = (x - \mu)/\sigma\)). |
| `ml.minmax_scaler()` | `() -> model` | Scales each feature independently into \([0, 1]\). |
| `ml.split_mask(n, test_ratio[, seed])` | `(int, float[, int]) -> ndarray` | Deterministic 1D mask of length `n` (`0` = train, `1` = test). Default `seed = 42`. |
| `ml.take_rows(arr, mask, flag)` | `(ndarray, ndarray, int) -> ndarray` | Extracts rows from a 1D or 2D `ndarray` where `mask[i] == flag`. |

### Scaler Methods

- `scaler.fit(X)` (or `scaler.fit_x(X)`) — computes per-feature statistics on training matrix `X` (`(n, d)`).
- `scaler.transform(X) -> ndarray` — applies the learned scaling.
- `scaler.inverse_transform(Z) -> ndarray` — maps scaled features back to original scale.

---

## Supervised Regression Models

All regressors accept `m.fit(X, y)` with `X: (n, d)` and `y: (n,)`, return 1D predictions from `m.predict(X)`, and compute \(R^2\) via `m.score(X, y)`.

| Constructor | Defaults | Algorithm |
|---|---|---|
| `ml.linear_reg()` | — | Multi-feature Ordinary Least Squares via SVD pseudoinverse (handles collinear features). |
| `ml.ridge([alpha])` | `alpha = 1.0` | L2-regularized Ridge regression solving \((X_c^\top X_c + \alpha I) w = X_c^\top y_c\). |
| `ml.lasso([alpha[, max_iter]])` | `alpha = 0.1, max_iter = 1000` | L1-regularized Lasso via cyclic coordinate descent with soft-thresholding (produces sparse weights). |
| `ml.decision_tree_reg([max_depth[, min_split]])` | `max_depth = 6, min_split = 2` | CART regression tree minimizing weighted MSE variance reduction. |
| `ml.random_forest_reg([n_trees[, max_depth[, seed]]])` | `n_trees = 25, max_depth = 6, seed = 42` | Bootstrap-aggregated ensemble of CART regression trees. |
| `ml.gbdt_reg([n_estimators[, lr[, max_depth]]])` | `n_estimators = 50, lr = 0.1, max_depth = 3` | Gradient Boosted Regression Trees with squared-error loss and shrinkage `lr`. |
| `ml.knn_reg([k])` | `k = 5` | Euclidean \(k\)-Nearest Neighbors regressor. |

---

## Supervised Classification Models

All classifiers support **binary and multi-class** targets (except `gbdt_clf`, which implements binary log-odds boosting with Newton-Raphson leaf updates).

- `clf.fit(X, y)` — trains on `X: (n, d)` and class labels `y: (n,)` (arbitrary numeric class IDs, e.g. `0, 1` or `0, 1, 2`).
- `clf.predict(X) -> ndarray` — returns 1D predicted class labels `(n,)`.
- `clf.predict_proba(X) -> ndarray` — returns **2D class probability matrix `(n, n_classes)`** across all classifiers (matching scikit-learn: column `1` is \(P(y=1)\) for binary tasks).
- `clf.score(X, y) -> float` — returns classification accuracy.

| Constructor | Defaults | Algorithm |
|---|---|---|
| `ml.logistic_reg([lr[, max_iter[, l2]]])` | `lr = 0.1, max_iter = 500, l2 = 0.01` | Binary sigmoid or multi-class Softmax Logistic Regression with L2 regularization and internal standardization. |
| `ml.decision_tree_clf([max_depth[, min_split]])` | `max_depth = 6, min_split = 2` | CART classification tree splitting on Gini impurity with leaf class probability distributions. |
| `ml.random_forest_clf([n_trees[, max_depth[, seed]]])` | `n_trees = 25, max_depth = 6, seed = 42` | Bagged ensemble of CART classifiers with \(\lfloor\sqrt{d}\rfloor\) feature subsampling per split and soft-vote probabilities. |
| `ml.gbdt_clf([n_estimators[, lr[, max_depth]]])` | `n_estimators = 50, lr = 0.1, max_depth = 3` | Binary Gradient Boosted Decision Trees minimizing binomial log-loss with second-order Newton leaf steps. |
| `ml.svm_clf([C[, lr[, max_iter]]])` | `C = 1.0, lr = 0.01, max_iter = 1000` | Soft-margin Linear SVM (hinge loss + L2) with One-vs-Rest extension for multi-class problems. |
| `ml.knn_clf([k])` | `k = 5` | Euclidean \(k\)-Nearest Neighbors classifier with vote-fraction probabilities. |
| `ml.naive_bayes()` | — | Multi-class Gaussian Naive Bayes with variance smoothing. |

---

## Unsupervised Learning & Dimensionality Reduction

All unsupervised models accept `m.fit(X)` (or `m.fit_x(X)`).

| Constructor | Defaults | Key Methods |
|---|---|---|
| `ml.kmeans(k[, max_iter[, seed]])` | `max_iter = 100, seed = 42` | Multi-dimensional K-Means++ initialization + Lloyd iterations. `fit(X)`, `fit_predict(X)`, `predict(X)`, `centers()`, `labels()`, `inertia()`. |
| `ml.dbscan(eps[, min_pts])` | `min_pts = 5` | Density-based clustering with automatic outlier detection (`-1` noise label). `fit(X)`, `fit_predict(X)`, `labels()`. |
| `ml.pca(n_components)` | — | SVD-backed Principal Component Analysis. `fit(X)`, `transform(X)`, `inverse_transform(Z)`, `components()`, `explained_variance_ratio()`. |

---

## Model Inspection Methods

| Method | Return Type | Supported Models |
|---|---|---|
| `m.weights()` | `ndarray` | OLS, Ridge, Lasso, Logistic Regression, Linear SVM (`(d,)` or `(K, d)` for multiclass). |
| `m.intercept()` | `float` | OLS, Ridge, Lasso, Logistic Regression, Linear SVM. |
| `m.feature_importances()` | `ndarray` | Decision Trees, Random Forests, GBDT (normalized to sum to `1.0`). |
| `m.centers()` | `ndarray` | K-Means (`(k, d)` centroid matrix). |
| `m.labels()` | `ndarray` | K-Means, DBSCAN (1D cluster assignments; `-1` indicates DBSCAN noise). |
| `m.inertia()` | `float` | K-Means (sum of squared distances to nearest centroid). |
| `m.components()` | `ndarray` | PCA (`(n_components, d)` principal axes). |
| `m.explained_variance_ratio()` | `ndarray` | PCA (fraction of total variance captured by each component). |
| `m.summary()` | `text` | All models (also used automatically by `print(m)` and `format("{}", m)`). |
| `m.free()` | `void` | Releases native model memory. |

---

## Evaluation Metrics & Cross-Validation

### Classification Metrics

| Function | Signature | Description |
|---|---|---|
| `ml.accuracy(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Overall fraction of exact label matches. |
| `ml.precision(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Positive-class precision (or macro precision for multiclass). |
| `ml.recall(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Positive-class recall (or macro recall for multiclass). |
| `ml.f1_score(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Harmonic mean of precision and recall. |
| `ml.roc_auc(y_true, y_score)` | `(ndarray, ndarray) -> float` | Area Under the ROC Curve via trapezoidal integration of sorted scores. |
| `ml.roc_curve(y_true, y_score)` | `(ndarray, ndarray) -> ndarray` | Returns `(m, 3)` array with columns `[fpr, tpr, threshold]`. |
| `ml.confusion_matrix(y_true, y_pred)` | `(ndarray, ndarray) -> ndarray` | Returns `(K, K)` confusion matrix (rows = true class, cols = predicted class). |
| `ml.classification_report(y_true, y_pred)` | `(ndarray, ndarray) -> map` | Returns a `map` with `"accuracy"`, `"precision"`, `"recall"`, `"f1"`, `"support"`, `"n_classes"`. |

### Regression & Clustering Metrics

| Function | Signature | Description |
|---|---|---|
| `ml.mse(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Mean Squared Error. |
| `ml.rmse(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Root Mean Squared Error. |
| `ml.mae(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Mean Absolute Error. |
| `ml.r2_score(y_true, y_pred)` | `(ndarray, ndarray) -> float` | Coefficient of determination \(R^2 = 1 - \text{SS}_{\text{res}} / \text{SS}_{\text{tot}}\). |
| `ml.silhouette_score(X, labels)` | `(ndarray, ndarray) -> float` | Mean cluster silhouette coefficient in \([-1, 1]\) (ignoring `-1` noise points). |

### K-Fold Cross-Validation

```strand
scores = ml.cross_val_score(model_template, X, y, 5, 42)
print(format("Mean CV score = {}, Std = {}", scores.mean(), scores.stdev()))
```

`ml.cross_val_score(model, X, y, k_folds[, seed])` clones the hyperparameters of `model` without mutating it, shuffles row indices deterministically using `seed` (default `42`), fits a fresh estimator on each training split, and returns a 1D `ndarray` of length `k_folds` containing accuracy (for classifiers) or \(R^2\) (for regressors).

---

## Model Persistence (`.smod` Binary Format)

Every fitted model — linear weights, full CART/RF/GBDT tree ensembles with leaf probabilities, KNN reference tables, Gaussian NB statistics, K-Means centroids, PCA eigenvectors, and scalers — can be saved losslessly to a compact binary `.smod` file and reloaded later with bit-exact predictions:

```strand
ok = rf.save("models/churn_rf.smod")
reloaded = ml.load("models/churn_rf.smod")
preds = reloaded.predict(X_new)
```

---

## Complete Examples

- **`examples/machine_learning/ml_pipeline/`** — Full workbench exercising all 19 algorithms across regression, binary & 3-class classification, K-Means++, DBSCAN outlier detection, PCA, scalers, 5-fold CV, and `.smod` round-trip persistence.
- **`examples/machine_learning/customer_churn/`** — End-to-end production workflow: `open_csv` -> `np.from_table` -> `StandardScaler` -> model comparison & CV -> native SVG ROC curve & feature importance charts via `viz.chart` -> `.smod` model export & reload for new-customer scoring.
