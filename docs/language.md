# Strand

Strand is a small general-purpose systems language. It is ahead-of-time compiled to C and then to a native binary, so optimized programs run at C speed. There is no bytecode virtual machine.

A Strand program can use the same tools C uses for systems work: functions, integers and floats, raw pointers, a heap, and files. Threads are explicit (`spawn` / `join`) or implicit (`parallel for`). A `parallel for` uses the CPU cores and the GPU at the same time when `nvcc` is installed. You do not write a special function and you do not choose a device.

`nvcc` is optional. When it is missing, or when the compiler is invoked with `--cpu`, `parallel for` runs on the thread pool. The CUDA source is still emitted when a loop can run on the GPU.

The first versions cover this systems subset. They are not a finished C substitute: there are no structs, unions, or inline assembly yet. `extern` calls C directly when a library is needed before the language grows.

## Build

The compiler is a Rust crate in `compiler/`. The runtime is `runtime/strand_rt.c`.

```text
cargo build --release --manifest-path compiler/Cargo.toml
strandc program.strand -o program.exe
```

`strandc` probes `gcc`, then `clang`, and keeps the first compiler that can actually link a C program. It compiles the generated C and the runtime with `-std=c11 -O3 -fwrapv`.

```text
strandc program.strand --check     typecheck only
strandc program.strand --emit-c out.c
strandc program.strand --cpu       run parallel loops on the CPU only
```

Generated C is kept next to the output binary (the `.exe` suffix is replaced with `.c`). A sibling `.cu` file is written when a `parallel for` can run on the GPU, or when the program has a `gpu` function.

## Navigator and IDE

`strand-nav` is the desktop home for Strand, in the role Anaconda Navigator plays for conda: projects, the editor, the language guide, and the toolchain in one local app.

```text
cargo build --release --manifest-path compiler/Cargo.toml --bin strand-nav
compiler/target/release/strand-nav.exe
```

It serves a page on `127.0.0.1` and opens a browser. Projects are folders under `.strand/projects` in the home directory. A project holds `.strand` programs and other source files. There is no import system yet.

Clicking a file loads its text and does not run it. Check typechecks a `.strand` buffer. Emit C writes the generated C and CUDA without linking. Build links a native binary. Run builds and executes a `.strand` program, or executes the other source file that is open, with no extra arguments. Check, Emit C, and Build leave that other file alone. A generated `.c` or `.cu` beside a `.strand` program stays out of the file list, and so do CSV, xlsx, and images. A new name with no dot becomes `.strand`. Stdout is the output panel. `print` is what writes a value there. The same five actions exist on the command line through `strandc`.

A `.snb` file is a Strand notebook, not a `.strand` program. A line that is `%%` starts a code cell, and `%% md` starts a note. Running a cell compiles every code cell from the top through that cell, so later cells see the earlier ones, and the output stays under the cell. While that cell runs, a spinner sits to the left of its cell number. The toolbar Run button runs every code cell. `examples/notes.snb` is one notebook.

## Program shape

A source file is the program. Write calls and variables directly. `def` adds a function, and `extern` declares a C function. There are no headers and no preprocessor. Names defined later in the file are visible. Spaces, tabs, and line breaks are the same: they never end a statement, and they can appear around any token. A semicolon is an optional separator. `//` line comments and `/* */` block comments are whitespace.

```strand
print(42)
```

Those statements are `main`. It takes no parameters and returns `i32`. The runtime prelude is always in scope. Nothing is imported. A `main` that does not return on some path returns `0`.

A colon introduces the next statement. Several statements on that colon are separated with `;`, or written on their own lines and closed with `end`. `end` closes that `if`, `while`, `for`, `def`, or `overlap`. A colon inside it still takes one statement. Indentation does not. `{ }` still works, and so do `fn`, `:=`, `&&`, `||`, `!`, `true`, `false`, and `null`.

```strand
def add(a: int, b: int) -> int:
  return a + b

n = add(20, 22)
if n == 42: print(n)
else: print(0)

total = 0
i = 0
while i < 3:
  total += i
  i += 1
end
print(total)
```

`name = value` declares a name the first time it is written and assigns it after that. You can also write the type yourself: `n: int = 1`, `note: text = 'hello'`, `sheet: table = open_file('scores.csv')`. `:=` still declares a new name even when an outer one exists. A function with no parameters may omit `()`. A return type may be written after the parameters, with or without `->`. Omitting it means `void`, except for `main`, which means `i32`.

