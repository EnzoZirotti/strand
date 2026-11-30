# Strand

Strand is a small systems language. A `.strand` file is one program. A `.snb` file is a notebook: `%%` starts a code cell, and running a cell compiles every code cell above it as well.

The language guide is [docs/language.md](docs/language.md).

A data file is opened with `open_file(path)`. A full Windows path is `open_file(r'C:\Users\ada\book.xlsx')`. A column is `sheet['name']`. In the IDE and in a `.snb` notebook, a table is a scrollable sheet of cells. On the command line the same table is one `[...]` row per line.

```text
cargo build --release --manifest-path compiler/Cargo.toml --bin strand-nav
```

The navigator binary serves the IDE on `127.0.0.1`.
