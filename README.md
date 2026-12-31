# Strand

Strand is a small systems language. A program compiles ahead of time to C, then to a native binary with `gcc` or `clang` at `-O3`. When the NVIDIA compiler `nvcc` is installed, numeric `parallel for` loops and `gpu` functions also run on the GPU. There is no virtual machine and no garbage collector.

One file can hold systems code, a table, and threads. [Strand Navigator](#navigator) is the desktop app: an editor, a notebook, this language's guide, and the toolchain.

The language is at version 0.1. It is usable and still growing. It is not a finished substitute for C. A borrow checker, inline assembly, self-hosting, and automatic GPU placement of ordinary pointer-chasing code are out of scope. The full guide is [docs/language.md](docs/language.md).

## Requirements

- Rust, stable. On Windows this repo pins `stable-x86_64-pc-windows-gnu` in `rust-toolchain.toml`.
- `gcc` or `clang` on `PATH`. `strandc` uses the first one that can link a small C program.
- Optional: `nvcc` and the CUDA toolkit. Without them, `parallel for` stays on the CPU thread pool.

## Build

From the repository root:

```text
cargo build --release --manifest-path compiler/Cargo.toml
```

That builds two programs in `compiler/target/release/`:

| Program | What it does |
| --- | --- |
| `strandc` | Compile a `.strand` file to a native executable. |
| `strand-nav` | Serve the Navigator IDE on `127.0.0.1`. |

Compile and run the hello program:

```text
compiler/target/release/strandc examples/hello.strand -o hello.exe
hello.exe
```

Other compiler flags:

```text
strandc program.strand --check      typecheck only
strandc program.strand --emit-c program.c
strandc program.strand --cpu        keep parallel for on the CPU
```

Generated C is written beside the executable. A sibling `.cu` file is written when a loop or a `gpu` function can run on the GPU. `--cpu` still emits that CUDA source, and the link stays on the C compiler.

## Navigator

```text
compiler/target/release/strand-nav
```

The app opens a browser. Projects are folders under `.strand/projects` in your home directory. A project holds `.strand` programs, `.snb` notebooks, and other source files. Use `import 'helpers'` to share functions and types across `.strand` files.

| Button | What it does |
| --- | --- |
| Check | Typecheck the open file. Nothing is linked or run. |
| Emit C | Write the generated C, and CUDA when the program uses the GPU. |
| Build | Link a native executable next to the file. It does not run it. |
| Run | Build, then run the program and show its output. A program stops after 20 seconds unless `"timeout"` in `project.json` says otherwise. |
| Stop | End a running web app. It is there while one runs. |

The Preview tab shows what a program made. A web app opens there and runs until you press Stop, run again, or leave the project. A report written as HTML opens there after the run. Charts saved as SVG or PNG appear under the printed output, and every file the run wrote is listed below that.

Ctrl+K searches projects, files, commands, templates, and the guide. Ctrl+B collapses the sidebar and Ctrl+J collapses the output panel. Documentation in the sidebar is [docs/language.md](docs/language.md).

Hover a button for the same note. Run is the everyday button. Build is the one to use when you want the executable and do not want the program to start.

The gauge on the output panel is the program that just finished, and that process only. The green arc is its share of the CPU cores. 100% means every CPU core was busy for the whole run. When a GPU is present, the amber arc is how much of the run its kernels occupied.

## The language

A source file is the program. Statements at the top level are `main`. `def` and `fn` are the same keyword. `=` on a name that does not exist yet declares it.

```strand
print(42)

def add(a: int, b: int) -> int:
  a + b

print(add(20, 22))
```

A function written with `->` returns the last expression that has no semicolon. `n;` throws that value away. `return` still returns from the middle of a function. A function with no `->`, including the program itself, does not do this, so a final `print` stays a print.

`//` line comments and `/* */` block comments are whitespace. A colon introduces a single statement or a multi-statement block closed with `end`. `:` ... `end` blocks nest to arbitrary depth across `def`, `if`/`elif`/`else`, `while`, `for`, `parallel for`, `match`, `switch`, and `overlap` — with zero indentation or whitespace sensitivity and no braces required. `{ }` braces also work optionally.

### Types

| Type | Meaning |
| --- | --- |
| `int` | A whole number. `i64` is the same type. |
| `float` | A fractional number. `f64` is the same type. |
| `byte` | One byte, from -128 to 127. `i8` is the same type. |
| `i32`, `f32` | The smaller integer and the smaller float. GPU buffers use `f32`. |
| `bool` | `true` or `false`. Conditions must be `bool`. Integers are not truthy. |
| `text` | A string. `'hello'` is `text`. A zero byte ends it. |
| `table` | A grid from a csv, tsv, json, ini, xlsx, or a query. |
| `*T` | A pointer to `T`. `null` is a pointer. |
| a struct or enum name | A named product or a named sum. |

Arithmetic wraps. `as` converts the way a C cast does. `sizeof(T)` is a byte count.

### Tables

```strand
sheet = open_file(r'C:\Users\ada\book.xlsx')
print(sheet['name'])
print(sheet.sum('score'))
```

`open_file` reads csv, tsv, json, ini, and xlsx into one table. The file is read when the call runs. The value in the variable is the table. On the command line a table prints one `[...]` row per line. In the IDE it is a scrollable sheet. [examples/csv.strand](examples/csv.strand) and [examples/frame.strand](examples/frame.strand) are the short programs. The Data section of the guide lists the calls and which of them use more than one core.

### Structs, enums, and reflection

```strand
struct Point:
  x: int
  y: int
end

enum Shape:
  Circle(r: float)
  Rect(w: float, h: float)
  Empty
end

def area(s: Shape) -> float:
  match s:
  case Circle(r):
    3.0 * r * r
  case Rect(w, h):
    w * h
  case Empty:
    0.0
  end
end
```

`Circle(2.0)` and `Empty()` build a case. `match` binds the fields of the case that is present. Every case is required unless there is an `else`.

`type_name(value)` is the type. `variant(value)` is the active case. `is_case(value, 'Circle')` is `true` or `false`. `fields(value)` is a `name,value` table of up to 8 fields. [examples/adt.strand](examples/adt.strand) is a complete program.

### Threads and the GPU

`spawn` starts an OS thread and `join` waits for it. Shared integers use `atomic`. `parallel for` is checked: the compiler rejects it unless the iterations are independent or the loop is a `reduce`. With `nvcc`, that loop splits its iterations between the CPU cores and the GPU. Without `nvcc`, the whole range stays on the thread pool.

```strand
total = 0
parallel for i in range(n) reduce total:
  total += 1
```

A `gpu` function runs on the device. `overlap` runs a CPU block beside one GPU call. [examples/parallel.strand](examples/parallel.strand), [examples/gpu.strand](examples/gpu.strand), and [examples/easy.strand](examples/easy.strand) cover those three shapes.

### Notebooks

A `.snb` file is a notebook, not a program. `%%` starts a code cell and `%% md` starts a note. Running a cell runs that cell together with the cells that already have a check. A cell you have not run is left out. Restart clears every check. [examples/notes.snb](examples/notes.snb) is a small one.

### Calling C

```strand
extern def puts(s: text) -> i32
```

The generated C uses that name and those parameter types. The same C compiler that links Strand links the C function. Variadic C functions are not declared this way.

## Examples

Every file in [examples/](examples/) compiles. These are the ones to read first:

| File | What it shows |
| --- | --- |
| [hello.strand](examples/hello.strand) | A one-line program. |
| [control.strand](examples/control.strand) | `while` and `if`. |
| [adt.strand](examples/adt.strand) | Enums, `match`, and reflection. |
| [next.strand](examples/next.strand) | A struct, `switch`, and `format`. |
| [csv.strand](examples/csv.strand) | Open a table. |
| [frame.strand](examples/frame.strand) | Filter, group, and join. |
| [parallel.strand](examples/parallel.strand) | A checked parallel loop. |
| [gpu.strand](examples/gpu.strand) | A function on the GPU. |
| [conjunction.strand](examples/conjunction.strand) | All-pairs conjunction screen, using sqrt. |
| [nbody.strand](examples/nbody.strand) | Gravity with sqrt, and a Lennard-Jones force. |
| [swarm.strand](examples/swarm.strand) | Drone keep-out screen with hypot, one tick at a time. |
| [migrate.strand](examples/migrate.strand) | Kirchhoff sum from a sqrt travel time, and a cone-beam slab. |
| [align.strand](examples/align.strand) | All-pairs Smith-Waterman. |
| [sequences.strand](examples/sequences.strand) | Smith-Waterman on 48 real influenza HA sequences. |
| [ships.strand](examples/ships.strand) | Neighbor screen of 2048 NOAA AIS positions, using hypot. |
| [stars.strand](examples/stars.strand) | Neighbor screen of 2048 HYG stars, using acos. |
| [quakes.strand](examples/quakes.strand) | Neighbor screen of a USGS earthquake month, using sqrt. |
| [live.strand](examples/live.strand) | Live USGS week feed. Latitude is converted with cos. |
| [json_api.strand](examples/json_api.strand) | Two USGS JSON calls. One field each, through json_get. |
| [post_api.strand](examples/post_api.strand) | POST JSON and an Authorization header. The echo returns the name. |
| [tcp.strand](examples/tcp.strand) | A socket to example.com port 80. Prints the status line. |
| [serve.strand](examples/serve.strand) | Answers one local request as CSV, or JSON when the request says json. |
| [math.strand](examples/math.strand) | sin, cos, sqrt, and the other numeric calls. |
| [notes.snb](examples/notes.snb) | A notebook. |

## How a program is compiled

`strandc` does not interpret the program.

1. `compiler/src/lexer.rs` turns the source into tokens.
2. `compiler/src/parser.rs` builds the syntax tree in `ast.rs`.
3. `compiler/src/check.rs` typechecks it and lowers it to the IR in `ir.rs`.
4. `compiler/src/codegen.rs` writes C, and CUDA when the program uses the GPU.
5. `compiler/src/lib.rs` asks `gcc` or `clang` to compile that C with the runtime. If the program uses the GPU and `nvcc` exists, `nvcc` does the link instead. The runtime is compiled once and its objects are kept in `%LOCALAPPDATA%\strand\runtime` (`~/.cache/strand/runtime` elsewhere). An edit under `runtime/` or a different compiler makes a new set.

The runtime linked into every program is `runtime/strand_rt.c`, plus `strand_files.c`, `strand_extra.c`, `strand_model.c`, and `strand_office.c`. GPU kernels are in `runtime/strand_gpu.cu`. Declarations shared with the generated code are in `runtime/strand_rt.h`.

The Navigator is `compiler/src/bin/strand-nav/`. Its page is `ui.html`, which the app reads from disk, so a layout change shows up on refresh. A change to the parser, the checker, or codegen is inside the binary and needs a rebuild.

## Contributing

Contributions are welcome. A useful change is small enough that a reviewer can see the user-facing result and the test that proves it.

1. Branch from `main`.
2. Keep the pull request to one change.
3. Add a test in `compiler/tests/run.rs`. Run that test, not the whole suite:

```text
cargo test --manifest-path compiler/Cargo.toml --test run <name> -- --test-threads=1
```

The `compile()` helper in that file passes `--cpu`. A test that must use the GPU should not.

Sample data and the small C programs those tests compare against are in `test files/`. That folder also holds the influenza, ship, star, and earthquake snapshots. The compiler, runtime, examples, and guide stay outside that folder.

4. When the language changes, update [docs/language.md](docs/language.md) and add a short program under `examples/`. Point the guide at that file instead of pasting a long program into the guide.
5. Open a pull request. Say what a user can do after the change, and which test you ran.

### Where the change goes

| You are adding | Start here |
| --- | --- |
| A keyword or a piece of syntax | `lexer.rs`, `parser.rs`, `ast.rs` |
| A type rule or a new call | `check.rs`, then `ir.rs` if the IR needs a new node |
| Generated C for that call | `codegen.rs` |
| Behavior at run time | A prototype in `runtime/strand_rt.h`, and the body in `runtime/strand_extra.c` or the runtime file that already owns that area |
| A GPU kernel | `runtime/strand_gpu.cu`, and the CPU path that runs when `nvcc` is absent |
| An IDE change | `compiler/src/bin/strand-nav/` |

A new call needs a checker arm and a codegen arm. A name that is only in the runtime is not yet a Strand function.

### What a change should preserve

- CPU programs link with `gcc` or `clang`. Do not require MSVC `link.exe` for that path. On Windows, `nvcc` still needs the Microsoft compiler for CUDA host code. Do not point `nvcc` at `gcc`.
- Generated C has to be C that MSVC can compile when `nvcc` is the linker. No statement expressions and no compound literals.
- `parallel for` stays rejected when the iterations can race, unless the loop is a reduction or the write is atomic.
- The gauge measures the program that just ran. It does not measure the rest of the machine.

### Out of scope

A garbage collector, a borrow checker, a bytecode interpreter, macros, `eval`, and inline assembly. Reflection in Strand is `type_name`, `variant`, `is_case`, and `fields`. It is resolved while the program compiles.

## License

Copyright 2026 EnzoZirotti.

Strand is licensed under either of these, at your option:

- [Apache License, Version 2.0](LICENSE-APACHE)
- [MIT license](LICENSE-MIT)

The license covers the code. It does not grant the Strand name. A fork that is not this project needs its own name. Programs you write in Strand are yours. You can sell them, and you can sell support or a product built around the language.