Parameters are mutable locals. Pointer parameters are compiled as `restrict`: the compiler assumes they do not alias each other for the duration of the call. Breaking that assumption is undefined, as it is in C code that uses `restrict`.

## Types

| Type | Meaning |
| --- | --- |
| `int` | A whole number: a count, a size, an index, or a file handle. |
| `float` | A fractional number. |
| `byte` | One byte, from -128 to 127. |
| `text` | A string. `'hello'` is `text`. A zero byte ends it. |
| `table` | A grid from `open_csv`, `open_tsv`, `open_json`, `open_ini`, `open_xlsx`, `open_file` on one of those types, or a `query_` call. |
| `bool` | `true` or `false`. Conditions must be `bool`. Integers are not truthy. |
| `*T` | Pointer to `T`. `*void` is an untyped pointer. `*int` is a pointer to whole numbers. |
| `void` | Return type only, written by omitting `->`. |
| `i32` `f32` | The smaller integer and the smaller float. GPU buffers use `f32`. |

The older names still work and mean the same thing: `i64` is `int`, `i8` is `byte`, `f64` is `float`, `*i8` is `text`, and `csv` is `table`. Arithmetic wraps (the C backend is compiled with `-fwrapv`).

`sizeof(T)` is an `int` byte count. `sizeof(*int)` is the pointer size.

Integer literals may contain `_` separators (`1_000_000`) and may be written in hex (`0xFF`) or binary (`0b1010`). A literal takes the type expected by its context. With no context it is `int`, or `float` if it contains a decimal point or exponent. An integer literal may initialize a float. A float literal does not become an integer without `as`.

```strand
n: int = 1_000
note: text = 'hello'
x: float = 0
y = n as i32
```

`as` converts among integer types, among float types, and between integers and floats (truncating toward zero, like a C cast). It also converts pointers to pointers, pointers to `int`, and `int` to pointers.

`null` is a pointer literal. It takes the pointer type expected by the context.

## Expressions and statements

Operators, tightest first: `as`, unary `not` `-` `*` `&`, `* / %`, `+ -`, comparisons, `== !=` `is` `is not`, `and`, `or`. `and` and `or` short-circuit and require `bool`. `not`, `and`, and `or` are the same operators as `!`, `&&`, and `||`. `%` is integer-only. Division by zero is undefined, as in C.

`p + n` and `p - n` move a typed pointer by `n` elements. `p - q` for two pointers of the same type is an `int` element distance. `p[i]` is the element `i` and may be assigned. The index may be any integer type and is converted to `int`.

`value.name` and `value.name(more)` call `name` with `value` as the first argument. `n.print` and `n.print()` are both `print(n)`. `fd.read(buf, n)` is `read(fd, buf, n)`. `"out.txt".open("w")` is `open("out.txt", "w")`. The names `file`, `thread`, and `data` are modules, so `file.open("out.txt", "w")` does not pass `file` as a value. Spaces around `.` and `()` do not matter, and the dot can start a new line.

```strand
p: *int = alloc(8 * sizeof(int))
p[0] = 1
q = p + 1
```

Statements:

```strand
name = 0
name = 2
name += 1
if name > 0: print(name)
elif name == 0: print(0)
else: print(1)
while name > 0: name -= 1
for i in range(name): print(i)
return name
```

`range(n)` is `0..n`. `range(start, end)` is `start..end`. Both are half-open. `0..name` still works. The index of `for` and `parallel for` is a fresh `int` local that exists only in the loop. Bounds are evaluated once. `True`, `False`, and `None` are `true`, `false`, and `null`. `+= -= *= /=` are statements, not expressions. `if` does not use parentheses. `else if` is allowed.

A block may declare a name that hides an outer name. A name cannot be declared twice in the same block.

Every path through a non-void function must return a value.

## Data and systems

Pointers, files, and threads stay ordinary systems tools. The same program can also hold a table of numbers in a `data` array. Copy these shapes. They are the ones an AI should emit, and the names do not change from program to program.

```strand
fd = file.open('out.txt', 'w')
file.write(fd, 'hi\n', 3)
file.close(fd)

xs = data.float(n)
parallel for i in range(data.len(xs)): xs[i] = 1.0
print(data.sum(xs))
data.free(xs)

h = thread.spawn(worker, &counter, 1000)
thread.join(h)
```

