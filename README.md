# Strand

Strand is a small systems language. A `.strand` file is one program. A `.snb` file is a notebook: `%%` starts a code cell, and running a cell compiles every code cell above it as well.

The language guide is [docs/language.md](docs/language.md).

```text
cargo build --release --manifest-path compiler/Cargo.toml --bin strand-nav
```

The navigator binary serves the IDE on `127.0.0.1`.
