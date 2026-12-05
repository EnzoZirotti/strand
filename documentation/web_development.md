# Strand Web Development — Native HTTP/1.1 Web Framework

Strand provides a built-in, Flask-style HTTP/1.1 web framework (`web` module, `app` server handle, and `web` request/response context) compiled directly to native C11 sockets with zero external runtime dependencies.

---

## 1. Quick Start

```strand
fn home(c: web) {
    c.html('<h1>Hello from Strand!</h1>')
}

fn greet(c: web) {
    name = c.param('name')
    shout = c.query_or('shout', '0')
    msg = 'Hello, ' + name + '!'
    if shout.eq('1') { msg = msg.upper() }
    c.text(msg)
}

fn main() -> i32 {
    server = web.app()
    server.get('/', home)
    server.get('/hello/:name', greet)
    server.listen(8080)
    server.free()
    return 0
}
```

Every route handler, middleware, and error handler has the clean signature `fn handler_name(c: web)`.

---

## 2. Application (`app`) API Reference

| Method | Return | Description |
|---|---|---|
| `web.app()` | `app` | Creates a new HTTP/1.1 web application. |
| `server.get(pattern, fn)` | `void` | Registers a `GET` (and automatic `HEAD`) route. |
| `server.post(pattern, fn)` | `void` | Registers a `POST` route. |
| `server.put(pattern, fn)` | `void` | Registers a `PUT` route. |
| `server.patch(pattern, fn)` | `void` | Registers a `PATCH` route. |
| `server.delete(pattern, fn)` | `void` | Registers a `DELETE` route. |
| `server.route(methods, pattern, fn)` | `void` | Registers a route for any method (`'ANY'`, `'GET,POST'`, `'OPTIONS'`, etc.). |
| `server.use(fn)` | `void` | Registers before-request middleware (short-circuits if it writes a response or calls `c.abort`). |
| `server.after(fn)` | `void` | Registers after-response middleware (headers, CORS, logging). |
| `server.on_error(status, fn)` | `void` | Registers a custom error handler (`404`, `405`, `403`, `500`, or `0` for fallback). |
| `server.static_dir(prefix, dir)` | `void` | Mounts a static file directory with automatic MIME types and path-traversal protection. |
| `server.templates(dir)` | `void` | Sets the template base directory (default `'templates'`). |
| `server.secret(key)` | `void` | Sets the HMAC-SHA256 signing key for tamper-proof session cookies. |
| `server.set(key, val)` / `server.config(key)` | `void` / `text` | Stores app-wide config (such as a database path) readable from any handler via `c.config(key)`. |
| `server.listen(port)` | `i64` | Starts blocking HTTP/1.1 server on `127.0.0.1:port`. |
| `server.listen_host(host, port)` | `i64` | Starts blocking HTTP/1.1 server on `host:port` (e.g. `'0.0.0.0'`). |
| `server.start(port)` | `i64` | Starts HTTP/1.1 server on a background OS thread; returns actual bound port (supports `0` for ephemeral port). |
| `server.port()` | `i64` | Returns the bound port. |
| `server.stop()` | `void` | Gracefully stops the server and joins the background thread. |
| `server.dispatch(method, target, headers, body)` | `map` | In-process test client returning a `map` (`status`, `content_type`, `body`, `headers`, `set_cookie`). |
| `server.free()` | `void` | Stops the server if active and releases all resources. |

### Route Patterns

- Exact segments: `/about`, `/api/v1/health`
- Named parameters (Express/FastAPI style): `/users/:id/posts/:slug`
- Named parameters (Flask style): `/users/<id>` or `/users/<int:id>`
- Catch-all wildcard: `/files/*filepath`

---

## 3. Request & Response Context (`web`) API Reference

### Reading the Request

| Method | Return | Description |
|---|---|---|
| `c.method()`, `c.path()`, `c.raw_query()`, `c.body()`, `c.remote()` | `text` | Core HTTP request fields. |
| `c.param(name)` | `text` | URL-decoded path parameter (`:name` / `<name>`). |
| `c.query(name)` / `c.query_or(name, fallback)` | `text` | URL-decoded query string parameter. |
| `c.header(name)` | `text` | Case-insensitive request header lookup. |
| `c.form(name)` | `text` | Parsed field from `application/x-www-form-urlencoded` or `multipart/form-data`. |
| `c.json_body()` / `c.json_list()` | `map` / `list` | Parses JSON object or array request body. |
| `c.cookie(name)` | `text` | Reads a cookie from the `Cookie` request header. |
| `c.session_get(key)` | `text` | Reads a verified value from the HMAC-SHA256 signed `strand_session` cookie. |
| `c.local_set(k, v)` / `c.local_get(k)` | `void` / `text` | Per-request storage for passing middleware data to route handlers. |
| `c.config(key)` | `text` | Reads app-level config stored via `server.set(key, val)`. |

