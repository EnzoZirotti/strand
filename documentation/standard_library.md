# Strand Standard Library — Core Foundations

Strand compiles directly to native binaries through C11 and CUDA with a self-contained C runtime. This guide covers the core language modules and runtime collections added in Step 2: multi-file imports, text utilities, dynamic `list` and `map` collections, deterministic `random`, native `crypto`, and structured `logger`.

---

## 1. Multi-File Imports

Split reusable types and functions across `.strand` files with top-level `import` declarations:

```strand
import 'helpers'
import 'lib/auth.strand'
```

- Paths resolve relative to the importing file's directory (`.strand` is appended automatically if omitted).
- Imported files are deduplicated by canonical path (diamond imports load once).
- Circular imports are reported at compile time.
- Imported modules define helper functions, structs, enums, and constants; entry files contain top-level script statements (or `def main() -> i32`).

---

## 2. Text Concatenation, Conversions & JSON Escaping

| Operation | Description |
|---|---|
| `a + b` | Concatenates two `text` values into a new `text` value. |
| `a.eq(b)` / `text_eq(a, b)` | Compares two `text` values by content (`bool`). |
| `to_text(x)` | Converts `text`, integer, float, or `bool` (`'true'`/`'false'`) to `text`. |
| `to_int(s)` | Parses `text` as `i64` (`0` on empty/non-numeric input). |
| `to_float(s)` | Parses `text` as `f64` (`0.0` on empty/non-numeric input). |
| `json_escape(s)` | Escapes control characters, quotes, and backslashes for JSON strings. |
| `json_quote(s)` | Wraps `json_escape(s)` in double quotes (`"..."`). |
| `format(tmpl, ...)` | Formats `{}` placeholders; supports integers, floats, `text`, `bool`, `list`, and `map`. |

---

## 3. Dynamic `list`

`list` is a dynamic, ordered collection of string-backed elements with numeric helpers and JSON serialization.

```strand
xs = list.new()
xs.push('alpha')
xs.push(42)
xs[0] = 'beta'
last = xs[-1]          // negative index counts from the end
joined = xs.join(', ')
raw = xs.json()        // ["beta","42"]
copy = list.parse_json(raw)
list.free(xs)
list.free(copy)
```

### API Reference

| Call / Method | Return | Description |
|---|---|---|
| `list.new()` | `list` | Creates an empty list. |
| `list.parse_json(text)` | `list` | Parses a JSON array into a list (scalars and nested values serialized cleanly). |
| `xs.push(v)` / `list.push(xs, v)` | `void` | Appends `text`, integer, float, or `bool`. |
| `xs.pop()` / `list.pop(xs)` | `text` | Removes and returns the last element (`""` if empty). |
| `xs[i]` / `xs.get(i)` | `text` | Returns element at `i` (supports negative indexing; `""` out of range). |
| `xs.num(i)` / `list.num(xs, i)` | `f64` | Parses element at `i` as `f64`. |
| `xs[i] = v` / `xs.set(i, v)` | `void` | Replaces element at `i` with `text`, integer, float, or `bool`. |
| `xs.del(i)` / `list.del(xs, i)` | `bool` | Removes element at `i`; returns `true` if removed. |
| `xs.len()` / `list.len(xs)` | `i64` | Number of elements. |
| `xs.find(v)` / `list.find(xs, v)` | `i64` | First index equal to `v`, or `-1`. |
| `xs.has(v)` / `list.has(xs, v)` | `bool` | `true` if `v` appears in the list. |
| `xs.join(sep)` | `text` | Joins elements with `sep`. |
| `xs.sort()` / `xs.sort_num()` | `void` | In-place lexicographic or numeric sort. |
| `xs.reverse()` | `void` | Reverses elements in place. |
| `xs.slice(start, count)` | `list` | Returns a new list with up to `count` items starting at `start`. |
| `xs.clear()` | `void` | Empties the list. |
| `xs.json()` | `text` | Serializes to a JSON array string. |
| `print(xs)` | `void` | Prints the JSON representation. |
| `xs.free()` / `list.free(xs)` | `void` | Releases memory. |

---

## 4. Dynamic `map`

`map` is an insertion-ordered string-keyed hash table with O(1) average lookup and JSON serialization.

```strand
cfg = map.new()
cfg['host'] = '127.0.0.1'
cfg['port'] = 8080
cfg['tls'] = True
port = cfg.num('port')
region = cfg.get_or('region', 'us-west-2')
raw = cfg.json()
parsed = map.parse_json(raw)
map.free(cfg)
map.free(parsed)
```

### API Reference

