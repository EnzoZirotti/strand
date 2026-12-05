# Native SQL Database ETL Pipeline

Demonstrates Strand's built-in pure-C11 relational SQL database engine (`db.*`) with persistent `SDB1` disk storage, zero external database installations, and zero Python dependencies.

## Features Covered

- **Schema DDL & Constraints**: `CREATE TABLE`, `PRIMARY KEY AUTOINCREMENT`, `NOT NULL`, `UNIQUE`, `DEFAULT`, `CREATE UNIQUE INDEX`.
- **Bulk CSV Ingestion**: `conn.load_csv(...)` loads `raw_customers.csv` and `raw_orders.csv` directly into typed SQL tables inside a single transaction.
- **ACID Transactions**: `conn.begin()`, `conn.commit()`, and `conn.rollback()` with snapshot restoration and atomic file persistence.
- **Prepared Parameters**: `conn.exec_params(...)` and `conn.query_one_params(...)` bind `?` placeholders safely.
- **Analytical SQL**: `INNER JOIN`, `LEFT JOIN`, `GROUP BY`, `HAVING`, `COUNT(DISTINCT ...)`, `COALESCE`, `ROUND`, `ORDER BY`, `LIMIT` returning native Strand `table` and `map` results.
- **Introspection & Backup**: `conn.tables()`, `conn.schema(...)`, `conn.dump_sql()`, plus zero-Python `query_sqlite(...)` persistence verification.

## Run

```powershell
.\compiler\target\release\strandc.exe examples\data_engineering\database_etl\main.strand -o database_etl.exe
Push-Location examples\data_engineering\database_etl
..\..\..\database_etl.exe
Pop-Location
```
