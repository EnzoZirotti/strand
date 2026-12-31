mod check;
mod codegen;
mod error;
mod ir;
mod lexer;
mod math;
mod parser;

pub mod ast;

use std::collections::HashSet;
use std::path::{Path, PathBuf};
use std::process::Command;
#[cfg(windows)]
use std::os::windows::process::CommandExt;

pub use error::{CompileError, Result};

pub fn compile_str(src: &str) -> Result<ir::Program> {
    compile_str_in(src, None)
}

pub fn compile_str_in(src: &str, base_dir: Option<&Path>) -> Result<ir::Program> {
    let tokens = lexer::lex(src)?;
    let mut ast = parser::parse(&tokens)?;
    let root_dir = base_dir.unwrap_or_else(|| Path::new("."));
    let mut loaded = HashSet::new();
    let mut loading = Vec::new();
    let mut merged = Vec::new();
    expand_imports(&ast.items, root_dir, false, &mut loaded, &mut loading, &mut merged)?;
    ast.items = merged;
    check::check(ast)
}

fn expand_imports(
    items: &[ast::Item],
    base_dir: &Path,
    in_module: bool,
    loaded: &mut HashSet<PathBuf>,
    loading: &mut Vec<PathBuf>,
    out: &mut Vec<ast::Item>,
) -> Result<()> {
    let mut local = Vec::new();
    for item in items {
        match item {
            ast::Item::Import { path, span } => {
                let mut rel = PathBuf::from(path);
                if rel.extension().is_none() {
                    rel.set_extension("strand");
                }
                let joined = if rel.is_absolute() {
                    rel
                } else {
                    base_dir.join(rel)
                };
                let canon = std::fs::canonicalize(&joined).map_err(|err| {
                    CompileError::new(
                        *span,
                        format!("cannot read import '{}' ({}): {}", path, joined.display(), err),
                    )
                })?;
                if loading.contains(&canon) {
                    return Err(CompileError::new(
                        *span,
                        format!("circular import '{}'", path),
                    ));
                }
                if !loaded.insert(canon.clone()) {
                    continue;
                }
                let src = std::fs::read_to_string(&canon).map_err(|err| {
                    CompileError::new(
                        *span,
                        format!("cannot read import '{}': {}", path, err),
                    )
                })?;
                let tokens = lexer::lex(&src).map_err(|err| {
                    CompileError::new(
                        *span,
                        format!("in import '{}' ({}:{}): {}", path, err.line, err.col, err.message),
                    )
                })?;
                let mod_ast = parser::parse(&tokens).map_err(|err| {
                    CompileError::new(
                        *span,
                        format!("in import '{}' ({}:{}): {}", path, err.line, err.col, err.message),
                    )
                })?;
                loading.push(canon.clone());
                let mod_dir = canon.parent().unwrap_or(base_dir);
                expand_imports(&mod_ast.items, mod_dir, true, loaded, loading, out)?;
                loading.pop();
            }
            ast::Item::Function { name, span, .. } if in_module && name == "main" => {
                return Err(CompileError::new(
                    *span,
                    "imported file cannot define main or top-level statements",
                ));
            }
            other => local.push(other.clone()),
        }
    }
    out.extend(local);
    Ok(())
}

pub struct ProgramInfo {
    pub has_main: bool,
    pub has_gpu: bool,
}

pub fn inspect(src: &str) -> Result<ProgramInfo> {
    inspect_in(src, None)
}

