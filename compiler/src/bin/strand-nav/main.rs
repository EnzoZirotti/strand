use std::collections::BTreeMap;
use std::fs;
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, ChildStdout, Command, Stdio};
use std::sync::{Arc, Mutex, OnceLock};
use std::thread;
use std::time::{Duration, Instant, SystemTime};

const EMPTY_PROGRAM: &str = "\
print(0)
";

struct Reply {
    status: u16,
    content_type: &'static str,
    body: Vec<u8>,
}

struct Tool {
    path: Option<String>,
    version: Option<String>,
}

fn main() {
    let mut args = std::env::args().skip(1);
    if std::env::args().nth(1).as_deref() == Some("--kernel") {
        if let Err(err) = strandc::kernel_main() {
            eprintln!("{err}");
            std::process::exit(1);
        }
        return;
    }
    let mut port = 47321u16;
    let mut open = true;
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "--no-open" => open = false,
            "--port" => {
                port = args
                    .next()
                    .and_then(|value| value.parse().ok())
                    .unwrap_or(port);
            }
            "-h" | "--help" => {
                println!("strand-nav [--port 47321] [--no-open]\n\nOpen the Strand navigator and IDE.");
                return;
            }
            other => {
                eprintln!("unknown option {other}");
                std::process::exit(1);
            }
        }
    }
    let (listener, port) = match bind_from(port) {
        Ok(bound) => bound,
        Err(err) => {
            eprintln!("could not listen on 127.0.0.1: {err}");
            std::process::exit(1);
        }
    };
    let url = format!("http://127.0.0.1:{port}/");
    println!("Strand Navigator  {url}");
    let _ = std::io::stdout().flush();
    if open {
        open_browser(&url);
    }
    thread::spawn(strandc::warm_runtime);
    for conn in listener.incoming() {
        let Ok(stream) = conn else { continue };
        let _ = thread::Builder::new()
            .stack_size(16 * 1024 * 1024)
            .spawn(move || {
                let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
                    if let Err(err) = handle(stream) {
                        eprintln!("request error: {err}");
                    }
                }));
            });
    }
}

fn bind_from(start: u16) -> std::io::Result<(TcpListener, u16)> {
    let mut last = None;
    for port in start..start.saturating_add(20) {
        match TcpListener::bind(("127.0.0.1", port)) {
            Ok(listener) => return Ok((listener, port)),
            Err(err) => last = Some(err),
        }
    }
    Err(last.unwrap_or_else(|| std::io::Error::new(std::io::ErrorKind::AddrInUse, "no free port")))
}

fn open_browser(url: &str) {
    let _ = if cfg!(windows) {
        Command::new("cmd").args(["/C", "start", "", url]).spawn()
    } else if cfg!(target_os = "macos") {
        Command::new("open").arg(url).spawn()
    } else {
        Command::new("xdg-open").arg(url).spawn()
    };
}

fn handle(mut stream: TcpStream) -> std::io::Result<()> {
    let req = match read_request(&mut stream) {
        Ok(req) => req,
        Err(_) => {
            return write_response(
                &mut stream,
                400,
                "application/json; charset=utf-8",
                "",
                br#"{"ok":false,"message":"bad request"}"#,
            );
        }
    };
    if !from_this_page(req.host.as_deref(), req.origin.as_deref()) {
        return write_response(
            &mut stream,
            403,
            "application/json; charset=utf-8",
            "",
            br#"{"ok":false,"message":"this request came from another page"}"#,
        );
    }
    let body = String::from_utf8_lossy(&req.body).into_owned();
    let path = req.path.split('?').next().unwrap_or("/");
    let segs: Vec<String> = path
        .split('/')
        .filter(|part| !part.is_empty())
        .map(percent_decode)
        .collect();
    let reply = dispatch(&req.method, &segs, &body);
    let extra = if segs.get(3).is_some_and(|seg| seg == "raw") { RAW_HEADERS } else { "" };
    write_response(&mut stream, reply.status, reply.content_type, extra, &reply.body)
}

/// A page a program wrote runs its scripts in an origin of its own, so it cannot
/// use the editor's API to read or change projects.
const RAW_HEADERS: &str = "Content-Security-Policy: sandbox allow-scripts allow-forms allow-popups allow-modals allow-downloads\r\nX-Content-Type-Options: nosniff\r\n";

/// Browsers send `Origin` when a page posts somewhere. Another site, or an app
/// running in the preview, must not drive the editor. Checking `Host` stops a
/// site that points its own domain name at this machine.
fn from_this_page(host: Option<&str>, origin: Option<&str>) -> bool {
    let Some(host) = host else {
        return origin.is_none();
    };
    let name = match host.rsplit_once(':') {
        Some((name, port)) if port.bytes().all(|b| b.is_ascii_digit()) => name,
        _ => host,
    };
    if !matches!(name.to_ascii_lowercase().as_str(), "127.0.0.1" | "localhost" | "[::1]") {
        return false;
    }
    origin.map_or(true, |origin| origin.eq_ignore_ascii_case(&format!("http://{host}")))
}

fn dispatch(method: &str, segs: &[String], body: &str) -> Reply {
    let s: Vec<&str> = segs.iter().map(String::as_str).collect();
    match (method, s.as_slice()) {
        ("GET", []) => Reply {
            status: 200,
            content_type: "text/html; charset=utf-8",
            body: page_html().into_owned().into_bytes(),
        },
        ("GET", ["api", "status"]) => json_ok(status_json()),
        ("GET", ["api", "cores"]) => json_ok(format!(
            r#"{{"cores":{},"cpu":{},"gpu":{}}}"#,
            machine_cores(),
            machine_cores(),
            gpu_cores()
        )),
        ("GET", ["api", "docs"]) => docs_reply(),
        ("GET", ["api", "examples"]) => json_ok(examples_json()),
        ("GET", ["api", "projects"]) => json_ok(projects_json()),
        ("POST", ["api", "projects"]) => create_project(body),
        ("GET", ["api", "projects", name]) => project_reply(name),
        ("DELETE", ["api", "projects", name]) => delete_project(name),
        ("GET", ["api", "projects", name, "files", file]) => read_file(name, file),
        ("PUT", ["api", "projects", name, "files", file]) => write_file(name, file, body),
        ("POST", ["api", "projects", name, "files", file]) => create_file(name, file, body),
        ("DELETE", ["api", "projects", name, "files", file]) => delete_file(name, file),
        ("GET", ["api", "projects", name, "raw", file @ ..]) => raw_file(name, &file.join("/")),
        ("GET", ["api", "projects", name, "live"]) => live_project(name),
        ("POST", ["api", "projects", name, "stop"]) => stop_project(name),
        ("POST", ["api", "projects", name, "settings"]) => save_settings(name, body),
        ("POST", ["api", "projects", name, "check"]) => check_project(name, body),
        ("POST", ["api", "projects", name, "build"]) => build_project(name, body),
        ("POST", ["api", "projects", name, "run"]) => run_project(name, body),
        ("POST", ["api", "projects", name, "continue"]) => continue_project(name),
        ("POST", ["api", "projects", name, "restart"]) => restart_project(name),
        ("POST", ["api", "check"]) => check_source(body),
        _ => json_err(404, "not found"),
    }
}

fn page_html() -> std::borrow::Cow<'static, str> {
    let path = Path::new(env!("CARGO_MANIFEST_DIR")).join("src/bin/strand-nav/ui.html");
    match fs::read_to_string(path) {
        Ok(text) => std::borrow::Cow::Owned(text),
        Err(_) => std::borrow::Cow::Borrowed(include_str!("ui.html")),
    }
}

fn status_json() -> String {
    let c = c_tool();
    let nvcc = nvcc_tool();
    format!(
        r#"{{"ok":true,"version":"{}","projects":"{}","c_compiler":{},"c_version":{},"nvcc":{},"nvcc_version":{}}}"#,
        env!("CARGO_PKG_VERSION"),
        js_escape(&projects_root().display().to_string()),
        json_opt(c.path.as_deref()),
        json_opt(c.version.as_deref()),
        json_opt(nvcc.path.as_deref()),
        json_opt(nvcc.version.as_deref()),
    )
}

fn c_tool() -> &'static Tool {
    static TOOL: OnceLock<Tool> = OnceLock::new();
    TOOL.get_or_init(|| match strandc::find_c_compiler() {
        Some(path) => Tool {
            version: version_line(&path),
            path: Some(path.display().to_string()),
        },
        None => Tool {
            path: None,
            version: None,
        },
    })
}

fn nvcc_tool() -> &'static Tool {
    static TOOL: OnceLock<Tool> = OnceLock::new();
    TOOL.get_or_init(|| match strandc::find_nvcc() {
        Some(path) => Tool {
            version: version_line(&path),
            path: Some(path.display().to_string()),
        },
        None => Tool {
            path: None,
            version: None,
        },
    })
}

fn version_line(path: &Path) -> Option<String> {
    let output = Command::new(path).arg("--version").output().ok()?;
    let text = String::from_utf8_lossy(&output.stdout);
    let combined = if text.trim().is_empty() {
        String::from_utf8_lossy(&output.stderr).into_owned()
    } else {
        text.into_owned()
    };
    combined
        .lines()
        .find(|line| !line.trim().is_empty())
        .map(|line| line.trim().to_string())
}

fn docs_reply() -> Reply {
    let path = Path::new(env!("CARGO_MANIFEST_DIR")).join("../docs/language.md");
    match fs::read_to_string(path) {
        Ok(text) => json_ok(format!(
            r#"{{"ok":true,"markdown":"{}"}}"#,
            js_escape(&normalize_newlines(text))
        )),
        Err(err) => json_err(500, &format!("cannot read the language guide: {err}")),
    }
}

fn examples_json() -> String {
    let mut items = Vec::new();
    for name in example_names() {
        items.push(format!(
            r#"{{"name":"{}","blurb":"{}"}}"#,
            js_escape(&name),
            js_escape(blurb(&name))
        ));
    }
    format!("[{}]", items.join(","))
}

fn example_names() -> Vec<String> {
    let mut projects = Vec::new();
    let mut files = Vec::new();
    let root = examples_dir();
    if let Ok(entries) = fs::read_dir(&root) {
        for entry in entries.flatten() {
            let name = entry.file_name().to_string_lossy().to_string();
            let path = entry.path();
            if path.is_dir() && valid_name(&name) {
                if let Ok(subs) = fs::read_dir(&path) {
                    for sub in subs.flatten() {
                        let sub_name = sub.file_name().to_string_lossy().to_string();
                        if sub.path().is_dir()
                            && valid_name(&sub_name)
                            && sub.path().join("main.strand").is_file()
                        {
                            let rel = format!("{name}/{sub_name}");
                            if valid_example(&rel) {
                                projects.push(rel);
                            }
                        }
                    }
                }
            } else if valid_example(&name) {
                files.push(name);
            }
        }
    }
    projects.sort();
    files.sort();
    projects.extend(files);
    projects
}

