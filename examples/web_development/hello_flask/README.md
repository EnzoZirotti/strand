# Hello Flask — Strand Native HTTP/1.1 Web Application

A complete Flask-equivalent web application compiled to a standalone native binary using Strand's pure-C11 `web` framework (zero Python, zero external web frameworks).

## Features Covered

- Persistent HTTP/1.1 TCP server (`server.listen(8080)` / `server.start(0)`).
- Route matching with path parameters (`/hello/:name`, `/api/items/:id`) and query strings (`?shout=1`).
- Full HTTP methods: `GET`, `POST`, `PUT`, `PATCH`, `DELETE`, automatic `HEAD`, and `405 Method Not Allowed`.
- URL-encoded & multipart form parsing (`c.form(...)`), JSON body parsing (`c.json_body()`), and JSON responses (`c.json(...)`).
- Cookies (`c.cookie`, `c.set_cookie`) and HMAC-SHA256 signed tamper-proof sessions (`c.session_get`, `c.session_set`, `c.session_clear`).
- Before/after middleware (`server.use`, `server.after`), custom error handlers (`server.on_error(404, ...)`, `c.abort(403, ...)`).
- Static file serving (`server.static_dir('/static', 'static')`) and HTML templates (`templates/*.html` with `{{ var }}`, `{% if %}`, `{% for %}`, `{% include %}`).

## Run

```powershell
.\compiler\target\release\strandc.exe examples\web_development\hello_flask\main.strand -o hello_flask.exe
Push-Location examples\web_development\hello_flask
..\..\..\hello_flask.exe
```

Open `http://127.0.0.1:8080/` in a browser, or run the built-in self-test:

```powershell
$env:STRAND_WEB_TEST = "1"
..\..\..\hello_flask.exe
Remove-Item Env:STRAND_WEB_TEST
```
