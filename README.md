# Strand

Strand is a small systems language. A `.strand` file is one program. A `.snb` file is a notebook: `%%` starts a code cell. Running a cell includes the cells already run, and skips the ones that have not. Restart clears that session.

The language guide is [docs/language.md](docs/language.md). The gauge at the top of the navigator is that program only. 100% means every core was busy for the whole run. The Data tab says which table calls use more than one core, and how to shape an analytics or file job.

A data file is opened with `open_file(path)`. A full Windows path is `open_file(r'C:\Users\ada\book.xlsx')`. A column is `sheet['name']`. In a `.strand` file, Run shows the value named on the last line. In a `.snb` notebook, an assignment shows nothing, and a cell whose last line is `df` shows that table as a scrollable sheet. On the command line the same table is one `[...]` row per line.

```text
cargo build --release --manifest-path compiler/Cargo.toml --bin strand-nav
```

The navigator binary serves the IDE on `127.0.0.1`.
