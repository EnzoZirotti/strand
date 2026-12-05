# Strand JWT + RBAC Authentication Service (`examples/web_development/authentication`)

Complete authentication and authorization service built natively in Strand.

## Features
- **Salted PBKDF2-HMAC-SHA256 Password Hashing**: `auth.hash_password` / `auth.hash_password_iters` with OS CSPRNG salt and constant-time `auth.verify_password`.
- **HS256 JWT Tokens**: `auth.jwt_sign` (auto `iat`/`exp`) + `c.require_jwt(secret)` (constant-time HMAC verification, `alg=none` downgrade protection, expiration check).
- **Role-Based Access Control (RBAC)**: `c.require_role('admin,editor')` and `c.require_role('admin')` enforcing `403 Forbidden` for unauthorized roles.
- **OpenAPI 3.0.3 Bearer Security Scheme**: `/openapi.json` and `/docs` include `bearerAuth` security annotations.

## Run
```bash
# Start live auth server on http://127.0.0.1:8082
strandc examples/web_development/authentication/main.strand -o auth_api
./auth_api

# Run automated self-test (register, duplicate check, login, JWT, RBAC 403/200)
STRAND_AUTH_TEST=1 ./auth_api
```