pub fn inspect_in(src: &str, base_dir: Option<&Path>) -> Result<ProgramInfo> {
    let program = compile_str_in(src, base_dir)?;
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
            | "unmap"
            | "tcp_close"
            | "csv_replace_re"
            | "replace_re"
            | "csv_time_col"
            | "data_matmul"
            | "csv_minmax"
            | "list_push"
            | "list_push_num"
            | "list_set"
            | "list_set_num"
            | "list_sort"
            | "list_sort_num"
            | "list_reverse"
            | "list_clear"
            | "list_free"
            | "map_set"
            | "map_set_num"
            | "map_clear"
            | "map_free"
            | "value_set"
            | "value_set_num"
            | "value_clear"
            | "rand_seed"
            | "rand_shuffle"
            | "log_level"
            | "log_file"
            | "log_json"
            | "log_debug"
            | "log_info"
            | "log_warn"
            | "log_error"
            | "value_close"
            | "db_close"
            | "web_route"
            | "web_get"
            | "web_post"
            | "web_put"
            | "web_patch"
            | "web_delete"
            | "web_use"
            | "web_after"
            | "web_on_error"
            | "web_static"
            | "web_templates"
            | "web_secret"
            | "web_set_config"
            | "web_stop"
            | "web_free"
            | "web_session_set"
            | "web_session_del"
            | "web_session_clear"
            | "web_local_set"
            | "web_status"
            | "web_set_header"
            | "web_set_cookie"
            | "web_set_cookie_opts"
            | "web_clear_cookie"
            | "web_send"
            | "web_resp_text"
            | "web_resp_html"
            | "web_resp_json"
            | "web_resp_json_map"
            | "web_resp_json_list"
            | "web_redirect"
            | "web_send_file"
            | "web_render"
            | "web_abort"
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
    static CACHED: std::sync::OnceLock<Option<PathBuf>> = std::sync::OnceLock::new();
    CACHED.get_or_init(probe_nvcc).clone()
}

