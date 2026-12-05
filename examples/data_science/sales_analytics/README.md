# Sales Analytics Application in Strand

An end-to-end data analytics application written completely in Strand using the native table, statistics, linear regression, and SVG chart runtime.

## What It Does

1. Loads `sales.csv` and `regions.csv`.
2. Cleans region and category text (`trim_col`, `lower_col`) and removes rows with missing unit counts (`drop_na`).
3. Computes `revenue`, `return_loss`, `net_revenue`, `day_num`, 4-row rolling average (`ma4_net`), and revenue rank (`rev_rank`).
4. Joins regional totals with `regions.csv` targets to compute variance (`vs_target`) and builds a `region x category` pivot table.
5. Calculates Pearson correlation, ordinary least squares regression (`linreg`), predicted revenue (`predict`), and error metrics (`errors`).
6. Generates three SVG charts (`revenue_by_region.svg`, `ad_spend_fit.svg`, `net_revenue_hist.svg`), exports `report_clean.csv` and `report_by_region.csv`, and writes a self-contained `sales_report.html`.

## Build and Run

From the repository root:

```powershell
.\compiler\target\release\strandc.exe "examples\data_science\sales_analytics\main.strand" -o "examples\data_science\sales_analytics\main.exe" --cpu
Push-Location "examples\data_science\sales_analytics"
.\main.exe
Pop-Location
```

Open `sales_report.html` in a browser to view the KPIs, regional table, and embedded SVG charts.
