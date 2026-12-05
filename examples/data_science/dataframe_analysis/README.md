# DataFrame Analysis in Strand

This project demonstrates Strand's native C `table` engine on a realistic multi-table order dataset.

## Capabilities Demonstrated

- CSV ingestion (`open_file`)
- Schema and missing-value profiling (`profile`)
- String normalization and missing-value cleanup (`trim_col`, `lower_col`, `drop_na`)
- Calculated columns, date conversion, window functions, and rankings (`calc`, `round_col`, `date_col`, `cumsum`, `rolling_mean`, `zscore`, `rank`)
- Relational joins (`left_join`, `anti_join`)
- Numeric filtering and IQR outlier detection (`select_num`, `outliers`)
- Grouping, pivoting, descriptive statistics, and in-memory queries (`group_sum`, `group_mean`, `pivot`, `query`, `describe`, `corr_matrix`)
- CSV export (`write_csv`) and native binary columnar persistence (`write_cols`, `read_cols`)

## Build and Run

From the repository root:

```powershell
.\compiler\target\release\strandc.exe "examples\data_science\dataframe_analysis\main.strand" -o "examples\data_science\dataframe_analysis\main.exe" --cpu
Push-Location "examples\data_science\dataframe_analysis"
.\main.exe
Pop-Location
```

## Outputs Written

- `orders_clean.csv`: Joined, cleaned order dataset with derived metrics.
- `orders_clean.scol`: Native columnar file reloaded at the end of the run to verify round-trip sums.