fn probe_nvcc() -> Option<PathBuf> {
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

fn windows_sdk_bin() -> Option<PathBuf> {
    let root = PathBuf::from(r"C:\Program Files (x86)\Windows Kits\10\bin");
    let mut versions = Vec::new();
    for entry in std::fs::read_dir(&root).ok()?.flatten() {
        let name = entry.file_name().to_string_lossy().to_string();
        if name.starts_with("10.") {
            versions.push(name);
        }
    }
    versions.sort();
    let bin = root.join(versions.pop()?).join("x64");
    bin.is_dir().then_some(bin)
}

/// A short PATH for nvcc. The inherited PATH can be long enough that nvcc's
/// host-compiler search drops cl.exe and reports it as missing.
fn nvcc_path(cl_dir: &Path) -> String {
    let mut dirs = vec![cl_dir.to_path_buf()];
    if let Some(cuda) = cuda_runtime_dir() {
        let x64 = cuda.join("x64");
        dirs.push(cuda);
        if x64.is_dir() {
            dirs.push(x64);
        }
    }
    if let Some(sdk) = windows_sdk_bin() {
        dirs.push(sdk);
    }
    dirs.push(PathBuf::from(r"C:\Windows\System32"));
    dirs.push(PathBuf::from(r"C:\Windows"));
    dirs.iter().map(|dir| dir.display().to_string()).collect::<Vec<_>>().join(";")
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
fn msvc_env() -> Option<&'static MsvcEnv> {
    static CACHED: std::sync::OnceLock<Option<MsvcEnv>> = std::sync::OnceLock::new();
    CACHED.get_or_init(probe_msvc_env).as_ref()
}

fn probe_msvc_env() -> Option<MsvcEnv> {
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
    pub break_line: u32,
    pub import_dir: Option<PathBuf>,
}

pub fn drive(opts: &Options) -> std::result::Result<(), String> {
    let src = std::fs::read_to_string(&opts.input)
        .map_err(|err| format!("cannot read {}: {err}", opts.input.display()))?;
    let base_dir = opts
        .import_dir
        .as_deref()
        .or_else(|| opts.input.parent().filter(|p| !p.as_os_str().is_empty()));
    let mut program = compile_str_in(&src, base_dir).map_err(|err| {
        format!(
            "{}:{}:{}: error: {}",
            opts.input.display(),
            err.line,
            err.col,
            err.message
        )
    })?;
    program.break_line = opts.break_line;
    let cuda_link = !opts.force_cpu && program_uses_gpu(&program);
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
    if cuda_link {
        if let Some(nvcc) = find_nvcc() {
            if let Some(msvc) = msvc_env() {
                let runtime = runtime_objects(&Toolchain::Cuda { nvcc: &nvcc, msvc })?;
                let mut cmd = Toolchain::Cuda { nvcc: &nvcc, msvc }.command();
                cmd.arg("-o").arg(&output).arg(&c_path).args(&runtime);
                if let Some(cu) = cu_path {
                    cmd.arg(cu);
                }
                if cfg!(windows) {
                    cmd.arg("winhttp.lib").arg("advapi32.lib").arg("ws2_32.lib");
                } else {
                    cmd.arg("-pthread").arg("-lm");
                }
                finish_tool(&mut cmd, &nvcc.to_string_lossy())?;
                bundle_runtime(&output, true);
                return Ok(());
            }
        }
    }
    let runtime = runtime_objects(&Toolchain::Host { cc: &cc })?;
    let mut cmd = Toolchain::Host { cc: &cc }.command();
    cmd.arg("-o").arg(&output).arg(&c_path).args(&runtime);
    if cfg!(windows) {
        cmd.arg("-lwinhttp").arg("-lws2_32");
    } else {
        cmd.arg("-pthread").arg("-lm");
    }
    finish_tool(&mut cmd, &cc.to_string_lossy())?;
    bundle_runtime(&output, false);
    Ok(())
}

const RUNTIME_SOURCES: &[&str] = &[
    "strand_rt.c", "strand_core.c", "strand_db_core.c", "strand_db_sql.c", "strand_web.c",
    "strand_api.c", "strand_viz_canvas.c", "strand_viz.c", "strand_ndarray.c", "strand_linalg.c",
    "strand_sci.c", "strand_ml_trees.c", "strand_ml.c", "strand_dl_autograd.c", "strand_dl_nn.c",
    "strand_nlp.c", "strand_img.c", "strand_etl.c", "strand_dom.c", "strand_dag.c", "strand_cli.c",
    "strand_files.c", "strand_model.c", "strand_office.c", "strand_extra.c",
];

enum Toolchain<'a> {
    Host { cc: &'a Path },
    Cuda { nvcc: &'a Path, msvc: &'a MsvcEnv },
}

impl Toolchain<'_> {
    fn name(&self) -> &'static str {
        match self {
            Toolchain::Host { .. } => "host",
            Toolchain::Cuda { .. } => "cuda",
        }
    }

    fn tool(&self) -> &Path {
        match self {
            Toolchain::Host { cc } => cc,
            Toolchain::Cuda { nvcc, .. } => nvcc,
        }
    }

    /// The compiler with the flags that the runtime and the program share.
    fn command(&self) -> Command {
        let mut cmd = Command::new(self.tool());
        match self {
            Toolchain::Host { .. } => {
                cmd.args(["-std=c11", "-O3", "-fwrapv", "-Wno-unused-parameter", "-Wno-unused-function"]);
            }
            Toolchain::Cuda { msvc, .. } => {
                for (key, value) in &msvc.vars {
                    if matches!(key.to_ascii_uppercase().as_str(), "INCLUDE" | "LIB" | "LIBPATH") {
                        cmd.env(key, value);
                    }
                }
                // nvcc looks up cl.exe through a fixed buffer. A long inherited PATH
                // makes that lookup fail even when cl.exe is on it, so the GPU link
                // gets only the compiler, CUDA, and the Windows SDK.
                cmd.env("PATH", nvcc_path(&msvc.cl_dir));
                cmd.args(["-O3", "-DSTRAND_CUDA", "-D_CRT_SECURE_NO_WARNINGS", "-D_CRT_NONSTDC_NO_DEPRECATE"])
                    .arg("-ccbin")
                    .arg(&msvc.cl_dir);
            }
        }
        cmd
    }

    fn sources(&self) -> Vec<PathBuf> {
        let dir = runtime_dir();
        let mut list: Vec<PathBuf> = RUNTIME_SOURCES.iter().map(|name| dir.join(name)).collect();
        if matches!(self, Toolchain::Cuda { .. }) {
            list.push(dir.join("strand_gpu.cu"));
        }
        list
    }

    /// Names one compiled runtime. An edit to any runtime file, another compiler,
    /// or another flag gives a new name, so a stale object is never linked.
    fn key(&self) -> std::io::Result<String> {
        use std::hash::{Hash, Hasher};
        fn tool_id(path: &Path, hash: &mut impl Hasher) {
            path.hash(hash);
            match std::fs::metadata(path) {
                Ok(meta) => (meta.len(), meta.modified().ok()).hash(hash),
                // A bare name such as gcc is found through PATH.
                Err(_) => Command::new(path).arg("--version").output().map(|out| out.stdout).ok().hash(hash),
            }
        }
        let mut hash = std::collections::hash_map::DefaultHasher::new();
        env!("CARGO_PKG_VERSION").hash(&mut hash);
        tool_id(self.tool(), &mut hash);
        let command = self.command();
        command.get_args().for_each(|arg| arg.hash(&mut hash));
        if let Toolchain::Cuda { msvc, .. } = self {
            tool_id(&msvc.cl_dir.join("cl.exe"), &mut hash);
            command.get_envs().for_each(|pair| pair.hash(&mut hash));
        }
        let mut files: Vec<PathBuf> = std::fs::read_dir(runtime_dir())?.flatten().map(|entry| entry.path()).collect();
        files.sort();
        for file in files {
            if matches!(file.extension().and_then(|ext| ext.to_str()), Some("c" | "h" | "cu")) {
                file.file_name().hash(&mut hash);
                std::fs::read(&file)?.hash(&mut hash);
            }
        }
        Ok(format!("{}-{:016x}", self.name(), hash.finish()))
    }
}

