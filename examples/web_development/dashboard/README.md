# Strand Interactive Web Analytics Dashboard (`examples/web_development/dashboard`)

Live SQL-backed analytics dashboard served by Strand's native HTTP/1.1 web server with zero external JS CDNs or external runtime dependencies.

## Features
- **Live SQL Filtering**: Region & Category dropdown filters dynamically recompute KPIs, 4 interactive charts, and the ledger table from the native SQL database.
- **Interactive Charts**: Hover tooltips, click-to-toggle series legends, wheel zoom & drag pan, and per-chart SVG download.
- **Interactive Data Table**: Client-side live row search, click-to-sort columns, and server-side filtered CSV export (`/api/export.csv`).
- **Live Vector & Raster Chart Endpoints**: `/api/chart/revenue.svg` (`image/svg+xml`) and `/api/chart/revenue.png` (in-memory native binary `image/png`).

## Run
```bash
cd examples/web_development/dashboard
strandc main.strand -o sales_dashboard
./sales_dashboard          # open http://127.0.0.1:8083

# Automated self-test
STRAND_DASH_TEST=1 ./sales_dashboard
```
