# Data Visualization & Interactive Dashboards in Strand

Strand includes a zero-dependency native C11 visualization engine (`viz` + `chart`) and interactive dashboard builder (`dash`), supporting publication-quality **SVG**, real binary RGBA **PNG**, and self-contained offline **interactive HTML** (hover tooltips, legend series filtering, mouse-wheel zoom & drag pan, sortable/searchable tables, and CSV export).

---

## 1. Supported Chart Types (`viz.chart(kind, title)`)

| Kind | Description | Primary Data Methods |
|---|---|---|
| `'line'` | Multi-series line chart with markers & legend | `labels`, `add_series`, `from_table` |
| `'bar'` | Multi-series grouped bar chart | `labels`, `add_series`, `from_table` |
| `'stacked_bar'` | Multi-series stacked bar chart | `labels`, `add_series`, `from_table` |
| `'area'` | Multi-series translucent area chart | `labels`, `add_series`, `from_table` |
| `'scatter'` | Multi-series X/Y scatter plot | `add_xy`, `from_table` |
| `'hist'` | Frequency histogram with auto or custom `bins(n)` | `add_series`, `from_table` |
| `'box'` | Box-and-whisker plot (Q1, median, Q3, 1.5×IQR whiskers, outliers) | `add_group`, `from_table_groups` |
| `'violin'` | Gaussian KDE mirrored density curves + embedded IQR box | `add_group`, `from_table_groups` |
| `'heatmap'` | 2D matrix heatmap with colorbar (`viridis`, `plasma`, `coolwarm`) | `col_labels` + `add_row_data`, `from_table_matrix` |
| `'pie'` / `'donut'` | Proportional wedge charts with percentage legend | `labels` + `add_series`, `from_table` |
| `'candlestick'` | Financial OHLC wicks & bullish/bearish bodies | `add_ohlc`, `from_table_ohlc` |

---

## 2. Chart (`chart`) API Reference

```strand
ch = viz.chart('line', 'Quarterly Revenue ($K)')
ch.size(840, 440)
ch.theme('dark')              // 'light' (default) or 'dark'
ch.axis('Quarter', 'USD ($K)')
ch.labels('Q1,Q2,Q3,Q4')
ch.add_series('North', '120,148,165,198')
ch.add_series('West',  '88,106,138,174')

ch.save_svg('revenue.svg')    // crisp vector SVG
ch.save_png('revenue.png')    // native binary RGBA PNG
ch.save_html('revenue.html')  // interactive HTML (tooltips, zoom/pan, legend filter)
ch.free()
```

### Configuration & Data Loading
- `ch.size(width, height)` — sets output dimensions in pixels (default `800×440`).
- `ch.axis(x_label, y_label)` — sets X and Y axis titles.
- `ch.theme('light' | 'dark')` — switches chart theme.
- `ch.palette('viridis' | 'plasma' | 'coolwarm')` — selects heatmap color map.
- `ch.bins(n)` — sets histogram bin count.
- `ch.labels(csv)` / `ch.col_labels(csv)` — sets X category or heatmap column labels.
- `ch.add_series(name, values_csv)` / `ch.add_group(name, values_csv)` / `ch.add_row_data(label, values_csv)` — appends a named numeric series, distribution group, or matrix row.
- `ch.add_xy(name, xs_csv, ys_csv)` — appends a scatter series.
- `ch.add_ohlc(label, open, high, low, close)` — appends a candlestick bar.
- `ch.from_table(tbl, x_col, y_cols_csv)` — loads X labels and 1..N series from a `table`.
- `ch.from_table_groups(tbl, group_col, val_col)` — groups numeric column by category for `box` / `violin`.
- `ch.from_table_matrix(tbl, row_col, val_cols_csv)` — loads a 2D matrix from a `table` for `heatmap`.
- `ch.from_table_ohlc(tbl, date_col, o_col, h_col, l_col, c_col)` — loads OHLC bars from a `table`.

### Rendering & Export
- `ch.svg() -> text` / `ch.save_svg(path) -> bool`
- `ch.html() -> text` / `ch.embed_html() -> text` / `ch.save_html(path) -> bool`
- `ch.save_png(path) -> bool` — pure-C11 rasterized RGBA PNG (valid `IHDR` + `IDAT` + `IEND`).
- `c.send_chart_png(ch)` — streams an in-memory PNG directly over HTTP/1.1 (`image/png`) from any `web` handler.

---

## 3. Interactive Dashboard Builder (`dash`)

```strand
board = dash.new('Executive Sales Dashboard')
board.theme('dark')
board.subtitle('Live SQL-filtered KPIs and interactive charts')
board.export_url('/api/export.csv')
board.filter_select('region', 'Region', 'All,North,South,East,West', selected_region)
board.kpi('Total Revenue', '$428,400', '+18.4% YoY', 'up')
board.add_chart(rev_chart, 1)
board.add_chart(donut_chart, 1)
board.add_table('Orders Ledger', orders_tbl, '/api/export.csv')
board.save_html('dashboard.html') // or c.html(board.html()) inside web.app()
board.free()
```

### Dashboard Methods
- `dash.new(title) -> dash`
- `d.subtitle(text)`, `d.theme('light' | 'dark')`, `d.export_url(url)`
- `d.kpi(label, value, delta, trend)` (`trend`: `'up'`, `'down'`, or `'flat'`)
- `d.filter_select(name, label, options_csv, selected)`
- `d.filter_range(name, label, min_v, max_v, current_v)`
- `d.filter_search(name, label, placeholder)`
- `d.add_chart(ch, span_cols)` (`1` = half-width, `2` = full-width)
- `d.add_table(title, tbl, export_url)` — sortable, searchable table with client-side or server-backed CSV download
- `d.add_note(title, body)` — insight callout card
- `d.html() -> text`, `d.save_html(path) -> bool`, `d.free()`

---

## Runnable Examples

- **Data Visualization Gallery**: [`examples/data_science/data_visualization/`](../examples/data_science/data_visualization/README.md) — generates all 10 chart types in SVG, PNG, and interactive HTML plus an offline gallery dashboard.
- **Interactive Web Analytics Dashboard (Example 6)**: [`examples/web_development/dashboard/`](../examples/web_development/dashboard/README.md) — live SQL-backed dashboard with dynamic filters, KPIs, 4 interactive charts, sortable table, CSV export, and live SVG/PNG endpoints.
