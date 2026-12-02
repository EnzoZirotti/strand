mod check;
mod codegen;
mod error;
mod ir;
mod lexer;
mod parser;

pub mod ast;

use std::path::{Path, PathBuf};
use std::process::Command;
#[cfg(windows)]
use std::os::windows::process::CommandExt;

pub use error::{CompileError, Result};

pub fn compile_str(src: &str) -> Result<ir::Program> {
    let tokens = lexer::lex(src)?;
    let ast = parser::parse(&tokens)?;
    check::check(ast)
}

pub struct ProgramInfo {
    pub has_main: bool,
    pub has_gpu: bool,
}

pub fn inspect(src: &str) -> Result<ProgramInfo> {
    let program = compile_str(src)?;
    Ok(ProgramInfo {
        has_main: program.functions.iter().any(|function| function.name == "main"),
        has_gpu: program.functions.iter().any(|function| function.gpu),
    })
}

/// A notebook cell shows its last expression. An assignment, and a call that
/// returns nothing, stay as they were written.
pub fn notebook_cell(src: &str) -> String {
    let Ok(tokens) = lexer::lex(src) else {
        return src.to_string();
    };
    let Ok(program) = parser::parse(&tokens) else {
        return src.to_string();
    };
    let Some(body) = program.items.iter().find_map(|item| match item {
        ast::Item::Function { name, body, .. } if name == "main" => Some(body),
        _ => None,
    }) else {
        return src.to_string();
    };
    let Some(stmt) = body.last() else {
        return src.to_string();
    };
    let ast::StmtKind::Expr(expr) = &stmt.kind else {
        return src.to_string();
    };
    if !expr_is_shown(expr) {
        return src.to_string();
    }
    let start = byte_at(src, stmt.span.line, stmt.span.col);
    if start > src.len() {
        return src.to_string();
    }
    let end = stmt_end(src, start);
    if end < start {
        return src.to_string();
    }
    let expr = src[start..end].trim_end();
    let gap = if src[end..].starts_with("//") || src[end..].starts_with("/*") {
        " "
    } else {
        ""
    };
    let mut out = String::new();
    out.push_str(&src[..start]);
    out.push_str("print(");
    out.push_str(expr);
    out.push(')');
    out.push_str(gap);
    out.push_str(&src[end..]);
    out
}

fn expr_is_shown(expr: &ast::Expr) -> bool {
    match &expr.kind {
        ast::ExprKind::Call { name, .. } => name != "print" && !call_returns_void(name),
        ast::ExprKind::Spawn { .. } => true,
        _ => true,
    }
}

fn call_returns_void(name: &str) -> bool {
    matches!(
        name,
        "free"
            | "value_free"
            | "csv_free"
            | "data_free"
            | "close"
            | "join"
            | "csv_add_row"
            | "csv_add_col"
            | "csv_clear"
            | "csv_drop_row"
            | "csv_drop_col"
            | "csv_set"
            | "csv_set_num"
            | "csv_fill"
            | "csv_rename"
            | "csv_calc"
            | "csv_cumsum"
            | "csv_rank"
            | "csv_clip"
            | "csv_round_col"
            | "csv_pow_col"
            | "csv_abs_col"
            | "csv_scale_col"
            | "csv_add_col_num"
            | "csv_bin"
            | "csv_qcut"
            | "csv_ntile"
            | "csv_replace"
            | "csv_lower_col"
            | "csv_upper_col"
            | "csv_trim_col"
            | "csv_fill_down"
            | "csv_fill_up"
            | "csv_log_col"
            | "csv_log10_col"
            | "csv_exp_col"
            | "csv_sqrt_col"
            | "csv_shift"
            | "csv_rolling_mean"
            | "csv_rolling_sum"
            | "csv_diff"
            | "csv_pct"
            | "csv_zscore"
            | "csv_predict"
            | "csv_resid"
            | "csv_ewma"
            | "csv_kmeans"
            | "csv_mark"
            | "csv_apply_line"
            | "csv_date_col"
            | "csv_replace_part"
            | "assert"
            | "csv_minmax"
            | "csv_percent_rank"
            | "csv_dense_rank"
            | "csv_row_number"
            | "csv_cumprod"
            | "csv_cummin"
            | "csv_cummax"
            | "csv_coalesce"
            | "atomic_store"
    )
}

