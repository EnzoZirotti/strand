# Strand

Strand is a small general-purpose systems language. It is ahead-of-time compiled to C and then to a native binary, so optimized programs run at C speed. There is no bytecode virtual machine and no garbage collector.

A Strand program can use the same tools C uses for systems work: functions, integers and floats, raw pointers, a heap, and files. It also has structs, enums, tables, and threads. Threads are explicit (`spawn` / `join`) or implicit (`parallel for`). A `parallel for` uses the CPU cores and the GPU at the same time when `nvcc` is installed. You do not write a special function and you do not choose a device.

`nvcc` is optional. When it is missing, or when the compiler is invoked with `--cpu`, `parallel for` runs on the thread pool. The CUDA source is still emitted when a loop can run on the GPU.

This is not a finished substitute for C. A borrow checker, inline assembly, self-hosting, and automatic placement of ordinary pointer-chasing code onto the GPU are out of scope. `extern` calls C directly when a library is needed.

The guide has three tabs: Development, Data, and Systems. Development includes the gauge for the last run. Data includes which table calls use more than one core, and how to shape an analytics or file job.

<!-- tab: Development -->

# Development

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

It serves a page on `127.0.0.1` and opens a browser. Projects are folders under `.strand/projects` in the home directory. A project holds `.strand` programs and other source files. Use `import 'helpers'` to share functions and types across `.strand` files.

Function names are blue, keywords are green, and types are gold. Ctrl+Space completes a function, a method, a keyword, or a name defined with `fn` or `def`. A suggestion also opens while a name is being typed. The selected name, and a function the cursor is on, shows a small card. Scroll inside the card for every way that call can be written, with an example of each.

Clicking a file loads its text and does not run it. Check typechecks a `.strand` buffer. Emit C writes the generated C and CUDA without linking. Build links a native binary. Run builds and executes a `.strand` program, or executes the other source file that is open, with no extra arguments. When the program does not call `print`, Run shows the value named on the last line, so `df = open_file(r'C:\Users\ada\book.xlsx')` opens as a spreadsheet. Check, Emit C, and Build leave that other file alone. A generated `.c` or `.cu` beside a `.strand` program stays out of the file list, and so do CSV, xlsx, and images. A new name with no dot becomes `.strand`. Stdout is the output panel. `print` is what writes a value there. The same five actions exist on the command line through `strandc`.

A `.snb` file is a Strand notebook, not a `.strand` program. A line that is `%%` starts a code cell, and `%% md` starts a note. Running a cell runs that cell together with the cells that already have a check. A cell you have not run is left out, so a later cell can be a test that does not execute the cells in between. Restart clears every check and every cell display, and the next run uses only the cells you run after that. Hide removes the display under a cell and leaves its check. Show puts that same display back without running the cell. An assignment stores a value and shows nothing under the cell. The last expression is what the cell shows: a cell that is `df` shows the table stored by a cell that has already run, and a cell that is `df['name']` shows that column. `print` in the same cell still writes, and the expression on the last line is shown as well. A table is a scrollable sheet there: letters across the top, row numbers down the side, and the cells scroll inside the grid. The Output tab shows the same sheet. While that cell runs, a spinner sits to the left of its cell number, and a green check replaces it when the run succeeds. The toolbar Run button runs every code cell. `examples/notes.snb` stores a small table, then shows it by naming the table. A notebook uses `nvcc` when it is installed, and the CPU thread pool when it is not.

## Last run

The gauge at the top of the navigator is the program that just finished. It counts that process only.

The green arc is that process's share of the CPU cores. 100% means every CPU core was busy for the whole run. One busy core on a 20-core machine is 5%. When a GPU is present, the amber arc is how much of the run its kernels occupied, and 100% there means the GPU was busy the whole run. The number on the gauge is the larger of those two, and the line under it names the other. The line beside the gauge repeats both percents, how many CPU cores that time adds up to, the GPU cores busy, the build time when the run compiled, the wall time, the CPU time, and the exit code. CPU time is the sum across cores, so it grows when more than one core worked. A program that finishes in a few milliseconds can sit near 0%, because the operating system records CPU time in steps of about 16 ms. The same gauge is used for a `.strand` file and a notebook.

## Program shape

A source file is the program. Write calls and variables directly. `def` adds a function, and `extern` declares a C function. There are no headers and no preprocessor. Names defined later in the file are visible. Spaces, tabs, and line breaks are the same: they never end a statement, and they can appear around any token. A semicolon is an optional separator. `//` line comments and `/* */` block comments are whitespace.

```strand
print(42)
```

Those statements are `main`. It takes no parameters and returns `i32`. The runtime prelude is always in scope. Nothing is imported. A `main` that does not return on some path returns `0`.

A colon introduces a block or a single statement. Multi-statement blocks are closed with `end`, and `:` ... `end` blocks nest to arbitrary depth across `def`, `if`/`elif`/`else`, `while`, `for`, `parallel for`, `match`, `switch`, and `overlap` — with zero indentation or whitespace sensitivity and no braces required. Single-statement `:` bodies still work without `end`, and `{ }` braces remain optional along with `fn`, `:=`, `&&`, `||`, `!`, `true`, `false`, and `null`.

```strand
def sum_positive(limit: int) -> int:
  total = 0
  for i in range(limit):
    if i % 2 == 0:
      total += i
    elif i == 5:
      total += 10
    end
  end
  return total
end

print(sum_positive(6))
```

Single-statement colons mix freely inside and outside `end` blocks, and indentation never affects parsing:

```strand
def add(a: int, b: int) -> int: return a + b

n = add(20, 22)
if n == 42: print(n)
else: print(0)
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

`value.name` and `value.name(more)` call `name` with `value` as the first argument. `n.print` and `n.print()` are both `print(n)`. `fd.read(buf, n)` is `read(fd, buf, n)`. `"out.txt".open("w")` is `open("out.txt", "w")`. The names `file`, `thread`, `data`, and `math` are modules, so `file.open("out.txt", "w")` does not pass `file` as a value. Spaces around `.` and `()` do not matter, and the dot can start a new line.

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
break
continue
switch name:
case 1:
  print(1)
else:
  print(0)
end
return name
```

