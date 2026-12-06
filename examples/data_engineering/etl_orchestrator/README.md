# ETL Orchestrator (Step 10 — Example 4)

A complete pure-C11 data engineering pipeline orchestrator built natively in Strand with zero Python or third-party dependencies.

## Pipeline DAG

```text
  ingest_orders ────────► incremental_cdc ──────┐
  ingest_html_catalog (retries=2) ──────────────┼──► load_warehouse
  ingest_xml_suppliers ─────────────────────────┘
```

## Capabilities Demonstrated
- **Multi-Threaded DAG Runner (`dag.*`)**: topological sort, cycle detection, 4 parallel worker threads, retry backoff (`ingest_html_catalog` simulates a transient failure on attempt 1 and succeeds on attempt 2), thread-safe shared context, and execution timing report.
- **Schema Validation & Profiling (`etl.*`)**: pipe-delimited rules (`required`, `int`, `float`, `email`, `min`, `max`, `in`, `regex`), valid/invalid quarantine splitting, and column profiling.
- **Deduplication & Incremental CDC (`etl.dedup`, `etl.cdc`, `etl.apply_cdc`, `etl.watermark_*`)**: key-based dedup, snapshot change detection (`INSERT`, `UPDATE`, `DELETE` + changed column tracking), state materialization, and JSON watermark persistence.
- **Native Apache Parquet (`parquet.*`)**: real binary Parquet v1 (`PAR1` + Thrift Compact metadata) writer, reader, schema table, and metadata inspector.
- **HTML5 & XML Scraping (`html.*`, `xml.*`)**: CSS selector extraction (`section#catalog > article.card`, `a@href`, `@data-sku`).
- **Native SQL Warehouse (`db.*`)** and **Terminal Tables (`term.*`)**.

## Run

```bash
strandc examples/data_engineering/etl_orchestrator/main.strand -o etl_orchestrator.exe
./etl_orchestrator.exe
```
