# Strand Data Visualization Gallery (`examples/data_science/data_visualization`)

Generates 10 publication-grade chart types natively in Strand (zero Python, zero external libraries):
- Multi-series Line, Stacked Bar, Area, Multi-series Scatter, Histogram
- Statistical Box-and-Whisker & Gaussian KDE Violin Plots
- 2D Viridis Correlation Heatmap
- Donut Chart & OHLC Financial Candlestick Chart
- Exports SVG, real binary RGBA PNG, interactive standalone HTML (tooltips, legend filtering, wheel zoom & drag pan), and a full offline Gallery Dashboard (`gallery_dashboard.html`).

## Run
```bash
cd examples/data_science/data_visualization
strandc main.strand -o data_viz
./data_viz
```
