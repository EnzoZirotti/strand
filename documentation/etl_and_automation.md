# Strand ETL Orchestration, Native Parquet, DOM Scraping & Automation

Strand provides a full pure-C11 data engineering and automation stack with zero Python or third-party dependencies.

## 1. Schema Validation, Profiling & Deduplication (`etl.*`)

Define validation rules in a standard Strand `map` mapping column names to pipe-delimited (`|`) predicates:

| Predicate | Meaning |
| --- | --- |
| `required` / `not_null` | Non-empty (not blank, `null`, `NULL`, `NA`, `NaN`) |
| `int` | Strict signed 64-bit integer |
| `float` / `number` | Strict finite floating-point number |
| `bool` | `true`, `false`, `1`, `0`, `yes`, `no` |
| `email` | Basic RFC-style email format check |
| `min:<v>`, `max:<v>` | Numeric bounds |
| `min_len:<n>`, `max_len:<n>` | String length bounds |
| `in:a,b,c` | Enumerated allowed set |
| `unique` | Column values must be unique across rows |
| `starts:<p>`, `ends:<s>`, `contains:<sub>` | Substring checks |
| `regex:<pat>` | Pure-C11 regex (`^`, `$`, `.`, `*`, `+`, `?`, `[a-z]`, `\d`, `\w`, `\s`, `{n,m}`) |

```strand
rules = map.new()
rules.set("id", "required|int|min:1|unique")
rules.set("email", "required|email")
rules.set("amount", "required|float|min:0")

errors = etl.validate(raw, rules)     // table(row, column, value, rule, message)
clean  = etl.valid_rows(raw, rules)   // passing rows
bad    = etl.invalid_rows(raw, rules) // failing rows + _error column
prof   = etl.profile(clean)           // nulls, distinct, inferred_type, min/max/mean
dedup  = etl.dedup(clean, "id")       // keep first (or etl.dedup_keep(t, "id", "last"))
dups   = etl.duplicates(clean, "id")  // duplicate audit rows
```

## 2. Incremental CDC & Watermarks (`etl.*`)

```strand
delta = etl.cdc(old_tbl, new_tbl, "id")         // _cdc_op (INSERT/UPDATE/DELETE), _cdc_changed, ...
next  = etl.apply_cdc(old_tbl, delta, "id")     // materialize updated snapshot

etl.watermark_set("state.json", "orders", "2026-12-01")
wm   = etl.watermark_get("state.json", "orders")
incr = etl.filter_since(new_tbl, "updated_at", wm)
```

## 3. Native Apache Parquet (`parquet.*` / `etl.*_parquet`)

Strand implements the binary Apache Parquet v1 format (`PAR1` magic, Thrift Compact Protocol `FileMetaData` & `PageHeader`, PLAIN & RLE/bit-packed levels, dictionary decoding) in pure C11:

```strand
parquet.write(tbl, "orders.parquet")
loaded = parquet.read("orders.parquet")
schema = parquet.schema("orders.parquet")
info   = parquet.info("orders.parquet")
```

## 4. XML & HTML5 DOM + CSS Selector Engine (`xml.*`, `html.*`)

```strand
doc = html.parse(src) // or html.open(path), xml.parse(src), xml.open(path)
titles = doc.select("article.card > h2.title")
first  = doc.select_one("#hero h1")
hrefs  = doc.select_attr("a[href^=https]", "href")
tbl    = doc.table("table.metrics")

fields = map.new()
fields.set("sku", "@data-sku")
fields.set("name", "h2.title")
fields.set("link", "a@href")
records = doc.extract("article.card", fields)
```

## 5. Multi-Threaded DAG Pipeline Runner (`dag.*`)

Task handlers take `d: dag` and return `bool` (`true` = success, `false` = trigger retry):

```strand
fn step_a(d: dag) -> bool {
    d.set("status", "ready")
    return true
}

pipe = dag.new("daily_etl")
pipe.retry_delay(10)
pipe.task("a", step_a, "", 2)
ok = pipe.run(4)      // 4 OS worker threads
rep = pipe.report()   // table(task, status, attempts, duration_ms, deps, worker)
```

## 6. CLI Parser (`cli.*`), Terminal UI (`term.*`) & Test Runner (`testing.*`)

```strand
app = cli.new("tool", "My CLI")
app.flag("verbose", "v", "Verbose output")
app.option("workers", "w", "4", "Worker threads")
app.required("target", "t", "Target path")
app.parse_argv() // or app.parse(list), app.parse_str("...")

print(term.box("Status", term.table(rep), 72))
print(term.progress(75, 100, 30, "Loading"))

suite = testing.new("Unit Tests")
suite.case("Arithmetic")
suite.assert_eq(2 + 2, 4, "addition works")
suite.assert_near(3.14159, 3.1416, 1e-3, "pi approx")
print(suite.report())
```