`break` and `continue` leave or skip the rest of a `while` or a serial `for`. They are a compile error in `parallel for` and outside a loop. `switch` compares an `int` or a short text with `==` for numbers and the text itself for words. It does not fall through. `examples/next.strand` uses both.

`range(n)` is `0..n`. `range(start, end)` is `start..end`. Both are half-open. `0..name` still works. The index of `for` and `parallel for` is a fresh `int` local that exists only in the loop. Bounds are evaluated once. `True`, `False`, and `None` are `true`, `false`, and `null`. `+= -= *= /=` are statements, not expressions. `if` does not use parentheses. `else if` is allowed.

A block may declare a name that hides an outer name. A name cannot be declared twice in the same block.

A function written with `->` returns the last expression when that expression has no semicolon. `n;` throws the value away, so `n;` at the end of `-> int` is still an error. `return` still returns from the middle of a function. A function with no `->`, including the program body, does not do this, so a final `print` stays a print.

## Math

`sqrt`, `sin`, `cos`, and the rest of this list are ordinary calls. They work in a `gpu` function and in `parallel for`. `examples/math.strand` prints them. `math.sqrt(x)` is the same call as `sqrt(x)`.

`pi`, `e`, `inf`, and `nan` are float constants. `math.pi` is the same value. A local with that name hides the constant. An `f32` destination keeps `pi` and a math result in `f32`. Every `f32` argument stays `f32`. An integer argument becomes `float`, unless the call is stored in an `f32` or another argument is already `f32`.

| Call | Result |
| --- | --- |
| `sqrt` `cbrt` `sin` `cos` `tan` `asin` `acos` `atan` `sinh` `cosh` `tanh` `asinh` `acosh` `atanh` | That function of one number. |
| `exp` `exp2` `expm1` `log` `log2` `log10` `log1p` | The exponential and the logarithm. |
| `floor` `ceil` `round` `trunc` | `round` rounds halfway away from zero. `trunc` drops the fraction. |
| `erf` `erfc` `tgamma` `lgamma` | The error function and the gamma function. |
| `atan2(y, x)` `hypot(x, y)` `pow(x, n)` `fmod(x, m)` `copysign(x, sign)` | Two numbers. `hypot` is the length of the two sides. |
| `fma(x, y, z)` | `x * y + z` as one rounding. |
| `abs(x)` | The same numeric type, with the sign dropped. |
| `min(a, b)` `max(a, b)` | The smaller or larger number. Two integers stay integers. On a table, `sheet.min(column)` is still the column minimum. |
| `isnan` `isinf` `isfinite` | `true` or `false`. |

`sheet.min(column)` and `sheet.max(column)` are table calls. The numeric calls are `min(a, b)` and `max(a, b)`.

## Output

`print(value)` writes one value and a newline. Integers print in decimal. Floats that are whole numbers in range print as integers; other floats print with `%.9g` (`f32`) or `%.17g` (`float`). `bool` prints `true` or `false`. `text` prints the string (`null` if the pointer is null). On the command line a `table` prints one `[...]` row per line. In the IDE and in a notebook that same table is a scrollable sheet of cells. Other pointers print an address.

`clock_ns()` returns a monotonic clock reading in nanoseconds, for benchmarks.

`format('{} scored {}', name, n)` fills each `{}` from the next value. `{{` and `}}` are braces. `arg_count()` and `arg(i)` are the path and the arguments the exe was started with. `arg(0)` is the program path. `hash(text)` and `file_hash(path)` are a 16-digit fingerprint, so a program can tell that a key or a file changed.

`text.match_re(pattern)` is true when the pattern matches. `text.replace_re(pattern, replacement)` replaces each match. `sheet.match_col(column, pattern)` keeps the header and the rows whose cell matches. `sheet.replace_re(column, pattern, replacement)` rewrites that column. `.` `*` `+` `?` `[]` `^` `$` and a top-level `|` are the pattern. `replace_part` stays an exact piece.

`json_get(text, 'user.id')` reads one nested field. `user.0` and `user[0]` are the same index. `map_file(path)` maps a file and `map_len` is its size. `unmap` releases it. `write_cols(path, sheet)` and `read_cols(path)` store a table in a columnar file so a numeric sheet reloads without parsing csv text.

`tcp_connect(host, port)` returns a handle. `tcp_send` and `tcp_recv` move bytes, and `tcp_close` drops the handle. `serve(port, sheet)` listens on this machine, accepts one request, and answers with the table as csv, or as json when the request contains `json`. `examples/next.strand` is the short form of the language pieces.

## Other languages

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

## C calls

```strand
extern def puts(s: text) -> i32
```

`extern def` declares a C function. `extern fn` is the same declaration. The generated C uses the same name and the same parameter types. The system C compiler links it. Variadic C functions are not declared this way.

## Structs

```strand
struct Point:
  x: int
  y: int
end
```

A struct is a named group of fields. `p: Point` starts at zero. `p.x = 3` writes a field, and assigning one struct to another copies every field. A struct cannot contain itself. There are no methods and no inheritance.

## Enums

```strand
enum Shape:
  Circle(r: float)
  Rect(w: float, h: float)
  Empty
end
```

An enum is a value that is one of its cases. `Circle(2.0)` and `Empty()` build a case. `match` names the case and binds its fields. Every case is required unless `else` is present. `type_name(value)`, `variant(value)`, `is_case(value, 'Circle')`, and `fields(value)` read the type, the active case, and the fields. `fields` returns a `name,value` table and keeps up to 8 fields. `examples/adt.strand` is a short program that uses all of this.

## What is still out of scope

