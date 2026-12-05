# Classical Machine Learning Workbench (`ml_pipeline`)

A self-contained, Scikit-learn-style classical machine learning suite written in Strand and compiled AOT to native machine code (zero Python, zero third-party dependencies).

## What It Demonstrates

1. **Regression Suite** — Multi-feature OLS (`ml.linear_reg`), Ridge (`ml.ridge`), Lasso (`ml.lasso`), Decision Tree (`ml.decision_tree_reg`), Random Forest (`ml.random_forest_reg`), Gradient Boosted Trees (`ml.gbdt_reg`), and KNN (`ml.knn_reg`), with `StandardScaler`, `ml.split_mask` / `ml.take_rows`, `r2_score` / `rmse` / `mae`, feature importances, 5-fold `ml.cross_val_score`, and lossless binary `.smod` persistence (`save` / `ml.load`).
2. **Classification Suite** — Binary and 3-class classification with Logistic/Softmax Regression (`ml.logistic_reg`), Decision Tree, Random Forest, Gradient Boosted Classifier (`ml.gbdt_clf`), Soft-Margin Linear SVM (`ml.svm_clf`), KNN, and Gaussian Naive Bayes (`ml.naive_bayes`), evaluated via `accuracy`, `precision`, `recall`, `f1_score`, `roc_auc`, `roc_curve`, `confusion_matrix`, `classification_report`, and 5-fold CV.
3. **Unsupervised Learning** — Multi-dimensional K-Means++ (`ml.kmeans`) + `ml.silhouette_score`, DBSCAN (`ml.dbscan`) density clustering with `-1` outlier detection, SVD-backed PCA (`ml.pca`) with `transform` / `inverse_transform` / `explained_variance_ratio`, and `MinMaxScaler`.

## Run

```bash
strandc examples/machine_learning/ml_pipeline/main.strand -o ml_pipeline
./ml_pipeline
```