fn byte_at(src: &str, line: u32, col: u32) -> usize {
    let mut current_line = 1u32;
    let mut current_col = 1u32;
    for (index, byte) in src.bytes().enumerate() {
        if current_line == line && current_col == col {
            return index;
        }
        if byte == b'\n' {
            current_line += 1;
            current_col = 1;
        } else {
            current_col += 1;
        }
    }
    src.len()
}

fn stmt_end(src: &str, start: usize) -> usize {
    let bytes = src.as_bytes();
    let mut i = start;
    let mut paren = 0i32;
    let mut bracket = 0i32;
    let mut brace = 0i32;
    while i < bytes.len() {
        if bytes[i] == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'/' {
            if paren == 0 && bracket == 0 && brace == 0 {
                return i;
            }
            while i < bytes.len() && bytes[i] != b'\n' {
                i += 1;
            }
            continue;
        }
        if bytes[i] == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'*' {
            if paren == 0 && bracket == 0 && brace == 0 {
                return i;
            }
            i += 2;
            while i + 1 < bytes.len() && !(bytes[i] == b'*' && bytes[i + 1] == b'/') {
                i += 1;
            }
            i = (i + 2).min(bytes.len());
            continue;
        }
        if bytes[i] == b'\'' || bytes[i] == b'"' || (matches!(bytes[i], b'r' | b'R') && i + 1 < bytes.len() && matches!(bytes[i + 1], b'\'' | b'"') && (i == 0 || !(bytes[i - 1].is_ascii_alphanumeric() || bytes[i - 1] == b'_'))) {
            let quote = if bytes[i] == b'r' || bytes[i] == b'R' {
                i += 1;
                bytes[i]
            } else {
                bytes[i]
            };
            let raw = i > start && (bytes[i - 1] == b'r' || bytes[i - 1] == b'R');
            i += 1;
            while i < bytes.len() && bytes[i] != quote && bytes[i] != b'\n' {
                if !raw && bytes[i] == b'\\' {
                    i += 1;
                    if i < bytes.len() && bytes[i] == b'x' {
                        i += 2;
                    }
                }
                if i < bytes.len() {
                    i += 1;
                }
            }
            if i < bytes.len() && bytes[i] == quote {
                i += 1;
            }
            continue;
        }
        if (bytes[i] == b'\n' || bytes[i] == b';') && paren == 0 && bracket == 0 && brace == 0 {
            return i;
        }
        match bytes[i] {
            b'(' => paren += 1,
            b')' => paren -= 1,
            b'[' => bracket += 1,
            b']' => bracket -= 1,
            b'{' => brace += 1,
            b'}' => brace -= 1,
            _ => {}
        }
        i += 1;
    }
    i
}

pub fn emit(program: &ir::Program, header: &str) -> codegen::Emitted {
    codegen::emit(program, header)
}

pub fn runtime_dir() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../runtime")
}

pub fn find_c_compiler() -> Option<PathBuf> {
    static CACHED: std::sync::OnceLock<Option<PathBuf>> = std::sync::OnceLock::new();
    CACHED.get_or_init(probe_c_compiler).clone()
}

fn probe_c_compiler() -> Option<PathBuf> {
    let mut candidates = vec![
        PathBuf::from("gcc"),
        PathBuf::from("clang"),
        PathBuf::from("cc"),
        PathBuf::from(r"C:\Program Files\LLVM\bin\clang.exe"),
    ];
    if let Ok(entries) = std::fs::read_dir(r"C:\Program Files\WinLibs") {
        for entry in entries.flatten() {
            let gcc = entry.path().join("mingw64").join("bin").join("gcc.exe");
            if gcc.exists() {
                candidates.insert(0, gcc);
            }
        }
    }
    if let Ok(local) = std::env::var("LOCALAPPDATA") {
        let packages = PathBuf::from(local).join("Microsoft").join("WinGet").join("Packages");
        if let Ok(entries) = std::fs::read_dir(packages) {
            for entry in entries.flatten() {
                let gcc = entry.path().join("mingw64").join("bin").join("gcc.exe");
                if gcc.exists() {
                    candidates.insert(0, gcc);
                }
            }
        }
    }
    candidates.into_iter().find(|path| compiler_can_link(path))
}