A borrow checker, inline assembly, self-hosting, and automatic placement of ordinary pointer-chasing code onto the GPU.

<!-- tab: Data -->

# Data

Open a data file with `open_file(path)`. A csv, tsv, json, ini, or xlsx comes back as one table. A copied Windows path is `open_file(r'C:\Users\ada\book.xlsx')`. The same grid also comes from `open_csv`, `open_tsv`, `open_ini`, `open_json`, `open_xlsx`, a `query_` result, a zip listing, a folder listing, `lines`, `split`, and `table.parse`. `sheet['name']`, `sum`, `pivot`, `join`, and every other call in this tab work on it. The source does not change the call. The value in the variable is the table. An xlsx is placed straight into that table. Cores and Data work, below, say which calls use more than one core and how to shape a job.

`table.parse(text)` reads text you already have: a web response, the output of `run`, a document, or a string in the program. It chooses csv, tsv, json, ini, an HTML `<table>`, or one line per row. `table.parse(text, 'html')` forces the kind. The kind is `csv`, `tsv`, `json`, `jsonl`, `html`, `ini`, or `lines`.

```strand
page = '<table><tr><th>name</th><th>score</th></tr><tr><td>ada</td><td>10</td></tr></table>'
sheet = table.parse(page)
print(sheet.sum('score'))
```

Row 0 holds the column names. Every later row is a record. A column name and a column number are the same argument: `sheet.select_eq('name', 'ada')` uses the name, and `sheet.select_eq(0, 'ada')` uses the number. `sheet.header('name')` is that number, or `-1` when row 0 has no cell with that exact text.

`sheet['employee_id']` is a new table with that one column, header included. `sheet.pick('name', 'score')` keeps those columns, in the order you name them, up to 16 names. A missing name returns `null`. There is no class to declare. A table is a value. `sheet.name(args)` is a method, and `table.name(sheet, args)` is the same call. `csv` is the same module as `table`. `table.parse` is only the module form.

```strand
sheet = open_file('test files/bad_employee_data.xlsx')
ids = sheet['employee_id']
print(ids)
print(sheet.sum('employee_id'))
```

`test files/bad_employee_data.xlsx` names its sheets `Bad Employee Data` and `Known Data Issues`. `open_file(path)` opens the first sheet. `open_file(path, 'Bad Employee Data')` selects that name, and letter case does not matter. A name that is not in the workbook still opens the first sheet. `open_xlsx` is that same opener when the type is already known. The first id in that sheet is `10001`. `sheet[row, col]` is one cell, and both indexes are numbers. `sheet.num(row, col)` is the number in that cell, or `nan` when the cell is not a number.

In the IDE and in a notebook, a table is a sheet: letters across the top, row numbers down the side, and the cells scroll inside the grid. The horizontal scrollbar is at the top of the grid, above the letters. The vertical scrollbar is on the right. The bar above the sheet shows the address and the full value of the selected cell. Click a cell, or use the arrow keys. An empty cell is blank there. On the command line the same table is one `["cell", "cell"]` row per line, and an empty cell is `""`.

An assignment stores a table and shows nothing in a notebook. The last expression of that cell is what appears, so a cell that is `ids` or `sheet['employee_id']` shows the sheet. In a `.strand` file, Run shows the value named on the last line when the program does not call `print`. `print` shows a value in either place. `examples/notes.snb` stores a small table and then names it. `examples/frame.strand` and `examples/science.strand` run the column calls below.

## Cores

`open_file` reads the file when that line runs and keeps the grid in the variable. Later calls use that variable. A writer is what puts a file back on disk.

A notebook run is a new program. A checked `open_file` cell reads the file again. Leave that cell checked and run the later cells, and the table is built once for that run. Restart drops the checks when an earlier cell should stay out.

These calls split across the CPU cores once a column has 256 rows or more. When `nvcc` is installed, a numeric filter or a numeric update of 1024 data rows or more also uses the GPU's CUDA cores. The split follows the core counts: the CPU keeps a share proportional to its cores, and the GPU takes the share proportional to its CUDA cores.

- Filters on the CPU cores: `select_eq`, `select_ne`, `select_has`, `select_starts`, `select_ends`, `drop_na`.
- Numeric filters that also use the GPU cores: `select_num`, `between`.
- Text columns, on the CPU cores: `lower_col`, `upper_col`, `trim_col`.
- Numeric updates that also use the GPU cores: `scale_col`, `add_col_num`, `abs_col`, `log_col`, `log10_col`, `exp_col`, `sqrt_col`, `pow_col`, `clip`, `round_col`.

`select_in`, sums, means, correlation, groups, joins, sort, pivot, fits, charts, and the other shape calls stay on one thread, so a sum prints the same digits as a serial scan. Opening the file, including an xlsx, stays on one thread.

A `parallel for` is the call for a numeric array from `data.float` or `data.int`. It uses the pool once the range has 8192 iterations. When `nvcc` is installed, a `.strand` file and a notebook both split that range across the CPU cores and the CUDA cores and run the two sides together. When `nvcc` is not installed, the same loop stays on the CPU thread pool. Read a file or a query first, then scan. The Systems tab is the full rule for that loop. The green arc is the CPU cores and the amber arc is the GPU. The number is the larger of the two.

## Data work

These are the jobs the language can carry. Copy the example named with each one.

### Analytics

Start from one table. `describe`, `counts`, `corr`, and `corr_matrix` summarize it. `group_sum`, `group_mean`, and `pivot` are the grouped numbers. `rank`, `zscore`, `minmax`, `bin`, `qcut`, `rolling_mean`, and `outliers` score a column. `examples/science.strand` and `examples/frame.strand` run those calls. A fit, a score, and a chart are in Models. `examples/model.strand` runs them.

### A file job