`file`, `thread`, and `data` are modules. They are not variables. `file.open(path, mode)` is `open(path, mode)`. `"out.txt".open("w")` is the same call with the path first. `thread.spawn(worker, arguments)` is `spawn worker(arguments)`. `thread.join(h)` is `join(h)`.

Use `parallel for` when each index owns its own element. Use `thread.spawn` when one extra function should run beside the caller. Join every spawn.

## Memory and files

```text
alloc(nbytes: int) -> *void
free(p: *void)
open(path: text, mode: int) -> int
open(path: text, mode: text) -> int
read(fd: int, buf: *void, n: int) -> int
write(fd: int, buf: *void, n: int) -> int
close(fd: int)
file.open(path, mode) -> int
file.read(fd, buf, n) -> int
file.write(fd, buf, n) -> int
file.close(fd)
```

`alloc` returns `null` if `nbytes < 0` or the system cannot satisfy the request. `alloc(0)` returns a unique allocation. `free(null)` does nothing. `*void` converts to and from any pointer type, so `alloc` can initialize `*float`, `*int`, or `text`.

A mode string is `"r"` or `"read"`, `"w"` or `"write"`, `"a"` or `"append"`. The integers `0`, `1`, and `2` are those same modes. An unknown mode returns `-1`. `read` and `write` return the byte count, or `-1` on a bad descriptor. Strings are `text`. String literals are null-terminated.

```strand
fd = file.open('out.txt', 'w')
file.write(fd, 'hi\n', 3)
file.close(fd)
```

A whole text file is one call. Single quotes and double quotes are both strings.

```text
open_<type>(path: text) -> text or table
open_<type>(path: text, encoding: text) -> text or table
open_file(path: text) -> text or table
write_text(path: text, text: text) -> int
```

`open_txt('note.txt')` reads the file and returns the text. Failure returns `null`. The text is a byte array, so `data.len` is its size and `data.free` releases it. `write_text('note.txt', 'hello')` replaces the file with that text and returns the byte count, or `-1` if it cannot write. `open_text` is the older name of `open_txt`.

```strand
note = open_txt('note.txt')
print(note)
data.free(note)
```

Scan a large text on the thread pool after it is loaded. `parallel for` walks the bytes. It does not call `open_text` or `write_text`.

A csv file becomes a table. `open_csv` is the same call as `open_file` on a `.csv` path. `sheet[row, col]` is the cell text. `sheet.num(row, col)` is the number in that cell, or `nan` when the cell is not a number. `sheet.rows()` and `sheet.cols()` are the dimensions. `sheet.sum()` adds every numeric cell on the thread pool and skips text. `sheet.free()` releases the table. Click a cell, or use the arrow keys, and the bar above the sheet shows its address and its full value. An empty cell is blank there. A missing file returns `null`, and `print` of that value is the word `null`. `examples/csv.strand` prints a grid, its sum, and one cell.

The number parse inside `open_csv`, and `sheet.sum()`, use the same thread pool as `parallel for`. A table smaller than 8192 cells is parsed on the caller.

## Preset files

An opener returns a value. The file does not change until a writer runs. Put the value in a variable and use that variable for every later call.

`open_<type>(path)` opens that file type. The type is the extension, so any suffix is a call: `open_png`, `open_mp3`, `open_yaml`, `open_py`, `open_log`. `open_file('scores.csv')` reads the extension from a path written in the program and returns the same value. When the path is a variable, `open_file` returns text, and a table is exported to that text first. A run looks for a relative path in the project folder.

Storing a value writes nothing. `print` is what shows it. A table, and CSV or TSV text with equal columns, is a spreadsheet in the IDE: letters across the top, row numbers down the side, and the first row locked while the rest scrolls. A later table with a different width is another sheet. The output panel scrolls between the log and every sheet. On the command line a grid is one `["cell", "cell"]` row per line, and an empty cell is `""`. `print(data.len(pic))` is the size of a binary file, because a zero byte inside those bytes ends `print`.

| Call | Result |
| --- | --- |
| `open_csv` `open_tsv` `open_tab` `open_ini` `open_json` `open_xlsx` `open_xlsm` | A table. `print` is a spreadsheet in the IDE. |
| `open_zip` `open_jar` `open_war` `open_ear` `open_apk` `open_cbz` | A table of `name` and `size`. `print` is a spreadsheet too. |
| `open_txt` `open_md` `open_html` `open_xml` `open_yaml` `open_py` `open_log`, and other source, markup, and config types | The file text. `print` writes that text. |
| `open_pdf` `open_docx` | The text extracted from the document. |
| `open_png` `open_jpg` `open_mp3` `open_mp4` `open_exe`, and every other type | The raw bytes. Print `data.len`. |