fn runtime_cache_dir() -> PathBuf {
    let base = if cfg!(windows) {
        std::env::var_os("LOCALAPPDATA").map(PathBuf::from)
    } else {
        std::env::var_os("XDG_CACHE_HOME")
            .map(PathBuf::from)
            .or_else(|| std::env::var_os("HOME").map(|home| PathBuf::from(home).join(".cache")))
    };
    base.unwrap_or_else(std::env::temp_dir).join("strand").join("runtime")
}

/// The runtime as object files. It is the same for every program, so it is
/// compiled once and kept. Compiling it again was nearly all of a build.
fn runtime_objects(tools: &Toolchain) -> std::result::Result<Vec<PathBuf>, String> {
    static HOST: std::sync::Mutex<()> = std::sync::Mutex::new(());
    static CUDA: std::sync::Mutex<()> = std::sync::Mutex::new(());
    // A second build in this process waits for the first one's objects.
    let _guard = match tools {
        Toolchain::Host { .. } => &HOST,
        Toolchain::Cuda { .. } => &CUDA,
    }
    .lock()
    .unwrap_or_else(|err| err.into_inner());
    let sources = tools.sources();
    let objects_in = |dir: &Path| -> Vec<PathBuf> {
        sources
            .iter()
            .map(|src| dir.join(src.file_stem().unwrap_or_default()).with_extension(if cfg!(windows) { "obj" } else { "o" }))
            .collect()
    };
    let complete = |dir: &Path| objects_in(dir).iter().all(|path| path.is_file());
    let key = tools.key().map_err(|err| format!("cannot read the runtime in {}: {err}", runtime_dir().display()))?;
    let cache = runtime_cache_dir();
    let ready = cache.join(&key);
    if complete(&ready) {
        return Ok(objects_in(&ready));
    }
    // Compile in a private folder and rename it, so another process never sees half a runtime.
    let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_nanos()).unwrap_or(0);
    let work = cache.join(format!("{key}.{}-{stamp}", std::process::id()));
    if std::fs::create_dir_all(&work).is_err() {
        // With nowhere to keep objects, the sources go on the link line as they are.
        return Ok(sources);
    }
    if let Err(err) = compile_all(tools, &sources, &objects_in(&work)) {
        let _ = std::fs::remove_dir_all(&work);
        return Err(err);
    }
    prune_runtime_cache(&cache);
    if std::fs::rename(&work, &ready).is_ok() {
        return Ok(objects_in(&ready));
    }
    if complete(&ready) {
        // Another process finished the same runtime first.
        let _ = std::fs::remove_dir_all(&work);
        return Ok(objects_in(&ready));
    }
    let _ = std::fs::remove_dir_all(&ready);
    if std::fs::rename(&work, &ready).is_ok() {
        return Ok(objects_in(&ready));
    }
    Ok(objects_in(&work))
}