Open once into a variable. Filter, rename, and fill on that variable. `join` when a second table shares a key. `write_csv`, `write_json`, or `write_xlsx` is the file that lands. `examples/table_edit.strand` writes a sheet after an edit. Put the SQL that shrinks a warehouse table in the `query_` call, and do the column work on the rows that come back. One call is one statement. `examples/query_shop.strand` is the SQLite form. `examples/cloud.strand` is the object-store form, using the `aws`, `gcloud`, or `az` login already on the machine.

### Many files

`list_files`, `find_files`, and `open_zip` are tables of paths. Open the files you need after that listing. A full Windows path belongs in `r'...'`.

### A long numeric scan

A scan of a numeric array belongs in `data.float` and `parallel for` on the Systems tab. The IDE stops a run at 20 seconds. A project can set `"timeout"` in `project.json`, in seconds, from 1 to 3600. A longer job is the built executable from the command line. The gauge shows the machine's core count before the first run.

### One record per output

Some jobs give every output its own long loop over one shared catalog, and the next step uses the positions from this step. The working set stays one record per object. A `gpu` function holds that loop. `parallel for` is only the step that touches each element at its own index.

- `examples/conjunction.strand` screens 4096 tracked objects for four steps. The keep-out is a `sqrt` distance.
- `examples/nbody.strand` computes softened gravity with `sqrt` and a Lennard-Jones force, then steps the bodies.
- `examples/swarm.strand` screens a swarm of drones with `hypot` on each tick, then moves them.
- `examples/migrate.strand` sums a Kirchhoff image. The sample index is a `sqrt` travel time.
- `examples/align.strand` scores every pair in a panel of sequences.

C, C++, Fortran, Rust, and CUDA compute these too. A Strand program is C after `strandc` runs. These files put the kernel and the report in one place. They are small enough to finish inside the 20 second stop.

### Real snapshots

Four programs read a saved public file and run the same kind of loop. Python can run them too. A NumPy distance is one broadcast that builds an n by n matrix. Smith-Waterman is different: each cell depends on the cell before it, so that broadcast does not exist. The coordinate files already store plain numbers. The ship screen uses `hypot`, the earthquake screen uses `sqrt`, and the star screen uses `acos` of the unit-vector dot product.

- `examples/sequences.strand` reads `flu_ha.fasta`, 48 influenza HA sequences of 200 bases, and scores every pair.
- `examples/ships.strand` reads `ships.csv`, 2048 NOAA AIS positions in meters, and counts vessels inside 200 m.
- `examples/stars.strand` reads `stars.csv`, 2048 HYG stars as unit vectors, and counts pairs inside half a degree.
- `examples/quakes.strand` reads `quakes.csv`, a USGS month of magnitude 2.5 and above, and counts events inside 25 km.

The files live in `test files/`. A project run looks for the same file name beside the program. Each one finishes inside the 20 second stop.

### A live feed

`http_get(url)` returns the body of a public address. `table.parse(text, 'csv')` turns that body into a table. `examples/live.strand` fetches the USGS week feed of magnitude 2.5 and above, converts latitude and longitude with `cos`, and counts events inside 25 km with `sqrt`. Python can fetch that address and run the same screen. The feed changes, so a later run can print a different count. If the request fails, the program reads `usgs_week.csv`, the copy saved on 2026-12-04. Set `STRAND_FEED` to a csv path to use a file instead of the network. The project is `live`.

### APIs and sockets

Python can make these same calls. `examples/json_api.strand` reads two USGS addresses and pulls fields with `json_get`. The count is magnitude 2.5 and above on 2026-12-01, which stays 75, and the place is event `us6000ufka`. `examples/post_api.strand` POSTs JSON and an `Authorization` header to `https://httpbin.org/post`, which echoes them. `examples/tcp.strand` opens a socket to `example.com` port 80 and prints the status line. `examples/serve.strand` answers one request on `127.0.0.1:8080` as CSV, or as JSON when the request text contains `json`. Run waits for that request. The projects are `json-api`, `post-api`, `tcp`, and `serve`. Set `STRAND_JSON` or `STRAND_POST` to any value to read the saved file instead of the network.

## Models

These calls fit a column, score that fit, and draw it. A column argument is a name or a number. `examples/model.strand` fits a straight line and draws it.

| Call | Result |
| --- | --- |
| `sheet.linreg(x, y)` | A table of `n`, `intercept`, `slope`, `r2`, and `rmse`. |
| `sheet.logistic(x, y)` | A table of `n`, `intercept`, `slope`, and `accuracy`. A y of 0.5 or more counts as 1. |
| `sheet.confusion(actual, pred)` | One row of `tp`, `fp`, `tn`, `fn`. A cell counts as positive at 0.5 or more, or as the text `1`, `true`, `yes`, or `pos`. |
| `sheet.tree(x, y)` | A shallow tree, at most four splits, on one numeric column and a 0/1 label. The row is `accuracy`, `cut`, and `splits`. |
| `sheet.predict(x, y, into)` | Writes the fitted line into that column. |
| `sheet.resid(x, y, into)` | Writes y minus the fitted line. |
| `sheet.mae(actual, pred)` | The mean absolute error. |
| `sheet.rmse(actual, pred)` | The root mean squared error. |
| `sheet.mape(actual, pred)` | The mean absolute percent error. A row whose actual value is 0 is skipped. |
| `sheet.errors(actual, pred)` | A table of `n`, `mae`, `rmse`, and `mape`. |
| `sheet.histogram(column, bins)` | A table of `bin`, `low`, `high`, and `n`. `bins` is from 1 to 48. |
| `sheet.crosstab(a, b)` | One row per pair of values, with `n`. At most 256 pairs. |
| `sheet.ewma(column, alpha, into)` | The exponential moving average. `alpha` is from 0 to 1. |
| `sheet.acf(column, lag)` | The correlation of the column with itself, shifted by `lag`. |
| `sheet.kmeans(column, k, into)` | A cluster number from 0. `k` is from 1 to 16. |
| `sheet.mark(frac, seed, into)` | Writes 1 on about `frac` of the data rows, and 0 on the rest. The same seed keeps the same rows. |
| `sheet.chart(kind, column)` | SVG text. `kind` is `bar`, `line`, or `hist`. A numeric chart labels the smallest value, the largest value, and the peak count. |
| `sheet.chart(kind, x, y)` | SVG text. `kind` is `scatter`, `fit`, or `line`. `fit` draws the regression line. |
| `sheet.chart('bins', low, n)` | Draws a histogram table. `low` is the bar label and `n` is the height, up to 24 bars. |
| `sheet.apply_line(intercept, slope, x, into)` | Writes that saved line. It does not fit this table again. |
| `sheet.profile()` | One row per column: `column`, `empty`, `numeric`, and `distinct`. |
| `sheet.date_col(column, into)` | Days since 1970-01-01 for `YYYY-MM-DD` or `YYYY/MM/DD`. A cell that is not a date stays empty. |
| `time_parse(text)` | Seconds since 1970-01-01 for `YYYY-MM-DD HH:MM:SS`. A text that is not that shape is `-1`. |
| `sheet.time_col(column, into)` | The same conversion, written into a column. |
| `sheet.group_linreg(key, x, y)` | One line per key: `n`, `intercept`, `slope`, and `r2`. At most 128 keys. |
| `sheet.group_corr(key, x, y)` | One correlation per key. |
| `sheet.mlinreg(y, x1, x2)` | An intercept and one slope per x column, up to four. The result is `n`, `intercept`, `b1`, `b2`, and `r2`. |
| `sheet.replace_part(column, find, repl)` | Replaces every copy of `find` inside each data cell. An empty `find` changes nothing. |