fn blurb(name: &str) -> &'static str {
    match name {
        "data_science/sales_analytics" => "Sales analytics pipeline with native tables, stats, and SVG charts.",
        "data_science/table_analysis" => "Table cleaning, pivoting, grouping, windowing, and summaries.",
        "automation/core_toolkit" => "Core stdlib — imports, lists, maps, seeded random, crypto, and logger.",
        "data_engineering/database_etl" => "Native SQL database engine — DDL/DML, joins, transactions, bulk load.",
        "web_development/hello_web" => "Native HTTP/1.1 web server with routing, templates, and sessions.",
        "web_development/rest_api" => "Native REST CRUD API with schema validation, SQL DB, OpenAPI, tasks, and WebSockets.",
        "web_development/authentication" => "JWT + PBKDF2 password hashing + RBAC authentication service.",
        "data_science/data_visualization" => "12 native chart types exported to SVG, PNG, and interactive HTML.",
        "web_development/dashboard" => "Live interactive analytics dashboard with KPIs, filters, and CSV/SVG/PNG.",
        "scientific_computing/numerical_lab" => "N-D arrays, linear algebra, FFT, ODE solvers, optimization, and statistical tests.",
        "machine_learning/ml_pipeline" => "Classical ML pipeline — trees, RF, GBDT, SVM, PCA, K-Means, CV, and ROC/AUC.",
        "machine_learning/customer_churn" => "End-to-end customer churn prediction with model persistence (.smod).",
        "deep_learning/neural_workbench" => "Native autograd tensors, MLP, RNN, Transformer Attention, and CUDA offload.",
        "deep_learning/vision_cnn" => "Native Conv2D/MaxPool2D CNN with pure-C11 PNG/PPM image processing.",
        "deep_learning/nlp_semantic_search" => "Tokenization, TF-IDF, dense embeddings, BM25, and vector index search.",
        "data_engineering/etl_orchestrator" => "Multi-threaded DAG ETL with validation, dedup, CDC, Parquet, HTML/XML & SQL.",
        "automation/cli_and_tests" => "CLI flag parser, terminal UI tables/progress bars, and native test runner.",
        "hello.strand" => "Print a number.",
        "adt.strand" => "Enums, match, and the type of a value.",
        "next.strand" => "A struct, a switch, and a formatted line.",
        "pointers.strand" => "Allocate a buffer, sum it, and free it.",
        "control.strand" => "while and if. Prints 45.",
        "files.strand" => "Write note.txt with file.open and read it back.",
        "text.strand" => "open_txt reads a whole text file and write_text replaces it.",
        "notes.snb" => "A notebook. A cell runs with the cells already run, and skips the rest. Restart clears them.",
        "csv.strand" => "Opens a csv with open_file. The IDE shows it as a sheet.",
        "frame.strand" => "Filter, group, join, and summarize a table by column name.",
        "science.strand" => "Reshape, window, rank, and summarize a table.",
        "model.strand" => "Fit a line, score it, and draw the chart.",
        "sources.strand" => "Run the same summaries on csv, json, HTML, and ini.",
        "table_edit.strand" => "Edit a table. The IDE shows the grid as a spreadsheet.",
        "text_edit.strand" => "Edit text in a variable and read UTF-16 back as UTF-8.",
        "folder_snap.strand" => "A folder list is a snapshot. set does not rename the file.",
        "office.strand" => "HTML, docx, and PDF print as text. The xlsx prints as a spreadsheet.",
        "records.strand" => "INI, JSON, and TSV print as spreadsheets.",
        "open_kinds.strand" => "Opens one file of each kind and prints it.",
        "run_kinds.strand" => "Runs Python, C, Rust, and a notebook.",
        "query_shop.strand" => "Queries SQLite. The result is a spreadsheet.",
        "cloud.strand" => "Lists and reads S3, GCS, and Azure. The body is text.",
        "file_scan.strand" => "Read a text file and scan it on the thread pool.",
        "file_numbers.strand" => "Load numbers from a file, double them in parallel, and save them.",
        "easy.strand" => "A file, a data array on the thread pool, and one spawned thread.",
        "spawn.strand" => "An OS thread updates an atomic counter.",
        "parallel.strand" => "A checked parallel loop and a reduction.",
        "parallel_sum.strand" => "Sum 100000 ones on the thread pool.",
        "gpu.strand" => "A gpu function scales an array.",
        "overlap.strand" => "Fill on the CPU while a kernel scales.",
        "cpu_gpu.strand" => "The CPU fills one array while the GPU scales another.",
        "bench.strand" => "Time a serial dot product.",
        "conjunction.strand" => "Screen a catalog of 4096 objects. The keep-out uses sqrt.",
        "nbody.strand" => "Direct gravity with sqrt, and a Lennard-Jones force, then four steps.",
        "swarm.strand" => "Each drone tests the others with hypot, then the swarm moves.",
        "migrate.strand" => "A Kirchhoff image from a sqrt travel time, and a cone-beam slab.",
        "align.strand" => "All-pairs Smith-Waterman on 128 sequences.",
        "sequences.strand" => "Smith-Waterman on 48 real influenza HA sequences.",
        "ships.strand" => "Neighbor screen of 2048 NOAA AIS positions, using hypot.",
        "stars.strand" => "Neighbor screen of 2048 HYG stars, using acos.",
        "quakes.strand" => "Neighbor screen of a USGS earthquake month, using sqrt.",
        "live.strand" => "Live USGS week feed. Latitude is converted with cos.",
        "json_api.strand" => "Two USGS JSON calls. One field each, through json_get.",
        "post_api.strand" => "POST JSON and an Authorization header. The echo returns the name.",
        "tcp.strand" => "A socket to example.com port 80. Prints the status line.",
        "serve.strand" => "Answers one local request as CSV, or JSON when the request says json.",
        "math.strand" => "sin, cos, sqrt, and the other numeric calls.",
        _ => "Example program.",
    }
}

fn projects_json() -> String {
    let mut items = Vec::new();
    if let Ok(entries) = fs::read_dir(projects_root()) {
        for entry in entries.flatten() {
            if !entry.path().join("project.json").is_file() {
                continue;
            }
            let name = entry.file_name().to_string_lossy().to_string();
            if valid_name(&name) {
                items.push(project_json(&name));
            }
        }
    }
    items.sort();
    format!("[{}]", items.join(","))
}

fn project_json(name: &str) -> String {
    let dir = projects_root().join(name);
    let (cpu, from) = read_meta(&dir);
    let files = project_files(&dir)
        .into_iter()
        .map(|file| format!("\"{}\"", js_escape(&file)))
        .collect::<Vec<_>>()
        .join(",");
    format!(
        r#"{{"ok":true,"name":"{}","cpu":{},"from":"{}","path":"{}","files":[{files}],"tree":[{}]}}"#,
        js_escape(name),
        if cpu { "true" } else { "false" },
        js_escape(&from),
        js_escape(&dir.display().to_string()),
        tree_json(&read_tree(&dir, "")),
    )
}

fn project_reply(name: &str) -> Reply {
    if !valid_name(name) || !projects_root().join(name).join("project.json").is_file() {
        return json_err(404, "no such project");
    }
    json_ok(project_json(name))
}

fn copy_example_dir(src: &Path, dst: &Path) -> std::io::Result<()> {
    fs::create_dir_all(dst)?;
    for entry in fs::read_dir(src)? {
        let entry = entry?;
        let name = entry.file_name().to_string_lossy().to_string();
        if name.starts_with('.') {
            continue;
        }
        let from = entry.path();
        let to = dst.join(&name);
        if from.is_dir() {
            copy_example_dir(&from, &to)?;
        } else if from.is_file() {
            if let Some((_, ext)) = name.rsplit_once('.') {
                let lower = ext.to_ascii_lowercase();
                if matches!(lower.as_str(), "exe" | "o" | "obj" | "pdb" | "exp" | "lib" | "sdb") {
                    continue;
                }
            }
            if generated_beside_strand(src, &name) {
                continue;
            }
            if let Ok(text) = fs::read_to_string(&from) {
                fs::write(&to, normalize_newlines(text))?;
            } else {
                fs::copy(&from, &to)?;
            }
        }
    }
    Ok(())
}

/// The recorded data a single-file example reads. It sits outside `examples`.
const EXAMPLE_DATA: &[(&str, &str)] = &[
    ("quakes.strand", "quakes.csv"),
    ("ships.strand", "ships.csv"),
    ("stars.strand", "stars.csv"),
    ("sequences.strand", "flu_ha.fasta"),
    ("live.strand", "usgs_week.csv"),
];

/// Runs before each run too, so a project made before this copy existed works.
fn supply_data(dir: &Path) {
    let (_, from) = read_meta(dir);
    for (example, data) in EXAMPLE_DATA {
        let to = dir.join(data);
        if from == *example && !to.exists() {
            let _ = fs::copy(examples_dir().join("../test files").join(data), to);
        }
    }
}

fn create_project(body: &str) -> Reply {
    let name = json_string_field(body, "name").unwrap_or_default();
    if !valid_name(&name) {
        return json_err(400, "use a letter, then letters, digits, _ or -");
    }
    let dir = projects_root().join(&name);
    if dir.exists() {
        return json_err(400, "a project with that name already exists");
    }
    let example = json_string_field(body, "example").unwrap_or_default();
    let cpu = true;
    if example.is_empty() {
        if fs::create_dir_all(&dir).is_err() {
            return json_err(500, "could not create the project folder");
        }
        if fs::write(dir.join("main.strand"), EMPTY_PROGRAM).is_err()
            || write_meta(&dir, &name, cpu, "").is_err()
        {
            let _ = fs::remove_dir_all(&dir);
            return json_err(500, "could not write the project");
        }
        return json_ok(project_json(&name));
    }
    if !valid_example(&example) {
        return json_err(400, "unknown example");
    }
    let src_path = examples_dir().join(&example);
    if src_path.is_dir() && src_path.join("main.strand").is_file() {
        if copy_example_dir(&src_path, &dir).is_err()
            || write_meta(&dir, &name, cpu, &example).is_err()
        {
            let _ = fs::remove_dir_all(&dir);
            return json_err(500, "could not copy the example project");
        }
        return json_ok(project_json(&name));
    }
    let source = match fs::read_to_string(&src_path) {
        Ok(text) => normalize_newlines(text),
        Err(_) => return json_err(400, "unknown example"),
    };
    if fs::create_dir_all(&dir).is_err() {
        return json_err(500, "could not create the project folder");
    }
    if fs::write(dir.join("main.strand"), &source).is_err()
        || write_meta(&dir, &name, cpu, &example).is_err()
    {
        let _ = fs::remove_dir_all(&dir);
        return json_err(500, "could not write the project");
    }
    supply_data(&dir);
    json_ok(project_json(&name))
}

fn delete_project(name: &str) -> Reply {
    if !valid_name(name) {
        return json_err(400, "bad project name");
    }
    let dir = projects_root().join(name);
    if !dir.join("project.json").is_file() {
        return json_err(404, "no such project");
    }
    stop_live_in(name);
    match fs::remove_dir_all(&dir) {
        Ok(()) => json_ok(r#"{"ok":true}"#.to_string()),
        Err(err) => json_err(500, &format!("could not delete the project: {err}")),
    }
}

fn read_file(name: &str, file: &str) -> Reply {
    let Some(path) = project_file(name, file) else {
        return json_err(400, "bad path");
    };
    match fs::read_to_string(&path) {
        Ok(text) => json_ok(format!(
            r#"{{"ok":true,"file":"{}","source":"{}"}}"#,
            js_escape(file),
            js_escape(&normalize_newlines(text))
        )),
        Err(_) if path.is_file() => json_err(400, "could not read the file as text"),
        Err(_) => json_err(404, "no such file"),
    }
}

/// A project file as it is on disk, for the preview.
fn raw_file(name: &str, file: &str) -> Reply {
    let Some(path) = project_dir(name).and_then(|dir| project_path(&dir, file)) else {
        return json_err(400, "bad path");
    };
    match fs::read(&path) {
        Ok(body) => Reply { status: 200, content_type: content_type(file), body },
        Err(_) => json_err(404, "no such file"),
    }
}

fn content_type(file: &str) -> &'static str {
    let ext = file.rsplit_once('.').map(|(_, ext)| ext.to_ascii_lowercase()).unwrap_or_default();
    match ext.as_str() {
        "html" | "htm" => "text/html; charset=utf-8",
        "svg" => "image/svg+xml",
        "png" => "image/png",
        "jpg" | "jpeg" => "image/jpeg",
        "gif" => "image/gif",
        "webp" => "image/webp",
        "bmp" => "image/bmp",
        "pdf" => "application/pdf",
        "css" => "text/css; charset=utf-8",
        "js" => "text/javascript; charset=utf-8",
        "json" => "application/json; charset=utf-8",
        "csv" => "text/csv; charset=utf-8",
        "txt" | "tsv" | "md" | "log" | "ini" | "xml" | "yaml" | "yml" | "sql" => "text/plain; charset=utf-8",
        _ => "application/octet-stream",
    }
}