A source extension returns the file text. `open_ipynb` and `open_nb` return the code cells and leave the markdown cells out. A suffix that is not listed above is still a call: text when the bytes look like text, and raw bytes otherwise. The second argument is an encoding for text, or a sheet name for `open_xlsx`. A missing file returns `null`. `open_htm` is `open_html`. `open_jpg` is `open_jpeg`. `examples/open_kinds.strand` prints one file of each kind.

`write_csv(sheet)` returns the CSV text of the variable. `write_csv('out.csv', sheet)` writes a new file and returns the byte count, or `-1`. `sheet.csv()` is the same text. `write_tsv`, `write_ini`, and `write_json` do the same for their formats. `examples/table_edit.strand` edits a cell and writes the sheet. An optional encoding is the last argument of the file form: `write_text('wide.txt', 'Ada', 'utf-16le')`.

`write_text` always takes a path, because a text variable already is the information. `write_xlsx`, `write_docx`, and `write_pdf` also take a path. Export a sheet's information with `sheet.csv()`.

Encodings are `utf-8`, `utf-8-sig`, `utf-16`, `utf-16le`, `utf-16be`, `latin-1`, `windows-1252`, and `ascii`. With no encoding, a BOM wins and is not part of the text, so `write_text('wide.txt', 'Ada', 'utf-16le')` then `open_txt('wide.txt')` prints `Ada`. Otherwise the bytes are UTF-8, and invalid UTF-8 is read as Windows-1252. The variable is always UTF-8.

Text (`open_txt`, `open_html`, `open_docx`, `open_pdf`, `open_zip_text`, `env`, `hostname`, `user_name`, `os_name`, `run`, and the path calls) has `len`, `slice`, `find`, `count`, `contains`, `starts`, `ends`, `lower`, `upper`, `trim`, `replace`, `replace_all`, `lines`, and `split`. Case changes are ASCII. `lines` and `split` return a one-column table. `text_join(sheet, separator)` builds text again. `html_text(markup)` returns a new variable with the tags removed. `sheet.lower()` is an error.

Bytes from `open_bytes` stay raw. Use `bytes_find`, `bytes_slice`, `bytes_replace`, and `data.len`. `lower` and `lines` are for text.

Every grid is a table: `open_csv`, `open_tsv`, `open_ini`, `open_json`, `open_xlsx`, `open_file` on those types, and every `query_` call. `csv` and `table` are the same module. On the variable: `rows`, `cols`, `set`, `set_num`, `add_row`, `add_col`, `drop_row`, `drop_col`, `clear`, `sort`, `sort_num`, `unique`, `select_eq`, `select_num`, `append`, `hstack`, `sum`, `min`, `max`, `mean`, `count`, `scale_col`, `add_col_num`, `group_sum`, `header`, and `free`. `sheet[row, col] = text` writes a cell. A number writes the numeric cell. `select_eq`, `select_num`, `unique`, `sort`, `sort_num`, `append`, and `hstack` return a new table. Sums and column updates of 8192 or more cells use the thread pool. `select_num` takes `=`, `<`, `>`, `<=`, or `>=`.

`open_ini` is columns `section`, `key`, and `value`. `write_ini` fails unless the table still has those three columns. `open_json` accepts a top-level array of flat objects, an array of arrays, or an array of values. Nested values stay text. `open_xlsx(path)` is the first sheet. `open_xlsx(path, 'Sheet1')` selects a name, ignoring letter case. A name that is not in the workbook opens the first sheet. Formulas, charts, and styling are dropped. A blank cell prints as `""` on the command line and as an empty cell in the IDE spreadsheet. `write_xlsx` writes the table you edited as one sheet named `Sheet1`.

`open_docx` is the paragraph text. `write_docx` stores new text and does not keep styles or images. `open_pdf` extracts text from simple content streams. It does not render a page or read a scan. `write_pdf` writes that text as a plain one-font PDF. `list_zip` is a snapshot of `name` and `size`. `open_zip_text(path, name)`, `extract_zip(path, folder)`, and `add_zip(path, name, text)` read or change the archive.

