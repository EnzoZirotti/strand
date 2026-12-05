# Strand FastAPI-Style REST API (`examples/web_development/rest_api`)

A complete, zero-dependency REST API service compiled to a single native executable.

## Features
- **Declarative Schema Validation** (`c.validate(rules)`): validates types (`string`, `int`, `float`, `bool`, `email`, `uuid`, `url`, `array`, `object`), `required`/`optional`, numeric `min`/`max`, string `minlen`/`maxlen`, `enum`, and default values — returning `422 Unprocessable Entity` with structured JSON errors on invalid payloads.
- **Native SQL Database CRUD** (`server.attach_db(conn)` + `c.db()`): thread-safe parameterized SQL queries serialized directly to typed JSON (`c.json_table`, `c.json_row`).
- **Auto-Generated OpenAPI 3.0.3 & Interactive Docs**: live OpenAPI spec at `/openapi.json` and offline interactive API explorer at `/docs`.
- **Background Tasks** (`c.background(...)`): executes async jobs on worker threads without blocking HTTP responses, with status/result tracking.
- **RFC 6455 WebSockets** (`server.ws('/ws/events/:channel', ...)`): concurrent per-connection threads with channel rooms and broadcast support.

## Run
```bash
# Start live server on http://127.0.0.1:8081 (Docs at /docs)
strandc examples/web_development/rest_api/main.strand -o rest_api
./rest_api

# Run automated self-test (HTTP CRUD + Validation + OpenAPI + Background Task + WebSocket)
STRAND_API_TEST=1 ./rest_api
```