fn compile_all(tools: &Toolchain, sources: &[PathBuf], objects: &[PathBuf]) -> std::result::Result<(), String> {
    let next = std::sync::atomic::AtomicUsize::new(0);
    let failed = std::sync::Mutex::new(None);
    let workers = std::thread::available_parallelism().map(|n| n.get()).unwrap_or(4).min(sources.len());
    std::thread::scope(|scope| {
        for _ in 0..workers {
            scope.spawn(|| loop {
                let index = next.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                if index >= sources.len() || failed.lock().map(|err| err.is_some()).unwrap_or(true) {
                    break;
                }
                let mut cmd = tools.command();
                cmd.arg("-c").arg("-o").arg(&objects[index]).arg(&sources[index]);
                if let Err(err) = finish_tool(&mut cmd, &tools.tool().to_string_lossy()) {
                    if let Ok(mut slot) = failed.lock() {
                        slot.get_or_insert(err);
                    }
                }
            });
        }
    });
    match failed.into_inner() {
        Ok(None) => Ok(()),
        Ok(Some(err)) => Err(err),
        Err(_) => Err("the runtime build stopped".into()),
    }
}

/// Drops runtimes made over two weeks ago. One that is still wanted is compiled again.
fn prune_runtime_cache(cache: &Path) {
    let Ok(entries) = std::fs::read_dir(cache) else {
        return;
    };
    for entry in entries.flatten() {
        let age = entry.metadata().and_then(|meta| meta.modified()).ok().and_then(|at| at.elapsed().ok());
        if age.is_some_and(|age| age.as_secs() > 14 * 24 * 60 * 60) {
            let _ = std::fs::remove_dir_all(entry.path());
        }
    }
}

/// Compiles the runtime ahead of the first build. The Navigator calls this when it starts.
pub fn warm_runtime() {
    if let Some(cc) = find_c_compiler() {
        let _ = runtime_objects(&Toolchain::Host { cc: &cc });
    }
    if let (Some(nvcc), Some(msvc)) = (find_nvcc(), msvc_env()) {
        let _ = runtime_objects(&Toolchain::Cuda { nvcc: &nvcc, msvc });
    }
}
fn program_uses_gpu(program: &ir::Program) -> bool {
    const NAMES: &[&str] = &[
        "csv_sum", "csv_min", "csv_max", "csv_select_num", "csv_between", "csv_scale_col",
        "csv_add_col_num", "csv_log_col", "csv_log10_col", "csv_exp_col", "csv_sqrt_col",
        "csv_pow_col", "csv_clip", "csv_round_col", "csv_abs_col", "data_dot", "data_matmul",
        "nn_use_gpu",
    ];
    fn call(name: &str) -> bool {
        NAMES.contains(&name)
    }
    fn expr_uses(expr: &ir::Expr) -> bool {
        match &expr.kind {
            ir::ExprKind::Call { name, args, .. } => call(name) || args.iter().any(expr_uses),
            ir::ExprKind::Unary { expr, .. } | ir::ExprKind::Cast { expr } | ir::ExprKind::Field { base: expr, .. } => {
                expr_uses(expr)
            }
            ir::ExprKind::Binary { left, right, .. } => expr_uses(left) || expr_uses(right),
            ir::ExprKind::Index { base, index } => expr_uses(base) || expr_uses(index),
            ir::ExprKind::Spawn { args, .. } | ir::ExprKind::Make { args, .. } => args.iter().any(expr_uses),
            ir::ExprKind::TypeName { base, .. }
            | ir::ExprKind::VariantName { base, .. }
            | ir::ExprKind::Fields { base, .. } => expr_uses(base),
            ir::ExprKind::IsCase { base, name, .. } => expr_uses(base) || expr_uses(name),
            _ => false,
        }
    }
    fn stmt_uses(stmt: &ir::Stmt) -> bool {
        match &stmt.kind {
            ir::StmtKind::Parallel { .. } | ir::StmtKind::Overlap { .. } => true,
            ir::StmtKind::Let { init, .. } => init.as_ref().map(expr_uses).unwrap_or(false),
            ir::StmtKind::Set { rhs, .. } => expr_uses(rhs),
            ir::StmtKind::Expr(expr) | ir::StmtKind::Return(Some(expr)) => expr_uses(expr),
            ir::StmtKind::If { cond, then_body, else_body } => {
                expr_uses(cond) || then_body.iter().any(stmt_uses) || else_body.iter().any(stmt_uses)
            }
            ir::StmtKind::While { cond, body } => expr_uses(cond) || body.iter().any(stmt_uses),
            ir::StmtKind::For { start, end, body, .. } => {
                expr_uses(start) || expr_uses(end) || body.iter().any(stmt_uses)
            }
            ir::StmtKind::Switch { expr, cases, default } => {
                expr_uses(expr) || cases.iter().any(|(_, body)| body.iter().any(stmt_uses)) || default.iter().any(stmt_uses)
            }
            ir::StmtKind::Match { expr, arms, default } => {
                expr_uses(expr)
                    || arms.iter().any(|arm| arm.body.iter().any(stmt_uses))
                    || default.iter().any(stmt_uses)
            }
            ir::StmtKind::AtomicAdd { rhs, .. } => expr_uses(rhs),
            ir::StmtKind::Break | ir::StmtKind::Continue | ir::StmtKind::Return(None) => false,
        }
    }
    program.functions.iter().any(|function| function.gpu || function.body.iter().any(stmt_uses))
}