`list_folder`, `list_files`, `list_dirs`, `find_files`, and `list_env` are snapshots. Sorting or `set` changes the variable only. `rename`, `copy_file`, `copy_tree`, `remove_file`, `remove_folder`, `remove_tree`, `make_folder`, `touch`, and `set_env` change the computer. `remove_tree` deletes everything under that folder. `file_exists`, `is_file`, `is_dir`, `file_size`, `file_modified`, and `cpu_count` are a bool or a number, not a dataset. `path_join`, `path_name`, `path_parent`, and `path_ext` edit characters. They do not move a file. `run(command)` and `run(command, input)` return the command's standard output. `file.open` stays the low-level handle and is not a table.

`run_py(path)` runs that source file and returns its output as text. The call is the extension, the same way `open_py` is: `run_rs`, `run_c`, `run_cpp`, `run_ipynb`, `run_js`, `run_go`, `run_java`, `run_ps1`, and the other source types below. `run_file('hi.py')` reads the extension from a path written in the program. When that path is a variable, the extension is read when the program runs. A second argument is extra arguments for the program: `run_py('hi.py', 'Ada')`. `print` shows the output, and it adds its own newline after the program's text.

A notebook's code cells run as one Python script. Lines that start with `%` or `!` are skipped. C, C++, Rust, and Fortran are compiled, then the program runs. Java is compiled with `javac` and then run. A file whose first line is `#!` uses that program when the extension has no runner. A missing file, a missing tool, or a type that holds data returns a short message such as `could not run pic.png: this file type has no runner`.

| Call | Extensions | Tool |
| --- | --- | --- |
| `run_py` | `py` `pyw` `pyi` `python` | `python` |
| `run_ipynb` | `ipynb` `nb` `notebook` | `python`, code cells only |
| `run_js` | `js` `mjs` `cjs` `javascript` | `node` |
| `run_ts` | `ts` `tsx` `jsx` `mts` `cts` `typescript` | `deno`, then `bun`, then `node` |
| `run_c` | `c` `h` `hh` | `gcc` |
| `run_cpp` | `cpp` `cc` `cxx` `hpp` `hxx` `cplusplus` | `g++` |
| `run_rs` | `rs` `rust` | `rustc` |
| `run_java` | `java` | `javac`, then `java` |
| `run_go` | `go` `golang` | `go run` |
| `run_rb` | `rb` `ruby` | `ruby` |
| `run_php` | `php` | `php` |
| `run_pl` | `pl` `pm` `perl` | `perl` |
| `run_lua` | `lua` | `lua` |
| `run_r` | `r` | `Rscript` |
| `run_jl` | `jl` | `julia` |
| `run_sh` `run_bash` | `sh` `bash` | `bash` |
| `run_zsh` | `zsh` | `zsh` |
| `run_fish` | `fish` | `fish` |
| `run_ps1` | `ps1` `psm1` | `powershell` |
| `run_bat` `run_cmd` | `bat` `cmd` | `cmd` |
| `run_kt` `run_kts` | `kt` `kts` | `kotlinc -script` |
| `run_scala` | `scala` `sc` | `scala` |
| `run_swift` | `swift` | `swift` |
| `run_dart` | `dart` | `dart` |
| `run_ex` | `ex` `exs` | `elixir` |
| `run_hs` | `hs` `lhs` | `runghc` |
| `run_ml` | `ml` | `ocaml` |
| `run_fs` `run_fsx` | `fs` `fsx` | `dotnet fsi` |
| `run_cr` | `cr` | `crystal run` |
| `run_nim` | `nim` | `nim c -r` |
| `run_zig` | `zig` | `zig run` |
| `run_d` | `d` | `dmd -run` |
| `run_v` | `v` | `v run` |
| `run_odin` | `odin` | `odin run` |
| `run_f` | `f` `f90` `f95` `for` | `gfortran` |
| `run_awk` | `awk` | `awk` |
| `run_tcl` | `tcl` | `tclsh` |
| `run_wasm` | `wasm` | `wasmtime` |
| `run_sql` | `sql` | `sqlite3` |
| `run_lisp` | `lisp` `lsp` | `sbcl --script` |
| `run_scm` | `scm` | `guile` |
| `run_raku` | `raku` | `raku` |
| `run_groovy` | `groovy` | `groovy` |
| `run_erl` | `erl` | `escript` |

