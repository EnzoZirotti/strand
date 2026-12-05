# Core Standard Library Toolkit

Demonstrates Strand's core language and standard library foundations compiled natively to C11 with zero external runtime dependencies.

## Features Covered

- **Multi-file modules**: `import 'helpers'` loads reusable functions from `helpers.strand` at compile time with relative resolution, diamond deduplication, and cycle detection.
- **Text concatenation & conversions**: `+` on `text`, `to_text`, `to_int`, `to_float`, `json_escape`, `json_quote`, and `.eq(...)`.
- **Dynamic `list`**: `list.new()`, `.push(...)`, `xs[i]` / `xs[-1]` indexing, `xs[i] = v`, `.join(...)`, `.sort_num()`, `.json()`, and `list.parse_json(...)`.
- **Dynamic `map`**: `map.new()`, `m['key'] = value`, `m['key']`, `.get_or(...)`, `.has(...)`, `.num(...)`, `.keys()`, `.json()`, and `map.parse_json(...)`.
- **Seeded `random`**: deterministic `xoshiro256**` PRNG via `random.seed(...)`, `random.range(...)`, `random.choice(...)`, `random.shuffle(...)`, `random.uniform(...)`, `random.normal(...)`.
- **Native `crypto`**: SHA-256, HMAC-SHA256 (hex & Base64URL), PBKDF2-HMAC-SHA256, Base64/Base64URL, URL encoding, constant-time `crypto.eq(...)`, CSPRNG hex, and UUID v4.
- **Structured `logger`**: level filtering (`debug`/`info`/`warn`/`error`), plain or JSON formatting, and file + stderr sinks.

## Run

```powershell
.\compiler\target\release\strandc.exe examples\automation\core_toolkit\main.strand -o core_toolkit.exe
.\core_toolkit.exe
```