fn cuda_runtime_dir() -> Option<PathBuf> {
    if let Ok(path) = std::env::var("PATH") {
        for dir in std::env::split_paths(&path) {
            let nvcc = dir.join(if cfg!(windows) { "nvcc.exe" } else { "nvcc" });
            if nvcc.is_file() {
                return Some(dir);
            }
        }
    }
    let root = PathBuf::from(r"C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA");
    let mut found = None;
    for entry in std::fs::read_dir(&root).ok()?.flatten() {
        let bin = entry.path().join("bin");
        if bin.join("nvcc.exe").is_file() {
            found = Some(bin);
        }
    }
    found
}

fn bundle_runtime(output: &Path, cuda: bool) {
    let Some(dir) = output.parent() else {
        return;
    };
    if !cfg!(windows) {
        return;
    }
    if cuda {
        if let Some(bin) = cuda_runtime_dir() {
            for folder in [bin.clone(), bin.join("x64")] {
                let Ok(entries) = std::fs::read_dir(&folder) else {
                    continue;
                };
                for entry in entries.flatten() {
                    let name = entry.file_name().to_string_lossy().to_ascii_lowercase();
                    if name.starts_with("cudart64_") && name.ends_with(".dll") {
                        let _ = std::fs::copy(entry.path(), dir.join(entry.file_name()));
                    }
                }
            }
        }
        return;
    }
    if let Some(cc) = find_c_compiler() {
        if let Some(bin) = cc.parent() {
            for dll in ["libgcc_s_seh-1.dll", "libwinpthread-1.dll"] {
                let src = bin.join(dll);
                if src.is_file() {
                    let _ = std::fs::copy(&src, dir.join(dll));
                }
            }
        }
    }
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

pub fn kernel_main() -> std::result::Result<(), String> {
    use std::io::{BufRead, Read, Write};
    let stdin = std::io::stdin();
    let mut input = stdin.lock();
    let mut stdout = std::io::stdout();
    let mut cwd = std::env::current_dir().unwrap_or_else(|_| PathBuf::from("."));
    loop {
        let mut line = String::new();
        if input.read_line(&mut line).map_err(|err| err.to_string())? == 0 {
            break;
        }
        let line = line.trim();
        if line == "QUIT" || line.is_empty() {
            if line == "QUIT" {
                break;
            }
            continue;
        }
        if let Some(path) = line.strip_prefix("CD ") {
            cwd = PathBuf::from(path);
            continue;
        }
        let Some(rest) = line.strip_prefix("RUN ") else {
            continue;
        };
        let mut parts = rest.split_whitespace();
        let len: usize = parts.next().unwrap_or("0").parse().unwrap_or(0);
        let timeout: u64 = parts.next().unwrap_or("20").parse().unwrap_or(20);
        let mut buf = vec![0u8; len];
        input.read_exact(&mut buf).map_err(|err| err.to_string())?;
        let source = String::from_utf8_lossy(&buf).into_owned();
        let (code, out, err, cpu_us, life_us) = kernel_run(&cwd, &source, timeout);
        let _ = write!(stdout, "PID {}\nCODE {code}\nOUT {}\n", std::process::id(), out.len());
        let _ = stdout.write_all(out.as_bytes());
        let _ = write!(stdout, "\nERR {}\n", err.len());
        let _ = stdout.write_all(err.as_bytes());
        let _ = writeln!(stdout, "\nCPU {cpu_us} {life_us}");
        let _ = writeln!(stdout, "DONE");
        let _ = stdout.flush();
    }
    Ok(())
}

fn kernel_run(cwd: &Path, source: &str, timeout: u64) -> (i32, String, String, u64, u64) {
    use std::io::Read;
    let dir = std::env::temp_dir().join(format!("strand-kernel-{}-{}", std::process::id(), std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_nanos()).unwrap_or(0)));
    if std::fs::create_dir_all(&dir).is_err() {
        return (1, String::new(), "could not prepare a run".into(), 0, 0);
    }
    let input = dir.join("cell.strand");
    let exe = dir.join(if cfg!(windows) { "cell.exe" } else { "cell" });
    if std::fs::write(&input, source).is_err() {
        return (1, String::new(), "could not prepare a run".into(), 0, 0);
    }
    let opts = Options {
        input,
        output: Some(exe.clone()),
        emit_c: None,
        check_only: false,
        force_cpu: false,
        break_line: 0,
        import_dir: Some(cwd.to_path_buf()),
    };
    if let Err(message) = drive(&opts) {
        let _ = std::fs::remove_dir_all(&dir);
        return (1, String::new(), message, 0, 0);
    }
    let mut child = match Command::new(&exe)
        .current_dir(cwd)
        .env("STRAND_GPU_REPORT", "1")
        .env("STRAND_TIME_REPORT", "1")
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::piped())
        .spawn()
    {
        Ok(child) => child,
        Err(err) => return (1, String::new(), err.to_string(), 0, 0),
    };
    // Drain both pipes while the program runs. A full pipe blocks the program
    // on its next print, and it would sit there until the timeout.
    fn drain(pipe: Option<impl Read + Send + 'static>) -> std::thread::JoinHandle<String> {
        std::thread::spawn(move || {
            let mut buf = Vec::new();
            if let Some(mut pipe) = pipe {
                let _ = pipe.read_to_end(&mut buf);
            }
            String::from_utf8_lossy(&buf).into_owned()
        })
    }
    let out = drain(child.stdout.take());
    let err = drain(child.stderr.take());
    let started = std::time::Instant::now();
    let code = loop {
        match child.try_wait() {
            Ok(Some(status)) => break status.code().unwrap_or(1),
            Ok(None) if started.elapsed() > std::time::Duration::from_secs(timeout.max(1)) => {
                let _ = child.kill();
                let _ = child.wait();
                break -1;
            }
            Ok(None) => std::thread::sleep(std::time::Duration::from_millis(20)),
            Err(_) => break -1,
        }
    };
    let out = out.join().unwrap_or_default();
    let err = err.join().unwrap_or_default();
    let (cpu_us, life_us) = child_times(&child);
    let _ = std::fs::remove_dir_all(&dir);
    (code, out.replace("\r\n", "\n"), err.replace("\r\n", "\n"), cpu_us, life_us)
}