### Writing the Response

| Method | Return | Description |
|---|---|---|
| `c.status(code)` / `c.get_status()` | `void` / `i64` | Sets or reads the HTTP response status code (default `200`). |
| `c.set_header(name, val)` | `void` | Adds or replaces a response header. |
| `c.set_cookie(name, val)` | `void` | Appends `Set-Cookie: name=val; Path=/; HttpOnly; SameSite=Lax`. |
| `c.set_cookie_opts(name, val, max_age, http_only, path)` | `void` | Appends a customized `Set-Cookie` header. |
| `c.clear_cookie(name)` | `void` | Expires a cookie (`Max-Age=0`). |
| `c.session_set(k, v)` / `c.session_del(k)` / `c.session_clear()` | `void` | Modifies the signed session and emits an updated `Set-Cookie` header automatically. |
| `c.text(body)` | `void` | Sends `text/plain; charset=utf-8`. |
| `c.html(body)` | `void` | Sends `text/html; charset=utf-8`. |
| `c.json(payload)` | `void` | Sends `application/json; charset=utf-8` from `text`, `map`, or `list`. |
| `c.send(status, content_type, body)` | `void` | Sends a response with explicit status and MIME type. |
| `c.redirect(location)` | `void` | Sends `302 Found` with `Location` header. |
| `c.send_file(path)` | `void` | Streams a file with automatic MIME detection (`404` if missing). |
| `c.render(template_name, data_map)` | `void` | Renders a template from `server.templates(...)` and sends `text/html`. |
| `c.abort(status, msg)` | `void` | Halts dispatch and invokes the matching `on_error` handler. |

---

## 4. HTML Template Engine

Templates are available via `c.render('page.html', view)` as well as standalone `web.render_string(tmpl, view)`, `web.render_file(path, view)`, and `web.html_escape(s)`:

- **Auto-escaped output**: `{{ title }}` (escapes `&`, `<`, `>`, `"`, `'`)
- **Raw HTML output**: `{{{ safe_html }}}`
- **Conditionals**: `{% if user %}...{% else %}...{% endif %}` and `{% if not user %}...{% endif %}`
- **Loops**: `{% for item in items %}{{ loop_index1 }}. {{ item }}{% endfor %}` (iterates JSON arrays `list.json()` or comma/newline-separated strings)
- **Partials**: `{% include 'header.html' %}`

---

## 5. FastAPI-Style Schema Validation & Typed JSON (`api`)

Define validation rules in a `map` using the compact rule string syntax:
`type[:required|:optional][:min=N][:max=N][:minlen=N][:maxlen=N][:enum=a|b|c][:default=VAL]`

Supported types: `string`/`str`, `int`/`integer`, `float`/`number`, `bool`/`boolean`, `email`, `uuid`, `url`, `array`/`list`, `object`/`map`.

```strand
rules = map.new()
rules['name'] = 'string:required:minlen=2:maxlen=100'
rules['category'] = 'string:optional:enum=hardware|software|books:default=hardware'
rules['price'] = 'float:required:min=0.01:max=100000'
rules['stock'] = 'int:optional:min=0:default=0'

body = c.validate(rules)
if c.is_aborted() {
    map.free(rules)
    map.free(body)
    return
}
```

- `c.validate(rules)` parses `c.json_body()`, populates any `default=...` values, and automatically responds `422 Unprocessable Entity` with `{"detail":[...]}` on invalid payloads (`c.is_aborted() == true`).
- `api.validate(data_map, rules_map) -> list`: standalone validation returning a `list` of error strings.
- `api.to_json(data_map, rules_map) -> text`: schema-typed JSON serialization (numbers/booleans/arrays/objects emitted unquoted).
- `api.schema_json(rules_map) -> text`: converts validation rules to an OpenAPI 3.0 JSON Schema object.
- `api.table_json(tbl)` / `api.row_json(tbl, idx)` and `c.json_table(tbl)` / `c.json_row(tbl, idx)`: serialize SQL query `table` results directly into typed JSON arrays or objects.
- `c.json_error(status, detail)`: responds with `{"detail":"..."}` and `application/json`.

---

## 6. Native SQL Database Integration

Attach a thread-safe Strand SQL database handle (`db.open(...)`) directly to your `app`:

```strand
conn = db.open('app.sdb')
server = web.app()
server.attach_db(conn)
```

Inside any HTTP handler (`c: web`), background task (`t: task`), or WebSocket handler (`sock: ws`), call `.db()` to run thread-safe parameterized queries:

```strand
tbl = c.db().query_params('SELECT id, name, price FROM products WHERE id = ?', params)
c.json_row(tbl, 0)
```

---

## 7. Authentication, Password Hashing, JWT & RBAC (`auth`)

