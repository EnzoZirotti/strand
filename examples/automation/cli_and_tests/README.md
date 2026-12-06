# CLI Flags, Terminal UI & Native Test Runner (Step 10)

Demonstrates Strand's native automation, command-line tooling, terminal formatting, and built-in test runner — compiled to a standalone native binary with zero external dependencies.

## Capabilities Demonstrated
- **CLI Parser (`cli.*`)**: long/short flags (`--verbose`, `-v`, `--no-flag`), valued options with defaults, required options, positional arguments, error diagnostics, and auto-generated `--help`.
- **Terminal Formatting (`term.*`)**: ANSI styling, color toggle, escape stripping (`term.strip`), status badges, rules, bordered boxes, aligned ASCII tables, progress bars, and key-value layouts.
- **Native Test Runner (`testing.*`)**: grouped test cases, polymorphic `assert_eq` (int/float/bool/text), `assert_near`, `assert_contains`, `assert_gt`/`assert_lt`, formatted report, and structured results `table`.

## Run

```bash
strandc examples/automation/cli_and_tests/main.strand -o cli_and_tests.exe
./cli_and_tests.exe
```