fn child_times(child: &std::process::Child) -> (u64, u64) {
    #[cfg(windows)]
    {
        use std::os::windows::io::AsRawHandle;
        #[repr(C)]
        struct FileTime {
            lo: u32,
            hi: u32,
        }
        extern "system" {
            fn GetProcessTimes(
                process: *mut core::ffi::c_void,
                created: *mut FileTime,
                exited: *mut FileTime,
                kernel: *mut FileTime,
                user: *mut FileTime,
            ) -> i32;
        }
        fn ticks(time: FileTime) -> u64 {
            ((time.hi as u64) << 32) | time.lo as u64
        }
        let handle = child.as_raw_handle();
        unsafe {
            let mut created = FileTime { lo: 0, hi: 0 };
            let mut exited = FileTime { lo: 0, hi: 0 };
            let mut kernel = FileTime { lo: 0, hi: 0 };
            let mut user = FileTime { lo: 0, hi: 0 };
            if GetProcessTimes(handle, &mut created, &mut exited, &mut kernel, &mut user) != 0 {
                let life = ticks(exited).saturating_sub(ticks(created)) / 10;
                let cpu = ticks(kernel).saturating_add(ticks(user)) / 10;
                return (cpu, life);
            }
        }
        (0, 0)
    }
    #[cfg(not(windows))]
    {
        let _ = child;
        (0, 0)
    }
}