In the IDE and in a notebook, that SVG is drawn. On the command line it prints as the SVG text. `bar` of a numeric column is a histogram. `bar` of a text column is the counts of the values. `predict` fits the table it is called on. `apply_line` uses a slope you already have.

## Cells

`rows`, `cols`, `header`, `names`, and `num` only read. `free` releases the value. The other calls in this list change the table you already have.

| Call | Result |
| --- | --- |
| `sheet.rows()` | The row count, including the header. |
| `sheet.cols()` | The column count. |
| `sheet.header('name')` | The column number of that exact text in row 0, or `-1`. |
| `sheet.names()` | A one-column table of the names in row 0. |
| `sheet.num(row, col)` | The number in that cell, or `nan`. Both indexes are numbers. |
| `sheet.set(row, col, text)` | Writes text into one cell. |
| `sheet.set_num(row, col, number)` | Writes a number into one cell. |
| `sheet[row, col] = value` | The same write. A number writes the numeric cell. |
| `sheet.add_row()` | Adds an empty row. |
| `sheet.add_col()` | Adds an empty column. |
| `sheet.drop_row(row)` | Removes that row number. |
| `sheet.drop_col(column)` | Removes that column. The argument is a name or a number. |
| `sheet.clear()` | Removes every row. |
| `sheet.free()` | Releases the table. `text.free()` releases text. |

## Choose rows and columns

These return a new table. The table you called them on stays as it was. A filter keeps the header row.

| Call | Result |
| --- | --- |
| `sheet.pick('name', 'score')` | Those columns, in that order, up to 16 names. One name matches `sheet['name']`. |
| `sheet.head(n)` `sheet.tail(n)` | The header and that many data rows, from the start or the end. |
| `sheet.top(column, n)` `sheet.bottom(column, n)` | The data rows with the largest or smallest numbers in that column. |
| `sheet.sample(n, seed)` | `n` data rows, in their original order. `seed` picks which rows. |
| `sheet.sort(column)` | A new order. Row 0 stays the header. Equal keys keep the earlier row. |
| `sheet.sort(column, column2)` | The second column breaks a tie in the first. |
| `sheet.sort_num(column)` | The same, with the smaller numbers first. |
| `sheet.sort_num(column, column2)` | The second column is numeric as well. |
| `sheet.unique(column)` | The first data row for each value in that column. |
| `sheet.select_eq(column, text)` | Data rows whose cell equals that text. |
| `sheet.select_ne(column, text)` | Data rows whose cell does not equal that text. |
| `sheet.select_num(column, op, number)` | Data rows whose number matches. `op` is `=`, `<`, `>`, `<=`, or `>=`. |
| `sheet.between(column, low, high)` | Inclusive on both ends. |
| `sheet.select_has(column, needle)` | Data rows whose text contains the needle. |
| `sheet.select_starts(column, needle)` | Data rows whose text starts with the needle. |
| `sheet.select_ends(column, needle)` | Data rows whose text ends with the needle. |
| `sheet.select_in(column, v1, v2)` | Data rows whose text is one of the values, up to 16 values. |
| `sheet.drop_na()` | Drops a data row that has any empty cell. |
| `sheet.drop_na(column)` | Drops a data row whose cell in that column is empty. |
| `sheet.outliers(column)` | Data rows outside one and a half times the interquartile range. |

## Numbers

A column argument is a name or a number. With no column, `sum`, `min`, `max`, `mean`, and `count` scan the whole table, and a numeric header is included. `median`, `stdev`, and `var` with no column use every number under the header. `stdev` divides by the count minus one. `quantile` is linear, and the probability is clamped to 0..1. `corr` is the Pearson correlation of two columns, using rows where both cells are numbers. `describe` is a table with columns `stat` and `value`: count, min, max, mean, median, and stdev.