| Call / Method | Return | Description |
|---|---|---|
| `map.new()` | `map` | Creates an empty map. |
| `map.parse_json(text)` | `map` | Parses a JSON object into a map. |
| `m[k] = v` / `m.set(k, v)` | `void` | Sets key `k` to `text`, integer, float, or `bool`. |
| `m[k]` / `m.get(k)` | `text` | Value for key `k`, or `""` if missing. |
| `m.get_or(k, fallback)` | `text` | Value for key `k`, or `fallback` if missing. |
| `m.num(k)` | `f64` | Value for key `k` parsed as `f64`. |
| `m.has(k)` | `bool` | `true` if key `k` exists. |
| `m.del(k)` | `bool` | Deletes key `k`; returns `true` if it existed. |
| `m.len()` / `map.len(m)` | `i64` | Number of active entries. |
| `m.keys()` / `m.values()` | `list` | Returns a new `list` of keys or values in insertion order. |
| `m.clear()` | `void` | Removes all entries. |
| `m.json()` | `text` | Serializes to a JSON object string. |
| `print(m)` | `void` | Prints the JSON representation. |
| `m.free()` / `map.free(m)` | `void` | Releases memory. |

---

## 5. Random Numbers & Sampling (`random`)

Backed by `xoshiro256**` seeded through `splitmix64` (automatically initialized from the OS cryptographic RNG on first use, or pinned with `random.seed`).

| Call | Return | Description |
|---|---|---|
| `random.seed(n)` | `void` | Sets a deterministic seed (`i64`). |
| `random.float()` | `f64` | Uniform float in `[0.0, 1.0)`. |
| `random.range(lo, hi)` | `i64` | Uniform integer in `[lo, hi)` (returns `lo` if `hi <= lo`). |
| `random.uniform(lo, hi)` | `f64` | Uniform float in `[lo, hi)`. |
| `random.normal(mean, std)` | `f64` | Gaussian sample via Box–Muller transform. |
| `random.shuffle(xs)` | `void` | Fisher–Yates in-place shuffle of a `list`. |
| `random.choice(xs)` | `text` | Uniformly chosen element from a `list` (`""` if empty). |

---

## 6. Cryptography & Encoding (`crypto`)

Pure C11 implementations of standard primitives plus OS CSPRNG (`BCryptGenRandom` on Windows, `/dev/urandom` on POSIX).

| Call | Return | Description |
|---|---|---|
| `crypto.sha256(text)` | `text` | Lowercase hex SHA-256 digest (FIPS 180-4). |
| `crypto.hmac_sha256(key, msg)` | `text` | Lowercase hex HMAC-SHA256 (RFC 2104). |
| `crypto.hmac_sha256_b64url(key, msg)` | `text` | Paddingless Base64URL HMAC-SHA256 (ideal for HS256 JWTs). |
| `crypto.pbkdf2(password, salt, iterations)` | `text` | 32-byte hex key via PBKDF2-HMAC-SHA256 (RFC 2898). |
| `crypto.eq(a, b)` | `bool` | Constant-time equality comparison for secrets/signatures. |
| `crypto.base64_encode(text)` (`b64_encode`) | `text` | Standard Base64 encoding (RFC 4648). |
| `crypto.base64_decode(text)` (`b64_decode`) | `text` | Decodes standard or URL-safe Base64. |
| `crypto.base64url_encode(text)` (`b64url_encode`) | `text` | URL-safe Base64 without `=` padding. |
| `crypto.base64url_decode(text)` (`b64url_decode`) | `text` | Decodes URL-safe Base64. |
| `crypto.url_encode(text)` | `text` | Percent-encodes reserved bytes (`%XX`). |
| `crypto.url_decode(text)` | `text` | Decodes `%XX` escapes and `+` spaces. |
| `crypto.random_hex(nbytes)` | `text` | Cryptographically secure random bytes as lowercase hex (`2 * nbytes` chars). |
| `crypto.uuid()` | `text` | Random RFC 4122 UUID v4 (`xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx`). |

---

## 7. Structured Logging (`logger`)

Named `logger` so it coexists cleanly with mathematical `log(x)`. Writes timestamped entries to `stderr` and optionally appends to a log file.

```strand
logger.level('info')        // 'debug', 'info', 'warn', or 'error'
logger.json(True)           // JSON lines or human-readable [timestamp] LEVEL msg
logger.file('service.log')  // pass '' to stop writing to a file
logger.debug('skipped at info level')
logger.info('server ready')
logger.warn('retrying connection')
logger.error('request timed out')
```

---

## Runnable Example

See [`examples/automation/core_toolkit/`](../examples/automation/core_toolkit/README.md) for a multi-file project exercising imports, collections, JSON round-trips, deterministic sampling, HMAC-signed tokens, and structured JSON logging.