The tool has to be installed. A file with another extension still runs when its first line is `#!` and that program is installed. `run(command)` is the call for any other command. `examples/run_kinds.strand` runs Python, C, Rust, a notebook, and `run_file`.

## Databases, warehouses, and cloud

`query_sqlite(path, sql)` runs one SQL statement and returns a table. `print` draws that table as a spreadsheet in the IDE. The call is the database. A missing tool or a failed statement returns a one-column table named `error`. Short names are the same call: `query_sqlite3`, `query_pg`, `query_postgresql`, `query_mariadb`, `query_mssql`, `query_mssqlserver`, and `query_bq`.

| Call | Target | How it connects |
| --- | --- | --- |
| `query_sqlite` `query_duckdb` | The database file. | Python for SQLite. `duckdb` for DuckDB. |
| `query_postgres` `query_redshift` | `host=localhost dbname=app user=ada password=secret` | `psql` |
| `query_mysql` | `host;user;password;database` | `mysql` |
| `query_sqlserver` | `server;database;user;password`. An empty user uses Windows login. | `sqlcmd` |
| `query_snowflake` | `account;user;password;database;warehouse;schema` | `snowsql` |
| `query_bigquery` | The project id. | `bq` |
| `query_databricks` | `host;token;warehouse_id` | HTTP |
| `query_clickhouse` | `http://host:8123` or a host name. | HTTP |
| `query_oracle` | `user/password@dsn` | `sqlplus` |

One call is one statement. `examples/query_shop.strand` builds a SQLite file and prints the rows.

`http_get(url)` returns the response body. `http_post(url, body)` sends a body. `http_call(method, url, body, headers)` sends both. Headers are lines of `Name: value`, so a cloud API can take `Authorization: Bearer ...`.

`cloud_s3`, `cloud_gcs`, and `cloud_azure` use the `aws`, `gcloud`, and `az` commands that are already logged in. `list` can take a prefix. An Azure object name is `container/blob`. `get` returns the object text. `put` and `delete` return the command output. `examples/cloud.strand` prints one call of each.

File, query, HTTP, and cloud calls are not inside `parallel for` or a `gpu` function. Read a file or a query result first, then scan the array or the table on the thread pool.

`print(value)` writes one value and a newline. Integers print in decimal. Floats that are whole numbers in range print as integers; other floats print with `%.9g` (`f32`) or `%.17g` (`float`). `bool` prints `true` or `false`. `text` prints the string (`null` if the pointer is null). A `table` prints one `[...]` row per line. Other pointers print an address.

`clock_ns()` returns a monotonic clock reading in nanoseconds, for benchmarks.

## Data arrays

```text
data.int(count: int) -> *int
data.float(count: int) -> *float
data.f32(count: int) -> *f32
data.bytes(count: int) -> text
data.len(array) -> int
data.free(array)
data.sum(array) -> int or float or f32
```

`data.float(n)` allocates `n` zeroed `float` values and returns a pointer to the first one. `data.int` does the same for whole numbers. `data.f32` does the same for the smaller float used by GPU buffers. `data.bytes(n)` allocates `n` bytes; the result is `text`, so a zero byte ends it when you print it. `data.i64` and `data.f64` are the older names of `data.int` and `data.float`. A negative count, or an allocation the system cannot satisfy, returns `null`. `data.len` reads the count stored in front of the elements. `data.free` releases that whole allocation. `free` does not. `data.free` does not release a pointer that came from `alloc`.

Index the pointer as usual: `xs[i] = 1.0`. `data.sum` adds every element. It accepts `*int`, `*float`, and `*f32`. Call it after the parallel loop, not inside it. For a sum that itself runs on the pool, use `parallel for` and `reduce`.

```strand
xs = data.float(n)
parallel for i in range(data.len(xs)): xs[i] = 1.0
print(data.sum(xs))
data.free(xs)
```

## Explicit threads

```strand
def worker(p: *int, n: int):
  for i in range(n): atomic *p += 1

counter = 0
h = thread.spawn(worker, &counter, 1000)
thread.join(h)
print(counter)
```

`thread.spawn(name, args)` copies the argument values into a heap record, runs `name` on a new OS thread, and returns a handle (`int`). The first argument is the function's name, not a value. `spawn name(args)` is the same call. `thread.join(handle)` waits for that thread. The copies are the values at the call, so a pointer argument shares the memory it points at. Join every spawn. A handle must not be joined twice.

`spawn` may call an ordinary function. It may not call a `gpu` function.