fn write_file(name: &str, file: &str, body: &str) -> Reply {
    let Some(path) = project_file(name, file) else {
        return json_err(400, "bad path");
    };
    if body.len() > 1_000_000 {
        return json_err(400, "file is too large");
    }
    if let Some(parent) = path.parent() {
        if fs::create_dir_all(parent).is_err() {
            return json_err(500, "could not create the folder");
        }
    }
    match fs::write(&path, body) {
        Ok(()) => json_ok(format!(r#"{{"ok":true,"file":"{}"}}"#, js_escape(file))),
        Err(err) => json_err(500, &format!("could not write the file: {err}")),
    }
}

/// Adds a new file. Saving goes through `write_file`; this one never replaces
/// a file that is already there.
fn create_file(name: &str, file: &str, body: &str) -> Reply {
    let Some(path) = project_file(name, file) else {
        return json_err(400, "use a file name such as notes.snb or other.strand");
    };
    if path.exists() {
        return json_err(400, "a file with that name already exists");
    }
    let leaf = file_leaf(file).unwrap_or_default();
    if path.parent().is_some_and(|parent| generated_beside_strand(parent, leaf)) {
        return json_err(400, "Emit C writes to that name. Choose another one");
    }
    write_file(name, file, body)
}

fn delete_file(name: &str, file: &str) -> Reply {
    let Some(dir) = project_dir(name) else {
        return json_err(404, "no such project");
    };
    let Some(path) = project_path(&dir, file) else {
        return json_err(400, "bad path");
    };
    let Some(leaf) = file_leaf(file) else {
        return json_err(400, "bad path");
    };
    if leaf == "project.json" {
        return json_err(400, "the project file stays");
    }
    if valid_file(leaf) {
        let programs = project_files(&dir)
            .into_iter()
            .filter(|name| file_leaf(name).is_some_and(valid_file))
            .count();
        if programs <= 1 {
            return json_err(400, "a project keeps at least one program");
        }
    }
    if path.is_dir() {
        return json_err(400, "remove the files inside the folder");
    }
    match fs::remove_file(&path) {
        Ok(()) => json_ok(r#"{"ok":true}"#.to_string()),
        Err(err) => json_err(500, &format!("could not delete the file: {err}")),
    }
}

fn save_settings(name: &str, body: &str) -> Reply {
    let Some(dir) = project_dir(name) else {
        return json_err(404, "no such project");
    };
    let cpu = json_bool_field(body, "cpu").unwrap_or(true);
    let (_, from) = read_meta(&dir);
    if write_meta(&dir, name, cpu, &from).is_err() {
        return json_err(500, "could not save the setting");
    }
    json_ok(project_json(name))
}

fn check_source(body: &str) -> Reply {
    match strandc::inspect(body) {
        Ok(_) => json_ok(r#"{"ok":true,"problems":[]}"#.to_string()),
        Err(err) => json_ok(problem_json(err.line, err.col, &err.message, "", "")),
    }
}

/// Typechecks a file the way Build does, so `import` finds the files beside it.
fn check_project(name: &str, body: &str) -> Reply {
    let Some(dir) = project_dir(name) else {
        return json_err(404, "no such project");
    };
    let file = json_string_field(body, "file").unwrap_or_else(|| "main.strand".into());
    let Some(path) = project_path(&dir, &file) else {
        return json_err(400, "bad path");
    };
    let Some(source) = json_string_field(body, "source") else {
        return json_err(400, "missing source");
    };
    // A notebook runs in the project folder. A program imports from its own folder.
    let base = if file_leaf(&file).is_some_and(valid_notebook) {
        dir.as_path()
    } else {
        path.parent().unwrap_or(&dir)
    };
    match strandc::inspect_in(&source, Some(base)) {
        Ok(_) => json_ok(r#"{"ok":true,"problems":[]}"#.to_string()),
        Err(err) => json_ok(problem_json(err.line, err.col, &err.message, "", "")),
    }
}

fn build_project(name: &str, body: &str) -> Reply {
    let Some(dir) = project_dir(name) else {
        return json_err(404, "no such project");
    };
    let file = json_string_field(body, "file").unwrap_or_else(|| "main.strand".into());
    let Some(leaf) = file_leaf(&file) else {
        return json_err(400, "bad path");
    };
    if valid_notebook(leaf) {
        return json_err(400, "Run executes this notebook");
    }
    if valid_source(leaf) {
        return json_err(400, "Run executes this file");
    }
    if !valid_file(leaf) || project_path(&dir, &file).is_none() {
        return json_err(400, "bad file name");
    }
    let Some(source) = json_string_field(body, "source") else {
        return json_err(400, "missing source");
    };
    if source.len() > 1_000_000 {
        return json_err(400, "file is too large");
    }
    let link = json_bool_field(body, "link").unwrap_or(true);
    let show = json_bool_field(body, "show").unwrap_or(false);
    let input = project_path(&dir, &file).expect("path checked");
    if fs::write(&input, &source).is_err() {
        return json_err(500, "could not save the file");
    }
    let shown = if show { shown_source(&source) } else { source.clone() };
    let compile_input = if shown == source {
        input.clone()
    } else {
        let temp = std::env::temp_dir().join(format!("strand-ide-show-{}", std::process::id()));
        if fs::create_dir_all(&temp).is_err() {
            return json_err(500, "could not prepare a run");
        }
        let path = temp.join("shown.strand");
        if fs::write(&path, &shown).is_err() {
            return json_err(500, "could not prepare a run");
        }
        path
    };
    let started = Instant::now();
    let import_base = input.parent().unwrap_or(&dir);
    let info = match strandc::inspect_in(&source, Some(import_base)) {
        Ok(info) => info,
        Err(err) => {
            return json_ok(problem_json(err.line, err.col, &err.message, "", ""));
        }
    };
    if link && !info.has_main {
        return json_ok(problem_json(1, 1, "a program needs fn main() -> i32", "", ""));
    }
    let exe = exe_path(&input);
    let c_path = with_ext(&input, "c");
    let cu_path = with_ext(&input, "cu");
    if !info.has_gpu {
        let _ = fs::remove_file(&cu_path);
    }
    if link {
        // A program paused on a breakpoint holds its executable open, and the linker cannot replace it.
        stop_live_in(name);
    }
    let compile_label = compile_input.display().to_string();
    let saved_label = input.display().to_string();
    let opts = strandc::Options {
        input: compile_input,
        output: if link { Some(exe.clone()) } else { None },
        emit_c: if link { None } else { Some(c_path.clone()) },
        check_only: false,
        force_cpu: false,
        break_line: json_u64_field(body, "break") as u32,
        import_dir: Some(import_base.to_path_buf()),
    };
    if let Err(message) = strandc::drive(&opts) {
        let message = message.replace(&compile_label, &saved_label);
        let c_text = fs::read_to_string(&c_path).unwrap_or_default();
        let cuda_text = fs::read_to_string(&cu_path).unwrap_or_default();
        return json_ok(format!(
            r#"{{"ok":false,"ms":{},"message":"{}","exe":"","problems":[],"c":"{}","cuda":"{}","compiler":""}}"#,
            started.elapsed().as_millis(),
            js_escape(&message),
            js_escape(&c_text),
            js_escape(&cuda_text),
        ));
    }
    let c_text = fs::read_to_string(&c_path).unwrap_or_default();
    let cuda_text = fs::read_to_string(&cu_path).unwrap_or_default();
    let compiler = compiler_label(info.has_gpu);
    let message = if link {
        format!("linked {} with {compiler}", exe.display())
    } else {
        format!("wrote {}", c_path.display())
    };
    json_ok(format!(
        r#"{{"ok":true,"ms":{},"message":"{}","exe":"{}","problems":[],"c":"{}","cuda":"{}","compiler":"{}"}}"#,
        started.elapsed().as_millis(),
        js_escape(&message),
        js_escape(&if link { exe.display().to_string() } else { String::new() }),
        js_escape(&c_text),
        js_escape(&cuda_text),
        js_escape(&compiler),
    ))
}

fn shown_source(source: &str) -> String {
    if source_prints(source) || source_defines_main(source) {
        return source.to_string();
    }
    let Some(name) = last_assigned(source) else {
        return source.to_string();
    };
    format!("{}\nprint({name})\n", source.trim_end())
}

fn source_defines_main(source: &str) -> bool {
    source.lines().any(|line| {
        let line = strip_line_comment(line).trim();
        let rest = line
            .strip_prefix("fn")
            .or_else(|| line.strip_prefix("def"))
            .map(str::trim_start);
        matches!(rest, Some(rest) if rest == "main" || rest.starts_with("main(") || rest.starts_with("main ") || rest.starts_with("main:"))
    })
}

fn source_prints(source: &str) -> bool {
    let bytes = source.as_bytes();
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'/' {
            while i < bytes.len() && bytes[i] != b'\n' {
                i += 1;
            }
            continue;
        }
        if bytes[i] == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'*' {
            i += 2;
            while i + 1 < bytes.len() && !(bytes[i] == b'*' && bytes[i + 1] == b'/') {
                i += 1;
            }
            i = (i + 2).min(bytes.len());
            continue;
        }
        if bytes[i] == b'\'' || bytes[i] == b'"' || ((bytes[i] == b'r' || bytes[i] == b'R') && i + 1 < bytes.len() && (bytes[i + 1] == b'\'' || bytes[i + 1] == b'"')) {
            let quote = if bytes[i] == b'r' || bytes[i] == b'R' {
                i += 1;
                bytes[i]
            } else {
                bytes[i]
            };
            i += 1;
            while i < bytes.len() && bytes[i] != quote && bytes[i] != b'\n' {
                if bytes[i] == b'\\' && quote_is_escaped(bytes[i - 1]) {
                    i += 1;
                }
                i += 1;
            }
            i += 1;
            continue;
        }
        if ident_at(source, i, "print") {
            let rest = source[i + 5..].trim_start();
            if rest.starts_with('(') {
                return true;
            }
        }
        i += 1;
    }
    false
}

fn quote_is_escaped(previous: u8) -> bool {
    previous != b'r' && previous != b'R'
}

fn ident_at(source: &str, i: usize, name: &str) -> bool {
    let bytes = source.as_bytes();
    if i > 0 && (bytes[i - 1].is_ascii_alphanumeric() || bytes[i - 1] == b'_') {
        return false;
    }
    let end = i + name.len();
    // Bytes, because i and end can fall inside a multi-byte character.
    if end > bytes.len() || &bytes[i..end] != name.as_bytes() {
        return false;
    }
    end == bytes.len() || !(bytes[end].is_ascii_alphanumeric() || bytes[end] == b'_')
}

fn last_assigned(source: &str) -> Option<String> {
    let mut name = None;
    let mut depth = 0i32;
    for line in source.lines() {
        let code = strip_line_comment(line);
        let trimmed = code.trim();
        if trimmed.is_empty() {
            continue;
        }
        let indent = code.len() - code.trim_start().len();
        if depth == 0 && indent == 0 {
            if let Some(found) = assigned_name(trimmed) {
                name = Some(found.to_string());
                depth = paren_balance(trimmed).max(0);
                continue;
            }
            name = None;
            depth = paren_balance(trimmed).max(0);
            continue;
        }
        depth += paren_balance(trimmed);
        if depth < 0 {
            depth = 0;
        }
    }
    name
}

fn assigned_name(line: &str) -> Option<&str> {
    let line = line.trim();
    let bytes = line.as_bytes();
    if bytes.first().map(|c| !c.is_ascii_alphabetic() && *c != b'_').unwrap_or(true) {
        return None;
    }
    let mut i = 1;
    while i < bytes.len() && (bytes[i].is_ascii_alphanumeric() || bytes[i] == b'_') {
        i += 1;
    }
    let name = &line[..i];
    if matches!(name, "if" | "for" | "while" | "return" | "fn" | "def" | "break" | "else" | "parallel" | "spawn") {
        return None;
    }
    let rest = line[i..].trim_start();
    let rest = if let Some(after) = rest.strip_prefix(':') {
        if let Some(after) = after.strip_prefix('=') {
            if after.starts_with('=') {
                return None;
            }
            after.trim_start()
        } else {
            let after = after.trim_start();
            let ab = after.as_bytes();
            if ab.first().map(|c| !c.is_ascii_alphabetic() && *c != b'_').unwrap_or(true) {
                return None;
            }
            let mut j = 1;
            while j < ab.len() && (ab[j].is_ascii_alphanumeric() || ab[j] == b'_') {
                j += 1;
            }
            let after = after[j..].trim_start();
            let after = after.strip_prefix('=')?;
            if after.starts_with('=') {
                return None;
            }
            after.trim_start()
        }
    } else {
        let after = rest.strip_prefix('=')?;
        if after.starts_with('=') {
            return None;
        }
        after.trim_start()
    };
    if rest.is_empty() { None } else { Some(name) }
}

fn paren_balance(line: &str) -> i32 {
    let mut depth = 0i32;
    let bytes = line.as_bytes();
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'\'' || bytes[i] == b'"' || ((bytes[i] == b'r' || bytes[i] == b'R') && i + 1 < bytes.len() && (bytes[i + 1] == b'\'' || bytes[i + 1] == b'"')) {
            let quote = if bytes[i] == b'r' || bytes[i] == b'R' { i += 1; bytes[i] } else { bytes[i] };
            i += 1;
            while i < bytes.len() && bytes[i] != quote {
                if bytes[i] == b'\\' {
                    i += 1;
                }
                i += 1;
            }
            i += 1;
            continue;
        }
        if bytes[i] == b'(' || bytes[i] == b'[' { depth += 1; }
        if bytes[i] == b')' || bytes[i] == b']' { depth -= 1; }
        i += 1;
    }
    depth
}

fn strip_line_comment(line: &str) -> &str {
    let mut quote = None;
    let bytes = line.as_bytes();
    let mut i = 0;
    while i + 1 < bytes.len() {
        let c = bytes[i];
        if let Some(q) = quote {
            if c == b'\\' {
                i += 2;
                continue;
            }
            if c == q {
                quote = None;
            }
            i += 1;
            continue;
        }
        if c == b'\'' || c == b'"' {
            quote = Some(c);
            i += 1;
            continue;
        }
        if c == b'/' && bytes[i + 1] == b'/' {
            return &line[..i];
        }
        i += 1;
    }
    line
}

fn compiler_label(has_gpu: bool) -> String {
    let cc = c_tool()
        .path
        .clone()
        .unwrap_or_else(|| "the C compiler".into());
    match nvcc_tool().path.clone() {
        Some(nvcc) => format!("{cc} and {nvcc}"),
        None if has_gpu => format!("{cc} (parallel code on the thread pool)"),
        None => cc,
    }
}

struct NbCell {
    markdown: bool,
    body: String,
}

fn parse_notebook(text: &str) -> Vec<NbCell> {
    let text = text.replace("\r\n", "\n").replace('\r', "\n");
    let lines: Vec<&str> = text.split('\n').collect();
    let marker = |line: &str| line.trim() == "%%" || line.trim() == "%% md";
    if !lines.iter().any(|line| marker(line)) {
        return vec![NbCell {
            markdown: false,
            body: text.trim_end_matches('\n').to_string(),
        }];
    }
    let mut cells = Vec::new();
    let mut markdown = false;
    let mut body = String::new();
    let mut started = false;
    for line in lines {
        if marker(line) {
            if started {
                cells.push(NbCell {
                    markdown,
                    body: body.trim_end_matches('\n').to_string(),
                });
            }
            started = true;
            markdown = line.trim() == "%% md";
            body.clear();
        } else if started || !line.is_empty() {
            if !started {
                started = true;
                markdown = false;
            }
            body.push_str(line);
            body.push('\n');
        }
    }
    if started {
        cells.push(NbCell {
            markdown,
            body: body.trim_end_matches('\n').to_string(),
        });
    }
    if cells.is_empty() {
        cells.push(NbCell {
            markdown: false,
            body: String::new(),
        });
    }
    cells
}

fn join_notebook(cells: &[NbCell], include: &[usize]) -> (String, Vec<(usize, usize)>) {
    let mut wanted: Vec<usize> = include
        .iter()
        .copied()
        .filter(|index| cells.get(*index).is_some_and(|cell| !cell.markdown))
        .collect();
    wanted.sort_unstable();
    wanted.dedup();
    let mut program = String::new();
    let mut spans = Vec::new();
    let mut line = 1usize;
    for index in wanted {
        let cell = &cells[index];
        program.push_str(&format!("print('@@strand-cell-{}@@')\n", spans.len()));
        line += 1;
        spans.push((index, line));
        let body = strandc::notebook_cell(&cell.body);
        if !body.is_empty() {
            program.push_str(&body);
            if !body.ends_with('\n') {
                program.push('\n');
            }
            line += body.matches('\n').count() + if body.ends_with('\n') { 0 } else { 1 };
        }
    }
    (program, spans)
}

fn split_cell_outputs(stdout: &str, count: usize) -> Vec<String> {
    let mut outputs = vec![String::new(); count];
    let mut current: Option<usize> = None;
    let mut rest: &str = stdout;
    while !rest.is_empty() {
        let Some(pos) = rest.find("@@strand-cell-") else {
            if let Some(index) = current {
                if index < count {
                    outputs[index].push_str(rest);
                }
            }
            break;
        };
        if let Some(index) = current {
            if index < count {
                outputs[index].push_str(&rest[..pos]);
            }
        }
        let after = &rest[pos + "@@strand-cell-".len()..];
        let digits: String = after.chars().take_while(|c| c.is_ascii_digit()).collect();
        let Ok(index) = digits.parse::<usize>() else {
            break;
        };
        current = Some(index);
        rest = &after[digits.len()..];
        if let Some(stripped) = rest.strip_prefix("@@") {
            rest = stripped;
        }
        if let Some(stripped) = rest.strip_prefix("\r\n") {
            rest = stripped;
        } else if let Some(stripped) = rest.strip_prefix("\n") {
            rest = stripped;
        }
    }
    outputs
}

fn notebook_error_line(message: &str) -> Option<usize> {
    let head = message.split(": error:").next()?;
    let mut parts = head.rsplitn(3, ':');
    let _col = parts.next()?;
    parts.next()?.parse().ok()
}

fn cell_at_line(spans: &[(usize, usize)], line: usize) -> Option<usize> {
    let mut found = None;
    for (index, start) in spans {
        if *start <= line {
            found = Some(*index);
        }
    }
    found
}

fn run_project(name: &str, body: &str) -> Reply {
    let Some(dir) = project_dir(name) else {
        return json_err(404, "no such project");
    };
    let file = json_string_field(body, "file").unwrap_or_else(|| "main.strand".into());
    let Some(leaf) = file_leaf(&file) else {
        return json_err(400, "bad path");
    };
    let Some(path) = project_path(&dir, &file) else {
        return json_err(400, "bad path");
    };
    if valid_notebook(leaf) {
        let source = json_string_field(body, "source").unwrap_or_default();
        let cell = json_string_field(body, "cell").unwrap_or_else(|| "all".into());
        return run_notebook(name, &dir, &file, &source, &cell, body);
    }
    if valid_source(leaf) {
        let source = json_string_field(body, "source").unwrap_or_default();
        return run_source(name, &dir, &file, &source);
    }
    if !valid_file(leaf) {
        return json_err(400, "bad file name");
    }
    let exe = exe_path(&path);
    if !exe.is_file() {
        return json_err(400, "build the program before running it");
    }
    supply_data(&dir);
    stop_live_in(name);
    let breaks = json_u64_field(body, "break") > 0;
    json_ok(run_exe(name, &exe, &dir, project_timeout(&dir), breaks))
}

fn run_source(name: &str, dir: &Path, file: &str, source: &str) -> Reply {
    let Some(path) = project_path(dir, file) else {
        return json_err(400, "bad path");
    };
    if source.len() > 1_000_000 {
        return json_err(400, "file is too large");
    }
    if fs::write(&path, source).is_err() {
        return json_err(500, "could not save the file");
    }
    let temp = std::env::temp_dir().join(format!("strand-ide-run-{}", std::process::id()));
    if fs::create_dir_all(&temp).is_err() {
        return json_err(500, "could not prepare a run");
    }
    let strand_path = temp.join("run_source.strand");
    let program = format!("got = run_file('{file}')\nprint(got)\n");
    if fs::write(&strand_path, program).is_err() {
        return json_err(500, "could not prepare a run");
    }
    let exe = temp.join(if cfg!(windows) { "run_source.exe" } else { "run_source" });
    let opts = strandc::Options {
        input: strand_path,
        output: Some(exe.clone()),
        emit_c: None,
        check_only: false,
        force_cpu: true,
        break_line: 0,
        import_dir: Some(dir.to_path_buf()),
    };
    if let Err(message) = strandc::drive(&opts) {
        return json_ok(format!(
            r#"{{"ok":false,"code":1,"stdout":"","stderr":"{}","timed_out":false,"ms":0}}"#,
            js_escape(&message)
        ));
    }
    json_ok(run_exe(name, &exe, dir, project_timeout(dir), false))
}

fn run_notebook(name: &str, dir: &Path, file: &str, source: &str, cell: &str, body: &str) -> Reply {
    let Some(path) = project_path(dir, file) else {
        return json_err(400, "bad path");
    };
    if source.len() > 1_000_000 {
        return json_err(400, "file is too large");
    }
    if fs::write(&path, source).is_err() {
        return json_err(500, "could not save the file");
    }
    let cells = parse_notebook(source);
    let include = if cell == "all" {
        (0..cells.len()).collect::<Vec<_>>()
    } else {
        match cell.parse::<usize>() {
            Ok(index) if index < cells.len() && !cells[index].markdown => {
                let mut include = json_usize_array(body, "ran");
                include.push(index);
                include
            }
            _ => return json_err(400, "no such cell"),
        }
    };
    let (program, spans) = join_notebook(&cells, &include);
    if spans.is_empty() {
        return json_ok(
            format!(
            r#"{{"ok":true,"code":0,"cells":[],"stderr":"","timed_out":false,"ms":0,"cpu_us":0,"life_us":0,"cores":{}}}"#,
            machine_cores()
        ),
        );
    }
    let started = Instant::now();
    let ran = match kernel_exec(name, dir, &program, project_timeout(dir)) {
        Err(message) => {
            let line = notebook_error_line(&message).unwrap_or(1);
            let index = cell_at_line(&spans, line).unwrap_or(spans[spans.len() - 1].0);
            return json_ok(format!(
                r#"{{"ok":false,"code":1,"cells":[{{"index":{index},"output":"","error":"{}"}}],"stderr":"","timed_out":false,"ms":0,"cpu_us":0,"life_us":0,"cores":{cores},"kernel":0}}"#,
                js_escape(&message),
                cores = machine_cores()
            ));
        }
        Ok(ran) => ran,
    };
    if ran.code != 0 && ran.stdout.is_empty() && ran.stderr.contains("error:") {
        let line = notebook_error_line(&ran.stderr).unwrap_or(1);
        let index = cell_at_line(&spans, line).unwrap_or(spans[spans.len() - 1].0);
        return json_ok(format!(
            r#"{{"ok":false,"code":1,"cells":[{{"index":{index},"output":"","error":"{}"}}],"stderr":"","timed_out":false,"ms":{},"cpu_us":0,"life_us":0,"cores":{cores},"kernel":{pid}}}"#,
            js_escape(&ran.stderr),
            started.elapsed().as_millis(),
            cores = machine_cores(),
            pid = ran.pid,
        ));
    }
    let (stderr, gpu_us, reported_gpu, times) = take_marks(&ran.stderr);
    let outputs = split_cell_outputs(&ran.stdout, spans.len());
    let listed = spans
        .iter()
        .enumerate()
        .map(|(slot, (index, _))| {
            format!(
                r#"{{"index":{index},"output":"{}","error":""}}"#,
                js_escape(&clip(outputs.get(slot).map(String::as_str).unwrap_or("")))
            )
        })
        .collect::<Vec<_>>()
        .join(",");
    let gpu = if reported_gpu > 0 { reported_gpu } else { gpu_cores() as u64 };
    let ok = if ran.code == 0 && !ran.timed_out { "true" } else { "false" };
    let code = ran.code;
    let stderr = js_escape(&clip(&stderr));
    let timed = if ran.timed_out { "true" } else { "false" };
    let ms = started.elapsed().as_millis();
    let cpu_us = ran.cpu_us;
    let life_us = ran.life_us;
    let cpu = machine_cores();
    let times = js_escape(&times);
    let pid = ran.pid;
    json_ok(format!(
        r#"{{"ok":{ok},"code":{code},"cells":[{listed}],"stderr":"{stderr}","timed_out":{timed},"ms":{ms},"cpu_us":{cpu_us},"life_us":{life_us},"cores":{cpu},"cpu_cores":{cpu},"gpu_cores":{gpu},"gpu_us":{gpu_us},"times":"{times}","kernel":{pid}}}"#
    ))
}

/// A program started by Run. It moves to `lives` when it pauses on a breakpoint
/// or turns out to be a server, and stays there until it is stopped.
struct LiveRun {
    dir: PathBuf,
    child: Child,
    stdout: Arc<Mutex<Vec<u8>>>,
    stderr: Arc<Mutex<Vec<u8>>>,
    pumps: Vec<thread::JoinHandle<()>>,
    go: PathBuf,
    mark: usize,
    limit: Duration,
    started: Instant,
    deadline: Instant,
    looked: Instant,
    listening: Option<(u16, Instant)>,
    port: Option<u16>,
    before: BTreeMap<String, (SystemTime, u64)>,
}

/// What a look at a running program found. `Held` is still running.
enum Seen {
    Running,
    Held(String),
    Done(String),
}

struct KernelProc {
    child: Child,
    stdin: ChildStdin,
    stdout: ChildStdout,
}

struct KernelResult {
    pid: u32,
    code: i32,
    stdout: String,
    stderr: String,
    cpu_us: u64,
    life_us: u64,
    timed_out: bool,
}

/// One per project, so a run in one window leaves an app in another alone.
fn lives() -> &'static Mutex<BTreeMap<String, LiveRun>> {
    static SLOT: OnceLock<Mutex<BTreeMap<String, LiveRun>>> = OnceLock::new();
    SLOT.get_or_init(|| Mutex::new(BTreeMap::new()))
}

fn kernels() -> &'static Mutex<Vec<(String, KernelProc)>> {
    static SLOT: OnceLock<Mutex<Vec<(String, KernelProc)>>> = OnceLock::new();
    SLOT.get_or_init(|| Mutex::new(Vec::new()))
}

fn take_live(name: &str) -> Option<LiveRun> {
    lives().lock().ok()?.remove(name)
}

fn stop_live_in(name: &str) {
    if let Some(mut live) = take_live(name) {
        live.kill();
    }
}

fn pump(mut pipe: impl Read + Send + 'static, slot: Arc<Mutex<Vec<u8>>>) -> thread::JoinHandle<()> {
    thread::spawn(move || {
        let mut buf = [0u8; 4096];
        loop {
            match pipe.read(&mut buf) {
                Ok(0) | Err(_) => break,
                Ok(n) => {
                    if let Ok(mut guard) = slot.lock() {
                        guard.extend_from_slice(&buf[..n]);
                    }
                }
            }
        }
    })
}

fn pumped(slot: &Mutex<Vec<u8>>) -> String {
    slot.lock().map(|buf| String::from_utf8_lossy(&buf).into_owned()).unwrap_or_default()
}

impl LiveRun {
    fn kill(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
        let _ = fs::remove_file(&self.go);
    }

    fn look(&mut self) -> Seen {
        if let Some((line, locals)) = parse_break_from(&pumped(&self.stderr), self.mark) {
            return Seen::Held(format!(
                r#"{{"ok":true,"paused":true,"line":{line},"locals":"{}","stdout":"{}","stderr":"{}","code":null,"times":""}}"#,
                js_escape(&locals),
                js_escape(&clip(&pumped(&self.stdout))),
                js_escape(&clip(&strip_break(&pumped(&self.stderr))))
            ));
        }
        match self.child.try_wait() {
            Ok(Some(status)) => return Seen::Done(self.report(status.code().unwrap_or(1), "")),
            Ok(None) => {}
            Err(_) => return Seen::Done(self.report(1, "")),
        }
        if self.port.is_none() && self.looked.elapsed() > Duration::from_millis(100) {
            self.looked = Instant::now();
            // A self-test that starts a server and closes it again is not an app to keep open.
            match (listening_port(self.child.id(), &pumped(&self.stdout)), self.listening) {
                (Some(port), Some((seen, since))) if seen == port => {
                    if since.elapsed() > Duration::from_millis(500) {
                        self.port = Some(port);
                    }
                }
                (Some(port), _) => self.listening = Some((port, Instant::now())),
                (None, _) => self.listening = None,
            }
        }
        if let Some(port) = self.port {
            let out = pumped(&self.stdout);
            return Seen::Held(format!(
                r#"{{"ok":true,"paused":false,"live":true,"url":"{}","stdout":"{}","stderr":"{}","code":null,"times":"","files":[]}}"#,
                js_escape(&app_url(port, &out)),
                js_escape(&clip(&out)),
                js_escape(&clip(&take_marks(&strip_break(&pumped(&self.stderr))).0))
            ));
        }
        if Instant::now() > self.deadline {
            self.kill();
            return Seen::Done(self.report(-1, r#""timed_out":true,"#));
        }
        Seen::Running
    }

    /// The result of a program that has ended.
    fn report(&mut self, code: i32, how: &str) -> String {
        // Something the program started can hold the pipes open after it ends.
        let wait = Instant::now();
        while self.pumps.iter().any(|pump| !pump.is_finished()) && wait.elapsed() < Duration::from_secs(1) {
            thread::sleep(Duration::from_millis(2));
        }
        let _ = fs::remove_file(&self.go);
        let (stderr, gpu_us, reported_gpu, times) = take_marks(&strip_break(&pumped(&self.stderr)));
        let (cpu_us, life_us) = process_cpu(&self.child);
        let gpu = if reported_gpu > 0 { reported_gpu } else { gpu_cores() as u64 };
        let files = written_files(&self.dir, &self.before)
            .iter()
            .map(|file| format!("\"{}\"", js_escape(file)))
            .collect::<Vec<_>>()
            .join(",");
        format!(
            r#"{{"ok":{},"paused":false,"code":{code},{how}"stdout":"{}","stderr":"{}","limit":{},"ms":{},"cpu_us":{cpu_us},"life_us":{life_us},"cores":{cpu},"cpu_cores":{cpu},"gpu_cores":{gpu},"gpu_us":{gpu_us},"times":"{}","files":[{files}]}}"#,
            code == 0,
            js_escape(&clip(&pumped(&self.stdout))),
            js_escape(&clip(&stderr)),
            self.limit.as_secs(),
            self.started.elapsed().as_millis(),
            js_escape(&times),
            cpu = machine_cores(),
        )
    }
}

/// Runs a program until it ends, pauses, or is serving.
fn run_exe(name: &str, exe: &Path, cwd: &Path, limit_secs: u64, breaks: bool) -> String {
    let go = std::env::temp_dir().join(format!("strand-go-{}-{name}", std::process::id()));
    let _ = fs::remove_file(&go);
    let before = file_marks(cwd);
    let mut command = Command::new(exe);
    command
        .current_dir(cwd)
        .env("STRAND_GPU_REPORT", "1")
        .env("STRAND_TIME_REPORT", "1")
        .env("STRAND_PREVIEW", "1")
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    if breaks {
        command.env("STRAND_DEBUG_GO", &go);
    }
    // An app that reads PORT gets one nothing else is using.
    if let Ok(port) = TcpListener::bind(("127.0.0.1", 0)).and_then(|free| free.local_addr()) {
        command.env("PORT", port.port().to_string());
    }
    let mut child = match command.spawn() {
        Ok(child) => child,
        Err(err) => {
            return format!(
                r#"{{"ok":false,"paused":false,"code":1,"stdout":"","stderr":"{}","ms":0,"times":"","files":[]}}"#,
                js_escape(&format!("could not start {}: {err}", exe.display()))
            );
        }
    };
    end_with_editor(&child);
    let stdout = Arc::new(Mutex::new(Vec::new()));
    let stderr = Arc::new(Mutex::new(Vec::new()));
    let pumps = vec![
        pump(child.stdout.take().expect("stdout"), stdout.clone()),
        pump(child.stderr.take().expect("stderr"), stderr.clone()),
    ];
    let limit = Duration::from_secs(limit_secs.max(1));
    let started = Instant::now();
    let mut live = LiveRun {
        dir: cwd.to_path_buf(),
        child,
        stdout,
        stderr,
        pumps,
        go,
        mark: 0,
        limit,
        started,
        deadline: started + limit,
        looked: started,
        listening: None,
        port: None,
        before,
    };
    loop {
        match live.look() {
            Seen::Running => thread::sleep(Duration::from_millis(10)),
            Seen::Done(reply) => return reply,
            Seen::Held(reply) => {
                stop_live_in(name);
                if let Ok(mut lives) = lives().lock() {
                    lives.insert(name.to_string(), live);
                }
                return reply;
            }
        }
    }
}

fn continue_project(name: &str) -> Reply {
    {
        let Ok(mut lives) = lives().lock() else {
            return json_err(500, "could not continue");
        };
        let Some(live) = lives.get_mut(name) else {
            return json_err(400, "nothing is paused");
        };
        // Time spent paused does not count against the program.
        live.deadline = Instant::now() + live.limit;
        live.mark = live.stderr.lock().map(|buf| buf.len()).unwrap_or(0);
        if fs::write(&live.go, b"go\n").is_err() {
            return json_err(500, "could not continue");
        }
    }
    loop {
        if let Some(reply) = look_at_live(name) {
            return reply;
        }
        thread::sleep(Duration::from_millis(10));
    }
}

/// `None` while the program is running and has nothing new to say.
fn look_at_live(name: &str) -> Option<Reply> {
    let Ok(mut lives) = lives().lock() else {
        return Some(json_err(500, "could not read the running program"));
    };
    let Some(live) = lives.get_mut(name) else {
        return Some(json_ok(r#"{"ok":true,"gone":true}"#.into()));
    };
    match live.look() {
        Seen::Running => None,
        Seen::Held(reply) => Some(json_ok(reply)),
        Seen::Done(reply) => {
            lives.remove(name);
            Some(json_ok(reply))
        }
    }
}

fn live_project(name: &str) -> Reply {
    look_at_live(name).unwrap_or_else(|| json_ok(r#"{"ok":true,"running":true}"#.into()))
}

fn stop_project(name: &str) -> Reply {
    match take_live(name) {
        Some(mut live) => {
            live.kill();
            json_ok(live.report(-1, r#""stopped":true,"#))
        }
        None => json_ok(r#"{"ok":true,"gone":true}"#.into()),
    }
}

/// The address to show. A program that printed one with a path, such as `/docs`, means that page.
fn app_url(port: u16, stdout: &str) -> String {
    let mut path = "/";
    for host in ["http://127.0.0.1", "http://localhost"] {
        let base = format!("{host}:{port}");
        for (at, _) in stdout.match_indices(&base) {
            let rest = &stdout[at + base.len()..];
            let end = rest
                .find(|c: char| c.is_whitespace() || matches!(c, '"' | '\'' | '<' | '>' | ')' | ','))
                .unwrap_or(rest.len());
            let found = rest[..end].trim_end_matches('.');
            if found.starts_with('/') && found.len() > path.len() {
                path = found;
            }
        }
    }
    format!("http://127.0.0.1:{port}{path}")
}

/// The port this process accepts connections on. Asking the system, not the port,
/// matters: a program that answers one request would spend it on the question.
#[cfg(windows)]
fn listening_port(pid: u32, _stdout: &str) -> Option<u16> {
    use core::ffi::c_void;
    #[link(name = "iphlpapi")]
    extern "system" {
        fn GetExtendedTcpTable(table: *mut c_void, size: *mut u32, order: i32, family: u32, class: u32, reserved: u32) -> u32;
    }
    const AF_INET: u32 = 2;
    const LISTENERS_WITH_PID: u32 = 3;
    let mut size = 0u32;
    unsafe { GetExtendedTcpTable(std::ptr::null_mut(), &mut size, 0, AF_INET, LISTENERS_WITH_PID, 0) };
    // Room for sockets opened between the two calls.
    size += 1024;
    let mut table = vec![0u32; size as usize / 4 + 1];
    let got = unsafe { GetExtendedTcpTable(table.as_mut_ptr().cast(), &mut size, 0, AF_INET, LISTENERS_WITH_PID, 0) };
    if got != 0 {
        return None;
    }
    // Each row is state, address, port, remote address, remote port, process.
    table[1..]
        .chunks_exact(6)
        .take(table[0] as usize)
        .find(|row| row[5] == pid)
        .map(|row| u16::from_be(row[2] as u16))
}

/// Elsewhere, the address the program printed.
#[cfg(not(windows))]
fn listening_port(_pid: u32, stdout: &str) -> Option<u16> {
    ["http://127.0.0.1:", "http://localhost:"].iter().find_map(|base| {
        let rest = &stdout[stdout.find(base)? + base.len()..];
        let end = rest.find(|c: char| !c.is_ascii_digit()).unwrap_or(rest.len());
        rest[..end].parse().ok()
    })
}

/// Windows ends the program when the editor ends, even if the editor is killed.
/// Programs it starts, such as a browser, are left alone.
#[cfg(windows)]
fn end_with_editor(child: &Child) {
    use core::ffi::c_void;
    use std::os::windows::io::AsRawHandle;
    #[repr(C)]
    #[derive(Default)]
    struct Limits {
        process_time: i64,
        job_time: i64,
        flags: u32,
        min_working_set: usize,
        max_working_set: usize,
        active_processes: u32,
        affinity: usize,
        priority: u32,
        scheduling: u32,
        io: [u64; 6],
        memory: [usize; 4],
    }
    extern "system" {
        fn CreateJobObjectW(attributes: *const c_void, name: *const u16) -> *mut c_void;
        fn SetInformationJobObject(job: *mut c_void, class: i32, info: *const c_void, size: u32) -> i32;
        fn AssignProcessToJobObject(job: *mut c_void, process: *mut c_void) -> i32;
    }
    const EXTENDED_LIMITS: i32 = 9;
    const SILENT_BREAKAWAY_OK: u32 = 0x1000;
    const KILL_ON_JOB_CLOSE: u32 = 0x2000;
    static JOB: OnceLock<usize> = OnceLock::new();
    let job = *JOB.get_or_init(|| unsafe {
        let job = CreateJobObjectW(std::ptr::null(), std::ptr::null());
        let limits = Limits { flags: SILENT_BREAKAWAY_OK | KILL_ON_JOB_CLOSE, ..Limits::default() };
        SetInformationJobObject(job, EXTENDED_LIMITS, (&limits as *const Limits).cast(), std::mem::size_of::<Limits>() as u32);
        job as usize
    });
    unsafe { AssignProcessToJobObject(job as *mut c_void, child.as_raw_handle().cast()) };
}

#[cfg(not(windows))]
fn end_with_editor(_child: &Child) {}

fn file_marks(dir: &Path) -> BTreeMap<String, (SystemTime, u64)> {
    fn walk(dir: &Path, rel: &str, marks: &mut BTreeMap<String, (SystemTime, u64)>) {
        let Ok(entries) = fs::read_dir(dir) else { return };
        for entry in entries.flatten() {
            let name = entry.file_name().to_string_lossy().to_string();
            if marks.len() >= 5000 || path_segments(&name).is_none() {
                continue;
            }
            let path = if rel.is_empty() { name.clone() } else { format!("{rel}/{name}") };
            let Ok(meta) = entry.metadata() else { continue };
            if meta.is_dir() {
                walk(&entry.path(), &path, marks);
            } else if !hidden_output(dir, &name) {
                marks.insert(path, (meta.modified().unwrap_or(SystemTime::UNIX_EPOCH), meta.len()));
            }
        }
    }
    let mut marks = BTreeMap::new();
    walk(dir, "", &mut marks);
    marks
}

/// The files a run added or changed, newest first.
fn written_files(dir: &Path, before: &BTreeMap<String, (SystemTime, u64)>) -> Vec<String> {
    let mut files: Vec<_> = file_marks(dir)
        .into_iter()
        .filter(|(path, mark)| before.get(path) != Some(mark))
        .collect();
    files.sort_by(|a, b| b.1 .0.cmp(&a.1 .0).then(a.0.cmp(&b.0)));
    files.truncate(200);
    files.into_iter().map(|(path, _)| path).collect()
}

fn parse_break_from(err: &str, from: usize) -> Option<(u32, String)> {
    let err = err.get(from..)?;
    let start = err.rfind("@@strand-break ")?;
    let rest = err.get(start + "@@strand-break ".len()..)?;
    let (line, after) = rest.split_once('\n')?;
    let end = after.find("@@strand-break-end")?;
    Some((line.trim().parse().ok()?, after[..end].to_string()))
}

fn strip_break(err: &str) -> String {
    let mut kept = String::new();
    let mut rest = err;
    while let Some(start) = rest.find("@@strand-break ") {
        kept.push_str(&rest[..start]);
        let Some(end) = rest[start..].find("@@strand-break-end") else {
            break;
        };
        let next = start + end + "@@strand-break-end".len();
        rest = rest.get(next..).unwrap_or("");
        if let Some(stripped) = rest.strip_prefix('\n') {
            rest = stripped;
        }
    }
    kept.push_str(rest);
    kept
}

fn restart_project(name: &str) -> Reply {
    if let Ok(mut slot) = kernels().lock() {
        if let Some(pos) = slot.iter().position(|(key, _)| key == name) {
            let (_, mut proc) = slot.remove(pos);
            let _ = proc.child.kill();
            let _ = proc.child.wait();
        }
    }
    json_ok(r#"{"ok":true}"#.into())
}

fn kernel_exec(name: &str, dir: &Path, source: &str, timeout: u64) -> std::result::Result<KernelResult, String> {
    let mut slot = kernels().lock().map_err(|_| "could not run the notebook".to_string())?;
    if let Some(pos) = slot.iter().position(|(key, _)| key == name) {
        let alive = slot[pos].1.child.try_wait().ok().flatten().is_none();
        if !alive {
            slot.remove(pos);
        }
    }
    if !slot.iter().any(|(key, _)| key == name) {
        let proc = start_kernel()?;
        slot.push((name.to_string(), proc));
    }
    let proc = slot.iter_mut().find(|(key, _)| key == name).map(|(_, proc)| proc).unwrap();
    if writeln!(proc.stdin, "CD {}", dir.display()).is_err() || write!(proc.stdin, "RUN {} {timeout}\n", source.len()).is_err() || proc.stdin.write_all(source.as_bytes()).is_err() || proc.stdin.flush().is_err() {
        let pos = slot.iter().position(|(key, _)| key == name).unwrap();
        let (_, mut dead) = slot.remove(pos);
        let _ = dead.child.kill();
        let _ = dead.child.wait();
        return Err("the notebook kernel stopped".into());
    }
    let pid_line = read_pipe_line(&mut proc.stdout).map_err(|err| err.to_string())?;
    let code_line = read_pipe_line(&mut proc.stdout).map_err(|err| err.to_string())?;
    let out_line = read_pipe_line(&mut proc.stdout).map_err(|err| err.to_string())?;
    let out_len: usize = out_line.trim().trim_start_matches("OUT ").parse().unwrap_or(0);
    let mut out_buf = vec![0u8; out_len];
    if out_len > 0 {
        proc.stdout.read_exact(&mut out_buf).map_err(|err| err.to_string())?;
    }
    let err_line = loop {
        let line = read_pipe_line(&mut proc.stdout).map_err(|err| err.to_string())?;
        if line.is_empty() {
            return Err("the notebook kernel stopped".into());
        }
        if line.trim().starts_with("ERR ") {
            break line;
        }
    };
    let err_len: usize = err_line.trim().trim_start_matches("ERR ").parse().unwrap_or(0);
    let mut err_buf = vec![0u8; err_len];
    if err_len > 0 {
        proc.stdout.read_exact(&mut err_buf).map_err(|err| err.to_string())?;
    }
    let mut cpu_us = 0u64;
    let mut life_us = 0u64;
    loop {
        let line = read_pipe_line(&mut proc.stdout).map_err(|err| err.to_string())?;
        let trimmed = line.trim();
        if let Some(rest) = trimmed.strip_prefix("CPU ") {
            let mut parts = rest.split_whitespace();
            cpu_us = parts.next().unwrap_or("0").parse().unwrap_or(0);
            life_us = parts.next().unwrap_or("0").parse().unwrap_or(0);
        }
        if trimmed == "DONE" || trimmed.is_empty() && line.is_empty() {
            break;
        }
    }
    let pid = pid_line.trim().trim_start_matches("PID ").parse().unwrap_or(0);
    let code = code_line.trim().trim_start_matches("CODE ").parse().unwrap_or(1);
    Ok(KernelResult {
        pid,
        code,
        stdout: String::from_utf8_lossy(&out_buf).replace("\r\n", "\n"),
        stderr: String::from_utf8_lossy(&err_buf).replace("\r\n", "\n"),
        cpu_us,
        life_us,
        timed_out: code < 0,
    })
}

fn start_kernel() -> std::result::Result<KernelProc, String> {
    let exe = std::env::current_exe().map_err(|err| err.to_string())?;
    let mut child = Command::new(exe)
        .arg("--kernel")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|err| format!("could not start the notebook kernel: {err}"))?;
    let stdin = child.stdin.take().ok_or("could not start the notebook kernel")?;
    let stdout = child.stdout.take().ok_or("could not start the notebook kernel")?;
    Ok(KernelProc { child, stdin, stdout })
}

fn read_pipe_line(pipe: &mut ChildStdout) -> std::io::Result<String> {
    let mut line = Vec::new();
    let mut byte = [0u8; 1];
    loop {
        if pipe.read(&mut byte)? == 0 {
            break;
        }
        line.push(byte[0]);
        if byte[0] == b'\n' {
            break;
        }
    }
    Ok(String::from_utf8_lossy(&line).into_owned())
}

fn take_gpu_mark(stderr: &str) -> (String, u64, u64) {
    let mut kept = String::new();
    let mut busy = 0u64;
    let mut cores = 0u64;
    for line in stderr.split_inclusive('\n') {
        let trimmed = line.trim();
        if let Some(rest) = trimmed.strip_prefix("@@strand-gpu ") {
            let mut parts = rest.split_whitespace();
            if let Some(us) = parts.next() {
                busy = us.parse().unwrap_or(busy);
            }
            if let Some(n) = parts.next() {
                cores = n.parse().unwrap_or(cores);
            }
            continue;
        }
        kept.push_str(line);
    }
    (kept, busy, cores)
}

fn take_marks(stderr: &str) -> (String, u64, u64, String) {
    let (text, busy, cores) = take_gpu_mark(stderr);
    let mut kept = String::new();
    let mut rows = Vec::new();
    for line in text.split_inclusive('\n') {
        let trimmed = line.trim();
        if let Some(rest) = trimmed.strip_prefix("@@strand-time ") {
            let mut parts = rest.split_whitespace();
            let name = parts.next().unwrap_or("call").to_string();
            let us: u64 = parts.next().unwrap_or("0").parse().unwrap_or(0);
            rows.push((us, name));
            continue;
        }
        kept.push_str(line);
    }
    rows.sort_by(|a, b| b.0.cmp(&a.0));
    let times = rows
        .iter()
        .take(4)
        .map(|(us, name)| {
            if *us >= 1000 {
                format!("{name} {} ms", us / 1000)
            } else {
                format!("{name} {us} us")
            }
        })
        .collect::<Vec<_>>()
        .join(" · ");
    (kept, busy, cores, times)
}

fn problem_json(line: u32, col: u32, message: &str, c: &str, cuda: &str) -> String {
    format!(
        r#"{{"ok":false,"ms":0,"message":"{}","exe":"","problems":[{{"line":{line},"col":{col},"message":"{}"}}],"c":"{}","cuda":"{}"}}"#,
        js_escape(&format!("{line}:{col}: {message}")),
        js_escape(message),
        js_escape(c),
        js_escape(cuda),
    )
}

fn project_dir(name: &str) -> Option<PathBuf> {
    if !valid_name(name) {
        return None;
    }
    let dir = projects_root().join(name);
    dir.join("project.json").is_file().then_some(dir)
}

fn path_segments(file: &str) -> Option<Vec<&str>> {
    if file.is_empty() {
        return None;
    }
    let mut segs = Vec::new();
    for seg in file.split(['/', '\\']) {
        if seg.is_empty() || seg == "." || seg == ".." || seg.starts_with('.') {
            return None;
        }
        if !seg
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-' || c == '.')
        {
            return None;
        }
        segs.push(seg);
    }
    if segs.is_empty() { None } else { Some(segs) }
}

fn file_leaf(file: &str) -> Option<&str> {
    path_segments(file).and_then(|segs| segs.last().copied())
}

fn project_path(dir: &Path, file: &str) -> Option<PathBuf> {
    let segs = path_segments(file)?;
    let mut path = dir.to_path_buf();
    for seg in segs {
        path.push(seg);
    }
    Some(path)
}

fn preview_file(name: &str) -> bool {
    let Some((_, ext)) = name.rsplit_once('.') else {
        return false;
    };
    matches!(
        ext.to_ascii_lowercase().as_str(),
        "csv" | "tsv" | "txt" | "html" | "htm" | "pdf" | "json" | "md" | "svg" | "ini" | "log"
            | "xml" | "yaml" | "yml" | "fasta" | "fa"
    )
}

fn project_file(name: &str, file: &str) -> Option<PathBuf> {
    let dir = project_dir(name)?;
    let leaf = file_leaf(file)?;
    if !(valid_project_file(leaf) || preview_file(leaf) || leaf == "project.json") {
        return None;
    }
    project_path(&dir, file)
}

fn projects_root() -> PathBuf {
    let home = std::env::var("USERPROFILE")
        .or_else(|_| std::env::var("HOME"))
        .unwrap_or_else(|_| ".".into());
    PathBuf::from(home).join(".strand").join("projects")
}

fn examples_dir() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../examples")
}

fn project_files(dir: &Path) -> Vec<String> {
    let mut files = Vec::new();
    walk_sources(dir, "", &mut files);
    files.sort_by(|a, b| file_rank(a).cmp(&file_rank(b)).then(a.cmp(b)));
    files
}

fn walk_sources(dir: &Path, rel: &str, files: &mut Vec<String>) {
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let name = entry.file_name().to_string_lossy().to_string();
        if path_segments(&name).is_none() {
            continue;
        }
        let path = if rel.is_empty() {
            name.clone()
        } else {
            format!("{rel}/{name}")
        };
        if entry.path().is_dir() {
            walk_sources(&entry.path(), &path, files);
        } else if valid_project_file(&name) && !generated_beside_strand(dir, &name) {
            files.push(path);
        }
    }
}

struct TreeNode {
    name: String,
    path: String,
    dir: bool,
    children: Vec<TreeNode>,
}

fn read_tree(dir: &Path, rel: &str) -> Vec<TreeNode> {
    let mut nodes = Vec::new();
    let Ok(entries) = fs::read_dir(dir) else {
        return nodes;
    };
    let mut entries: Vec<_> = entries.flatten().collect();
    entries.sort_by_key(|entry| entry.file_name());
    for entry in entries {
        let name = entry.file_name().to_string_lossy().to_string();
        if path_segments(&name).is_none() {
            continue;
        }
        let path = if rel.is_empty() {
            name.clone()
        } else {
            format!("{rel}/{name}")
        };
        if entry.path().is_dir() {
            let children = read_tree(&entry.path(), &path);
            nodes.push(TreeNode {
                name,
                path,
                dir: true,
                children,
            });
        } else if !hidden_output(dir, &name) {
            nodes.push(TreeNode {
                name,
                path,
                dir: false,
                children: Vec::new(),
            });
        }
    }
    nodes.sort_by(|a, b| b.dir.cmp(&a.dir).then(a.name.cmp(&b.name)));
    nodes
}

fn hidden_output(dir: &Path, name: &str) -> bool {
    name.to_ascii_lowercase().ends_with(".exe") || generated_beside_strand(dir, name)
}

fn tree_json(nodes: &[TreeNode]) -> String {
    nodes
        .iter()
        .map(|node| {
            if node.dir {
                format!(
                    r#"{{"name":"{}","path":"{}","dir":true,"children":[{}]}}"#,
                    js_escape(&node.name),
                    js_escape(&node.path),
                    tree_json(&node.children)
                )
            } else {
                format!(
                    r#"{{"name":"{}","path":"{}","dir":false}}"#,
                    js_escape(&node.name),
                    js_escape(&node.path)
                )
            }
        })
        .collect::<Vec<_>>()
        .join(",")
}

fn file_rank(name: &str) -> u8 {
    if name.ends_with(".strand") { 0 } else { 1 }
}

fn read_meta(dir: &Path) -> (bool, String) {
    let text = fs::read_to_string(dir.join("project.json")).unwrap_or_default();
    let cpu = json_bool_field(&text, "cpu").unwrap_or(true);
    let from = json_string_field(&text, "from").unwrap_or_default();
    (cpu, from)
}

fn project_timeout(dir: &Path) -> u64 {
    let text = fs::read_to_string(dir.join("project.json")).unwrap_or_default();
    match json_u64_field(&text, "timeout") {
        0 => 20,
        n if n > 3600 => 3600,
        n => n,
    }
}

fn write_meta(dir: &Path, name: &str, cpu: bool, from: &str) -> std::io::Result<()> {
    let timeout = project_timeout(dir);
    let text = format!(
        "{{\n  \"name\": \"{}\",\n  \"cpu\": {},\n  \"from\": \"{}\",\n  \"timeout\": {timeout}\n}}\n",
        js_escape(name),
        if cpu { "true" } else { "false" },
        js_escape(from),
    );
    fs::write(dir.join("project.json"), text)
}

fn exe_path(input: &Path) -> PathBuf {
    let mut path = input.to_path_buf();
    if cfg!(windows) {
        path.set_extension("exe");
    } else {
        path.set_extension("");
    }
    path
}

fn with_ext(path: &Path, ext: &str) -> PathBuf {
    let mut path = path.to_path_buf();
    path.set_extension(ext);
    path
}

fn valid_name(name: &str) -> bool {
    let mut chars = name.chars();
    match chars.next() {
        Some(c) if c.is_ascii_alphabetic() => {}
        _ => return false,
    }
    name.len() <= 41
        && name
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-')
}

fn valid_file(name: &str) -> bool {
    name.strip_suffix(".strand")
        .map(valid_name)
        .unwrap_or(false)
}

const SOURCE_EXTS: &[&str] = &[
    "py", "pyw", "pyi", "ipynb", "nb", "js", "mjs", "cjs", "ts", "tsx", "jsx", "mts", "cts", "c",
    "h", "hh", "cpp", "cc", "cxx", "hpp", "hxx", "rs", "java", "go", "rb", "php", "pl", "pm", "lua",
    "r", "jl", "sh", "bash", "zsh", "fish", "ps1", "psm1", "bat", "cmd", "kt", "kts", "scala", "sc",
    "swift", "dart", "ex", "exs", "hs", "lhs", "ml", "fs", "fsx", "cr", "nim", "zig", "d", "v",
    "odin", "f", "f90", "f95", "for", "awk", "tcl", "wasm", "sql", "lisp", "lsp", "scm", "raku",
    "groovy", "erl",
];

fn valid_source(name: &str) -> bool {
    if name.len() > 80 || name.contains('/') || name.contains('\\') || name.contains("..") {
        return false;
    }
    let Some((stem, ext)) = name.rsplit_once('.') else {
        return false;
    };
    !stem.is_empty()
        && stem
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-')
        && SOURCE_EXTS.contains(&ext.to_ascii_lowercase().as_str())
}

fn valid_notebook(name: &str) -> bool {
    name.strip_suffix(".snb").map(valid_name).unwrap_or(false)
}

fn valid_project_file(name: &str) -> bool {
    valid_file(name) || valid_notebook(name) || valid_source(name)
}

fn generated_beside_strand(dir: &Path, name: &str) -> bool {
    let Some((stem, ext)) = name.rsplit_once('.') else {
        return false;
    };
    (ext.eq_ignore_ascii_case("c") || ext.eq_ignore_ascii_case("cu"))
        && dir.join(format!("{stem}.strand")).is_file()
}

fn valid_example(name: &str) -> bool {
    if name.contains("..") || name.contains('\\') {
        return false;
    }
    if let Some((cat, proj)) = name.split_once('/') {
        return !proj.contains('/')
            && valid_name(cat)
            && valid_name(proj)
            && examples_dir().join(cat).join(proj).join("main.strand").is_file();
    }
    name.ends_with(".strand")
        && name
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-' || c == '.')
}

fn normalize_newlines(text: String) -> String {
    text.replace("\r\n", "\n").replace('\r', "\n")
}

fn clip(text: &str) -> String {
    const MAX: usize = 200_000;
    if text.len() <= MAX {
        return text.to_string();
    }
    let mut end = MAX;
    while end > 0 && !text.is_char_boundary(end) {
        end -= 1;
    }
    format!("{}\noutput truncated", &text[..end])
}

fn json_ok(body: String) -> Reply {
    Reply {
        status: 200,
        content_type: "application/json; charset=utf-8",
        body: body.into_bytes(),
    }
}

fn json_err(status: u16, message: &str) -> Reply {
    json_ok_status(
        status,
        format!(r#"{{"ok":false,"message":"{}"}}"#, js_escape(message)),
    )
}

fn json_ok_status(status: u16, body: String) -> Reply {
    Reply {
        status,
        content_type: "application/json; charset=utf-8",
        body: body.into_bytes(),
    }
}

fn json_opt(value: Option<&str>) -> String {
    match value {
        Some(value) => format!("\"{}\"", js_escape(value)),
        None => "null".to_string(),
    }
}

fn js_escape(text: &str) -> String {
    let mut out = String::new();
    for c in text.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if c.is_control() => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out
}

fn machine_cores() -> usize {
    std::thread::available_parallelism().map(|count| count.get()).unwrap_or(1)
}

fn cores_per_sm(major: i32, minor: i32) -> i32 {
    if major == 8 && minor == 0 {
        64
    } else if major == 7 || (major == 6 && minor == 0) {
        64
    } else if major == 3 {
        192
    } else if major == 2 && minor == 0 {
        32
    } else if major == 2 {
        48
    } else if major >= 5 {
        128
    } else {
        0
    }
}

fn gpu_cores() -> usize {
    static CACHED: OnceLock<usize> = OnceLock::new();
    *CACHED.get_or_init(query_gpu_cores)
}

#[cfg(windows)]
fn query_gpu_cores() -> usize {
    use std::ffi::c_void;
    extern "system" {
        fn LoadLibraryA(name: *const u8) -> *mut c_void;
        fn GetProcAddress(module: *mut c_void, name: *const u8) -> *mut c_void;
    }
    type CuInit = unsafe extern "system" fn(u32) -> i32;
    type CuCount = unsafe extern "system" fn(*mut i32) -> i32;
    type CuGet = unsafe extern "system" fn(*mut i32, i32) -> i32;
    type CuAttr = unsafe extern "system" fn(*mut i32, i32, i32) -> i32;
    unsafe {
        let lib = LoadLibraryA(b"nvcuda.dll\0".as_ptr());
        if lib.is_null() {
            return 0;
        }
        let init_ptr = GetProcAddress(lib, b"cuInit\0".as_ptr());
        let count_ptr = GetProcAddress(lib, b"cuDeviceGetCount\0".as_ptr());
        let get_ptr = GetProcAddress(lib, b"cuDeviceGet\0".as_ptr());
        let attr_ptr = GetProcAddress(lib, b"cuDeviceGetAttribute\0".as_ptr());
        if init_ptr.is_null() || count_ptr.is_null() || get_ptr.is_null() || attr_ptr.is_null() {
            return 0;
        }
        let init: CuInit = std::mem::transmute(init_ptr);
        let count_fn: CuCount = std::mem::transmute(count_ptr);
        let get: CuGet = std::mem::transmute(get_ptr);
        let attr: CuAttr = std::mem::transmute(attr_ptr);
        if init(0) != 0 {
            return 0;
        }
        let mut count = 0;
        if count_fn(&mut count) != 0 || count < 1 {
            return 0;
        }
        let mut device = 0;
        if get(&mut device, 0) != 0 {
            return 0;
        }
        let mut sm = 0;
        let mut major = 0;
        let mut minor = 0;
        if attr(&mut sm, 16, device) != 0 || attr(&mut major, 75, device) != 0 || attr(&mut minor, 76, device) != 0 || sm < 1 {
            return 0;
        }
        let each = cores_per_sm(major, minor);
        if each < 1 {
            0
        } else {
            (sm * each) as usize
        }
    }
}

#[cfg(not(windows))]
fn query_gpu_cores() -> usize {
    0
}

fn json_u64_field(body: &str, key: &str) -> u64 {
    let pattern = format!("\"{key}\":");
    body.split(&pattern)
        .nth(1)
        .and_then(|rest| rest.split([',', '}']).next())
        .and_then(|text| text.trim().parse().ok())
        .unwrap_or(0)
}

fn process_cpu(child: &std::process::Child) -> (u128, u128) {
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
        let mut cpu = 0u128;
        let mut life = 0u128;
        for _ in 0..4 {
            unsafe {
                let mut created = FileTime { lo: 0, hi: 0 };
                let mut exited = FileTime { lo: 0, hi: 0 };
                let mut kernel = FileTime { lo: 0, hi: 0 };
                let mut user = FileTime { lo: 0, hi: 0 };
                if GetProcessTimes(handle, &mut created, &mut exited, &mut kernel, &mut user) != 0 {
                    life = (ticks(exited).saturating_sub(ticks(created)) / 10) as u128;
                    cpu = (ticks(kernel).saturating_add(ticks(user)) / 10) as u128;
                }
            }
            if cpu > 0 {
                break;
            }
            thread::sleep(Duration::from_millis(20));
        }
        (cpu, life)
    }
    #[cfg(not(windows))]
    {
        let _ = child;
        (0, 0)
    }
}

fn json_string_field(body: &str, key: &str) -> Option<String> {
    let pattern = format!("\"{key}\"");
    let mut start = 0;
    while let Some(rel) = body[start..].find(&pattern) {
        let idx = start + rel;
        let after = body[idx + pattern.len()..].trim_start();
        if let Some(rest) = after.strip_prefix(':') {
            let rest = rest.trim_start();
            if let Some(rest) = rest.strip_prefix('"') {
                if let Some(value) = parse_json_string(rest) {
                    return Some(value);
                }
            }
        }
        start = idx + pattern.len();
    }
    None
}

fn json_usize_array(body: &str, key: &str) -> Vec<usize> {
    let pattern = format!("\"{key}\"");
    let Some(pos) = body.find(&pattern) else {
        return Vec::new();
    };
    let after = &body[pos + pattern.len()..];
    let Some(start) = after.find('[') else {
        return Vec::new();
    };
    let Some(end) = after[start..].find(']') else {
        return Vec::new();
    };
    after[start + 1..start + end]
        .split(',')
        .filter_map(|part| part.trim().parse().ok())
        .collect()
}

fn json_bool_field(body: &str, key: &str) -> Option<bool> {
    let pattern = format!("\"{key}\"");
    let mut start = 0;
    while let Some(rel) = body[start..].find(&pattern) {
        let idx = start + rel;
        let after = body[idx + pattern.len()..].trim_start();
        if let Some(rest) = after.strip_prefix(':') {
            let rest = rest.trim_start();
            if rest.starts_with("true") {
                return Some(true);
            }
            if rest.starts_with("false") {
                return Some(false);
            }
        }
        start = idx + pattern.len();
    }
    None
}

fn parse_json_string(rest: &str) -> Option<String> {
    let mut out = String::new();
    let mut chars = rest.chars();
    while let Some(c) = chars.next() {
        match c {
            '"' => return Some(out),
            '\\' => match chars.next()? {
                '"' => out.push('"'),
                '\\' => out.push('\\'),
                '/' => out.push('/'),
                'n' => out.push('\n'),
                'r' => out.push('\r'),
                't' => out.push('\t'),
                'u' => {
                    let hex: String = chars.by_ref().take(4).collect();
                    let code = u32::from_str_radix(&hex, 16).ok()?;
                    out.push(char::from_u32(code).unwrap_or('\u{FFFD}'));
                }
                other => out.push(other),
            },
            other => out.push(other),
        }
    }
    None
}

fn percent_decode(text: &str) -> String {
    let bytes = text.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            let hex = std::str::from_utf8(&bytes[i + 1..i + 3]).unwrap_or("");
            if let Ok(value) = u8::from_str_radix(hex, 16) {
                out.push(value);
                i += 3;
                continue;
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

struct Request {
    method: String,
    path: String,
    host: Option<String>,
    origin: Option<String>,
    body: Vec<u8>,
}

fn read_request(stream: &mut TcpStream) -> std::io::Result<Request> {
    stream.set_read_timeout(Some(Duration::from_secs(60)))?;
    let mut buf = Vec::new();
    let mut tmp = [0u8; 8192];
    let header_end = loop {
        if buf.len() > 1024 * 1024 {
            return Err(std::io::Error::new(
                std::io::ErrorKind::InvalidData,
                "headers too large",
            ));
        }
        let n = stream.read(&mut tmp)?;
        if n == 0 {
            return Err(std::io::Error::new(
                std::io::ErrorKind::UnexpectedEof,
                "closed",
            ));
        }
        buf.extend_from_slice(&tmp[..n]);
        if let Some(pos) = buf.windows(4).position(|window| window == b"\r\n\r\n") {
            break pos;
        }
    };
    let header = String::from_utf8_lossy(&buf[..header_end]).to_string();
    let mut lines = header.split("\r\n");
    let request_line = lines.next().unwrap_or("");
    let mut parts = request_line.split_whitespace();
    let method = parts.next().unwrap_or("").to_string();
    let path = parts.next().unwrap_or("/").to_string();
    let mut content_length = 0usize;
    let mut host = None;
    let mut origin = None;
    for line in lines {
        if let Some((key, value)) = line.split_once(':') {
            if key.eq_ignore_ascii_case("host") {
                host = Some(value.trim().to_string());
            } else if key.eq_ignore_ascii_case("origin") {
                origin = Some(value.trim().to_string());
            }
        }
        if let Some(rest) = line.to_ascii_lowercase().strip_prefix("content-length:") {
            content_length = rest.trim().parse().unwrap_or(0);
        }
    }
    if content_length > 2_000_000 {
        return Err(std::io::Error::new(
            std::io::ErrorKind::InvalidData,
            "body too large",
        ));
    }
    let mut body = buf[header_end + 4..].to_vec();
    while body.len() < content_length {
        let n = stream.read(&mut tmp)?;
        if n == 0 {
            break;
        }
        body.extend_from_slice(&tmp[..n]);
    }
    body.truncate(content_length);
    Ok(Request { method, path, host, origin, body })
}

fn write_response(stream: &mut TcpStream, status: u16, content_type: &str, extra: &str, body: &[u8]) -> std::io::Result<()> {
    let reason = match status {
        200 => "OK",
        400 => "Bad Request",
        403 => "Forbidden",
        404 => "Not Found",
        _ => "Error",
    };
    let header = format!(
        "HTTP/1.1 {status} {reason}\r\nContent-Type: {content_type}\r\nContent-Length: {}\r\nCache-Control: no-store\r\n{extra}Connection: close\r\n\r\n",
        body.len()
    );
    stream.write_all(header.as_bytes())?;
    stream.write_all(body)?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn answers_only_its_own_page() {
        let host = Some("127.0.0.1:47321");
        assert!(from_this_page(host, None));
        assert!(from_this_page(host, Some("http://127.0.0.1:47321")));
        assert!(from_this_page(Some("localhost:47321"), Some("http://localhost:47321")));
        assert!(!from_this_page(host, Some("https://example.com")));
        assert!(!from_this_page(host, Some("http://127.0.0.1:8083")));
        assert!(!from_this_page(host, Some("null")));
        assert!(!from_this_page(Some("example.com:47321"), None));
        assert!(!from_this_page(Some("example.com"), None));
    }

    #[test]
    fn opens_the_page_the_program_named() {
        assert_eq!(app_url(80, ""), "http://127.0.0.1:80/");
        assert_eq!(app_url(8081, "on http://127.0.0.1:8081\nDocs: http://127.0.0.1:8081/docs.\n"), "http://127.0.0.1:8081/docs");
        assert_eq!(app_url(8081, "http://127.0.0.1:9000/other"), "http://127.0.0.1:8081/");
        assert_eq!(app_url(8081, "http://127.0.0.1:80812/other"), "http://127.0.0.1:8081/");
    }

    #[test]
    fn lists_only_what_a_run_wrote() {
        let dir = std::env::temp_dir().join(format!("strand-written-{}", std::process::id()));
        fs::create_dir_all(dir.join("out")).unwrap();
        fs::write(dir.join("main.strand"), "print(1)").unwrap();
        fs::write(dir.join("old.csv"), "a").unwrap();
        let before = file_marks(&dir);
        fs::write(dir.join("old.csv"), "a,b").unwrap();
        fs::write(dir.join("out/page.html"), "x").unwrap();
        fs::write(dir.join("main.exe"), "x").unwrap();
        fs::write(dir.join("main.c"), "x").unwrap();
        let mut got = written_files(&dir, &before);
        got.sort();
        let _ = fs::remove_dir_all(&dir);
        assert_eq!(got, ["old.csv", "out/page.html"]);
    }

    #[test]
    fn parses_json_fields_without_taking_text_inside_source() {
        let body = r#"{"file":"main.strand","cpu":false,"link":true,"source":"var s = \"cpu\"\nprint(\"hi\")\n"}"#;
        assert_eq!(json_string_field(body, "file").as_deref(), Some("main.strand"));
        assert_eq!(json_bool_field(body, "cpu"), Some(false));
        assert_eq!(json_bool_field(body, "link"), Some(true));
        assert_eq!(
            json_string_field(body, "source").as_deref(),
            Some("var s = \"cpu\"\nprint(\"hi\")\n")
        );
    }

    #[test]
    fn project_names_stay_inside_the_projects_folder() {
        assert!(valid_name("hello"));
        assert!(valid_name("parallel_sum"));
        assert!(!valid_name(""));
        assert!(!valid_name("../x"));
        assert!(!valid_name("1abc"));
        assert!(valid_file("main.strand"));
        assert!(path_segments("main.strand").is_some());
        assert!(path_segments("out/report.csv").is_some());
        assert!(path_segments("../x").is_none());
        assert!(path_segments("a/../b").is_none());
        assert!(path_segments("/abs").is_none());
        assert!(file_leaf("out/report.csv") == Some("report.csv"));
        assert!(!valid_file("main.c"));
        assert!(valid_source("hi.py"));
        assert!(valid_source("add.c"));
        assert!(valid_source("note.ipynb"));
        assert!(!valid_source("photo.png"));
        assert!(!valid_source("../hi.py"));
        assert!(valid_notebook("notes.snb"));
        assert!(!valid_notebook("notes.strand"));
    }

    #[test]
    fn a_source_outside_ascii_is_scanned_by_bytes() {
        assert_eq!(shown_source("name = '😀'\n"), "name = '😀'\nprint(name)\n");
        assert_eq!(shown_source("a='日本'\nprint(a)\n"), "a='日本'\nprint(a)\n");
        assert_eq!(percent_decode("caf%C3%A9"), "café");
        assert_eq!(percent_decode("%é"), "%é");
    }

    #[test]
    fn project_timeout_defaults_and_clamps() {
        let dir = std::env::temp_dir().join(format!("strand-limit-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        assert_eq!(project_timeout(&dir), 20);
        fs::write(dir.join("project.json"), "{\"timeout\": 45}").unwrap();
        assert_eq!(project_timeout(&dir), 45);
        fs::write(dir.join("project.json"), "{\"timeout\": 99999}").unwrap();
        assert_eq!(project_timeout(&dir), 3600);
        fs::write(dir.join("project.json"), "{\"timeout\": 0}").unwrap();
        assert_eq!(project_timeout(&dir), 20);
        let _ = fs::remove_dir_all(&dir);
        assert!(gpu_cores() > 0, "the NVIDIA driver did not report CUDA cores");
        let (text, busy, cores) = take_gpu_mark("hello\n@@strand-gpu 40 10496\n");
        assert_eq!(text, "hello\n");
        assert_eq!(busy, 40);
        assert_eq!(cores, 10496);
        assert!(!valid_source("notes.snb"));
        assert!(valid_project_file("notes.snb"));
        let text = "%%\nx = 1\nprint(x)\n\n%% md\nAdds one.\n\n%%\nx = x + 1\nprint(x)\n";
        let cells = parse_notebook(text);
        assert_eq!(cells.len(), 3);
        assert!(cells[1].markdown);
        let (program, spans) = join_notebook(&cells, &[0, 2]);
        assert_eq!(spans, vec![(0, 2), (2, 5)]);
        assert!(program.contains("print('@@strand-cell-0@@')"));
        assert!(program.contains("x = x + 1"));
        let split = split_cell_outputs("@@strand-cell-0@@\n1\n@@strand-cell-1@@\n2\n", 2);
        assert_eq!(split, vec!["1\n".to_string(), "2\n".to_string()]);
        assert!(valid_project_file("main.strand"));
        assert!(valid_example("gpu.strand"));
        assert!(!valid_example("../gpu.strand"));
        assert!(valid_example("data_engineering/etl_orchestrator"));
        assert!(!valid_example("../data_engineering/etl_orchestrator"));
        assert!(example_names().contains(&"data_engineering/etl_orchestrator".to_string()));
    }

    #[test]
    fn notebook_shows_the_last_expression_and_not_the_assignment() {
        let assign = "df = open_file(r\"C:\\Users\\zirot\\New folder\\test files\\bad_employee_data.xlsx\")";
        assert_eq!(strandc::notebook_cell(assign), assign);
        assert_eq!(strandc::notebook_cell("df"), "print(df)");
        assert_eq!(strandc::notebook_cell("df // the table"), "print(df) // the table");
        assert_eq!(
            strandc::notebook_cell("df['employee_id']"),
            "print(df['employee_id'])"
        );
        assert_eq!(
            strandc::notebook_cell("df = open_file('a.xlsx')\ndf"),
            "df = open_file('a.xlsx')\nprint(df)"
        );
        assert_eq!(
            strandc::notebook_cell("print('loading')\ndf"),
            "print('loading')\nprint(df)"
        );
        assert_eq!(strandc::notebook_cell("print(df)"), "print(df)");
        assert_eq!(strandc::notebook_cell("df.free()"), "df.free()");
        let text = "%%\ndf = open_file(r'C:\\Users\\ada\\book.xlsx')\n\n%%\ndf\n";
        let (program, _) = join_notebook(&parse_notebook(text), &[0, 1]);
        let skipped = "%%\na = 1\n\n%%\nb = 2\n\n%%\nc = a\n";
        let (picked, picked_spans) = join_notebook(&parse_notebook(skipped), &[0, 2]);
        assert_eq!(picked_spans.iter().map(|span| span.0).collect::<Vec<_>>(), vec![0, 2]);
        assert!(picked.contains("a = 1"));
        assert!(picked.contains("c = a"));
        assert!(!picked.contains("b = 2"));
        let first = program.find("@@strand-cell-0@@").unwrap();
        let second = program.find("@@strand-cell-1@@").unwrap();
        let shown = program.find("print(df)").unwrap();
        assert!(first < second);
        assert!(program[first..second].contains("df = open_file"));
        assert!(!program[first..second].contains("print(df)"));
        assert!(shown > second);
    }
}