| Call | Result |
| --- | --- |
| `sheet.sum(column)` `sheet.min` `sheet.max` `sheet.mean` | A number. The column may be omitted. |
| `sheet.count()` | How many cells are not empty. |
| `sheet.count(column)` | How many data cells in that column are not empty. |
| `sheet.median(column)` `sheet.stdev` `sheet.var` | A number. The column may be omitted. |
| `sheet.quantile(p)` | That probability over every numeric data cell. |
| `sheet.quantile(column, p)` | That probability in one column. |
| `sheet.prod(column)` | The product of the numbers. |
| `sheet.sem(column)` | The standard error of the mean. |
| `sheet.mad(column)` | The median absolute deviation. |
| `sheet.skew(column)` | The skew. |
| `sheet.kurtosis(column)` | The excess kurtosis. |
| `sheet.nunique(column)` | How many distinct values. |
| `sheet.mode(column)` | The most common text. |
| `sheet.corr(left, right)` | The Pearson correlation. |
| `sheet.cov(left, right)` | The covariance. |
| `sheet.describe()` `sheet.describe(column)` | The `stat`, `value` table. |
| `sheet.counts(column)` | A table of the value and `n`. |
| `sheet.corr_matrix()` | The correlation of every numeric column. |

`text.count(needle)` counts matches in text. `sheet.count` is the table form above.

## Groups and joins

`group_sum`, `group_mean`, `group_min`, `group_max`, `group_count`, and `group_nunique` skip the header and return one row per key. A group with no numbers sums to `0`. Its min, max, and mean are blank. The key is a column name or a column number.

| Call | Result |
| --- | --- |
| `sheet.group_count(key)` | One row per key, with how many data rows it has. |
| `sheet.group_sum(key, value)` | The sum of that value in each group. |
| `sheet.group_mean(key, value)` | The mean. |
| `sheet.group_min(key, value)` `sheet.group_max(key, value)` | The smallest or largest number. |
| `sheet.group_nunique(key, value)` | How many distinct values in each group. |
| `sheet.join(other, key)` | One result row for each match. The key is the column name on both tables. |
| `sheet.left_join(other, key)` | Matches, plus left rows that have no match. The extra columns are blank. |
| `sheet.right_join(other, key)` | Matches, plus unmatched right rows. |
| `sheet.outer_join(other, key)` | Matches, plus unmatched rows from both sides. |
| `sheet.anti_join(other, key)` | Left rows that have no match. |
| `sheet.asof(other, left_key, right_key)` | For each left row, the right row with the latest key that is not after it. Both sheets are time-ordered by that key. |
| `sheet.query('name, sum(score) by name')` | A small query on the grid already in memory. `sum`, `min`, `max`, `mean`, and `count` are the aggregates. `where column >= value` filters first. |

Several matches on the right produce one row per pair.

## Shape

These return a new table.

| Call | Result |
| --- | --- |
| `sheet.pivot(row, col, value)` | One row per key, one column per second key. Values for the same pair are summed. |
| `sheet.melt(id)` | A tall table of `id`, `variable`, and `value`. |
| `sheet.transpose()` | Rows become columns. |
| `sheet.dummies(column)` | Keeps the original columns and adds a 0 or 1 column for each value. An empty cell is named `blank`. |
| `sheet.append(other)` | The rows of `other` under this table. |
| `sheet.hstack(other)` | The tables side by side. Different row counts return `null`. |

## Change a column

These write into the table you already have. The header text stays. A cell that is not a number stays as it is when the call expects a number. `replace` on a table is exact text in the data rows. `replace` on text is a different call, listed with the text methods.

| Call | Result |
| --- | --- |
| `sheet.fill(column, text)` | Writes that text into the empty data cells. |
| `sheet.rename(old, new)` | Changes a name in row 0. |
| `sheet.replace(column, find, repl)` | Exact replacement in the data rows. |
| `sheet.replace_part(column, find, repl)` | Replaces a piece of the cell, every time it occurs. |
| `sheet.lower_col(column)` `sheet.upper_col` `sheet.trim_col` | ASCII case, or the surrounding spaces, in that column. |
| `sheet.fill_down(column)` `sheet.fill_up(column)` | Copies the nearest text into empty data cells. |
| `sheet.scale_col(column, factor)` | Multiplies each number. |
| `sheet.add_col_num(column, amount)` | Adds to each number. |
| `sheet.abs_col(column)` | The absolute value. |
| `sheet.log_col(column)` `sheet.log10_col` `sheet.exp_col` `sheet.sqrt_col` | That function of each number. |
| `sheet.pow_col(column, exponent)` | Each number raised to that exponent. |
| `sheet.clip(column, low, high)` | Clamps each number. |
| `sheet.round_col(column, digits)` | Rounds each number. `digits` is from 0 to 8. |

## Add a column

These add a column named `into`. The source columns stay as they were. The header of the new column is that name, and the numbers are written in the data rows.

| Call | Result |
| --- | --- |
| `sheet.calc(left, op, right, into)` | `left op right`. `op` is `+`, `-`, `*`, or `/`. |
| `sheet.coalesce(a, b, into)` | The first of the two cells that is not empty. |
| `sheet.shift(column, by, into)` | A lag when `by` is positive, a lead when it is negative. |
| `sheet.diff(column, into)` | The change from the previous number. |
| `sheet.pct(column, into)` | That change divided by the previous number. |
| `sheet.rolling_mean(column, n, into)` | The mean of a window of `n` ending on the current row. |
| `sheet.rolling_sum(column, n, into)` | The sum of that window. |
| `sheet.cumsum(column, into)` | The running sum. |
| `sheet.cumprod(column, into)` `sheet.cummin` `sheet.cummax` | The running product, minimum, or maximum. |
| `sheet.rank(column, into)` | Competition rank. The largest number is 1. |
| `sheet.percent_rank(column, into)` | The percent rank. |
| `sheet.dense_rank(column, into)` | Dense rank. |
| `sheet.row_number(column, into)` | Starts at 1 for the smallest number. |
| `sheet.zscore(column, into)` | Distance from the mean, in standard deviations. |
| `sheet.minmax(column, into)` | A scale from 0 to 1. |
| `sheet.bin(column, n, into)` | Equal-width bin numbers, starting at 0. |
| `sheet.qcut(column, n, into)` | Equal-count bin numbers, starting at 0. |
| `sheet.ntile(column, n, into)` | Tile numbers from `n` equal-count groups. |