Shared integers use atomics. The statement `atomic place += value` is a sequentially consistent add. `place` is an `i32` or `int` variable, or an index expression of that type. These calls do the same work and also cover loads and stores:

```text
atomic_load(p: *i32) -> i32
atomic_load(p: *int) -> int
atomic_store(p: *i32, v: i32)
atomic_store(p: *int, v: int)
atomic_add(p: *i32, v: i32) -> i32
atomic_add(p: *int, v: int) -> int
```

`atomic_add` returns the new value. The pointer must be naturally aligned; `alloc` and locals are.

## Implicit threads

```strand
parallel for i in range(n) reduce sum:
  sum += a[i] * b[i]
```

`parallel for` is the ordinary way to use every processor. When `nvcc` is installed, the GPU takes the larger share of the iterations and the CPU cores take the rest, at the same time. The loop body is the work. There is no `gpu` function to write. When `nvcc` is missing, or the body uses `atomic` or calls another function, the whole range stays on the thread pool. The pool is persistent. If a parallel loop is already running on the pool, the new loop uses a private team of threads so the two cannot deadlock. Ranges smaller than 8192 iterations run on the calling thread when the GPU is not used.

The compiler accepts a parallel loop only when it can prove the iterations do not race. Otherwise it is a compile error.

Allowed in the body:

- Locals declared in the loop, including the index, which is immutable.
- A single `reduce` variable updated only with `+=`, `-=`, or `*=`. The right-hand side must not read the reduction variable. `+=` and `-=` may be mixed (both are additive). `*=` may not be mixed with them. Plain `=` to the reduction variable is rejected.
- Indexed reads and writes `base[index]` where `base` is a pointer variable, `index` is an injective linear function of the loop index (`i`, `c * i + k` with constant `c != 0`), and every access to that base uses the same function. Distinct pointer variables are assumed not to alias.
- Calls to scalar functions that take no pointers and do not write memory, spawn, print, allocate, or touch files.
- `atomic`, `atomic_load`, `atomic_store`, and `atomic_add`.

Rejected: nested `parallel for`, `overlap`, `spawn`, `return`, stores to outer scalars other than the reduction, stores through an unanalyzed pointer, and calls that might write memory.

`reduce` combines partial results in thread order after the loop. An empty range leaves the variable unchanged. The variable must already exist and must be a numeric local or parameter.

## GPU

```strand
gpu def scale(b: *f32, n: int, s: f32):
  if gid < n: b[gid] = b[gid] * s
```

A named `gpu` function is optional. `parallel for` already uses both processors. A `gpu` function returns nothing. `gid` is the element index, an `int` that the body may read and may not assign. The first `int` parameter is the element count of every pointer argument. Each element is independent. The runtime gives the larger share to the GPU and the rest to the CPU cores, and those two sides run at the same time.

Inside a `gpu` function the body may use numeric types, pointers, `if`, `while`, serial `for`, and calls to other `gpu` functions. It may not allocate, free, print, spawn, join, touch files, use atomics, `overlap`, or `parallel for`.

A call to a `gpu` function from ordinary code launches the kernel. A call from another `gpu` function is an ordinary device call on the same thread.

```strand
overlap:
  cpu: fill(a, n, 1.0)
  gpu: scale(b, n, 2.0)
end
```

`overlap` is for different host work beside one `gpu` call. The `gpu` call still splits its own elements across the CPU and the GPU. `overlap` starts that call, runs the `cpu` block on the caller, then joins. Arguments to the `gpu` call are captured before either side runs. The `cpu` block may contain any ordinary statements. The `gpu` block is exactly one `gpu` function call. The two sides must not free or mutate the same memory. When CUDA is not used, the `gpu` call runs on its own threads at the same time as the `cpu` block, via the thread pool or a private team.

With CUDA, the generated `.cu` file defines an `extern "C"` launcher per `gpu` function. The host binary calls that launcher instead of the thread-pool fallback.

## C calls

```strand
extern def puts(s: text) -> i32
```

`extern def` declares a C function. `extern fn` is the same declaration. The generated C uses the same name and the same parameter types. The system C compiler links it. Variadic C functions are not declared this way.

## What is still out of scope

Structs, unions, a borrow checker, inline assembly, self-hosting, and automatic placement of ordinary pointer-chasing code onto the GPU. Those wait until the C subset, the thread pool, and the GPU launch path are solid.
