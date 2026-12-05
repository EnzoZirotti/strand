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

## Runnable Example

See [`examples/web_development/hello_flask/`](../examples/web_development/hello_flask/README.md) for a full Flask-style application with templates, static CSS, forms, JSON API routes, cookies, signed sessions, middleware, and custom 403/404 pages.