fn compiler_can_link(path: &Path) -> bool {
    let dir = std::env::temp_dir().join("strand-cc-probe");
    let _ = std::fs::create_dir_all(&dir);
    let src = dir.join("probe.c");
    let out = dir.join("probe.exe");
    if std::fs::write(&src, "#include <stdio.h>\nint main(void){return 0;}\n").is_err() {
        return false;
    }
    Command::new(path)
        .arg("-std=c11")
        .arg("-o")
        .arg(&out)
        .arg(&src)
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .status()
        .map(|status| status.success())
        .unwrap_or(false)
}

pub fn find_nvcc() -> Option<PathBuf> {
    if command_ok("nvcc") {
        return Some(PathBuf::from("nvcc"));
    }
    let root = PathBuf::from(r"C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA");
    let entries = std::fs::read_dir(&root).ok()?;
    let mut found = None;
    for entry in entries.flatten() {
        let candidate = entry.path().join("bin").join("nvcc.exe");
        if candidate.exists() {
            found = Some(candidate);
        }
    }
    found
}

fn command_ok(name: &str) -> bool {
    Command::new(name)
        .arg("--version")
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .status()
        .map(|status| status.success())
        .unwrap_or(false)
}

struct MsvcEnv {
    vars: Vec<(String, String)>,
    cl_dir: PathBuf,
}

fn windows_sdk() -> Option<(String, String)> {
    let root = PathBuf::from(r"C:\Program Files (x86)\Windows Kits\10");
    let mut versions = Vec::new();
    for entry in std::fs::read_dir(root.join("Include")).ok()?.flatten() {
        let name = entry.file_name().to_string_lossy().to_string();
        if name.starts_with("10.") {
            versions.push(name);
        }
    }
    versions.sort();
    let ver = versions.pop()?;
    let root = root.display();
    let include = format!("{root}\\Include\\{ver}\\ucrt;{root}\\Include\\{ver}\\um;{root}\\Include\\{ver}\\shared");
    let lib = format!("{root}\\Lib\\{ver}\\ucrt\\x64;{root}\\Lib\\{ver}\\um\\x64");
    Some((include, lib))
}

fn extend_env(vars: &mut Vec<(String, String)>, key: &str, extra: &str, marker: &str) {
    if let Some((_, value)) = vars.iter_mut().find(|(name, _)| name.eq_ignore_ascii_case(key)) {
        if value.to_ascii_lowercase().contains(&marker.to_ascii_lowercase()) {
            return;
        }
        if !value.is_empty() && !value.ends_with(';') {
            value.push(';');
        }
        value.push_str(extra);
    } else {
        vars.push((key.to_string(), extra.to_string()));
    }
}

