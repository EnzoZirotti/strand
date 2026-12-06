# Strand Data Engineering — Native SQL Database & Warehouse Drivers

Strand includes a self-contained, pure-C11 relational SQL database engine (`db`) compiled directly into every Strand binary, alongside native HTTP warehouse drivers for ClickHouse and Databricks. All local database queries, transactions, bulk CSV/table loads, and HTTP warehouse calls execute natively without Python or external driver libraries.

---

## 1. Opening, Persistence, and Lifecycle (`db`)

```strand
conn = db.open('warehouse.sdb')   // persistent on-disk SDB1 binary file
mem  = db.open(':memory:')        // fast in-memory database

// ... execute DDL, DML, and queries ...

conn.close()                      // or db.close(conn) / conn.free()
```

- On-disk databases persist atomically via temp-file swap (`<path>.tmp` -> `<path>`).
- Outside an explicit transaction, every mutating statement auto-commits and flushes to disk.
- Inside `conn.begin()` ... `conn.commit()`, all mutations stay in memory until `commit()` flushes once atomically, and `conn.rollback()` restores the full pre-transaction snapshot.

---

## 2. Database API Reference

Every function can be called either on the `db` module (`db.query(conn, sql)`) or as a method on the connection (`conn.query(sql)`).

| Call / Method | Return | Description |
|---|---|---|
| `db.open(path)` | `db` | Opens or creates a persistent database file (`':memory:'` for in-memory). |
| `conn.close()` | `void` | Releases the database handle and memory. |
| `conn.exec(sql)` | `i64` | Runs one or more `;`-separated DDL/DML/TCL statements; returns affected rows (`-1` on error). |
| `conn.exec_params(sql, list)` | `i64` | Executes SQL with safely bound `?` / `$1` parameters from a `list`. |
| `conn.query(sql)` | `table` | Runs a `SELECT` query and returns a native Strand `table` with column headers. |
| `conn.query_params(sql, list)` | `table` | Parameterized `SELECT` returning a native Strand `table`. |
| `conn.query_one(sql)` | `map` | Returns the first result row as a `map` (`column -> value`), or an empty `map`. |
| `conn.query_one_params(sql, list)` | `map` | Parameterized single-row lookup returning a `map`. |
| `conn.scalar(sql)` | `text` | Returns the single value at row 0, col 0 (e.g., `SELECT COUNT(*) ...`), or `''`. |
| `conn.scalar_params(sql, list)` | `text` | Parameterized scalar lookup. |
| `conn.begin()` | `bool` | Starts an ACID transaction snapshot. |
| `conn.commit()` | `bool` | Commits the active transaction and persists atomically to disk. |
| `conn.rollback()` | `bool` | Discards uncommitted mutations and restores the snapshot. |
| `conn.tables()` | `table` | Lists all tables with columns `name,columns,rows`. |
| `conn.schema(table_name)` | `table` | Inspects columns (`column,type,nullable,primary_key,unique,default_value`). |
| `conn.load_table(name, tbl)` | `i64` | Bulk-loads a Strand `table` into SQL (auto-creates table with inferred types if missing). |
| `conn.load_csv(name, path)` | `i64` | Bulk-loads a CSV file directly into a SQL table. |
| `conn.dump_sql()` | `text` | Exports full `CREATE TABLE` + `INSERT INTO` SQL script. |
| `conn.last_error()` | `text` | Returns `''` on success or the most recent SQL error message. |
| `conn.changes()` | `i64` | Number of rows modified by the previous statement. |
| `conn.last_id()` | `i64` | Last assigned `INTEGER PRIMARY KEY` / `AUTOINCREMENT` ID. |

---

## 3. Supported SQL Dialect

- **DDL**: `CREATE TABLE [IF NOT EXISTS]` (`INTEGER`, `REAL`, `TEXT`, `PRIMARY KEY [AUTOINCREMENT]`, `NOT NULL`, `UNIQUE`, `DEFAULT`), `DROP TABLE [IF EXISTS]`, `ALTER TABLE ... ADD COLUMN / RENAME TO`, `CREATE [UNIQUE] INDEX [IF NOT EXISTS]`, `DROP INDEX [IF EXISTS]`.
- **DML**: `INSERT [OR IGNORE | OR REPLACE] INTO ... VALUES (...), (...)`, `UPDATE ... SET ... [WHERE ...]`, `DELETE FROM ... [WHERE ...]`.
- **Transactions**: `BEGIN [TRANSACTION]`, `COMMIT [TRANSACTION]`, `ROLLBACK [TRANSACTION]`.
- **Queries**:
  - `SELECT [DISTINCT] ...` (`*`, `alias.*`, expressions, aliases)
  - `FROM table [AS alias]` with chained `INNER JOIN`, `LEFT [OUTER] JOIN`, `RIGHT [OUTER] JOIN`, and `CROSS JOIN ... ON ...`
  - `WHERE`, `GROUP BY`, `HAVING`, `UNION [ALL]`, `ORDER BY ... [ASC|DESC]` (columns, expressions, aliases, ordinals), `LIMIT n [OFFSET m]`
- **Expressions & Predicates**: `+`, `-`, `*`, `/`, `%`, `||`, `=`, `!=`, `<>`, `<`, `<=`, `>`, `>=`, `AND`, `OR`, `NOT`, `IS [NOT] NULL`, `[NOT] LIKE`, `[NOT] IN (...)`, `[NOT] BETWEEN a AND b`, `CASE ... WHEN ... THEN ... [ELSE ...] END`, `CAST(x AS type)`, prepared placeholders `?` and `$1`.
- **Scalar Functions**: `LOWER`, `UPPER`, `LENGTH`, `TRIM`, `SUBSTR`/`SUBSTRING`, `REPLACE`, `ABS`, `ROUND`, `FLOOR`, `CEIL`, `COALESCE`, `IFNULL`, `NULLIF`, `TYPEOF`.
- **Aggregate Functions**: `COUNT(*)`, `COUNT(x)`, `COUNT(DISTINCT x)`, `SUM`, `AVG`, `MIN`, `MAX`, `GROUP_CONCAT`.

---

## 4. One-Shot Queries & Cloud Warehouses

All `query_*` functions run natively in C:

| Function | Execution Path |
|---|---|
| `query_sqlite(path, sql)` | Pure-C native Strand SQL engine (`strand_db_run_oneshot`) |
| `query_clickhouse(host_or_url, sql)` | Pure-C native HTTP `POST` (`FORMAT CSVWithNames` parsed directly to `table`) |
| `query_databricks('host;token;warehouse_id', sql)` | Pure-C native HTTPS `POST /api/2.0/sql/statements` (`JSON_ARRAY` parsed directly to `table`) |
| `query_postgres`, `query_mysql`, `query_duckdb`, `query_sqlserver`, `query_snowflake`, `query_bigquery`, `query_oracle` | Direct native invocation of installed database CLI (`psql`, `mysql`, `duckdb`, `sqlcmd`, `snowsql`, `bq`, `sqlplus`) |

---

## Runnable Examples

- See [`examples/data_engineering/database_etl/`](../examples/data_engineering/database_etl/README.md) for an end-to-end relational ETL warehouse pipeline built entirely on Strand's native SQL engine.
- See [`examples/data_engineering/etl_orchestrator/`](../examples/data_engineering/etl_orchestrator/README.md) and [`documentation/etl_and_automation.md`](./etl_and_automation.md) for multi-threaded DAG orchestration, schema validation, deduplication, incremental CDC, native Apache Parquet, HTML/XML scraping, CLI parsing, terminal UI, and the native test runner.
