# Data Science in Strand

Strand includes a native C table engine (`runtime/strand_files.c`, `runtime/strand_model.c`, `runtime/strand_extra.c`) with CPU thread-pool and CUDA GPU offload for large numeric columns.

## Native Table Capabilities Available Today

- **Ingestion and export**: `open_file`, `open_csv`, `open_tsv`, `open_json`, `open_ini`, `open_xlsx`, `table.parse` (`csv`, `tsv`, `json`, `jsonl`, `html`, `ini`, `lines`), `write_csv`, `write_tsv`, `write_json`, `write_ini`, `write_xlsx`, `write_book`, plus binary columnar storage with `write_cols` and `read_cols`.
- **Selection and filtering**: `sheet['col']`, `pick`, `head`, `tail`, `top`, `bottom`, `sample`, `sort`, `sort_num`, `unique`, `drop_na`, `outliers`, `select_eq`, `select_ne`, `select_num`, `between`, `select_has`, `select_starts`, `select_ends`, `select_in`, `match_col`, and in-memory `query`.
- **Cleaning and transformation**: `trim_col`, `lower_col`, `upper_col`, `replace`, `replace_part`, `replace_re`, `fill`, `fill_down`, `fill_up`, `coalesce`, `rename`, `calc`, `scale_col`, `add_col_num`, `abs_col`, `log_col`, `log10_col`, `exp_col`, `sqrt_col`, `pow_col`, `clip`, `round_col`.
- **Grouping, joins, and reshaping**: `group_count`, `group_sum`, `group_mean`, `group_min`, `group_max`, `group_nunique`, `group_linreg`, `group_corr`, `join`, `left_join`, `right_join`, `outer_join`, `anti_join`, `asof`, `pivot`, `melt`, `transpose`, `dummies`, `append`, `hstack`.
- **Window, time-series, and statistics**: `shift`, `diff`, `pct`, `rolling_mean`, `rolling_sum`, `cumsum`, `cumprod`, `cummin`, `cummax`, `rank`, `percent_rank`, `dense_rank`, `row_number`, `ntile`, `bin`, `qcut`, `zscore`, `minmax`, `ewma`, `acf`, `date_col`, `time_col`, `time_parse`, `describe`, `profile`, `counts`, `crosstab`, `histogram`, `corr`, `cov`, `corr_matrix`, `median`, `stdev`, `var`, `quantile`, `sem`, `mad`, `skew`, `kurtosis`.
- **Modeling and charts**: `linreg`, `mlinreg` (up to 4 features), `predict`, `resid`, `apply_line`, `logistic`, `tree`, `kmeans`, `mark`, `mae`, `rmse`, `mape`, `errors`, `confusion`, and SVG `chart` (`bar`, `line`, `hist`, `bins`, `scatter`, `fit`).
- **Numeric arrays and math**: `data.int`, `data.float`, `data.f32`, `data.bytes`, `data.dot`, `data.matmul`, C99 math prelude (`sin`, `cos`, `sqrt`, `hypot`, `exp`, `log`, `erf`, `gamma`, etc.), `parallel for` with reductions, and `gpu fn`.

## Working Example Projects

- [`examples/data_science/dataframe_analysis/`](../examples/data_science/dataframe_analysis/): Profiling, cleaning, window calculations, joins, pivot, in-memory query, and binary columnar persistence.
- [`examples/data_science/sales_analytics/`](../examples/data_science/sales_analytics/): Complete analytics pipeline with KPIs, ad-spend linear regression, SVG charts, CSV exports, and an HTML report.

## Planned Additions (Later Steps)

- Multi-dimensional arrays with slicing, broadcasting, linear algebra (`solve`, `inv`, `det`, `LU`, `QR`, `SVD`), FFT, optimization, and hypothesis tests (Step 7).
- Native Parquet read/write and multi-column schema validation (Step 10).
- Expanded multi-feature classical ML, cross-validation, model serialization, and neural networks (Steps 8–9).
- Interactive HTML charts and additional plot types such as heatmaps, box plots, and multi-series lines (Step 6).
