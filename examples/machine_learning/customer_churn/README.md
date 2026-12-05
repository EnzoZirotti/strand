# End-to-End Customer Churn Prediction Pipeline (`customer_churn`)

A realistic SaaS customer churn prediction pipeline demonstrating how Strand's native CSV tables (`open_csv`), numerical arrays (`np.from_table`), classical machine learning (`ml.*`), visualization (`viz.chart`), and binary model persistence (`.smod`) compose together with zero Python or external dependencies.

## Workflow

1. Loads `churn_customers.csv` (120 accounts, 5 behavioral & billing features + churn target).
2. Splits 75/25 into train/test sets using `ml.split_mask` / `ml.take_rows` and fits `StandardScaler`.
3. Benchmarks Logistic Regression, Random Forest, Gradient Boosted Trees (`GBDTClf`), and Gaussian Naive Bayes on hold-out accuracy, F1, ROC AUC, and 5-fold cross-validation.
4. Exports two native SVG charts:
   - `churn_roc_curve.svg` — multi-model ROC curve from `ml.roc_curve`
   - `churn_feature_importance.svg` — Random Forest feature importance bar chart
5. Saves the trained Random Forest to `churn_model.smod`, reloads it via `ml.load(...)`, and scores 3 incoming accounts with predicted churn probabilities.

## Run

```bash
cd examples/machine_learning/customer_churn
strandc main.strand -o customer_churn
./customer_churn
```
