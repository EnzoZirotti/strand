use std::fs;
use std::path::PathBuf;
use std::process::Command;

fn bin() -> PathBuf {
    PathBuf::from(env!("CARGO_BIN_EXE_strandc"))
}

fn root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("..")
}

fn cc() -> Option<PathBuf> {
    strandc::find_c_compiler()
}

fn compile(src: &std::path::Path, out: &std::path::Path) {
    let status = Command::new(bin())
        .arg(src)
        .arg("-o")
        .arg(out)
        .arg("--cpu")
        .status()
        .expect("run strandc");
    assert!(status.success(), "strandc failed for {}", src.display());
}

fn run(exe: &std::path::Path, dir: &std::path::Path) -> String {
    let output = Command::new(exe)
        .current_dir(dir)
        .output()
        .expect("run program");
    assert!(
        output.status.success(),
        "program failed: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    String::from_utf8_lossy(&output.stdout)
        .replace("\r\n", "\n")
        .replace('\r', "")
}

fn compile_c(src: &std::path::Path, out: &std::path::Path) {
    let cc = cc().expect("clang");
    let mut cmd = Command::new(cc);
    cmd.arg("-std=c11")
        .arg("-O3")
        .arg("-fwrapv")
        .arg("-o")
        .arg(out)
        .arg(src);
    if !cfg!(windows) {
        cmd.arg("-pthread");
    }
    let status = cmd.status().expect("clang");
    assert!(status.success(), "clang failed for {}", src.display());
}

#[test]
fn programs_match_their_expected_output() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-test-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let examples = root().join("examples");

    let cases = [
        ("hello.strand", "42\n"),
        ("pointers.strand", "10\n"),
        ("control.strand", "45\n"),
        ("files.strand", "hi\n"),
        ("text.strand", "hello\n"),
        ("csv.strand", "[\"name\", \"score\"]\n[\"ada\", \"10\"]\n[\"bea\", \"20\"]\n30\nada\n20\n"),
        ("file_scan.strand", "3\n6\n"),
        ("file_numbers.strand", "1001000\n"),
        ("easy.strand", "hi\n100\n1000\n"),
        ("spawn.strand", "2000\n"),
        ("parallel.strand", "9900\n"),
        ("gpu.strand", "3000\n"),
        ("overlap.strand", "20000\n"),
        ("cpu_gpu.strand", "4000000\n"),
        ("parallel_sum.strand", "100000\n"),
        ("table_edit.strand", "[\"name\", \"score\"]\n[\"ada\", \"11\"]\n[\"bea\", \"20\"]\n31\nname,score\nada,11\nbea,20\n\n3\n"),
        ("text_edit.strand", "jello\nAda\n"),
        ("folder_snap.strand", "[\"name\", \"kind\"]\n[\"a.txt\", \"file\"]\ntrue\nfalse\n"),
        (
            "office.strand",
            "Hello Ada\nHello Ada\nHello Ada\n[\"name\", \"n\"]\n[\"ada\", \"1\"]\n[\"name\", \"n\"]\n[\"ada\", \"1\"]\n",
        ),
        ("records.strand", "[\"section\", \"key\", \"value\"]\n[\"pet\", \"name\", \"ada\"]\n[\"name\", \"n\"]\n[\"ada\", \"1\"]\nyes\n[\"a\", \"b\"]\n"),
        (
            "open_kinds.strand",
            "hello\nprint(1)\n\nprint(8)\n\npub fn main() void {}\n\n[\"name\", \"n\"]\n[\"ada\", \"2\"]\n2\n[\"a\", \"b\"]\n[\"section\", \"key\", \"value\"]\n[\"pet\", \"name\", \"ada\"]\n[\"name\"]\n[\"ada\"]\n[\"name\", \"n\"]\n[\"ada\", \"2\"]\n[\"name\", \"n\"]\n[\"ada\", \"2\"]\n[\"name\", \"size\"]\n[\"note.txt\", \"6\"]\ninside\nHello Ada\nHello Ada\nHello Ada\n3\n3\ncustom\nAda\n0\nname,n\nada,2\n\n",
        ),
        (
            "run_kinds.strand",
            "Ada\n\n7\n\n9\n\n8\n\nAda\n\ncould not run pic.png: this file type has no runner\n\n",
        ),
        ("query_shop.strand", "[\"name\", \"n\"]\n[\"ada\", \"2\"]\n"),
    ];
    for (name, expected) in cases {
        let exe = temp.join(name.replace(".strand", ".exe"));
        compile(&examples.join(name), &exe);
        let stdout = run(&exe, &temp);
        assert_eq!(stdout, expected, "{name}");
    }

    let bad = temp.join("race.strand");
    fs::write(
        &bad,
        r#"
        fn main() -> i32 {
          var a: *i64 = alloc(80)
          parallel for i in 0..4 {
            a[0] = 1
          }
          return 0
        }
        "#,
    )
    .unwrap();
    let output = Command::new(bin()).arg(&bad).arg("--check").output().unwrap();
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("error"), "{err}");

    let scale_c = temp.join("scale.c.exe");
    compile_c(&root().join("tests/c/scale.c"), &scale_c);
    assert_eq!(run(&scale_c, &temp), run(&temp.join("gpu.exe"), &temp));

    let parallel_c = temp.join("parallel.c.exe");
    compile_c(&root().join("tests/c/parallel_dot.c"), &parallel_c);
    assert_eq!(
        run(&parallel_c, &temp),
        run(&temp.join("parallel_sum.exe"), &temp)
    );

    let serial_c = temp.join("serial.c.exe");
    compile_c(&root().join("tests/c/serial_dot.c"), &serial_c);
    let bench = temp.join("bench.exe");
    compile(&examples.join("bench.strand"), &bench);
    let mut strand_times = Vec::new();
    let mut c_times = Vec::new();
    let mut strand_result = String::new();
    let mut c_result = String::new();
    for _ in 0..3 {
        let s = run(&bench, &temp);
        let c = run(&serial_c, &temp);
        let mut s_lines = s.lines();
        let mut c_lines = c.lines();
        strand_result = s_lines.next().unwrap().to_string();
        c_result = c_lines.next().unwrap().to_string();
        strand_times.push(s_lines.next().unwrap().parse::<i64>().unwrap());
        c_times.push(c_lines.next().unwrap().parse::<i64>().unwrap());
    }
    assert_eq!(strand_result, c_result);
    assert_eq!(strand_result, "8000000");
    strand_times.sort();
    c_times.sort();
    let strand_ns = strand_times[1];
    let c_ns = c_times[1];
    eprintln!("bench median strand {strand_ns} ns, c {c_ns} ns");
    assert!(
        strand_ns < c_ns.saturating_mul(4) + 50_000_000,
        "strand {strand_ns} ns is much slower than C {c_ns} ns"
    );
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn opens_every_file_type() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-types-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();

    let text = [
        "text", "html", "md", "yaml", "xml", "svg", "jsonl", "ndjson", "cfg", "conf", "env",
        "properties", "log", "rst", "adoc", "asciidoc", "tex", "latex", "bib", "srt", "vtt", "ics",
        "vcf", "diff", "patch", "sql", "graphql", "proto", "css", "scss", "less", "c", "h", "hh",
        "hpp", "hxx", "cpp", "cc", "cxx", "rs", "py", "pyw", "pyi", "js", "mjs", "cjs", "ts", "tsx",
        "jsx", "java", "kt", "kts", "scala", "go", "rb", "php", "pl", "pm", "lua", "r", "jl", "sh",
        "bash", "zsh", "fish", "ps1", "bat", "cmd", "vue", "svelte", "toml", "makefile", "cmake",
        "dockerfile", "gitignore", "txt", "htm", "xhtml", "yml", "markdown",
    ];
    let binary = [
        "png", "jpeg", "gif", "bmp", "webp", "ico", "tif", "tiff", "heic", "heif", "avif", "psd",
        "mp3", "wav", "flac", "aac", "ogg", "m4a", "wma", "aiff", "opus", "mp4", "mov", "avi", "mkv",
        "webm", "wmv", "flv", "mpeg", "mpg", "m4v", "7z", "rar", "gz", "gzip", "bz2", "xz", "tar",
        "tgz", "exe", "dll", "so", "dylib", "bin", "o", "obj", "class", "wasm", "pyc", "ttf", "otf",
        "woff", "woff2", "sqlite", "db", "dbf", "mdb", "iso", "img", "dmg", "doc", "xls", "ppt",
        "pptx", "swf", "blend", "jpg",
    ];
    let raw = [65u8, 0, 66];
    for ext in text {
        fs::write(temp.join(format!("f.{ext}")), b"ada").unwrap();
    }
    for ext in binary {
        fs::write(temp.join(format!("f.{ext}")), raw).unwrap();
    }
    fs::write(temp.join("f.csv"), b"name,n\nada,2\n").unwrap();
    fs::write(temp.join("f.tsv"), b"name\tn\nada\t2\n").unwrap();
    fs::write(temp.join("f.tab"), b"name\tn\nada\t2\n").unwrap();
    fs::write(temp.join("f.ini"), b"[pet]\nname=ada\n").unwrap();
    fs::write(temp.join("f.json"), b"[{\"name\":\"ada\",\"n\":1}]").unwrap();
    fs::write(temp.join("f.zzq"), b"ada").unwrap();
    fs::write(temp.join("f.blob"), raw).unwrap();
    fs::write(temp.join("wide.txt"), [0x61, 0x00, 0x64, 0x00, 0x61, 0x00]).unwrap();

    let mut src = String::from(
        r#"def show_text(name: text, value: text):
  print(name)
  if value == null: print(0)
  else: print(value)
end

def show_len(name: text, value: text):
  print(name)
  if value == null: print(0)
  else: print(data.len(value))
end

def show_cell(name: text, sheet: table):
  print(name)
  if sheet == null: print(0)
  else: print(sheet[0, 0])
end

grid = open_csv('f.csv')
write_xlsx('sample.xlsx', grid)
copy_file('sample.xlsx', 'sample.xlsm')
grid.free()
add_zip('pack.zip', 'note.txt', 'inside')
copy_file('pack.zip', 'pack.jar')
copy_file('pack.zip', 'pack.war')
copy_file('pack.zip', 'pack.ear')
copy_file('pack.zip', 'pack.apk')
copy_file('pack.zip', 'pack.cbz')
write_docx('note.docx', 'Hello Ada')
write_pdf('note.pdf', 'Hello Ada')
"#,
    );
    let mut expect = Vec::new();
    for ext in text {
        src.push_str(&format!("show_text('t-{ext}', open_{ext}('f.{ext}'))\n"));
        expect.push((format!("t-{ext}\nada\n"), format!("text {ext}")));
    }
    for ext in binary {
        src.push_str(&format!("show_len('b-{ext}', open_{ext}('f.{ext}'))\n"));
        expect.push((format!("b-{ext}\n3\n"), format!("bytes {ext}")));
    }
    for (label, call, cell) in [
        ("table-csv", "open_csv('f.csv')", "name"),
        ("table-tsv", "open_tsv('f.tsv')", "name"),
        ("table-tab", "open_tab('f.tab')", "name"),
        ("table-ini", "open_ini('f.ini')", "section"),
        ("table-json", "open_json('f.json')", "name"),
        ("table-xlsx", "open_xlsx('sample.xlsx')", "name"),
        ("table-xlsx-name", "open_xlsx('sample.xlsx', 'sheet1')", "name"),
        ("table-xlsx-missing", "open_xlsx('sample.xlsx', 'Nope')", "name"),
        ("table-xlsm", "open_xlsm('sample.xlsm')", "name"),
        ("table-zip", "open_zip('pack.zip')", "name"),
        ("table-jar", "open_jar('pack.jar')", "name"),
        ("table-war", "open_war('pack.war')", "name"),
        ("table-ear", "open_ear('pack.ear')", "name"),
        ("table-apk", "open_apk('pack.apk')", "name"),
        ("table-cbz", "open_cbz('pack.cbz')", "name"),
        ("file-csv", "open_file('f.csv')", "name"),
    ] {
        src.push_str(&format!("show_cell('{label}', {call})\n"));
        expect.push((format!("{label}\n{cell}\n"), label.to_string()));
    }
    src.push_str(
        r#"show_text('docx', open_docx('note.docx'))
show_text('pdf', open_pdf('note.pdf'))
show_text('zip-text', open_zip_text('pack.zip', 'note.txt'))
show_len('open-bytes', open_bytes('f.png'))
show_text('missing', open_txt('no-such-file-zz.txt'))
show_text('wide', open_txt('wide.txt', 'utf-16le'))
show_text('zzq', open_zzq('f.zzq'))
show_len('blob', open_blob('f.blob'))
show_text('file-md', open_file('f.md'))
show_len('file-png', open_file('f.png'))
pic = 'f.png'
show_len('file-png-var', open_file(pic))
path = 'f.csv'
got = open_file(path)
print('file-var')
if got == null: print(0)
else: print(got)
"#,
    );
    expect.push(("docx\nHello Ada\n".into(), "docx".into()));
    expect.push(("pdf\nHello Ada\n".into(), "pdf".into()));
    expect.push(("zip-text\ninside\n".into(), "zip text".into()));
    expect.push(("open-bytes\n3\n".into(), "open_bytes".into()));
    expect.push(("missing\n0\n".into(), "missing file".into()));
    expect.push(("wide\nada\n".into(), "utf-16le".into()));
    expect.push(("zzq\nada\n".into(), "unknown text".into()));
    expect.push(("blob\n3\n".into(), "unknown bytes".into()));
    expect.push(("file-md\nada\n".into(), "open_file text".into()));
    expect.push(("file-png\n3\n".into(), "open_file bytes".into()));
    expect.push(("file-png-var\n3\n".into(), "open_file variable bytes".into()));

    let program = temp.join("all_types.strand");
    fs::write(&program, src).unwrap();
    let exe = temp.join("all_types.exe");
    compile(&program, &exe);
    let stdout = run(&exe, &temp);
    for (needle, label) in &expect {
        assert!(stdout.contains(needle), "{label} missing from output");
    }
    assert!(stdout.contains("file-var\n"), "variable csv path missing");
    assert!(stdout.contains("ada"), "variable csv path lost the row");

    let book = root().join("bad_employee_data.xlsx");
    fs::copy(&book, temp.join("bad_employee_data.xlsx")).unwrap();
    let employee = temp.join("employee.strand");
    fs::write(
        &employee,
        r#"sheet = open_xlsx('bad_employee_data.xlsx', 'Sheet1')
print(sheet[0, 0])
print(sheet.rows())
print(sheet.cols())
known = open_xlsx('bad_employee_data.xlsx', 'Known Data Issues')
print(known[0, 0])
first = open_xlsx('bad_employee_data.xlsx')
print(first[0, 0])
sheet.free()
known.free()
first.free()
"#,
    )
    .unwrap();
    let employee_exe = temp.join("employee.exe");
    compile(&employee, &employee_exe);
    let listed = run(&employee_exe, &temp);
    assert_eq!(listed, "employee_id\n1041\n14\nIssue_Type\nemployee_id\n");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn runs_source_files() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-run-kinds-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let exe = temp.join("run_kinds.exe");
    compile(&root().join("examples").join("run_kinds.strand"), &exe);
    let stdout = run(&exe, &temp);
    assert_eq!(
        stdout,
        "Ada\n\n7\n\n9\n\n8\n\nAda\n\ncould not run pic.png: this file type has no runner\n\n"
    );
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn queries_sqlite() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-query-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let exe = temp.join("query_shop.exe");
    compile(&root().join("examples").join("query_shop.strand"), &exe);
    let stdout = run(&exe, &temp);
    assert_eq!(
        stdout,
        "[\"name\", \"n\"]\n[\"ada\", \"2\"]\n"
    );
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn sources_share_one_table() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-sources-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let exe = temp.join("sources.exe");
    compile(&root().join("examples").join("sources.strand"), &exe);
    let stdout = run(&exe, &temp);
    assert_eq!(stdout, include_str!("sources.stdout").replace("\r\n", "\n"));
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn science_reshapes_and_summarizes() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-science-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let exe = temp.join("science.exe");
    compile(&root().join("examples").join("science.strand"), &exe);
    let stdout = run(&exe, &temp);
    assert_eq!(stdout, include_str!("science.stdout").replace("\r\n", "\n"));
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn open_file_reads_a_full_path() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-path-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let csv = temp.join("box.csv");
    fs::write(&csv, b"name,n\nada,2\n").unwrap();
    let shown = csv.display().to_string();
    let src = temp.join("open_path.strand");
    fs::write(
        &src,
        format!("sheet = open_file(r'{shown}')\nprint(sheet[1, 0])\npath = r'\"{shown}\"'\nsheet2 = open_file(path)\nprint(sheet2['name'])\n"),
    )
    .unwrap();
    let exe = temp.join("open_path.exe");
    compile(&src, &exe);
    let stdout = run(&exe, &temp);
    assert_eq!(stdout, "ada\n[\"name\"]\n[\"ada\"]\n");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn frame_uses_column_names() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-frame-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let exe = temp.join("frame.exe");
    compile(&root().join("examples").join("frame.strand"), &exe);
    let stdout = run(&exe, &temp);
    assert_eq!(stdout, include_str!("frame.stdout").replace("\r\n", "\n"));
    let _ = fs::remove_dir_all(&temp);
}