| Function / Method | Return | Description |
|---|---|---|
| `auth.hash_password(pw)` / `auth.hash_password_iters(pw, iters)` | `text` | PBKDF2-HMAC-SHA256 hash with 16-byte CSPRNG salt (`pbkdf2_sha256$<iters>$<salt>$<hash>`). |
| `auth.verify_password(pw, encoded)` | `bool` | Constant-time PBKDF2 verification. |
| `auth.jwt_sign(claims_map, secret, ttl_sec)` | `text` | Signs an RFC 7519 HS256 JWT (automatically embeds `iat` and `exp`). |
| `auth.jwt_verify(token, secret)` | `map` | Verifies HS256 signature (blocks `alg=none`), `exp`, and `nbf`; sets `_valid = "1"` on success. |
| `auth.jwt_valid(token, secret)` | `bool` | Returns `true` if token signature and expiry are valid. |
| `auth.jwt_decode(token)` | `map` | Decodes JWT payload claims without verifying signature. |
| `auth.bearer_token(header)` / `c.bearer()` | `text` | Extracts Bearer token from `Authorization` header. |
| `auth.has_role(roles, req)` / `auth.has_any_role(roles, allowed)` | `bool` | Matches comma-separated or JSON-array role lists (supports `*` wildcard). |
| `c.require_jwt(secret)` | `map` | Validates Bearer JWT, populates `c.local_get('sub'/'user'/'role'/'roles')`, or aborts with `401` JSON. |
| `c.require_role(allowed_roles)` | `bool` | Enforces RBAC role membership on verified claims, or aborts with `403` JSON. |

---

## 8. OpenAPI 3.0.3 & Interactive Docs UI

```strand
server.api_info('Strand Products API', '1.0.0', 'Native CRUD REST API')
server.enable_docs('/openapi.json', '/docs')
server.doc_route('POST', '/api/products', 'Create product', 'products', true, product_rules)
```

- `GET /openapi.json` (or `server.openapi_json()`) returns a complete OpenAPI 3.0.3 document including path parameters (`:id` / `<int:id>` -> `{id}`), request schemas derived from `rules_map`, and `components.securitySchemes.bearerAuth`.
- `GET /docs` serves a self-contained, zero-CDN offline interactive API Explorer where you can enter a Bearer JWT and invoke endpoints live.

---

## 9. Background Tasks (`task`)

Offload async work from HTTP handlers without delaying responses:

```strand
fn job_report(t: task) {
    count = t.db().scalar('SELECT COUNT(*) FROM products')
    t.set_result('count=' + count + ',tag=' + t.payload())
}

fn handle_export(c: web) {
    tid = c.background('export', job_report, 'nightly')
    c.status(202)
    c.text(tid)
}
```

- `c.background(name, fn_ref, payload)` / `server.background(name, fn_ref, payload)` -> `task_id` (`text`).
- `server.task_status(task_id)` -> `'queued'`, `'running'`, or `'done'`.
- `server.task_result(task_id)` -> value set via `t.set_result(val)`.
- `server.wait_tasks()` -> blocks until all queued/running tasks complete (also drained cleanly on `server.free()`).
- Inside `fn my_job(t: task)`: `t.id()`, `t.name()`, `t.payload()`, `t.db()`, `t.config(key)`, `t.set_result(val)`.

---

## 10. Native RFC 6455 WebSockets (`ws`)

```strand
fn handle_chat(sock: ws) {
    room = sock.param('room')
    sock.join(room)
    sock.send('welcome:' + room)
    while sock.is_open() {
        msg = sock.recv()
        if !sock.is_open() { return }
        sock.broadcast(room, room + ':' + msg)
    }
}

server.ws('/ws/chat/:room', handle_chat)
```

- Server routes run concurrently in per-connection threads with automatic `PING`->`PONG`, `CLOSE` handling, masking/unmasking, and room broadcasts (`sock.join(room)`, `sock.broadcast(room, msg)`).
- Native client: `sock = ws.connect('ws://127.0.0.1:8081/ws/chat/general')` exposes the exact same `send`, `recv`, `is_open`, `close`, and `free` API.

---

## Runnable Examples

- **Flask-Style Web App**: [`examples/web_development/hello_flask/`](../examples/web_development/hello_flask/README.md) — templates, static CSS, forms, JSON, cookies, signed sessions, middleware, and 403/404 handlers.
- **FastAPI-Style REST API**: [`examples/web_development/rest_api/`](../examples/web_development/rest_api/README.md) — schema validation, SQL CRUD, OpenAPI 3.0.3 + `/docs`, background tasks, and WebSockets.
- **JWT + RBAC Auth Service**: [`examples/web_development/authentication/`](../examples/web_development/authentication/README.md) — PBKDF2 password hashing, HS256 JWTs, Bearer auth, and role-based access control.