`examples/table_edit.strand` edits one cell and writes the sheet. `examples/csv.strand` prints a small grid.

## Queries

A query result is the same kind of table, so `sheet['name']` and the other column calls work on it.

```strand
sheet = query_sqlite('shop.db', 'select name, n from item order by name')
print(sheet['name'])
sheet.free()
```

## Preset files

An opener returns a value. The file does not change until a writer runs. Put the value in a variable and use that variable for every later call.

`open_<type>(path)` opens that file type. The type is the extension, so any suffix is a call: `open_png`, `open_mp3`, `open_yaml`, `open_py`, `open_log`. `open_file(path)` reads the extension and returns the same value. A relative path is found in the project folder. A full path, including one copied from the file explorer, is opened where it is. Write a copied Windows path as `r'C:\Users\ada\scores.csv'` so the backslashes stay. Quotes around a copied path are ignored. A path kept in a variable works the same way when that variable was set to the path text. A run looks for a relative path in the project folder.

Storing a value writes nothing. In a `.strand` file, Run shows the value named on the last line when the program does not call `print`. In a notebook, an assignment shows nothing, and the last expression of the cell is shown. `print` shows a value in the same place. A table, and CSV or TSV text with equal columns, is a spreadsheet there: letters across the top, row numbers down the side, and the cells scroll inside the grid. A later table with a different width is another sheet. On the command line a grid is one `["cell", "cell"]` row per line, and an empty cell is `""`. `print(data.len(pic))` is the size of a binary file, because a zero byte inside those bytes ends `print`.

| Call | Result |
| --- | --- |
| `open_file` on those types, and `open_csv` `open_tsv` `open_tab` `open_ini` `open_json` `open_xlsx` `open_xlsm` | A table. The IDE and a notebook show a scrollable sheet. |
| `open_zip` `open_jar` `open_war` `open_ear` `open_apk` `open_cbz` | A table of `name` and `size`. `print` is a spreadsheet too. |
| `open_txt` `open_md` `open_html` `open_xml` `open_yaml` `open_py` `open_log`, and other source, markup, and config types | The file text. `print` writes that text. |
| `open_pdf` `open_docx` | The text extracted from the document. |
| `open_png` `open_jpg` `open_mp3` `open_mp4` `open_exe`, and every other type | The raw bytes. Print `data.len`. |

A source extension returns the file text. `open_ipynb` and `open_nb` return the code cells and leave the markdown cells out. A suffix that is not listed above is still a call: text when the bytes look like text, and raw bytes otherwise. The second argument is an encoding for text, or a sheet name for `open_xlsx`. A missing file returns `null`. `open_htm` is `open_html`. `open_jpg` is `open_jpeg`. `examples/open_kinds.strand` prints one file of each kind.

`write_csv(sheet)` returns the CSV text of the variable. `write_csv('out.csv', sheet)` writes a new file and returns the byte count, or `-1`. `sheet.csv()` is the same text. `write_tsv`, `write_ini`, and `write_json` do the same for their formats. `examples/table_edit.strand` edits a cell and writes the sheet. An optional encoding is the last argument of the file form: `write_text('wide.txt', 'Ada', 'utf-16le')`.

`write_text` always takes a path, because a text variable already is the information. `write_xlsx`, `write_docx`, and `write_pdf` also take a path. Export a sheet's information with `sheet.csv()`.

Encodings are `utf-8`, `utf-8-sig`, `utf-16`, `utf-16le`, `utf-16be`, `latin-1`, `windows-1252`, and `ascii`. With no encoding, a BOM wins and is not part of the text, so `write_text('wide.txt', 'Ada', 'utf-16le')` then `open_txt('wide.txt')` prints `Ada`. Otherwise the bytes are UTF-8, and invalid UTF-8 is read as Windows-1252. The variable is always UTF-8.

Text from `open_txt`, `open_html`, `open_docx`, `open_pdf`, `open_zip_text`, `env`, `hostname`, `user_name`, `os_name`, `run`, and the path calls has these methods. Case changes are ASCII. `sheet.lower()` is an error. The column form is `lower_col`.

| Call | Result |
| --- | --- |
| `note.len()` | The number of bytes. |
| `note.slice(start, length)` | New text from `start`, for `length` bytes. |
| `note.find(needle)` | The byte index, or `-1`. |
| `note.count(needle)` | How many times the needle appears. |
| `note.contains(needle)` `note.starts` `note.ends` | `true` or `false`. |
| `note.lower()` `note.upper()` `note.trim()` | New text. |
| `note.replace(find, repl)` | New text, with the first match changed. |
| `note.replace_all(find, repl)` | New text, with every match changed. |
| `note.lines()` | A one-column table named `line`. |
| `note.split(separator)` | A one-column table named `part`. |
| `text_join(sheet, separator)` | Text built from a one-column table. |
| `html_text(markup)` | New text with the tags removed. |

Bytes from `open_bytes` stay raw. `bytes_find(data, needle)` returns an index. `bytes_slice(data, start, length)` and `bytes_replace(data, find, repl)` return bytes. `data.len` is the size, because a zero byte inside those bytes ends `print`. `lower` and `lines` are for text.

Every grid is a table: `open_file`, the typed `open_csv`, `open_tsv`, `open_ini`, `open_json`, and `open_xlsx` calls, and every `query_` call. `csv` and `table` are the same module. `sheet[row, col] = text` writes a cell, and a number writes the numeric cell.