fn find_vcvars64() -> Option<PathBuf> {
    let vswhere = PathBuf::from(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe");
    if !vswhere.exists() {
        return None;
    }
    let output = Command::new(&vswhere)
        .args([
            "-latest",
            "-products",
            "*",
            "-requires",
            "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
            "-property",
            "installationPath",
        ])
        .output()
        .ok()?;
    if !output.status.success() {
        return None;
    }
    let text = String::from_utf8_lossy(&output.stdout);
    let install = text.lines().next().unwrap_or("").trim();
    if install.is_empty() {
        return None;
    }
    let bat = PathBuf::from(install).join(r"VC\Auxiliary\Build\vcvars64.bat");
    bat.exists().then_some(bat)
}

/// nvcc on Windows compiles the host half with cl.exe. The Visual C++ environment
/// supplies that compiler, the Windows SDK, and link.exe. Programs stay on gcc
/// when this environment is not installed.
fn msvc_env() -> Option<MsvcEnv> {
    let vcvars = find_vcvars64()?;
    let mut vc = Command::new("cmd");
    #[cfg(windows)]
    {
        // cmd.exe treats quotes in a CreateProcess argument specially. Pass the
        // text through without Rust's extra escaping.
        vc.raw_arg("/c");
        vc.raw_arg(format!("call \"{}\" >nul && set", vcvars.display()));
    }
    let output = vc.output().ok()?;
    if !output.status.success() {
        return None;
    }
    let text = String::from_utf8_lossy(&output.stdout);
    let mut vars = Vec::new();
    let mut path = None;
    for line in text.lines() {
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        let key = key.trim();
        let value = value.trim();
        if key.is_empty() || key.starts_with('=') {
            continue;
        }
        if key.eq_ignore_ascii_case("PATH") {
            path = Some(value.to_string());
        }
        vars.push((key.to_string(), value.to_string()));
    }
    if let Some((sdk_inc, sdk_lib)) = windows_sdk() {
        extend_env(&mut vars, "INCLUDE", &sdk_inc, "\\ucrt");
        extend_env(&mut vars, "LIB", &sdk_lib, "\\ucrt\\");
    }
    let path = path?;
    let cl_dir = path
        .split(';')
        .map(str::trim)
        .filter(|dir| !dir.is_empty())
        .map(PathBuf::from)
        .find(|dir| dir.join("cl.exe").is_file())?;
    Some(MsvcEnv { vars, cl_dir })
}

pub struct Options {
    pub input: PathBuf,
    pub output: Option<PathBuf>,
    pub emit_c: Option<PathBuf>,
    pub check_only: bool,
    pub force_cpu: bool,
}

pub fn drive(opts: &Options) -> std::result::Result<(), String> {
    let src = std::fs::read_to_string(&opts.input)
        .map_err(|err| format!("cannot read {}: {err}", opts.input.display()))?;
    let program = compile_str(&src).map_err(|err| {
        format!(
            "{}:{}:{}: error: {}",
            opts.input.display(),
            err.line,
            err.col,
            err.message
        )
    })?;
    if opts.check_only {
        return Ok(());
    }
    if !program.functions.iter().any(|function| function.name == "main") && opts.output.is_some()
    {
        return Err(format!(
            "{}:1:1: error: a program needs fn main() -> i32",
            opts.input.display()
        ));
    }
    let header = runtime_dir().join("strand_rt.h");
    let header = header.canonicalize().unwrap_or(header);
    let header = header.to_string_lossy().replace('\\', "/");
    let header = header.trim_start_matches("//?/").to_string();
    let emitted = emit(&program, &header);
    let wants_link = opts.emit_c.is_none() || opts.output.is_some();
    if !wants_link && opts.emit_c.is_none() {
        return Err("nothing to do".into());
    }
    let output = if wants_link && opts.emit_c.is_none() {
        Some(opts.output.clone().unwrap_or_else(|| default_output(&opts.input)))
    } else {
        opts.output.clone()
    };
    let c_path = if let Some(path) = &opts.emit_c {
        path.clone()
    } else {
        let exe = output.as_ref().unwrap();
        replace_extension(exe, "c")
    };
    if let Some(parent) = c_path.parent() {
        std::fs::create_dir_all(parent).ok();
    }
    std::fs::write(&c_path, &emitted.c).map_err(|err| format!("cannot write {}: {err}", c_path.display()))?;
    let cu_path = if emitted.cuda.is_some() {
        let path = replace_extension(&c_path, "cu");
        std::fs::write(&path, emitted.cuda.as_deref().unwrap())
            .map_err(|err| format!("cannot write {}: {err}", path.display()))?;
        Some(path)
    } else {
        None
    };
    let Some(output) = output else {
        return Ok(());
    };
    if !program.functions.iter().any(|function| function.name == "main") {
        return Err(format!(
            "{}:1:1: error: a program needs fn main() -> i32",
            opts.input.display()
        ));
    }
    let cc = find_c_compiler().ok_or("no C compiler that can link was found; install gcc or clang")?;
    let runtime = runtime_dir().join("strand_rt.c");
    let files = runtime_dir().join("strand_files.c");
    let model = runtime_dir().join("strand_model.c");
    let office = runtime_dir().join("strand_office.c");
    let gpu_runtime = runtime_dir().join("strand_gpu.cu");
    if !opts.force_cpu {
        if let Some(nvcc) = find_nvcc() {
            if let Some(msvc) = msvc_env() {
                let mut cmd = Command::new(&nvcc);
                for (key, value) in &msvc.vars {
                    if matches!(key.to_ascii_uppercase().as_str(), "INCLUDE" | "LIB" | "LIBPATH") {
                        cmd.env(key, value);
                    }
                }
                if let Ok(path) = std::env::var("PATH") {
                    cmd.env("PATH", format!("{};{path}", msvc.cl_dir.display()));
                }
                cmd.arg("-O3")
                    .arg("-DSTRAND_CUDA")
                    .arg("-D_CRT_SECURE_NO_WARNINGS")
                    .arg("-D_CRT_NONSTDC_NO_DEPRECATE")
                    .arg("-ccbin")
                    .arg(&msvc.cl_dir)
                    .arg("-o")
                    .arg(&output)
                    .arg(&c_path)
                    .arg(&runtime)
                    .arg(&files)
                    .arg(&model)
                    .arg(&office)
                    .arg(&gpu_runtime);
                if let Some(cu) = cu_path {
                    cmd.arg(cu);
                }
                if cfg!(windows) {
                    cmd.arg("winhttp.lib").arg("advapi32.lib");
                } else {
                    cmd.arg("-pthread").arg("-lm");
                }
                return finish_tool(&mut cmd, &nvcc.to_string_lossy());
            }
        }
    }
    let mut cmd = Command::new(&cc);
    cmd.arg("-std=c11")
        .arg("-O3")
        .arg("-fwrapv")
        .arg("-Wno-unused-parameter")
        .arg("-Wno-unused-function")
        .arg("-o")
        .arg(&output)
        .arg(&c_path)
        .arg(&runtime)
        .arg(&files)
        .arg(&model)
        .arg(&office);
    if cfg!(windows) {
        cmd.arg("-lwinhttp");
    } else {
        cmd.arg("-pthread").arg("-lm");
    }
    finish_tool(&mut cmd, &cc.to_string_lossy())
}

fn finish_tool(cmd: &mut Command, label: &str) -> std::result::Result<(), String> {
    let output = cmd
        .output()
        .map_err(|err| format!("failed to run {label}: {err}"))?;
    if output.status.success() {
        return Ok(());
    }
    let mut detail = String::from_utf8_lossy(&output.stderr).trim().to_string();
    if detail.is_empty() {
        detail = String::from_utf8_lossy(&output.stdout).trim().to_string();
    }
    if detail.is_empty() {
        Err(format!(
            "{label} failed ({}; stderr {} bytes, stdout {} bytes)",
            output.status,
            output.stderr.len(),
            output.stdout.len()
        ))
    } else {
        Err(format!("{label} failed\n{detail}"))
    }
}

fn default_output(input: &Path) -> PathBuf {
    let mut path = input.to_path_buf();
    if cfg!(windows) {
        path.set_extension("exe");
    } else {
        path.set_extension("");
    }
    path
}

fn replace_extension(path: &Path, ext: &str) -> PathBuf {
    let mut path = path.to_path_buf();
    path.set_extension(ext);
    path
}

pub fn drive_args<I>(args: I) -> std::result::Result<(), String>
where
    I: IntoIterator<Item = String>,
{
    let mut input = None;
    let mut output = None;
    let mut emit_c = None;
    let mut check_only = false;
    let mut force_cpu = false;
    let mut it = args.into_iter();
    while let Some(arg) = it.next() {
        match arg.as_str() {
            "-o" => {
                output = Some(PathBuf::from(it.next().ok_or("missing path after -o")?));
            }
            "--emit-c" => {
                emit_c = Some(PathBuf::from(it.next().ok_or("missing path after --emit-c")?));
            }
            "--check" => check_only = true,
            "--cpu" => force_cpu = true,
            "-h" | "--help" => {
                println!(
                    "strandc file.strand [-o out] [--check] [--emit-c file.c] [--cpu]\n\nCompile a Strand program to a native binary through clang -O3."
                );
                return Ok(());
            }
            other if other.starts_with('-') => return Err(format!("unknown option {other}")),
            other => {
                if input.is_some() {
                    return Err("only one source file is supported".into());
                }
                input = Some(PathBuf::from(other));
            }
        }
    }
    let input = input.ok_or("usage: strandc file.strand [-o out] [--check] [--cpu]")?;
    drive(&Options {
        input,
        output,
        emit_c,
        check_only,
        force_cpu,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn assert_ok(src: &str) {
        compile_str(src).unwrap_or_else(|err| panic!("{err}"));
    }

    fn assert_err(src: &str, needle: &str) {
        let err = compile_str(src).expect_err("expected a compile error");
        assert!(
            err.message.contains(needle),
            "error '{}' does not contain '{needle}'",
            err.message
        );
    }

    #[test]
    fn manipulates_tables_text_and_rejects_the_wrong_kind() {
        assert_ok(
            r#"
            fn main {
              sheet := open_csv('scores.csv')
              sheet[1, 1] = '11'
              sheet.set(2, 1, '21')
              ranked := sheet.sort_num(1)
              info := write_csv(ranked)
              write_csv('out.csv', ranked)
              text := open_text('note.txt')
              print(text.lower())
              files := list_folder('.')
              print(file_exists('out.csv'))
              data.free(info)
              data.free(text)
              sheet.free()
              ranked.free()
              files.free()
            }
            "#,
        );
        assert_err("fn main { text := open_text('a') text.sort(0) }", "expects a table");
        assert_err("fn main { sheet := open_csv('a') sheet.lower() }", "expects text");
    }

    #[test]
    fn accepts_python_shapes_without_indentation() {
        assert_ok(
            r#"
            def add(a: int, b: int) -> int:
              return a + b
            def main(): {
              n = add(20, 22)
              missing = None
              if n == 42:
                print(True)
              elif missing is None:
                print(False)
              else:
                print(0)
              total = 0
              for i in range(3):
                total += i
              print(total)
              print(not False and True)
            }
            "#,
        );
        assert_ok(
            r#"
            def add(a: int, b: int) -> int:
              c = a + b
              return c
            end
            total2 = 0
            i = 0
            while i < 3:
              total2 += i
              i += 1
            end
            def twice(n: int) -> int:
              return n + n
            shown = twice(3)
            if shown == 6: print(shown); print(total2)
            "#,
        );
    }

    #[test]
    fn opens_any_file_type_by_name() {
        assert_ok(
            r#"
            note = open_md('note.md')
            print(note.lower())
            pic = open_png('photo.png')
            song = open_mp3('song.mp3')
            code = open_py('hi.py')
            page = open_htm('a.html', 'utf-8')
            book = open_zip('a.zip')
            print(book.rows())
            sheet = open_file('scores.csv')
            print(sheet.sum())
            "#,
        );
        assert_err("fn main { book := open_zip('a.zip') book.lower() }", "expects text");
    }

    #[test]
    fn runs_source_by_name() {
        assert_ok(
            r#"
            got = run_py('hi.py', 'Ada')
            print(got)
            print(run_c('add.c'))
            print(run_cpp('add.cpp'))
            print(run_rs('hi.rs'))
            print(run_ipynb('note.ipynb'))
            print(run_js('app.js'))
            print(run_file('hi.py'))
            code: text = 'hi.py'
            print(run_file(code))
            "#,
        );
        assert_err("def run_py(path: text) -> text:\n  return path\nend\n", "prelude");
    }

    #[test]
    fn queries_databases_and_cloud() {
        assert_ok(
            r#"
            sheet = query_sqlite('shop.db', 'select 1')
            print(sheet.rows())
            sheet.free()
            ware = query_snowflake('acct;ada;;;wh;', 'select 1')
            ware.free()
            page = http_get('https://example.com')
            sent = http_post('https://example.com', 'hi')
            data.free(page)
            data.free(sent)
            body = http_call('PUT', 'https://example.com/a', 'hi', 'Authorization: Bearer token')
            data.free(body)
            listing = cloud_s3('list', 'bucket')
            note = cloud_gcs('get', 'bucket', 'a.txt')
            cloud_azure('put', 'account', 'box/a.txt', 'hi')
            data.free(listing)
            data.free(note)
            "#,
        );
    }

    #[test]
    fn accepts_everyday_type_names() {
        assert_ok(
            r#"
            fn add(a int, b int) int {
              return a + b
            }
            fn main {
              n: int = 20
              note: text = 'hello'
              xs := data.int(4)
              ys := data.float(4)
              sheet: table = open_csv('scores.csv')
              x: float = 1.5
              print(add(n, 1))
              print(note)
              data.free(xs)
              data.free(ys)
              sheet.free()
            }
            "#,
        );
    }

    #[test]
    fn reads_text_and_csv_with_preset_calls() {
        assert_ok(
            r#"
            fn main {
              write_text('note.txt', 'hello')
              text := open_text('note.txt')
              print(text)
              data.free(text)
              sheet := open_csv('scores.csv')
              print(sheet[0, 1])
              print(csv.sum(sheet))
              csv.free(sheet)
            }
            "#,
        );
    }

    #[test]
    fn accepts_file_data_and_thread_modules() {
        assert_ok(
            r#"
            fn worker(p *i64) {
              atomic *p += 1
            }
            fn main {
              fd := file.open("note.txt", "w")
              file.write(fd, "hi", 2)
              file.close(fd)
              xs := data.f64(4)
              parallel for i in 0..data.len(xs) {
                xs[i] = 1.0
              }
              print(data.sum(xs))
              data.free(xs)
              n := 0
              h := thread.spawn(worker, &n)
              thread.join(h)
              "note.txt".open("r")
            }
            "#,
        );
        assert_err("fn main { file.nope() }", "file has open");
        assert_err("fn main { file := 1 }", "module");
    }

    #[test]
    fn ignores_whitespace_and_accepts_dot_calls() {
        assert_ok(
            r#"
            fn main {
              n := 40 +
                2
              n
                .print()
              n.print
            }
            "#,
        );
    }

    #[test]
    fn accepts_the_short_forms() {
        assert_ok(
            r#"
            fn add(a i64, b i64) i64 {
              return a + b
            }
            fn main {
              n := add(20, 22)
              print(n)
            }
            "#,
        );
    }

    #[test]
    fn lexes_underscores_ranges_and_strings() {
        let tokens = lexer::lex("fn main() -> i32 {\n  var n: i64 = 1_000\n  var p = 0..n\n}\n").unwrap();
        assert!(tokens.iter().any(|tok| tok.text == "1000"));
        assert!(tokens.iter().any(|tok| tok.kind == lexer::TokenKind::DotDot));
        let raw = lexer::lex(r"open_file(r'C:\Users\ada\notes.txt')").unwrap();
        assert!(raw.iter().any(|tok| tok.text == r"C:\Users\ada\notes.txt"));
    }

    #[test]
    fn compiles_the_prelude_and_control_flow() {
        assert_ok(
            r#"
            fn abs_i(x: i64) -> i64 {
              if x < 0 {
                return 0 - x
              } else {
                return x
              }
            }
            fn main() -> i32 {
              var n: i64 = 4
              var p: *i64 = alloc(n * sizeof(i64))
              var i: i64 = 0
              while i < n {
                p[i] = i + 1
                i += 1
              }
              print(abs_i(0 - 3))
              free(p)
              return 0
            }
            "#,
        );
    }

    #[test]
    fn rejects_a_racy_parallel_loop() {
        assert_err(
            r#"
            fn main() -> i32 {
              var a: *i64 = alloc(80)
              parallel for i in 0..10 {
                a[0] = i
              }
              free(a)
              return 0
            }
            "#,
            "same element",
        );
    }

    #[test]
    fn accepts_an_independent_parallel_loop_and_a_reduction() {
        assert_ok(
            r#"
            fn twice(x: i64) -> i64 {
              return x + x
            }
            fn main() -> i32 {
              var n: i64 = 10
              var a: *i64 = alloc(n * sizeof(i64))
              parallel for i in 0..n {
                a[i] = twice(i)
              }
              var sum: i64 = 0
              parallel for i in 0..n reduce sum {
                sum += a[i]
              }
              print(sum)
              free(a)
              return 0
            }
            "#,
        );
    }

    #[test]
    fn rejects_gpu_allocation_and_emits_cuda() {
        assert_err(
            r#"
            gpu fn bad(n: i64) {
              var p: *i8 = alloc(n)
            }
            "#,
            "gpu",
        );
        let program = compile_str(
            r#"
            gpu fn scale(b: *f32, n: i64, s: f32) {
              if gid < n {
                b[gid] = b[gid] * s
              }
            }
            fn main() -> i32 {
              var n: i64 = 4
              var b: *f32 = alloc(n * 4)
              scale(b, n, 2.0)
              free(b)
              return 0
            }
            "#,
        )
        .unwrap();
        let emitted = emit(&program, "strand_rt.h");
        let cuda = emitted.cuda.expect("cuda source");
        assert!(cuda.contains("__global__"));
        assert!(cuda.contains("strand_cuda_scale"));
        assert!(cuda.contains("strand_cpu_share"));
        assert!(cuda.contains("strand_cpu_run_scale"));
        assert!(emitted.c.contains("strand_parallel_for"));
        assert!(emitted.c.contains("strand_cpu_run_scale"));
        assert!(emitted.c.contains("STRAND_CUDA"));
        let program = compile_str(
            r#"
            fn main {
              n: int = 4
              a: *float = data.float(n)
              sum: float = 0.0
              parallel for i in 0..n reduce sum {
                a[i] = 1.0
                sum += a[i]
              }
              print(sum)
              data.free(a)
            }
            "#,
        )
        .unwrap();
        let emitted = emit(&program, "strand_rt.h");
        let cuda = emitted.cuda.expect("parallel for uses the gpu");
        assert!(cuda.contains("strand_par_kernel_"));
        assert!(cuda.contains("strand_cpu_share"));
        assert!(emitted.c.contains("strand_cpu_par_"));
        assert!(!program.functions.iter().any(|function| function.gpu));
    }
}