pub fn drive_args<I>(args: I) -> std::result::Result<(), String>
where
    I: IntoIterator<Item = String>,
{
    let args: Vec<String> = args.into_iter().collect();
    if args.first().map(String::as_str) == Some("--kernel") {
        return kernel_main();
    }
    let mut input = None;
    let mut output = None;
    let mut emit_c = None;
    let mut check_only = false;
    let mut force_cpu = false;
    let mut break_line = 0u32;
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
            "--break" => {
                break_line = it.next().and_then(|value| value.parse().ok()).unwrap_or(0);
            }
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
        break_line,
        import_dir: None,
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

    #[test]
    fn accepts_nested_colon_blocks_without_indentation_or_braces() {
        // Zero indentation, nested def -> for -> if/elif/else -> while -> end
        assert_ok(
            r#"
def score(n: int) -> int:
total = 0
for i in range(n):
if i % 3 == 0:
total += i * 2
print(total)
elif i % 3 == 1:
j = 0
while j < 2:
total += 1
j += 1
end
else:
total += 5
end
end
return total
end
print(score(10))
"#,
        );
        // Entire program on ONE single line — zero newlines, zero indentation, zero braces
        assert_ok(
            "def f(x: int) -> int: if x < 0: return 0 end total = 0 for i in range(x): if i == 2: total += 10 elif i == 3: total += 20 else: total += i end end return total end print(f(5))",
        );
        // Inner closed `if ... end` inside outer `if ... else ... end` (Case 13a)
        assert_ok(
            r#"
def nested_if(a: int, b: int) -> int:
if a > 0:
if b > 0:
return 1
end
else:
return 2
end
return 0
end
print(nested_if(1, 0))
"#,
        );
        // Mixed single-statement `if` without `end` alongside multi-statement `if ... end`
        assert_ok(
            r#"
def mixed(x: int) -> int:
if x < 0: return -1
if x > 0:
y = x * 2
return y
end
return 0
end
if mixed(3) < 0: return 1
k = 0
while k < 3:
k += 1
end
print(k)
"#,
        );
        // Nested `if ... end` inside `match` and `overlap` without braces
        assert_ok(
            r#"
enum Mode:
Fast
Safe
end
def eval_mode(m: Mode, n: int) -> int:
out = 0
match m:
case Fast:
for i in range(n):
if i > 1:
out += i
end
end
case Safe:
out = n
end
return out
end
print(eval_mode(Fast(), 5))
"#,
        );
        // Bare `return` inside void functions followed by `if`, assignment, or call on next line
        assert_ok(
            r#"
def early(n: int):
if n < 0: return
if n == 0: return
x = n + 1
if x > 10: return
print(x)
end
early(3)
"#,
        );
        // Bare `return` followed by assignment or `if ... end` even on ONE single line
        assert_ok("def early1(n: int): if n < 0: return x = n + 1 print(x) end early1(2)");
        assert_ok("def early2(n: int): if n < 0: return end if n == 0: return end print(n) end early2(2)");
        // Unclosed block, stray extra `end`, and returning a value from a void fn must still error cleanly
        assert_err("def bad(x: int) -> int:\ny = 1\nreturn y\n", "must return");
        assert_err("def bad(x: int) -> int:\nreturn 1\nend\nend\n", "end");
        assert_err("def bad_void(): return 1\n", "does not return a value");
    }
}