`open_ini` is columns `section`, `key`, and `value`, with those names in row 0. `write_ini` fails unless the table still has those three columns, and it skips that name row. `open_zip` and the other archive openers are columns `name` and `size`. `list_folder`, `list_files`, and `list_dirs` are `name` and `kind`. `list_env` is `name` and `value`. `find_files` is `path`. `lines` is `line`. `split` is `part`. `open_json` accepts a top-level array of flat objects, an array of arrays, or an array of values. Nested values stay text. `open_xlsx(path)` is the first sheet. `open_xlsx(path, 'Sheet1')` selects a name, ignoring letter case. A name that is not in the workbook opens the first sheet. The first open of a workbook reads every sheet, and a later open of that same path uses that read. Formulas, charts, and styling are dropped. A blank cell prints as `""` on the command line and as an empty cell in the IDE spreadsheet. `write_xlsx` writes the table you edited as one sheet named `Sheet1`. `write_book(path, a, 'One', b, 'Two')` writes two sheets. `read_rows(path, start, count)` keeps the header and a window of data rows from a csv or tsv. `start` is the first data row, counting from 0. An xlsx is still the whole sheet. `failed(sheet)` is true when that table is the one-column `error` result from a query. `assert(cond)` stops the program when `cond` is 0. `assert(cond, 'message')` writes that message.

`open_docx` is the paragraph text. `write_docx` stores new text and does not keep styles or images. `open_pdf` extracts text from simple content streams. It does not render a page or read a scan. `write_pdf` writes that text as a plain one-font PDF. `list_zip` is a snapshot of `name` and `size`. `open_zip_text(path, name)`, `extract_zip(path, folder)`, and `add_zip(path, name, text)` read or change the archive.

`list_folder`, `list_files`, `list_dirs`, `find_files`, and `list_env` are snapshots. Sorting or `set` changes the variable only. `rename`, `copy_file`, `copy_tree`, `remove_file`, `remove_folder`, `remove_tree`, `make_folder`, `touch`, and `set_env` change the computer. `remove_tree` deletes everything under that folder. `file_exists`, `is_file`, `is_dir`, `file_size`, `file_modified`, and `cpu_count` are a bool or a number, not a dataset. `path_join`, `path_name`, `path_parent`, and `path_ext` edit characters. They do not move a file. `run(command)` and `run(command, input)` return the command's standard output. `file.open` stays the low-level handle and is not a table.

## Databases, warehouses, and cloud

`query_sqlite(path, sql)` runs one SQL statement and returns a table. It uses the same sheet as any other table. The call is the database. A missing tool or a failed statement returns a one-column table named `error`. Short names are the same call: `query_sqlite3`, `query_pg`, `query_postgresql`, `query_mariadb`, `query_mssql`, `query_mssqlserver`, and `query_bq`.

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

## Numeric arrays

`data` is a module of numeric arrays, not a table. These are the calls. The Systems tab is where `parallel for` uses them.

| Call | Result |
| --- | --- |
| `data.int(count)` | A pointer to `count` zeroed whole numbers. `data.i64` is the same call. |
| `data.float(count)` | A pointer to `count` zeroed floats. `data.f64` is the same call. |
| `data.f32(count)` | A pointer to `count` zeroed `f32` values, the size a GPU buffer uses. |
| `data.bytes(count)` | `count` bytes. The result is text, so a zero byte ends `print`. |
| `data.len(array)` | The count stored in front of a `data.int`, `data.float`, `data.f32`, or `data.bytes` array. |
| `data.sum(array)` | The sum of a `*int`, `*float`, or `*f32`. Call it after a parallel loop. |
| `data.free(array)` | Releases that array. It does not release `alloc`. |

A negative count, or an allocation the system cannot make, returns `null`.

<!-- tab: Systems -->

# Systems

`file`, `thread`, `data`, and `math` are modules. They are not variables. Copy the calls in the sections below. The names do not change from program to program. Use `parallel for` when each index owns its own element. Use `thread.spawn` when one extra function should run beside the caller. Join every spawn.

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

`parallel for` is the ordinary way to use every processor. When `nvcc` is installed, a program and a notebook split the iteration count by the CPU core count plus the GPU's CUDA core count, and the two sides run at the same time. The loop body is the work. There is no `gpu` function to write. When `nvcc` is missing, or the body uses `atomic` or calls another function, the whole range stays on the thread pool. The pool is persistent. If a parallel loop is already running on the pool, the new loop uses a private team of threads so the two cannot deadlock. Ranges smaller than 8192 iterations run on the calling thread when the GPU is not used. Numeric filters and numeric column updates of 1024 data rows or more use the same CUDA cores. `sum`, `min`, and `max` of a numeric column of that length run on those cores as well. `data.dot` and `data.matmul` split a `data.f32` buffer the same way `parallel for` does. Text filters, files, joins, and fits stay on the CPU. The green arc is that program's share of the CPU cores, and the amber arc is the share of the run the GPU kernels occupied. The number is the larger of the two. A program that used the GPU is linked with it and carries the CUDA runtime beside the exe. A program that did not stays on the C compiler and does not need that runtime.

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

Inside a `gpu` function the body may use numeric types, pointers, `if`, `while`, serial `for`, calls to other `gpu` functions, and math calls such as `sqrt`, `sin`, and `cos`. It may not allocate, free, print, spawn, join, touch files, use atomics, `overlap`, or `parallel for`.

A call to a `gpu` function from ordinary code launches the kernel. A call from another `gpu` function is an ordinary device call on the same thread.

```strand
overlap:
  cpu: fill(a, n, 1.0)
  gpu: scale(b, n, 2.0)
end
```

`overlap` is for different host work beside one `gpu` call. The `gpu` call still splits its own elements across the CPU and the GPU. `overlap` starts that call, runs the `cpu` block on the caller, then joins. Arguments to the `gpu` call are captured before either side runs. The `cpu` block may contain any ordinary statements. The `gpu` block is exactly one `gpu` function call. The two sides must not free or mutate the same memory. When CUDA is not used, the `gpu` call runs on its own threads at the same time as the `cpu` block, via the thread pool or a private team.

With CUDA, the generated `.cu` file defines an `extern "C"` launcher per `gpu` function. The host binary calls that launcher instead of the thread-pool fallback.
