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
            "hello\nprint(1)\n\nprint(8)\n\npub fn main() void {}\n\n[\"name\", \"n\"]\n[\"ada\", \"2\"]\n2\n[\"a\", \"b\"]\n[\"section\", \"key\", \"value\"]\n[\"pet\", \"name\", \"ada\"]\n[\"name\"]\n[\"ada\"]\n[\"name\", \"n\"]\n[\"ada\", \"2\"]\n[\"name\", \"n\"]\n[\"ada\", \"2\"]\n[\"name\", \"size\"]\n[\"note.txt\", \"6\"]\ninside\nHello Ada\nHello Ada\nHello Ada\n3\n3\ncustom\nAda\n0\n[\"name\", \"n\"]\n[\"ada\", \"2\"]\n",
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
    compile_c(&root().join("test files/c/scale.c"), &scale_c);
    assert_eq!(run(&scale_c, &temp), run(&temp.join("gpu.exe"), &temp));

    let parallel_c = temp.join("parallel.c.exe");
    compile_c(&root().join("test files/c/parallel_dot.c"), &parallel_c);
    assert_eq!(
        run(&parallel_c, &temp),
        run(&temp.join("parallel_sum.exe"), &temp)
    );

    let serial_c = temp.join("serial.c.exe");
    compile_c(&root().join("test files/c/serial_dot.c"), &serial_c);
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

    let book = root().join("test files/bad_employee_data.xlsx");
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

#[test]
fn model_fits_scores_and_draws() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-model-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let exe = temp.join("model.exe");
    compile(&root().join("examples").join("model.strand"), &exe);
    let stdout = run(&exe, &temp);
    assert!(
        stdout.starts_with("[\"stat\", \"value\"]\n[\"n\", \"5\"]\n[\"intercept\", \"0\"]\n[\"slope\", \"2\"]\n[\"r2\", \"1\"]\n[\"rmse\", \"0\"]\n0\n"),
        "{stdout}"
    );
    assert!(stdout.contains("<svg") && stdout.contains("</svg>"), "{stdout}");
    assert!(stdout.contains("stroke=\"#c4552a\""), "{stdout}");

    let more = temp.join("more.strand");
    fs::write(
        &more,
        "sheet = table.parse('x,y,city\\n1,0,a\\n2,0,a\\n3,0,b\\n4,1,b\\n5,1,b\\n6,1,b\\n')\nprint(sheet.logistic('x', 'y'))\nprint(sheet.histogram('x', 2))\nprint(sheet.crosstab('city', 'y'))\nsheet.kmeans('x', 2, 'group')\nprint(sheet['group'])\nsheet.mark(1, 7, 'train')\nprint(sheet['train'])\nsheet.ewma('x', 1, 'smooth')\nprint(sheet['smooth'])\n",
    )
    .unwrap();
    let more_exe = temp.join("more.exe");
    compile(&more, &more_exe);
    let more_out = run(&more_exe, &temp);
    assert!(more_out.contains("[\"accuracy\", \"1\"]\n"), "{more_out}");
    assert!(more_out.contains("[\"0\", \"1\", \"3.5\", \"3\"]\n"), "{more_out}");
    assert!(more_out.contains("[\"a\", \"0\", \"2\"]\n"), "{more_out}");
    assert!(more_out.contains("[\"b\", \"0\", \"1\"]\n"), "{more_out}");
    assert!(more_out.contains("[\"b\", \"1\", \"3\"]\n"), "{more_out}");
    assert!(more_out.contains("[\"0\"]\n[\"0\"]\n[\"0\"]\n[\"1\"]\n[\"1\"]\n[\"1\"]\n"), "{more_out}");
    assert!(more_out.contains("[\"train\"]\n[\"1\"]\n[\"1\"]\n[\"1\"]\n[\"1\"]\n[\"1\"]\n[\"1\"]\n"), "{more_out}");
    assert!(more_out.contains("[\"smooth\"]\n[\"1\"]\n[\"2\"]\n[\"3\"]\n[\"4\"]\n[\"5\"]\n[\"6\"]\n"), "{more_out}");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn added_calls_fit_sort_window_and_book() {
    let cc = match cc() {
        Some(cc) => cc,
        None => {
            eprintln!("skipping run tests: clang is not installed");
            return;
        }
    };
    let _ = cc;
    let temp = std::env::temp_dir().join(format!("strand-added-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let src = temp.join("added.strand");
    fs::write(
        &src,
        concat!(
            "line = table.parse('x,y\\n0,1\\n1,3\\n2,5\\n3,7\\n')\n",
            "print(line.mlinreg('y', 'x'))\n",
            "wide = table.parse('x1,x2,y\\n1,0,3\\n0,1,4\\n1,1,6\\n2,1,8\\n')\n",
            "print(wide.mlinreg('y', 'x1', 'x2'))\n",
            "sheet = table.parse('x,y\\n1,a\\n,a\\n')\n",
            "other = table.parse('x,k\\n3,a\\n4,b\\n')\n",
            "other.apply_line(1, 2, 'x', 'hat')\n",
            "print(other)\n",
            "print(sheet.profile())\n",
            "when = table.parse('d,k\\n1970-01-02,a\\n1970/01/01,b\\nnope,c\\n')\n",
            "when.date_col('d', 'day')\n",
            "print(when['day'])\n",
            "groups = table.parse('g,x,y\\na,1,2\\na,2,4\\nb,1,3\\nb,2,6\\n')\n",
            "print(groups.group_linreg('g', 'x', 'y'))\n",
            "print(groups.group_corr('g', 'x', 'y'))\n",
            "order = table.parse('name,n,tag\\nb,1,first\\na,2,mid\\nb,0,last\\na,1,early\\n')\n",
            "print(order.sort('name', 'n'))\n",
            "tied = table.parse('name,tag\\na,first\\nb,mid\\na,second\\n')\n",
            "print(tied.sort('name'))\n",
            "names = table.parse('name,k\\nhello,a\\n')\n",
            "names.replace_part('name', 'll', 'LL')\n",
            "print(names)\n",
            "wrote = write_text('rows.csv', 'a,b\\n1,2\\n3,4\\n5,6\\n7,8\\n')\n",
            "print(read_rows('rows.csv', 1, 2))\n",
            "saved_bad = write_text('bad.csv', 'error\\n\"bad\"\\n')\n",
            "bad = open_csv('bad.csv')\n",
            "print(failed(bad))\n",
            "print(failed(sheet))\n",
            "assert(1)\n",
            "assert(1 == 1, 'kept')\n",
            "left = table.parse('id,k\\n1,a\\n')\n",
            "right = table.parse('id,k\\n2,b\\n')\n",
            "saved = write_book('book.xlsx', left, 'One', right, 'Two')\n",
            "print(open_xlsx('book.xlsx', 'One'))\n",
            "print(open_xlsx('book.xlsx', 'Two'))\n",
            "gone = remove_file('book.xlsx')\n",
            "print('after')\n",
            "print(open_xlsx('book.xlsx', 'Two'))\n",
            "seq = table.parse('x,k\\n1,a\\n2,a\\n3,a\\n4,a\\n5,a\\n6,a\\n')\n",
            "bars = seq.histogram('x', 2)\n",
            "print(bars.chart('bins', 'low', 'n'))\n",
            "print(seq.chart('hist', 'x'))\n",
        ),
    )
    .unwrap();
    let exe = temp.join("added.exe");
    compile(&src, &exe);
    let out = run(&exe, &temp);
    assert!(out.contains("[\"intercept\", \"1\"]\n[\"b1\", \"2\"]\n[\"r2\", \"1\"]\n"), "{out}");
    assert!(out.contains("[\"b2\", \"3\"]\n"), "{out}");
    assert!(out.contains("[\"x\", \"k\", \"hat\"]\n[\"3\", \"a\", \"7\"]\n[\"4\", \"b\", \"9\"]\n"), "{out}");
    assert!(out.contains("[\"x\", \"1\", \"1\", \"1\"]\n"), "{out}");
    assert!(out.contains("[\"y\", \"0\", \"0\", \"1\"]\n"), "{out}");
    assert!(out.contains("[\"day\"]\n[\"1\"]\n[\"0\"]\n[\"\"]\n"), "{out}");
    assert!(out.contains("[\"a\", \"2\", \"0\", \"2\", \"1\"]\n"), "{out}");
    assert!(out.contains("[\"b\", \"2\", \"0\", \"3\", \"1\"]\n"), "{out}");
    assert!(out.contains("[\"a\", \"2\", \"1\"]\n"), "{out}");
    assert!(out.contains("[\"a\", \"1\", \"early\"]\n[\"a\", \"2\", \"mid\"]\n[\"b\", \"0\", \"last\"]\n[\"b\", \"1\", \"first\"]\n"), "{out}");
    assert!(out.contains("[\"a\", \"first\"]\n[\"a\", \"second\"]\n[\"b\", \"mid\"]\n"), "{out}");
    assert!(out.contains("[\"heLLo\", \"a\"]\n"), "{out}");
    assert!(out.contains("[\"a\", \"b\"]\n[\"3\", \"4\"]\n[\"5\", \"6\"]\n"), "{out}");
    assert!(out.contains("true\nfalse\n"), "{out}");
    assert!(out.contains("[\"id\", \"k\"]\n[\"1\", \"a\"]\n"), "{out}");
    assert!(out.contains("after\n[\"id\", \"k\"]\n[\"2\", \"b\"]\n"), "{out}");
    assert!(out.contains("3.5"), "{out}");
    assert!(out.contains(">6</text>"), "{out}");
    let boom = temp.join("boom.strand");
    fs::write(&boom, "assert(0, 'boom')\n").unwrap();
    let boom_exe = temp.join("boom.exe");
    compile(&boom, &boom_exe);
    let failed = Command::new(&boom_exe).current_dir(&temp).output().expect("run assert");
    assert!(!failed.status.success(), "assert should stop the program");
    let err = String::from_utf8_lossy(&failed.stderr);
    assert!(err.contains("boom"), "{err}");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn gpu_cores_share_numeric_work() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let temp = std::env::temp_dir().join(format!("strand-gpu-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let src = temp.join("gpu_share.strand");
    fs::write(
        &src,
        "n = 100000\na: *int = alloc(n * sizeof(int))\nfor i in range(n): a[i] = 1\nsum = 0\nparallel for i in range(n) reduce sum: sum += a[i]\nprint(sum)\nfree(a)\nsheet = table.parse('n,k')\nrow = 0.0\nwhile row < 1200.0 {\n  sheet.add_row()\n  sheet.set_num(sheet.rows() - 1, 0, row)\n  row = row + 1.0\n}\nkept = sheet.select_num('n', '>', 999)\nprint(kept.rows())\nsheet.scale_col('n', 2)\nprint(sheet.num(2, 0))\n",
    )
    .unwrap();
    let exe = temp.join("gpu_share.exe");
    let status = Command::new(bin())
        .arg(&src)
        .arg("-o")
        .arg(&exe)
        .status()
        .expect("run strandc");
    assert!(status.success(), "strandc failed to link with nvcc");
    let output = Command::new(&exe)
        .current_dir(&temp)
        .env("STRAND_GPU_REPORT", "1")
        .output()
        .expect("run gpu program");
    let stdout = String::from_utf8_lossy(&output.stdout).replace("\r\n", "\n");
    let stderr = String::from_utf8_lossy(&output.stderr).replace("\r\n", "\n");
    assert!(output.status.success(), "{stderr}");
    assert_eq!(stdout, "100000\n201\n2\n", "{stdout}");
    let mark = stderr.lines().find(|line| line.starts_with("@@strand-gpu ")).unwrap_or("");
    let mut parts = mark.split_whitespace().skip(1);
    let busy: i64 = parts.next().unwrap_or("0").parse().unwrap_or(0);
    let cores: i64 = parts.next().unwrap_or("0").parse().unwrap_or(0);
    assert!(cores > 0, "gpu cores were not counted: {stderr}");
    assert!(busy > 0, "gpu did no timed work: {stderr}");
    let _ = fs::remove_dir_all(&temp);
}

fn fnv64(bytes: &[u8]) -> String {
    let mut hash: u64 = 14695981039346656037;
    for &byte in bytes {
        hash ^= byte as u64;
        hash = hash.wrapping_mul(1099511628211);
    }
    format!("{hash:016x}")
}

fn link(dir: &std::path::Path, name: &str, source: &str, cpu: bool) -> PathBuf {
    let src = dir.join(format!("{name}.strand"));
    fs::write(&src, source).unwrap();
    let exe = dir.join(format!("{name}.exe"));
    let mut cmd = Command::new(bin());
    cmd.arg(&src).arg("-o").arg(&exe);
    if cpu {
        cmd.arg("--cpu");
    }
    let output = cmd.output().expect("run strandc");
    assert!(
        output.status.success(),
        "strandc failed for {name}: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    exe
}

fn system_only(exe: &std::path::Path, dir: &std::path::Path) -> std::process::Output {
    Command::new(exe)
        .current_dir(dir)
        .env("PATH", r"C:\Windows\System32")
        .output()
        .expect("run bundled program")
}

#[test]
fn next_features() {
    use std::io::{Read, Write};
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let temp = std::env::temp_dir().join(format!("strand-next-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let source = r#"struct Point:
  x: int
  y: int
end
found = 0
i = 1
while i < 10 {
  if i == 4 {
    found = i
    break
  }
  i = i + 1
}
print(found)
total = 0
i = 0
while i < 6 {
  i = i + 1
  if i == 2 {
    continue
  }
  total = total + i
}
print(total)
n = 2
switch n:
case 1:
  print(10)
case 2:
  print(20)
else:
  print(30)
end
word = 'be'
switch word:
case 'a':
  print(1)
case 'be':
  print(2)
else:
  print(0)
end
print(format('{} scored {}', 'ada', 10))
print('abc'.match_re('a.c'))
print('abab'.replace_re('ab', 'x'))
sheet = table.parse('name,city\nAda,Austin\nBea,Boston\n')
kept = sheet.match_col('name', '^A')
print(kept.rows())
sheet.replace_re('city', 'o', '0')
print(sheet[2, 1])
left = table.parse('t,name\n1,a\n3,c\n')
right = table.parse('t,price\n1,10\n2,20\n4,40\n')
joined = left.asof(right, 't', 't')
print(joined[1, 2])
print(joined[2, 2])
scores = table.parse('name,score\nada,10\nada,30\nbea,5\n')
print(scores.query('name, sum(score) by name'))
print(json_get('{"user":{"id":7}}', 'user.id'))
print(time_parse('1970-01-02 00:00:01'))
cls = table.parse('actual,pred\n1,1\n1,0\n0,1\n0,0\n')
print(cls.confusion('actual', 'pred'))
model = table.parse('x,y\n1,0\n1,0\n3,1\n3,1\n')
print(model.tree('x', 'y'))
p: Point
p.x = 3
p.y = 4
q: Point
q = p
print(q.x)
print(p.y)
print(hash('ab'))
write_text('note.txt', 'hello')
print(file_hash('note.txt'))
write_text('blob.bin', 'Za')
view = map_file('blob.bin')
print(view[0])
print(map_len(view))
unmap(view)
write_cols('sheet.col', scores)
back = read_cols('sheet.col')
print(back[1, 0])
print(back[1, 1])
write_text('tiny.csv', 'name,score\nada,10\n')
opened = open_csv('tiny.csv')
print(opened[1, 0])
people = table.parse('id,name\n1,ada\n')
extra = table.parse('id,city\n1,Austin\n')
both = people.join(extra, 'id')
print(both[1, 1])
print(arg(1))
print(arg(2))
print(arg_count())
"#;
    let exe = link(&temp, "features", source, true);
    let output = Command::new(&exe)
        .current_dir(&temp)
        .arg("one")
        .arg("two")
        .env("STRAND_TIME_REPORT", "1")
        .output()
        .expect("run features");
    let stdout = String::from_utf8_lossy(&output.stdout).replace("\r\n", "\n");
    let stderr = String::from_utf8_lossy(&output.stderr).replace("\r\n", "\n");
    assert!(output.status.success(), "{stderr}\n{stdout}");
    let expect = format!(
        "4\n19\n20\n2\nada scored 10\ntrue\nxx\n2\nB0st0n\n10\n20\n[\"name\", \"sum\"]\n[\"ada\", \"40\"]\n[\"bea\", \"5\"]\n7\n86401\n[\"tp\", \"fp\", \"tn\", \"fn\"]\n[\"1\", \"1\", \"1\", \"1\"]\n[\"accuracy\", \"cut\", \"splits\"]\n[\"1\", \"2\", \"1\"]\n3\n4\n{}\n{}\n90\n2\nada\n10\nada\nada\none\ntwo\n3\n",
        fnv64(b"ab"),
        fnv64(b"hello")
    );
    assert_eq!(stdout, expect, "{stdout}");
    assert!(stderr.contains("@@strand-time open "), "{stderr}");
    assert!(stderr.contains("@@strand-time join "), "{stderr}");

    let paused = link(&temp, "pause", "n = 7\nprint(n)\n", true);
    let break_src = temp.join("pause.strand");
    let paused_exe = temp.join("paused.exe");
    let built = Command::new(bin())
        .arg(&break_src)
        .arg("-o")
        .arg(&paused_exe)
        .arg("--cpu")
        .arg("--break")
        .arg("1")
        .output()
        .expect("break build");
    assert!(built.status.success(), "{}", String::from_utf8_lossy(&built.stderr));
    let paused_out = Command::new(&paused_exe).current_dir(&temp).output().expect("paused run");
    let paused_err = String::from_utf8_lossy(&paused_out.stderr).replace("\r\n", "\n");
    assert!(paused_out.status.success(), "{paused_err}");
    assert!(paused_err.contains("@@strand-break 1\n"), "{paused_err}");
    assert!(paused_err.contains("n = 7\n"), "{paused_err}");
    let _ = paused;

    let mut kernel = Command::new(bin())
        .arg("--kernel")
        .stdin(std::process::Stdio::piped())
        .stdout(std::process::Stdio::piped())
        .spawn()
        .expect("kernel");
    let mut kin = kernel.stdin.take().unwrap();
    let mut kout = kernel.stdout.take().unwrap();
    let mut pid = String::new();
    for (nth, body) in ["print(1)\n", "print(2)\n"].iter().enumerate() {
        write!(kin, "RUN {} 30\n", body.len()).unwrap();
        kin.write_all(body.as_bytes()).unwrap();
        kin.flush().unwrap();
        let mut header = String::new();
        loop {
            let mut byte = [0u8; 1];
            assert_eq!(kout.read(&mut byte).unwrap(), 1);
            header.push(byte[0] as char);
            if header.ends_with("OUT ") {
                break;
            }
            assert!(header.len() < 400, "{header}");
        }
        let this_pid = header.lines().find(|line| line.starts_with("PID ")).unwrap().to_string();
        if nth == 0 {
            pid = this_pid;
        } else {
            assert_eq!(this_pid, pid, "kernel process changed");
        }
        let mut digits = String::new();
        loop {
            let mut byte = [0u8; 1];
            kout.read_exact(&mut byte).unwrap();
            if byte[0] == b'\n' {
                break;
            }
            digits.push(byte[0] as char);
        }
        let len: usize = digits.trim().parse().unwrap();
        let mut body_out = vec![0u8; len];
        kout.read_exact(&mut body_out).unwrap();
        let text = String::from_utf8_lossy(&body_out).replace("\r\n", "\n");
        assert_eq!(text, format!("{}\n", nth + 1), "{text}");
        let mut rest = String::new();
        loop {
            let mut byte = [0u8; 1];
            kout.read_exact(&mut byte).unwrap();
            rest.push(byte[0] as char);
            if rest.contains("DONE\n") {
                break;
            }
        }
    }
    writeln!(kin, "QUIT").unwrap();
    drop(kin);
    let status = kernel.wait().unwrap();
    assert!(status.success(), "kernel exit {status}");

    let port = 25000 + (std::process::id() % 10000) as u16;
    let serve = link(
        &temp,
        "serve",
        &format!("sheet = table.parse('name,score\\nada,10\\n')\nserve({port}, sheet)\n"),
        true,
    );
    let child = Command::new(&serve).current_dir(&temp).spawn().expect("serve");
    let mut body = String::new();
    for _ in 0..50 {
        std::thread::sleep(std::time::Duration::from_millis(50));
        if let Ok(mut stream) = std::net::TcpStream::connect(format!("127.0.0.1:{port}")) {
            stream.set_read_timeout(Some(std::time::Duration::from_secs(2))).ok();
            stream.write_all(b"GET /json HTTP/1.0\r\n\r\n").ok();
            let _ = stream.read_to_string(&mut body);
            break;
        }
    }
    let _ = child.wait_with_output();
    assert!(body.contains("ada"), "serve body: {body}");

    let tcp_port = port + 1;
    let listener = std::net::TcpListener::bind(format!("127.0.0.1:{tcp_port}")).unwrap();
    let client = link(
        &temp,
        "tcp",
        &format!("h = tcp_connect('127.0.0.1', {tcp_port})\ntcp_send(h, 'ping')\nprint(tcp_recv(h, 8))\ntcp_close(h)\n"),
        true,
    );
    let client_exe = client.clone();
    let client_dir = temp.clone();
    let client_thread = std::thread::spawn(move || {
        Command::new(&client_exe).current_dir(&client_dir).output().expect("tcp client")
    });
    let (mut sock, _) = listener.accept().expect("accept");
    sock.set_read_timeout(Some(std::time::Duration::from_secs(5))).ok();
    let mut ping = [0u8; 4];
    sock.read_exact(&mut ping).unwrap();
    assert_eq!(&ping, b"ping");
    sock.write_all(b"pong").unwrap();
    let tcp_out = client_thread.join().unwrap();
    let tcp_stdout = String::from_utf8_lossy(&tcp_out.stdout).replace("\r\n", "\n");
    assert!(tcp_out.status.success(), "{}", String::from_utf8_lossy(&tcp_out.stderr));
    assert_eq!(tcp_stdout, "pong\n", "{tcp_stdout}");

    let hello = link(&temp, "hello", "print(1)\n", false);
    assert!(
        !temp.read_dir().unwrap().any(|entry| {
            entry.unwrap().file_name().to_string_lossy().to_ascii_lowercase().starts_with("cudart")
        }),
        "a cpu program bundled the cuda runtime"
    );
    let hello_out = system_only(&hello, &temp);
    assert!(hello_out.status.success(), "{}", String::from_utf8_lossy(&hello_out.stderr));
    assert_eq!(String::from_utf8_lossy(&hello_out.stdout).replace("\r\n", "\n"), "1\n");

    let gpu = link(
        &temp,
        "gpu",
        "sheet = table.parse('n,k')\nrow = 0.0\nwhile row < 1200.0 {\n  sheet.add_row()\n  sheet.set_num(sheet.rows() - 1, 0, 1.0)\n  row = row + 1.0\n}\nprint(sheet.sum('n'))\nprint(sheet.min('n'))\nprint(sheet.max('n'))\nn = 4096\na: *f32 = alloc(n * sizeof(f32))\nb: *f32 = alloc(n * sizeof(f32))\ni = 0\nwhile i < n {\n  a[i] = 1.0 as f32\n  b[i] = 1.0 as f32\n  i = i + 1\n}\nprint(data.dot(a, b, n))\nm = 8\nc: *f32 = alloc(m * m * sizeof(f32))\ndata.matmul(a, b, c, m, m, m)\nprint(c[0])\nfree(a)\nfree(b)\nfree(c)\n",
        false,
    );
    assert!(
        temp.read_dir().unwrap().any(|entry| {
            let name = entry.unwrap().file_name().to_string_lossy().to_ascii_lowercase();
            name.starts_with("cudart64_") && name.ends_with(".dll")
        }),
        "the gpu program did not bundle cudart"
    );
    let gpu_out = Command::new(&gpu)
        .current_dir(&temp)
        .env("PATH", r"C:\Windows\System32")
        .env("STRAND_GPU_REPORT", "1")
        .output()
        .expect("gpu run");
    let gpu_stdout = String::from_utf8_lossy(&gpu_out.stdout).replace("\r\n", "\n");
    let gpu_stderr = String::from_utf8_lossy(&gpu_out.stderr).replace("\r\n", "\n");
    assert!(gpu_out.status.success(), "{gpu_stderr}\n{gpu_stdout}");
    assert_eq!(gpu_stdout, "1200\n1\n1\n4096\n8\n", "{gpu_stdout}");
    assert!(gpu_stderr.contains("@@strand-gpu "), "{gpu_stderr}");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn adt_reflect() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let temp = std::env::temp_dir().join(format!("strand-adt-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let src = temp.join("adt.strand");
    fs::write(
        &src,
        r#"enum Shape:
  Circle(r: float)
  Rect(w: float, h: float)
  Empty
end
fn area(s: Shape) -> float:
  match s:
  case Circle(r):
    3.0 * r * r
  case Rect(w, h):
    w * h
  case Empty:
    0.0
  end
end
fn id(n: int) -> int:
  n
end
fn both(n: int) -> int:
  if n > 0 {
    n
  } else {
    0
  }
end
fn kept(n: int) -> int:
  n;
  4
end
c = Circle(2.0)
print(area(c))
print(area(Rect(3.0, 4.0)))
print(area(Empty()))
print(id(9))
print(both(3))
print(both(0))
print(kept(1))
print(type_name(c))
print(variant(c))
print(is_case(c, 'Circle'))
print(is_case(c, 'Rect'))
print(fields(c))
struct Point:
  x: int
  y: int
end
p: Point
p.x = 3
p.y = 4
print(type_name(p))
print(fields(p))
print(type_name(1))
"#,
    )
    .unwrap();
    let exe = temp.join("adt.exe");
    compile(&src, &exe);
    let got = run(&exe, &temp);
    assert_eq!(
        got,
        "12\n12\n0\n9\n3\n0\n4\nShape\nCircle\ntrue\nfalse\n[\"name\", \"value\"]\n[\"r\", \"2\"]\nPoint\n[\"name\", \"value\"]\n[\"x\", \"3\"]\n[\"y\", \"4\"]\nint\n"
    );
    let bad = temp.join("bad.strand");
    fs::write(&bad, "fn bad(n: int) -> int:\n  n;\nend\n").unwrap();
    let failed = Command::new(bin())
        .arg(&bad)
        .arg("-o")
        .arg(temp.join("bad.exe"))
        .arg("--cpu")
        .output()
        .expect("run strandc");
    assert!(!failed.status.success());
    let err = String::from_utf8_lossy(&failed.stderr);
    assert!(err.contains("must return"), "{err}");
    let _ = fs::remove_dir_all(&temp);
}

fn run_example(name: &str) -> (std::path::PathBuf, String) {
    let temp = std::env::temp_dir().join(format!("strand-{name}-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let exe = temp.join(format!("{name}.exe"));
    compile(&root().join("examples").join(format!("{name}.strand")), &exe);
    let stdout = run(&exe, &temp);
    (temp, stdout)
}

#[test]
fn math_calls() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_example("math");
    assert_eq!(
        stdout,
        "3\n2\n8\n1\n4\n3\n4\n3\n-3\n256\n5\n1\n10\n0\n1\n0\n1\n0\n-2\ntrue\ntrue\ntrue\n4\ntrue\ntrue\n5\n5\n"
    );
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn kernels_conjunction() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_example("conjunction");
    assert_eq!(
        stdout,
        "3055\n7\n5462\nTracked\nKind\nfalse\nConjunction screen\n"
    );
    let html = fs::read_to_string(temp.join("conjunction.html")).unwrap();
    assert!(html.contains("<svg"), "{html}");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn kernels_nbody() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_example("nbody");
    assert_eq!(stdout, "592821\n-3850\n75099\nN-body forces\n");
    let html = fs::read_to_string(temp.join("nbody.html")).unwrap();
    assert!(html.contains("<svg"), "{html}");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn kernels_swarm() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_example("swarm");
    assert_eq!(stdout, "2508\n59\n");
    assert!(temp.join("swarm.csv").is_file());
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn kernels_migrate() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_example("migrate");
    assert_eq!(stdout, "742239\n262144\n");
    let html = fs::read_to_string(temp.join("migrate.html")).unwrap();
    assert!(html.contains("<svg"), "{html}");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn kernels_align() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_example("align");
    assert_eq!(stdout, "8128\n128\n0\n1\nA\n");
    assert!(temp.join("align.csv").is_file());
    let _ = fs::remove_dir_all(&temp);
}

fn run_real(name: &str, data: &str) -> (std::path::PathBuf, String) {
    let temp = std::env::temp_dir().join(format!("strand-{name}-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    fs::copy(root().join("test files").join(data), temp.join(data)).unwrap();
    let exe = temp.join(format!("{name}.exe"));
    compile(&root().join("examples").join(format!("{name}.strand")), &exe);
    let stdout = run(&exe, &temp);
    (temp, stdout)
}

#[test]
fn real_ships() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_real("ships", "ships.csv");
    assert_eq!(stdout, "2048\n411\n482\n8\n338385508\n");
    assert!(temp.join("ships_hits.csv").is_file());
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn real_stars() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_real("stars", "stars.csv");
    assert_eq!(stdout, "2048\n110\n145\n4\n17702\n");
    assert!(temp.join("stars_hits.csv").is_file());
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn real_quakes() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_real("quakes", "quakes.csv");
    assert_eq!(stdout, "2035\n12428\n398\n133\naka2026xrumva\n");
    assert!(temp.join("quakes_hits.csv").is_file());
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn live_quakes_from_file() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let temp = std::env::temp_dir().join(format!("strand-live-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    fs::copy(root().join("test files").join("usgs_week.csv"), temp.join("usgs_week.csv")).unwrap();
    let exe = temp.join("live.exe");
    compile(&root().join("examples").join("live.strand"), &exe);
    let output = std::process::Command::new(&exe)
        .current_dir(&temp)
        .env("STRAND_FEED", "usgs_week.csv")
        .output()
        .expect("run live");
    assert!(output.status.success(), "{}", String::from_utf8_lossy(&output.stderr));
    let stdout = String::from_utf8_lossy(&output.stdout).replace("\r\n", "\n").replace('\r', "");
    assert_eq!(stdout, "674\n11650\n400\n143\naka2026xrumva\nsaved\n");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn net_examples_from_file() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let temp = std::env::temp_dir().join(format!("strand-net-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let files = root().join("test files");
    fs::copy(files.join("count.json"), temp.join("count.json")).unwrap();
    fs::copy(files.join("event.json"), temp.join("event.json")).unwrap();
    fs::copy(files.join("echo.json"), temp.join("echo.json")).unwrap();
    let json_exe = temp.join("json_api.exe");
    compile(&root().join("examples").join("json_api.strand"), &json_exe);
    let json_out = std::process::Command::new(&json_exe)
        .current_dir(&temp)
        .env("STRAND_JSON", "saved")
        .output()
        .expect("run json api");
    assert!(json_out.status.success(), "{}", String::from_utf8_lossy(&json_out.stderr));
    let json_stdout = String::from_utf8_lossy(&json_out.stdout).replace("\r\n", "\n").replace('\r', "");
    assert_eq!(json_stdout, "75\n7 km ESE of Mazo Cruz, Peru\nus6000ufka\nsaved\n");
    let post_exe = temp.join("post_api.exe");
    compile(&root().join("examples").join("post_api.strand"), &post_exe);
    let post_out = std::process::Command::new(&post_exe)
        .current_dir(&temp)
        .env("STRAND_POST", "saved")
        .output()
        .expect("run post api");
    assert!(post_out.status.success(), "{}", String::from_utf8_lossy(&post_out.stderr));
    let post_stdout = String::from_utf8_lossy(&post_out.stdout).replace("\r\n", "\n").replace('\r', "");
    assert_eq!(post_stdout, "ada\n2\nBearer demo\nsaved\n");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn real_sequences() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let (temp, stdout) = run_real("sequences", "flu_ha.fasta");
    assert_eq!(stdout, "48\n1128\n400\n0\n1\nG\n");
    assert!(temp.join("sequences.csv").is_file());
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn data_science_examples() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let pid = std::process::id();
    let ds = root().join("examples").join("data_science");

    // 1. table_analysis
    let df_temp = std::env::temp_dir().join(format!("strand-ds-tbl-{pid}"));
    let _ = fs::remove_dir_all(&df_temp);
    fs::create_dir_all(&df_temp).unwrap();
    let df_src = ds.join("table_analysis");
    fs::copy(df_src.join("orders.csv"), df_temp.join("orders.csv")).unwrap();
    fs::copy(df_src.join("customers.csv"), df_temp.join("customers.csv")).unwrap();
    let df_exe = df_temp.join("table_analysis.exe");
    compile(&df_src.join("main.strand"), &df_exe);
    let df_out = run(&df_exe, &df_temp);
    assert!(df_out.contains("RAW_ROWS\n12\n"), "{df_out}");
    assert!(df_out.contains("CLEAN_ROWS\n11\n"), "{df_out}");
    assert!(df_out.contains("UNMATCHED_ROWS\n1\n"), "{df_out}");
    assert!(df_out.contains("HIGH_VALUE_ROWS\n8\n"), "{df_out}");
    assert!(df_out.contains("EXPORT_OK\ntrue\n"), "{df_out}");
    assert!(df_temp.join("orders_clean.csv").is_file());
    assert!(df_temp.join("orders_clean.scol").is_file());
    let _ = fs::remove_dir_all(&df_temp);

    // 2. sales_analytics
    let sales_temp = std::env::temp_dir().join(format!("strand-ds-sales-{pid}"));
    let _ = fs::remove_dir_all(&sales_temp);
    fs::create_dir_all(&sales_temp).unwrap();
    let sales_src = ds.join("sales_analytics");
    fs::copy(sales_src.join("sales.csv"), sales_temp.join("sales.csv")).unwrap();
    fs::copy(sales_src.join("regions.csv"), sales_temp.join("regions.csv")).unwrap();
    let sales_exe = sales_temp.join("sales_analytics.exe");
    compile(&sales_src.join("main.strand"), &sales_exe);
    let sales_out = run(&sales_exe, &sales_temp);
    assert!(sales_out.contains("VALID_RECORDS\n23\n"), "{sales_out}");
    assert!(sales_out.contains("GROSS_REVENUE\n42919\n"), "{sales_out}");
    assert!(sales_out.contains("NET_REVENUE\n41046\n"), "{sales_out}");
    assert!(sales_out.contains("AD_REV_CORR_PCT\n99\n"), "{sales_out}");
    assert!(sales_out.contains("FIT_R2_PCT\n98\n"), "{sales_out}");
    assert!(sales_out.contains("FILES_WRITTEN\ntrue\n"), "{sales_out}");
    for artifact in [
        "report_clean.csv",
        "report_by_region.csv",
        "revenue_by_region.svg",
        "ad_spend_fit.svg",
        "net_revenue_hist.svg",
        "sales_report.html",
    ] {
        assert!(sales_temp.join(artifact).is_file(), "missing {artifact}");
    }
    let html = fs::read_to_string(sales_temp.join("sales_report.html")).unwrap();
    assert!(html.contains("<svg ") && html.contains("41046") && html.contains("Elena"), "{html}");
    let _ = fs::remove_dir_all(&sales_temp);
}

#[test]
fn core_foundations() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let pid = std::process::id();
    let temp = std::env::temp_dir().join(format!("strand-core-foundations-{pid}"));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(temp.join("sub")).unwrap();

    // 1. Multi-file diamond import + full standard library test program
    fs::write(
        temp.join("sub").join("shared.strand"),
        "fn base_factor() -> i64 {\n    return 7\n}\n",
    )
    .unwrap();
    fs::write(
        temp.join("mod_a.strand"),
        "import 'sub/shared'\nfn from_a(x: i64) -> i64 {\n    return x * base_factor()\n}\n",
    )
    .unwrap();
    fs::write(
        temp.join("mod_b.strand"),
        "import 'sub/shared'\nfn from_b(x: i64) -> i64 {\n    return x + base_factor()\n}\n",
    )
    .unwrap();

    let main_src = r#"import 'mod_a'
import 'mod_b'

fn main() -> i32 {
    // Imports (diamond deduplication)
    print(format('IMPORT={}', from_a(6) + from_b(3)))

    // Text concat, conversions, json escape/quote
    s = 'hello' + ' ' + 'strand' + ' ' + to_text(42) + ' ' + to_text(true)
    print('CONCAT=' + s)
    print(format('CONV={},{}', to_int('-123') + 23, to_float('2.5') * 4.0))
    print('JQUOTE=' + json_quote('a"b'))

    // List operations
    xs = list.new()
    xs.push('charlie')
    xs.push('alpha')
    xs.push('bravo')
    xs.sort()
    xs[1] = 'beta'
    xs.push(99)
    popped = xs.pop()
    sub = xs.slice(0, 2)
    print(format('LIST={}|{}|{}|{}|{}|{}',
        xs.join(','),
        xs[-1],
        popped,
        xs.find('beta'),
        xs.has('alpha'),
        sub.join(':')))
    xs_round = list.parse_json(xs.json())
    print(format('LIST_JSON={}|{}', xs_round.len(), xs_round.join(',')))
    nums = list.new()
    nums.push(100)
    nums.push(2)
    nums.push(30)
    nums.sort_num()
    nums.reverse()
    print('NUMS=' + nums.join(','))
    deleted_item = xs.del(1)
    print(format('LIST_DEL={}|{}', deleted_item, xs.len()))

    // Map operations
    m = map.new()
    m['host'] = 'localhost'
    m['port'] = 8080
    m['ratio'] = 1.5
    m['tls'] = true
    print(format('MAP={}|{}|{}|{}|{}|{}',
        m['host'],
        to_int(m['port']),
        m.num('ratio'),
        m.has('tls'),
        m.get_or('missing', 'fallback'),
        m.len()))
    m_round = map.parse_json(m.json())
    print(format('MAP_JSON={}|{}|{}',
        m_round.keys().join(','),
        m_round.values().join(','),
        m_round['host']))
    removed_key = m.del('ratio')
    print(format('MAP_DEL={}|{}', removed_key, m.len()))

    // Seeded random determinism
    random.seed(12345)
    r1 = random.range(0, 100000)
    u1 = random.uniform(10.0, 20.0)
    n1 = random.normal(0.0, 1.0)
    deck = list.new()
    deck.push('A')
    deck.push('B')
    deck.push('C')
    deck.push('D')
    random.shuffle(deck)
    shuf1 = deck.join('')
    ch1 = random.choice(deck)

    random.seed(12345)
    r2 = random.range(0, 100000)
    u2 = random.uniform(10.0, 20.0)
    n2 = random.normal(0.0, 1.0)
    deck2 = list.new()
    deck2.push('A')
    deck2.push('B')
    deck2.push('C')
    deck2.push('D')
    random.shuffle(deck2)
    shuf2 = deck2.join('')
    ch2 = random.choice(deck2)
    print(format('RAND_DET={}|{}|{}|{}|{}|{}',
        r1 == r2,
        u1 == u2,
        n1 == n2,
        shuf1.eq(shuf2),
        ch1.eq(ch2),
        u1 >= 10.0 && u1 < 20.0))

    // Crypto exact NIST/RFC vectors
    print('SHA_EMPTY=' + crypto.sha256(''))
    print('SHA_ABC=' + crypto.sha256('abc'))
    print('HMAC_RFC=' + crypto.hmac_sha256('Jefe', 'what do ya want for nothing?'))
    print('PBKDF2_RFC=' + crypto.pbkdf2('password', 'salt', 1))
    b64 = crypto.base64_encode('Strand>>2026?')
    b64u = crypto.base64url_encode('Strand>>2026?')
    url = crypto.url_encode('a=1&b=hello world/ok')
    rhex = crypto.random_hex(16)
    uid = crypto.uuid()
    print(format('CRYPTO_RT={}|{}|{}|{}|{}|{}|{}|{}',
        crypto.base64_decode(b64).eq('Strand>>2026?'),
        crypto.base64url_decode(b64u).eq('Strand>>2026?'),
        b64u.find('=') < 0,
        crypto.url_decode(url).eq('a=1&b=hello world/ok'),
        crypto.eq('secret', 'secret'),
        crypto.eq('secret', 'Secret'),
        rhex.len(),
        uid.len()))
    print('UUID_V4=' + uid.slice(14, 1))

    // Structured logger
    logger.level('warn')
    logger.json(true)
    logger.file('events.log')
    logger.info('filtered out')
    logger.warn('disk high')
    logger.error('disk full')
    logger.file('')

    list.free(xs)
    list.free(sub)
    list.free(xs_round)
    list.free(nums)
    list.free(deck)
    list.free(deck2)
    map.free(m)
    map.free(m_round)
    return 0
}
"#;
    let main_path = temp.join("main.strand");
    fs::write(&main_path, main_src).unwrap();
    let exe = temp.join("core_test.exe");
    compile(&main_path, &exe);
    let out = run(&exe, &temp);

    assert!(out.contains("IMPORT=52\n"), "{out}");
    assert!(out.contains("CONCAT=hello strand 42 true\n"), "{out}");
    assert!(out.contains("CONV=-100,10\n"), "{out}");
    assert!(out.contains("JQUOTE=\"a\\\"b\"\n"), "{out}");
    assert!(out.contains("LIST=alpha,beta,charlie|charlie|99|1|true|alpha:beta\n"), "{out}");
    assert!(out.contains("LIST_JSON=3|alpha,beta,charlie\n"), "{out}");
    assert!(out.contains("NUMS=100,30,2\n"), "{out}");
    assert!(out.contains("LIST_DEL=true|2\n"), "{out}");
    assert!(out.contains("MAP=localhost|8080|1.5|true|fallback|4\n"), "{out}");
    assert!(out.contains("MAP_JSON=host,port,ratio,tls|localhost,8080,1.5,true|localhost\n"), "{out}");
    assert!(out.contains("MAP_DEL=true|3\n"), "{out}");
    assert!(out.contains("RAND_DET=true|true|true|true|true|true\n"), "{out}");
    assert!(
        out.contains("SHA_EMPTY=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\n"),
        "{out}"
    );
    assert!(
        out.contains("SHA_ABC=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n"),
        "{out}"
    );
    assert!(
        out.contains("HMAC_RFC=5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843\n"),
        "{out}"
    );
    assert!(
        out.contains("PBKDF2_RFC=120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b\n"),
        "{out}"
    );
    assert!(out.contains("CRYPTO_RT=true|true|true|true|true|false|32|36\n"), "{out}");
    assert!(out.contains("UUID_V4=4\n"), "{out}");

    let log_text = fs::read_to_string(temp.join("events.log")).unwrap();
    assert!(!log_text.contains("filtered out"), "{log_text}");
    assert!(log_text.contains("\"level\":\"WARN\",\"msg\":\"disk high\""), "{log_text}");
    assert!(log_text.contains("\"level\":\"ERROR\",\"msg\":\"disk full\""), "{log_text}");

    // 2. Circular import & imported-main error checks
    fs::write(temp.join("cyc_a.strand"), "import 'cyc_b'\nfn fa() -> i64 { return 1 }\n").unwrap();
    fs::write(temp.join("cyc_b.strand"), "import 'cyc_a'\nfn fb() -> i64 { return 2 }\n").unwrap();
    let cyc_err = strandc::compile_str_in("import 'cyc_a'\nfn main() -> i32 { return 0 }\n", Some(&temp))
        .err()
        .expect("circular import must fail");
    assert!(cyc_err.message.contains("circular import"), "{}", cyc_err.message);

    fs::write(temp.join("has_main.strand"), "fn main() -> i32 { return 0 }\n").unwrap();
    let main_err = strandc::compile_str_in("import 'has_main'\nfn main() -> i32 { return 0 }\n", Some(&temp))
        .err()
        .expect("imported main must fail");
    assert!(main_err.message.contains("cannot define main"), "{}", main_err.message);

    // 3. Example project: examples/automation/core_toolkit
    let tk_temp = std::env::temp_dir().join(format!("strand-core-toolkit-{pid}"));
    let _ = fs::remove_dir_all(&tk_temp);
    fs::create_dir_all(&tk_temp).unwrap();
    let tk_src = root().join("examples").join("automation").join("core_toolkit").join("main.strand");
    let tk_exe = tk_temp.join("core_toolkit.exe");
    compile(&tk_src, &tk_exe);
    let tk_out = run(&tk_exe, &tk_temp);
    assert!(tk_out.contains("Strand Core v2\n"), "{tk_out}");
    assert!(tk_out.contains("services: ingest -> validate -> serve -> publish\n"), "{tk_out}");
    assert!(tk_out.contains("token valid=true tampered=false\n"), "{tk_out}");
    assert!(tk_out.contains("pbkdf2 len=64 url_roundtrip=true uuid_len=36\n"), "{tk_out}");
    assert!(tk_temp.join("toolkit_events.log").is_file());

    let _ = fs::remove_dir_all(&temp);
    let _ = fs::remove_dir_all(&tk_temp);
}

#[test]
fn native_sql_database() {
    use std::io::{Read, Write};
    use std::net::TcpListener;
    use std::thread;

    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let pid = std::process::id();
    let temp = std::env::temp_dir().join(format!("strand-native-db-{pid}"));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();

    // Local mock HTTP server answering both ClickHouse (CSVWithNames) and Databricks (JSON_ARRAY)
    let listener = TcpListener::bind("127.0.0.1:0").expect("bind mock http");
    let port = listener.local_addr().unwrap().port();
    let server = thread::spawn(move || {
        for _ in 0..2 {
            if let Ok((mut stream, _)) = listener.accept() {
                let mut buf = [0u8; 4096];
                let n = stream.read(&mut buf).unwrap_or(0);
                let req = String::from_utf8_lossy(&buf[..n]);
                if req.contains("/api/2.0/sql/statements") {
                    let body = r#"{"status":{"state":"SUCCEEDED"},"manifest":{"schema":{"columns":[{"name":"env"},{"name":"rows"}]}},"result":{"data_array":[["prod","42"],["stage","7"]]}}"#;
                    let resp = format!(
                        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
                        body.len(),
                        body
                    );
                    let _ = stream.write_all(resp.as_bytes());
                } else {
                    let body = "metric,val\nclicks,128\nviews,512\n";
                    let resp = format!(
                        "HTTP/1.1 200 OK\r\nContent-Type: text/csv\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
                        body.len(),
                        body
                    );
                    let _ = stream.write_all(resp.as_bytes());
                }
            }
        }
    });

    let src = format!(
        r#"fn main() -> i32 {{
    conn = db.open('test_suite.sdb')

    // DDL + constraints + AUTOINCREMENT + DEFAULT
    conn.exec('CREATE TABLE users (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, email TEXT UNIQUE, dept TEXT DEFAULT \'eng\', score REAL);')
    conn.exec('CREATE TABLE tasks (tid INTEGER PRIMARY KEY AUTOINCREMENT, uid INTEGER, title TEXT, pts INTEGER, done INTEGER DEFAULT 0);')
    conn.exec('INSERT INTO users (name, email, dept, score) VALUES (\'Ada\', \'ada@ex.com\', \'eng\', 95.5), (\'Grace\', \'grace@ex.com\', \'eng\', 98.0), (\'Alan\', \'alan@ex.com\', \'math\', 91.0), (\'Linus\', \'linus@ex.com\', \'ops\', NULL);')
    print(format('LAST_ID={{}}', conn.last_id()))

    // UNIQUE & NOT NULL constraint enforcement
    dup_rc = conn.exec('INSERT INTO users (name, email) VALUES (\'Copy\', \'ada@ex.com\')')
    dup_err = conn.last_error()
    null_rc = conn.exec('INSERT INTO users (name, email) VALUES (NULL, \'x@ex.com\')')
    print(format('CONSTRAINTS={{}}|{{}}|{{}}', dup_rc, dup_err.contains('UNIQUE'), null_rc))

    // INSERT OR IGNORE / OR REPLACE
    ign = conn.exec('INSERT OR IGNORE INTO users (name, email) VALUES (\'Copy\', \'ada@ex.com\')')
    rep = conn.exec('INSERT OR REPLACE INTO users (id, name, email, dept, score) VALUES (3, \'Alan T\', \'alan@ex.com\', \'math\', 94.0)')
    print(format('CONFLICT_MODES={{}}|{{}}', ign, rep))

    // ALTER TABLE ADD COLUMN & UPDATE & prepared params (including injection-safe text)
    conn.exec('ALTER TABLE users ADD COLUMN active INTEGER DEFAULT 1')
    p = list.new()
    p.push('x\' OR \'1\'=\'1')
    p.push('safe@ex.com')
    p.push(88.5)
    conn.exec_params('INSERT INTO users (name, email, score) VALUES (?, ?, ?)', p)
    list.free(p)
    q = list.new()
    q.push('x\' OR \'1\'=\'1')
    found = conn.query_one_params('SELECT email, score FROM users WHERE name = ?', q)
    list.free(q)
    print(format('PARAM_SAFE={{}}|{{}}', found['email'], found['score']))
    found.free()

    // Tasks for JOIN / GROUP BY / HAVING / UNION / LIMIT / OFFSET / functions
    conn.exec('INSERT INTO tasks (uid, title, pts, done) VALUES (1, \'Build SQL\', 10, 1), (1, \'Add Joins\', 8, 1), (2, \'Compiler\', 12, 1), (3, \'Proof\', 6, 0), (99, \'Orphan\', 5, 0);')

    // INNER JOIN + GROUP BY + HAVING + ORDER BY alias
    agg = conn.query('SELECT u.name, COUNT(*) AS cnt, SUM(t.pts) AS total_pts, GROUP_CONCAT(t.title, \'/\') AS titles FROM users u INNER JOIN tasks t ON u.id = t.uid GROUP BY u.name HAVING SUM(t.pts) >= 10 ORDER BY total_pts DESC')
    print(format('AGG={{}}|{{}}|{{}}', agg.rows() - 1, agg[1, 0], agg[1, 2]))
    agg.free()

    // RIGHT JOIN catches orphan task
    rj = conn.query('SELECT COALESCE(u.name, \'unassigned\') AS owner, t.title FROM users u RIGHT JOIN tasks t ON u.id = t.uid WHERE u.id IS NULL')
    print(format('RIGHT_JOIN={{}}|{{}}', rj[1, 0], rj[1, 1]))
    rj.free()

    // Scalar functions, CASE, LIKE, BETWEEN, IN, DISTINCT, UNION, LIMIT/OFFSET
    fx = conn.scalar('SELECT UPPER(SUBSTR(name, 1, 3)) || \'-\' || CAST(ROUND(score, 0) AS TEXT) FROM users WHERE email LIKE \'%grace%\' AND score BETWEEN 90 AND 100')
    print('FUNCS=' + fx)
    un = conn.query('SELECT dept FROM users WHERE dept IN (\'eng\', \'math\') UNION SELECT \'ops\' ORDER BY 1 ASC LIMIT 2 OFFSET 1')
    print(format('UNION={{}}|{{}}|{{}}', un.rows() - 1, un[1, 0], un[2, 0]))
    un.free()
    case_v = conn.scalar('SELECT CASE WHEN score >= 95 THEN \'top\' ELSE \'good\' END FROM users WHERE id = 1')
    print('CASE=' + case_v)
    no_from = conn.scalar('SELECT 6 * 7')
    print('NO_FROM=' + no_from)

    // SQL-level transaction rollback + commit + dump replay
    conn.exec('BEGIN; DELETE FROM tasks WHERE done = 0; ROLLBACK;')
    print('SQL_ROLLBACK=' + conn.scalar('SELECT COUNT(*) FROM tasks'))
    dump = conn.dump_sql()
    mem = db.open(':memory:')
    mem.exec(dump)
    print('DUMP_REPLAY=' + mem.scalar('SELECT COUNT(*) FROM tasks'))
    mem.close()

    // Bulk load_table with inferred types
    write_text('inv.csv', 'sku,qty,price\nA1,4,12.5\nB2,2,25.0\n')
    raw_tbl = open_csv('inv.csv')
    nloaded = conn.load_table('inventory', raw_tbl)
    raw_tbl.free()
    inv_sum = conn.scalar('SELECT SUM(qty * price) FROM inventory')
    print(format('LOAD_TABLE={{}}|{{}}', nloaded, inv_sum))

    // Schema introspection + persistence across close/reopen
    sch = conn.schema('inventory')
    print(format('INV_SCHEMA={{}}|{{}}|{{}}', sch[1, 1], sch[2, 1], sch[3, 1]))
    sch.free()
    conn.close()

    // Zero-Python query_sqlite on persisted SDB1 file
    sq = query_sqlite('test_suite.sdb', 'SELECT COUNT(*) AS n FROM inventory')
    print('QUERY_SQLITE=' + sq[1, 0])
    sq.free()

    // Zero-Python native HTTP ClickHouse & Databricks drivers
    ch = query_clickhouse('http://127.0.0.1:{port}/', 'SELECT metric, val FROM events')
    print(format('CLICKHOUSE={{}}|{{}}|{{}}', ch.rows() - 1, ch[1, 0], ch[2, 1]))
    ch.free()

    dbx = query_databricks('http://127.0.0.1:{port};demo-token;wh-1', 'SELECT env, rows FROM summary')
    print(format('DATABRICKS={{}}|{{}}|{{}}', dbx.rows() - 1, dbx[1, 0], dbx[1, 1]))
    dbx.free()
    return 0
}}
"#
    );

    let main_path = temp.join("main.strand");
    fs::write(&main_path, src).unwrap();
    let exe = temp.join("native_db_test.exe");
    compile(&main_path, &exe);
    let out = run(&exe, &temp);
    let _ = server.join();

    assert!(out.contains("LAST_ID=4\n"), "{out}");
    assert!(out.contains("CONSTRAINTS=-1|true|-1\n"), "{out}");
    assert!(out.contains("CONFLICT_MODES=0|1\n"), "{out}");
    assert!(out.contains("PARAM_SAFE=safe@ex.com|88.5\n"), "{out}");
    assert!(out.contains("AGG=2|Ada|18\n"), "{out}");
    assert!(out.contains("RIGHT_JOIN=unassigned|Orphan\n"), "{out}");
    assert!(out.contains("FUNCS=GRA-98\n"), "{out}");
    assert!(out.contains("UNION=2|math|ops\n"), "{out}");
    assert!(out.contains("CASE=top\n"), "{out}");
    assert!(out.contains("NO_FROM=42\n"), "{out}");
    assert!(out.contains("SQL_ROLLBACK=5\n"), "{out}");
    assert!(out.contains("DUMP_REPLAY=5\n"), "{out}");
    assert!(out.contains("LOAD_TABLE=2|100\n"), "{out}");
    assert!(out.contains("INV_SCHEMA=TEXT|INTEGER|REAL\n"), "{out}");
    assert!(out.contains("QUERY_SQLITE=2\n"), "{out}");
    assert!(out.contains("CLICKHOUSE=2|clicks|512\n"), "{out}");
    assert!(out.contains("DATABRICKS=2|prod|42\n"), "{out}");
    let _ = fs::remove_dir_all(&temp);

    // End-to-end example project: examples/data_engineering/database_etl
    let etl_temp = std::env::temp_dir().join(format!("strand-db-etl-{pid}"));
    let _ = fs::remove_dir_all(&etl_temp);
    fs::create_dir_all(&etl_temp).unwrap();
    let etl_dir = root().join("examples").join("data_engineering").join("database_etl");
    fs::copy(etl_dir.join("raw_customers.csv"), etl_temp.join("raw_customers.csv")).unwrap();
    fs::copy(etl_dir.join("raw_orders.csv"), etl_temp.join("raw_orders.csv")).unwrap();
    let etl_exe = etl_temp.join("database_etl.exe");
    compile(&etl_dir.join("main.strand"), &etl_exe);
    let etl_out = run(&etl_exe, &etl_temp);
    assert!(etl_out.contains("LOADED_CUSTOMERS\n10\n"), "{etl_out}");
    assert!(etl_out.contains("LOADED_ORDERS\n18\n"), "{etl_out}");
    assert!(etl_out.contains("ROLLBACK_CHECK mid=17 restored=18\n"), "{etl_out}");
    assert!(etl_out.contains("CLEANED_NON_COMPLETED\n2\n"), "{etl_out}");
    assert!(etl_out.contains("TOP_ENTERPRISE name=Grace Hopper spend=5600\n"), "{etl_out}");
    assert!(etl_out.contains("[\"16\", \"26940\"]\n"), "{etl_out}");
    assert!(etl_temp.join("analytics_warehouse.sdb").is_file());
    assert!(etl_temp.join("region_summary.csv").is_file());
    assert!(etl_temp.join("warehouse_backup.sql").is_file());
    let _ = fs::remove_dir_all(&etl_temp);
}

#[test]
fn native_web_framework() {
    use std::io::{Read, Write};
    use std::net::TcpStream;

    let temp = std::env::temp_dir().join("strand_web_framework_test");
    let _ = fs::remove_dir_all(&temp);
    let tpl_dir = temp.join("templates");
    let static_dir = temp.join("static");
    fs::create_dir_all(&tpl_dir).unwrap();
    fs::create_dir_all(&static_dir).unwrap();

    // Secret file outside static_dir to verify path-traversal protection
    fs::write(temp.join("secret.txt"), "TOP_SECRET_VALUE").unwrap();
    fs::write(static_dir.join("app.css"), "body { color: #333; }\n").unwrap();
    fs::write(static_dir.join("meta.json"), "{\"ok\":true}").unwrap();
    fs::write(tpl_dir.join("badge.html"), "<span class=\"badge\">{{ badge }}</span>").unwrap();
    fs::write(
        tpl_dir.join("page.html"),
        "<h1>{{ title }}</h1>\n\
         {% include 'badge.html' %}\n\
         <div class=\"raw\">{{{ raw_html }}}</div>\n\
         {% if show_items %}<ul>{% for it in items %}<li>{{ loop_index1 }}:{{ it }}</li>{% endfor %}</ul>{% else %}<p>EMPTY</p>{% endif %}\n\
         {% if not hidden %}<p>VISIBLE</p>{% endif %}\n",
    )
    .unwrap();

    // 1) In-process dispatch + live HTTP/1.1 TCP server test program
    let src = r#"fn before_mw(c: web) {
    c.local_set('trace', 'req-ok')
    if c.path().eq('/protected') && !c.header('X-Auth').eq('allow') {
        c.abort(401, 'unauthorized')
    }
}

fn after_mw(c: web) {
    c.set_header('X-Powered-By', 'Strand')
}

fn err_404(c: web) {
    c.status(404)
    c.json('{"error":"custom_404","path":' + json_quote(c.path()) + '}')
}

fn err_401(c: web) {
    c.status(401)
    c.json('{"error":"custom_401"}')
}

fn h_home(c: web) {
    view = map.new()
    view['title'] = '<script>xss</script>'
    view['badge'] = c.config('app_name')
    view['raw_html'] = '<b>safe</b>'
    view['show_items'] = '1'
    view['hidden'] = ''
    view['items'] = '["alpha","beta","gamma"]'
    c.render('page.html', view)
    map.free(view)
}

fn h_item(c: web) {
    out = map.new()
    out['id'] = c.param('id')
    out['q'] = c.query('q')
    out['lang'] = c.query_or('lang', 'en')
    out['trace'] = c.local_get('trace')
    c.json(out)
    map.free(out)
}

fn h_wild(c: web) {
    c.text('WILD=' + c.param('rest'))
}

fn h_post_form(c: web) {
    c.status(201)
    c.text('FORM=' + c.form('user') + '|' + c.form('note'))
}

fn h_post_json(c: web) {
    m = c.json_body()
    c.status(201)
    resp = map.new()
    resp['echo_name'] = m['name']
    resp['echo_role'] = m['role']
    c.json(resp)
    map.free(m)
    map.free(resp)
}

fn h_put(c: web) {
    c.text('PUT=' + c.param('id') + ':' + c.body())
}

fn h_patch(c: web) {
    c.text('PATCH=' + c.param('id') + ':' + c.body())
}

fn h_delete(c: web) {
    c.status(200)
    c.text('DELETE=' + c.param('id'))
}

fn h_login(c: web) {
    c.session_set('user', 'ada')
    c.session_set('role', 'admin')
    c.set_cookie('theme', 'dark')
    c.text('LOGGED_IN')
}

fn h_whoami(c: web) {
    c.text('USER=' + c.session_get('user') + '|ROLE=' + c.session_get('role') + '|THEME=' + c.cookie('theme'))
}

fn h_logout(c: web) {
    c.session_clear()
    c.clear_cookie('theme')
    c.text('LOGGED_OUT')
}

fn h_protected(c: web) {
    c.text('SECRET_AREA')
}

fn h_redirect(c: web) {
    c.redirect('/items/99')
}

fn main() -> i32 {
    server = web.app()
    server.secret('unit-test-hmac-secret-key')
    server.templates('templates')
    server.static_dir('/static', 'static')
    server.set('app_name', 'StrandWeb')
    server.use(before_mw)
    server.after(after_mw)
    server.on_error(404, err_404)
    server.on_error(401, err_401)

    server.get('/', h_home)
    server.get('/items/<int:id>', h_item)
    server.get('/nums/<int:id>', h_item)
    server.get('/files/*rest', h_wild)
    server.post('/form', h_post_form)
    server.post('/api/json', h_post_json)
    server.put('/items/:id', h_put)
    server.patch('/items/:id', h_patch)
    server.delete('/items/:id', h_delete)
    server.post('/login', h_login)
    server.get('/whoami', h_whoami)
    server.post('/logout', h_logout)
    server.get('/protected', h_protected)
    server.get('/go', h_redirect)

    // --- In-process dispatch checks ---
    r_home = server.dispatch('GET', '/', '', '')
    print('HOME_STATUS=' + r_home['status'])
    print(format('HOME_ESCAPED={}', r_home['body'].contains('&lt;script&gt;xss&lt;/script&gt;')))
    print(format('HOME_RAW={}', r_home['body'].contains('<b>safe</b>')))
    print(format('HOME_INCLUDE={}', r_home['body'].contains('<span class="badge">StrandWeb</span>')))
    print(format('HOME_LOOP={}', r_home['body'].contains('<li>1:alpha</li><li>2:beta</li><li>3:gamma</li>')))
    print(format('HOME_NOT={}', r_home['body'].contains('<p>VISIBLE</p>')))
    print(format('HOME_AFTER={}', r_home['headers'].contains('X-Powered-By: Strand')))
    map.free(r_home)

    r_item = server.dispatch('GET', '/items/42?q=hello+world%21', '', '')
    print('ITEM_STATUS=' + r_item['status'])
    print('ITEM_BODY=' + r_item['body'])
    map.free(r_item)

    // <int:id> rejects non-integers (falls through to custom 404 when no other method matches)
    r_bad_int = server.dispatch('GET', '/nums/abc', '', '')
    print('BAD_INT_STATUS=' + r_bad_int['status'])
    print(format('BAD_INT_404={}', r_bad_int['body'].contains('custom_404')))
    map.free(r_bad_int)

    // Wildcard route
    r_wild = server.dispatch('GET', '/files/docs/2026/report.pdf', '', '')
    print('WILD_BODY=' + r_wild['body'])
    map.free(r_wild)

    // URL-encoded form
    r_form = server.dispatch('POST', '/form', 'Content-Type: application/x-www-form-urlencoded\r\n', 'user=Grace+Hopper&note=a%26b')
    print('FORM_STATUS=' + r_form['status'])
    print('FORM_BODY=' + r_form['body'])
    map.free(r_form)

    // Multipart form
    mp_body = '--B1\r\nContent-Disposition: form-data; name="user"\r\n\r\nAlan\r\n--B1\r\nContent-Disposition: form-data; name="note"\r\n\r\nEnigma\r\n--B1--\r\n'
    r_mp = server.dispatch('POST', '/form', 'Content-Type: multipart/form-data; boundary=B1\r\n', mp_body)
    print('MP_BODY=' + r_mp['body'])
    map.free(r_mp)

    // JSON POST + PUT + PATCH + DELETE
    r_json = server.dispatch('POST', '/api/json', 'Content-Type: application/json\r\n', '{"name":"Ada","role":"engineer"}')
    print('JSON_STATUS=' + r_json['status'])
    print('JSON_BODY=' + r_json['body'])
    map.free(r_json)

    r_put = server.dispatch('PUT', '/items/7', '', 'updated')
    print('PUT_BODY=' + r_put['body'])
    map.free(r_put)

    r_patch = server.dispatch('PATCH', '/items/7', '', 'patched')
    print('PATCH_BODY=' + r_patch['body'])
    map.free(r_patch)

    r_del = server.dispatch('DELETE', '/items/7', '', '')
    print('DEL_BODY=' + r_del['body'])
    map.free(r_del)

    // Automatic HEAD + 405 Method Not Allowed
    r_head = server.dispatch('HEAD', '/items/42', '', '')
    print('HEAD_STATUS=' + r_head['status'])
    print(format('HEAD_EMPTY={}', r_head['body'].len() == 0))
    map.free(r_head)

    r_405 = server.dispatch('DELETE', '/api/json', '', '')
    print('M405_STATUS=' + r_405['status'])
    print(format('M405_ALLOW={}', r_405['headers'].contains('Allow: POST')))
    map.free(r_405)

    // Middleware abort + custom 401 + after middleware still runs
    r_unauth = server.dispatch('GET', '/protected', '', '')
    print('UNAUTH_STATUS=' + r_unauth['status'])
    print('UNAUTH_BODY=' + r_unauth['body'])
    print(format('UNAUTH_AFTER={}', r_unauth['headers'].contains('X-Powered-By: Strand')))
    map.free(r_unauth)

    r_auth = server.dispatch('GET', '/protected', 'X-Auth: allow\r\n', '')
    print('AUTH_BODY=' + r_auth['body'])
    map.free(r_auth)

    // Redirect
    r_redir = server.dispatch('GET', '/go', '', '')
    print('REDIR_STATUS=' + r_redir['status'])
    print(format('REDIR_LOC={}', r_redir['headers'].contains('Location: /items/99')))
    map.free(r_redir)

    // Static files + path traversal rejection
    r_css = server.dispatch('GET', '/static/app.css', '', '')
    print('CSS_STATUS=' + r_css['status'])
    print('CSS_CT=' + r_css['content_type'])
    print(format('CSS_OK={}', r_css['body'].contains('color: #333')))
    map.free(r_css)

    r_trav = server.dispatch('GET', '/static/../secret.txt', '', '')
    print('TRAV_STATUS=' + r_trav['status'])
    print(format('TRAV_SAFE={}', !r_trav['body'].contains('TOP_SECRET_VALUE')))
    map.free(r_trav)

    // Signed session cookie round-trip + tamper detection + clear
    r_login = server.dispatch('POST', '/login', '', '')
    sc = r_login['set_cookie']
    print(format('LOGIN_HAS_SESSION={}', sc.contains('strand_session=')))
    pos = sc.find('strand_session=')
    tail = sc.slice(pos + 15, sc.len())
    semi = tail.find(';')
    session_tok = tail.slice(0, semi)
    map.free(r_login)

    r_me = server.dispatch('GET', '/whoami', 'Cookie: theme=dark; strand_session=' + session_tok + '\r\n', '')
    print('WHOAMI_VALID=' + r_me['body'])
    map.free(r_me)

    // Tamper with signed token -> must fail HMAC verification
    r_tamper = server.dispatch('GET', '/whoami', 'Cookie: theme=dark; strand_session=' + session_tok + 'X\r\n', '')
    print('WHOAMI_TAMPER=' + r_tamper['body'])
    map.free(r_tamper)

    r_logout = server.dispatch('POST', '/logout', '', '')
    print(format('LOGOUT_CLEARED={}', r_logout['set_cookie'].contains('Max-Age=0')))
    map.free(r_logout)

    // --- Live HTTP/1.1 TCP server checks ---
    port = server.start(0)
    base = 'http://127.0.0.1:' + to_text(port)
    live_item = http_get(base + '/items/77?q=live%20test')
    print(format('LIVE_GET={}', live_item.contains('"id":"77"') && live_item.contains('"q":"live test"')))
    live_css = http_get(base + '/static/app.css')
    print(format('LIVE_STATIC={}', live_css.contains('color: #333')))
    live_post = http_call('POST', base + '/api/json', '{"name":"Linus","role":"kernel"}', 'Content-Type: application/json')
    print(format('LIVE_POST={}', live_post.contains('"echo_name":"Linus"') && live_post.contains('"echo_role":"kernel"')))

    // Signal external Rust TCP client for chunked/HEAD/405/traversal checks
    ready_file = env('STRAND_READY_FILE')
    stop_file = env('STRAND_STOP_FILE')
    if ready_file.len() > 0 {
        write_text(ready_file, to_text(port))
        while !file_exists(stop_file) {
            spin = 0
            while spin < 50000 {
                spin = spin + 1
            }
        }
    }

    server.stop()
    server.free()
    print('WEB_ALL_DONE=1')
    return 0
}
"#;
    let src_path = temp.join("web_suite.strand");
    let exe_path = temp.join("web_suite.exe");
    fs::write(&src_path, src).unwrap();
    compile(&src_path, &exe_path);

    let ready_file = temp.join("ready.port");
    let stop_file = temp.join("stop.flag");
    let child = Command::new(&exe_path)
        .current_dir(&temp)
        .env("STRAND_READY_FILE", &ready_file)
        .env("STRAND_STOP_FILE", &stop_file)
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::piped())
        .spawn()
        .expect("spawn web_suite");

    // Wait for server to publish ephemeral port
    let mut port_str = String::new();
    for _ in 0..200 {
        if ready_file.is_file() {
            if let Ok(s) = fs::read_to_string(&ready_file) {
                if !s.trim().is_empty() {
                    port_str = s.trim().to_string();
                    break;
                }
            }
        }
        std::thread::sleep(std::time::Duration::from_millis(25));
    }
    let port: u16 = port_str.parse().expect("server should write bound port");

    // Helper to send raw HTTP/1.1 request over TCP and read full response
    let send_raw = |req: &str| -> String {
        let mut s = TcpStream::connect(("127.0.0.1", port)).unwrap();
        s.write_all(req.as_bytes()).unwrap();
        let mut buf = String::new();
        s.read_to_string(&mut buf).unwrap();
        buf
    };

    // Raw chunked Transfer-Encoding POST
    let chunked_resp = send_raw(
        "POST /api/json HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n\
         10\r\n{\"name\":\"Chunked\r\n\
         11\r\n\",\"role\":\"ok123\"}\r\n\
         0\r\n\r\n",
    );
    assert!(chunked_resp.starts_with("HTTP/1.1 201 Created"), "{chunked_resp}");
    assert!(chunked_resp.contains("\"echo_name\":\"Chunked\""), "{chunked_resp}");
    assert!(chunked_resp.contains("\"echo_role\":\"ok123\""), "{chunked_resp}");

    // Raw HTTP/1.1 HEAD + 405 + path traversal over real socket
    let head_resp = send_raw("HEAD /items/42 HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
    assert!(head_resp.starts_with("HTTP/1.1 200 OK"), "{head_resp}");
    let head_parts: Vec<&str> = head_resp.splitn(2, "\r\n\r\n").collect();
    assert_eq!(head_parts.len(), 2);
    assert!(head_parts[1].is_empty(), "HEAD body must be empty: {:?}", head_parts[1]);

    let m405_resp = send_raw("DELETE /api/json HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
    assert!(m405_resp.starts_with("HTTP/1.1 405 Method Not Allowed"), "{m405_resp}");
    assert!(m405_resp.contains("Allow: POST"), "{m405_resp}");

    let trav_resp = send_raw("GET /static/../secret.txt HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
    assert!(trav_resp.starts_with("HTTP/1.1 403 Forbidden"), "{trav_resp}");
    assert!(!trav_resp.contains("TOP_SECRET_VALUE"), "{trav_resp}");

    // Signal server to stop and collect output
    fs::write(&stop_file, "stop").unwrap();
    let output = child.wait_with_output().expect("wait web_suite");
    let stdout = String::from_utf8_lossy(&output.stdout).replace("\r\n", "\n");
    let stderr = String::from_utf8_lossy(&output.stderr);
    assert!(output.status.success(), "web_suite failed:\nstdout:\n{stdout}\nstderr:\n{stderr}");

    for expected in [
        "HOME_STATUS=200",
        "HOME_ESCAPED=true",
        "HOME_RAW=true",
        "HOME_INCLUDE=true",
        "HOME_LOOP=true",
        "HOME_NOT=true",
        "HOME_AFTER=true",
        "ITEM_STATUS=200",
        "\"id\":\"42\"",
        "\"q\":\"hello world!\"",
        "\"lang\":\"en\"",
        "\"trace\":\"req-ok\"",
        "BAD_INT_STATUS=404",
        "BAD_INT_404=true",
        "WILD_BODY=WILD=docs/2026/report.pdf",
        "FORM_STATUS=201",
        "FORM_BODY=FORM=Grace Hopper|a&b",
        "MP_BODY=FORM=Alan|Enigma",
        "JSON_STATUS=201",
        "\"echo_name\":\"Ada\"",
        "PUT_BODY=PUT=7:updated",
        "PATCH_BODY=PATCH=7:patched",
        "DEL_BODY=DELETE=7",
        "HEAD_STATUS=200",
        "HEAD_EMPTY=true",
        "M405_STATUS=405",
        "M405_ALLOW=true",
        "UNAUTH_STATUS=401",
        "UNAUTH_BODY={\"error\":\"custom_401\"}",
        "UNAUTH_AFTER=true",
        "AUTH_BODY=SECRET_AREA",
        "REDIR_STATUS=302",
        "REDIR_LOC=true",
        "CSS_STATUS=200",
        "CSS_CT=text/css; charset=utf-8",
        "CSS_OK=true",
        "TRAV_STATUS=403",
        "TRAV_SAFE=true",
        "LOGIN_HAS_SESSION=true",
        "WHOAMI_VALID=USER=ada|ROLE=admin|THEME=dark",
        "WHOAMI_TAMPER=USER=|ROLE=|THEME=dark",
        "LOGOUT_CLEARED=true",
        "LIVE_GET=true",
        "LIVE_STATIC=true",
        "LIVE_POST=true",
        "WEB_ALL_DONE=1",
    ] {
        assert!(stdout.contains(expected), "missing `{expected}` in:\n{stdout}");
    }
    let _ = fs::remove_dir_all(&temp);

    // 2) End-to-end compile & run of examples/web_development/hello_web
    let web_temp = std::env::temp_dir().join("strand_hello_web_e2e");
    let _ = fs::remove_dir_all(&web_temp);
    fs::create_dir_all(web_temp.join("templates")).unwrap();
    fs::create_dir_all(web_temp.join("static")).unwrap();
    let web_dir = root().join("examples").join("web_development").join("hello_web");
    for entry in fs::read_dir(web_dir.join("templates")).unwrap() {
        let p = entry.unwrap().path();
        fs::copy(&p, web_temp.join("templates").join(p.file_name().unwrap())).unwrap();
    }
    for entry in fs::read_dir(web_dir.join("static")).unwrap() {
        let p = entry.unwrap().path();
        fs::copy(&p, web_temp.join("static").join(p.file_name().unwrap())).unwrap();
    }
    let web_exe = web_temp.join("hello_web.exe");
    compile(&web_dir.join("main.strand"), &web_exe);
    let web_out = Command::new(&web_exe)
        .current_dir(&web_temp)
        .env("STRAND_WEB_TEST", "1")
        .output()
        .expect("run hello_web");
    let web_stdout = String::from_utf8_lossy(&web_out.stdout).replace("\r\n", "\n");
    assert!(web_out.status.success(), "hello_web failed: {web_stdout}");
    for expected in [
        "HOME_OK=true",
        "GREET_OK=true",
        "INFO_OK=true",
        "STATIC_OK=true",
        "ECHO_OK=true",
    ] {
        assert!(web_stdout.contains(expected), "missing `{expected}` in:\n{web_stdout}");
    }
    let _ = fs::remove_dir_all(&web_temp);
}

#[test]
fn native_rest_api_and_auth() {
    use std::io::{Read, Write};
    use std::net::TcpStream;

    let temp = std::env::temp_dir().join("strand_step5_api_auth_test");
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();

    // 1) Core unit & security suite: PBKDF2, JWT (incl. alg=none & exp), RBAC,
    //    schema validation + typed JSON, OpenAPI 3.0.3, multi-client WS broadcast + raw RFC 6455
    let src = r#"fn on_ws_room(sock: ws) {
    room = sock.param('room')
    sock.join(room)
    sock.send('joined:' + room)
    while sock.is_open() {
        msg = sock.recv()
        if !sock.is_open() {
            return
        }
        if msg.eq('close') {
            sock.close()
            return
        }
        sock.broadcast(room, room + ':' + msg)
    }
}

fn job_compute(t: task) {
    conn = t.db()
    p = list.new()
    p.push(t.payload())
    conn.exec_params('INSERT INTO audit (note) VALUES (?)', p)
    list.free(p)
    cnt = conn.scalar('SELECT COUNT(*) FROM audit')
    t.set_result('audit_count=' + cnt + '|cfg=' + t.config('env'))
}

fn main() -> i32 {
    // --- PBKDF2 Password Hashing ---
    h1 = auth.hash_password_iters('s3cr3t-pass', 5000)
    h2 = auth.hash_password_iters('s3cr3t-pass', 5000)
    print(format('PW_SALTED={}', h1.starts('pbkdf2_sha256$5000$') && !h1.eq(h2)))
    print(format('PW_VERIFY_OK={}', auth.verify_password('s3cr3t-pass', h1)))
    print(format('PW_VERIFY_BAD={}', !auth.verify_password('wrong-pass', h1)))
    print(format('PW_VERIFY_MALFORMED={}', !auth.verify_password('s3cr3t-pass', 'plain-text')))

    // --- HS256 JWT Sign / Verify / Tamper / Expired / alg=none ---
    claims = map.new()
    claims['sub'] = '42'
    claims['user'] = 'ada'
    claims['roles'] = '["admin","editor"]'
    tok = auth.jwt_sign(claims, 'top-secret', 300)
    map.free(claims)

    v_ok = auth.jwt_verify(tok, 'top-secret')
    print(format('JWT_VALID={}', v_ok['_valid'].eq('1') && v_ok['sub'].eq('42') && v_ok['user'].eq('ada')))
    map.free(v_ok)
    print(format('JWT_BOOL_OK={}', auth.jwt_valid(tok, 'top-secret')))
    print(format('JWT_WRONG_SEC={}', !auth.jwt_valid(tok, 'wrong-secret')))
    print(format('JWT_TAMPER={}', !auth.jwt_valid(tok + 'x', 'top-secret')))

    // Expired JWT (exp = 1000 in 1970)
    exp_claims = map.new()
    exp_claims['sub'] = '1'
    exp_claims['exp'] = '1000'
    exp_tok = auth.jwt_sign(exp_claims, 'top-secret', 0)
    map.free(exp_claims)
    v_exp = auth.jwt_verify(exp_tok, 'top-secret')
    print(format('JWT_EXPIRED={}', v_exp['_valid'].eq('0') && v_exp['_error'].eq('expired')))
    map.free(v_exp)

    // alg=none downgrade attack must be rejected
    none_tok = 'eyJhbGciOiJub25lIiwidHlwIjoiSldUIn0.eyJzdWIiOiJhZG1pbiJ9.'
    v_none = auth.jwt_verify(none_tok, 'top-secret')
    print(format('JWT_ALG_NONE_BLOCKED={}', v_none['_valid'].eq('0') && v_none['_error'].eq('unsupported_alg')))
    map.free(v_none)

    // Bearer + RBAC
    b = auth.bearer_token('bEaReR   abc.def.ghi  ')
    print(format('BEARER_OK={}', b.eq('abc.def.ghi')))
    print(format('RBAC_JSON_OK={}', auth.has_role('["admin","editor"]', 'editor') && !auth.has_role('["viewer"]', 'admin')))
    print(format('RBAC_ANY_OK={}', auth.has_any_role('viewer,moderator', 'admin,moderator') && auth.has_role('*', 'anything')))

    // --- Schema Validation & Typed JSON Serialization ---
    rules = map.new()
    rules['email'] = 'email:required'
    rules['age'] = 'int:required:min=18:max=120'
    rules['score'] = 'float:optional:min=0:max=100:default=50.5'
    rules['active'] = 'bool:optional:default=true'
    rules['site'] = 'url:optional'
    rules['uid'] = 'uuid:optional'
    rules['tier'] = 'string:optional:enum=free|pro|enterprise:default=free'
    rules['tags'] = 'array:optional'

    bad = map.new()
    bad['email'] = 'not-an-email'
    bad['age'] = '12'
    bad['site'] = 'ftp://invalid'
    bad['uid'] = 'not-a-uuid'
    bad['tier'] = 'unknown'
    bad['tags'] = 'not-array'
    errs = api.validate(bad, rules)
    print(format('SCHEMA_ERR_COUNT={}', errs.len()))
    list.free(errs)
    map.free(bad)

    good = map.new()
    good['email'] = 'ada@strand.dev'
    good['age'] = '36'
    good['site'] = 'https://strand.dev'
    good['uid'] = crypto.uuid()
    good['tags'] = '["systems","ai"]'
    g_errs = api.validate(good, rules)
    typed_json = api.to_json(good, rules)
    schema_json = api.schema_json(rules)
    print(format('SCHEMA_VALID={}', g_errs.len() == 0 && good['tier'].eq('free') && good['score'].eq('50.5')))
    print(format('TYPED_JSON_OK={}', typed_json.contains('"age":36') && typed_json.contains('"score":50.5') && typed_json.contains('"active":true') && typed_json.contains('"tags":["systems","ai"]')))
    print(format('JSON_SCHEMA_OK={}', schema_json.contains('"format":"email"') && schema_json.contains('"minimum":18') && schema_json.contains('"required":["email","age"]')))
    list.free(g_errs)
    map.free(good)
    map.free(rules)

    // --- Thread-safe DB + Background Task + Concurrent Multi-Client WebSockets ---
    conn = db.open(':memory:')
    conn.exec('CREATE TABLE audit (id INTEGER PRIMARY KEY AUTOINCREMENT, note TEXT NOT NULL)')
    server = web.app()
    server.attach_db(conn)
    server.set('env', 'test')
    server.ws('/ws/room/:room', on_ws_room)

    tid = server.background('audit_job', job_compute, 'batch-1')
    server.wait_tasks()
    print(format('TASK_DB_OK={}', server.task_status(tid).eq('done') && server.task_result(tid).eq('audit_count=1|cfg=test')))

    port = server.start(0)
    url = 'ws://127.0.0.1:' + to_text(port) + '/ws/room/lobby'
    c1 = ws.connect(url)
    c2 = ws.connect(url)
    j1 = c1.recv()
    j2 = c2.recv()
    c1.send('hello-all')
    m1 = c1.recv()
    m2 = c2.recv()
    print(format('WS_BROADCAST_OK={}', j1.eq('joined:lobby') && j2.eq('joined:lobby') && m1.eq('lobby:hello-all') && m2.eq('lobby:hello-all')))
    c1.send('close')
    c2.send('close')
    c1.free()
    c2.free()

    // Let external Rust TCP client test RFC 6455 Sec-WebSocket-Accept + PING/PONG
    ready_file = env('STRAND_WS_READY')
    stop_file = env('STRAND_WS_STOP')
    if ready_file.len() > 0 {
        write_text(ready_file, to_text(port))
        while !file_exists(stop_file) {
            spin = 0
            while spin < 50000 {
                spin = spin + 1
            }
        }
    }

    server.stop()
    server.free()
    conn.close()
    print('STEP5_SUITE_DONE=1')
    return 0
}
"#;

    let src_path = temp.join("step5_suite.strand");
    let exe_path = temp.join("step5_suite.exe");
    fs::write(&src_path, src).unwrap();
    compile(&src_path, &exe_path);

    let ready_file = temp.join("ws.port");
    let stop_file = temp.join("ws.stop");
    let child = Command::new(&exe_path)
        .current_dir(&temp)
        .env("STRAND_WS_READY", &ready_file)
        .env("STRAND_WS_STOP", &stop_file)
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::piped())
        .spawn()
        .expect("spawn step5_suite");

    let mut port_str = String::new();
    for _ in 0..200 {
        if ready_file.is_file() {
            if let Ok(s) = fs::read_to_string(&ready_file) {
                if !s.trim().is_empty() {
                    port_str = s.trim().to_string();
                    break;
                }
            }
        }
        std::thread::sleep(std::time::Duration::from_millis(25));
    }
    let port: u16 = port_str.parse().expect("WS server should publish port");

    // Verify exact RFC 6455 handshake test vector + PING -> PONG frame!
    {
        let mut s = TcpStream::connect(("127.0.0.1", port)).unwrap();
        s.set_read_timeout(Some(std::time::Duration::from_secs(5))).unwrap();
        let req = "GET /ws/room/rfc HTTP/1.1\r\n\
                   Host: localhost\r\n\
                   Upgrade: websocket\r\n\
                   Connection: Upgrade\r\n\
                   Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\
                   Sec-WebSocket-Version: 13\r\n\r\n";
        s.write_all(req.as_bytes()).unwrap();

        // Read HTTP 101 headers byte-by-byte
        let mut hdr = Vec::new();
        let mut b = [0u8; 1];
        while hdr.len() < 4096 {
            s.read_exact(&mut b).unwrap();
            hdr.push(b[0]);
            if hdr.ends_with(b"\r\n\r\n") {
                break;
            }
        }
        let hdr_str = String::from_utf8_lossy(&hdr);
        assert!(hdr_str.starts_with("HTTP/1.1 101"), "{hdr_str}");
        assert!(
            hdr_str.contains("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo="),
            "RFC 6455 Sec-WebSocket-Accept mismatch:\n{hdr_str}"
        );

        // Read server's initial welcome frame ("joined:rfc")
        let mut fh = [0u8; 2];
        s.read_exact(&mut fh).unwrap();
        assert_eq!(fh[0], 0x81);
        let mut wbuf = vec![0u8; (fh[1] & 0x7F) as usize];
        s.read_exact(&mut wbuf).unwrap();
        assert_eq!(String::from_utf8_lossy(&wbuf), "joined:rfc");

        // Send masked PING frame (opcode 0x9, payload "hi", mask 0x11,0x22,0x33,0x44)
        let ping_frame: [u8; 8] = [
            0x89, 0x82,
            0x11, 0x22, 0x33, 0x44,
            b'h' ^ 0x11, b'i' ^ 0x22,
        ];
        s.write_all(&ping_frame).unwrap();

        // Expect automatic unmasked PONG frame (opcode 0xA, payload "hi")
        let mut ph = [0u8; 2];
        s.read_exact(&mut ph).unwrap();
        assert_eq!(ph[0], 0x8A, "expected PONG opcode 0x8A, got {:#x}", ph[0]);
        let mut pbuf = vec![0u8; (ph[1] & 0x7F) as usize];
        s.read_exact(&mut pbuf).unwrap();
        assert_eq!(String::from_utf8_lossy(&pbuf), "hi");

        // Send masked CLOSE frame (opcode 0x8, 0 len)
        let close_frame: [u8; 6] = [0x88, 0x80, 0x01, 0x02, 0x03, 0x04];
        let _ = s.write_all(&close_frame);
    }

    fs::write(&stop_file, "stop").unwrap();
    let output = child.wait_with_output().expect("wait step5_suite");
    let stdout = String::from_utf8_lossy(&output.stdout).replace("\r\n", "\n");
    let stderr = String::from_utf8_lossy(&output.stderr);
    assert!(output.status.success(), "step5_suite failed:\nstdout:\n{stdout}\nstderr:\n{stderr}");

    for expected in [
        "PW_SALTED=true",
        "PW_VERIFY_OK=true",
        "PW_VERIFY_BAD=true",
        "PW_VERIFY_MALFORMED=true",
        "JWT_VALID=true",
        "JWT_BOOL_OK=true",
        "JWT_WRONG_SEC=true",
        "JWT_TAMPER=true",
        "JWT_EXPIRED=true",
        "JWT_ALG_NONE_BLOCKED=true",
        "BEARER_OK=true",
        "RBAC_JSON_OK=true",
        "RBAC_ANY_OK=true",
        "SCHEMA_ERR_COUNT=6",
        "SCHEMA_VALID=true",
        "TYPED_JSON_OK=true",
        "JSON_SCHEMA_OK=true",
        "TASK_DB_OK=true",
        "WS_BROADCAST_OK=true",
        "STEP5_SUITE_DONE=1",
    ] {
        assert!(stdout.contains(expected), "missing `{expected}` in:\n{stdout}");
    }
    let _ = fs::remove_dir_all(&temp);

    // 2) End-to-end compile & run of examples/web_development/rest_api
    let api_temp = std::env::temp_dir().join("strand_rest_api_e2e");
    let _ = fs::remove_dir_all(&api_temp);
    fs::create_dir_all(&api_temp).unwrap();
    let api_exe = api_temp.join("rest_api.exe");
    compile(&root().join("examples").join("web_development").join("rest_api").join("main.strand"), &api_exe);
    let api_out = Command::new(&api_exe)
        .current_dir(&api_temp)
        .env("STRAND_API_TEST", "1")
        .output()
        .expect("run rest_api");
    let api_stdout = String::from_utf8_lossy(&api_out.stdout).replace("\r\n", "\n");
    assert!(api_out.status.success(), "rest_api failed: {api_stdout}");
    for expected in [
        "OPENAPI_OK=true",
        "DOCS_UI_OK=true",
        "VALIDATION_422=true",
        "CREATE_OK=true",
        "LIST_OK=true",
        "UPDATE_OK=true",
        "BG_TASK_OK=true",
        "WS_OK=true",
        "DELETE_OK=true",
    ] {
        assert!(api_stdout.contains(expected), "missing `{expected}` in:\n{api_stdout}");
    }
    let _ = fs::remove_dir_all(&api_temp);

    // 3) End-to-end compile & run of examples/web_development/authentication
    let auth_temp = std::env::temp_dir().join("strand_auth_api_e2e");
    let _ = fs::remove_dir_all(&auth_temp);
    fs::create_dir_all(&auth_temp).unwrap();
    let auth_exe = auth_temp.join("auth_api.exe");
    compile(&root().join("examples").join("web_development").join("authentication").join("main.strand"), &auth_exe);
    let auth_out = Command::new(&auth_exe)
        .current_dir(&auth_temp)
        .env("STRAND_AUTH_TEST", "1")
        .output()
        .expect("run authentication");
    let auth_stdout = String::from_utf8_lossy(&auth_out.stdout).replace("\r\n", "\n");
    assert!(auth_out.status.success(), "authentication failed: {auth_stdout}");
    for expected in [
        "REGISTER_OK=true",
        "BAD_PW_401=true",
        "ME_OK=true",
        "RBAC_DENY_OK=true",
        "RBAC_ALLOW_OK=true",
    ] {
        assert!(auth_stdout.contains(expected), "missing `{expected}` in:\n{auth_stdout}");
    }
    let _ = fs::remove_dir_all(&auth_temp);
}

fn assert_valid_png(bytes: &[u8], expected_w: u32, expected_h: u32, label: &str) {
    const PNG_SIG: [u8; 8] = [0x89, b'P', b'N', b'G', 0x0D, 0x0A, 0x1A, 0x0A];
    assert!(bytes.len() > 64, "{label}: PNG too small ({} bytes)", bytes.len());
    assert_eq!(&bytes[..8], &PNG_SIG, "{label}: invalid PNG signature");
    assert_eq!(&bytes[12..16], b"IHDR", "{label}: missing IHDR chunk");
    let w = u32::from_be_bytes([bytes[16], bytes[17], bytes[18], bytes[19]]);
    let h = u32::from_be_bytes([bytes[20], bytes[21], bytes[22], bytes[23]]);
    assert_eq!((w, h), (expected_w, expected_h), "{label}: unexpected PNG dimensions");
    assert!(bytes.windows(4).any(|win| win == b"IDAT"), "{label}: missing IDAT chunk");
    assert!(bytes.windows(4).any(|win| win == b"IEND"), "{label}: missing IEND chunk");
}

#[test]
fn native_viz_and_dashboard() {
    // 1) End-to-end compile & run of examples/data_science/data_visualization
    let viz_temp = std::env::temp_dir().join("strand_viz_gallery_e2e");
    let _ = fs::remove_dir_all(&viz_temp);
    fs::create_dir_all(&viz_temp).unwrap();
    let viz_dir = root().join("examples").join("data_science").join("data_visualization");
    fs::copy(viz_dir.join("quarterly_metrics.csv"), viz_temp.join("quarterly_metrics.csv")).unwrap();
    fs::copy(viz_dir.join("ohlc_prices.csv"), viz_temp.join("ohlc_prices.csv")).unwrap();

    let viz_exe = viz_temp.join("viz_gallery.exe");
    compile(&viz_dir.join("main.strand"), &viz_exe);
    let viz_out = Command::new(&viz_exe)
        .current_dir(&viz_temp)
        .output()
        .expect("run viz_gallery");
    let viz_stdout = String::from_utf8_lossy(&viz_out.stdout).replace("\r\n", "\n");
    let viz_stderr = String::from_utf8_lossy(&viz_out.stderr);
    assert!(viz_out.status.success(), "viz_gallery failed:\n{viz_stdout}\n{viz_stderr}");
    for expected in [
        "LINE_OK=true",
        "STACKED_BAR_OK=true",
        "AREA_OK=true",
        "SCATTER_OK=true",
        "BOX_OK=true",
        "VIOLIN_OK=true",
        "HEATMAP_OK=true",
        "DONUT_OK=true",
        "CANDLE_OK=true",
        "HIST_OK=true",
        "GALLERY_DASH_OK=true",
    ] {
        assert!(viz_stdout.contains(expected), "missing `{expected}` in:\n{viz_stdout}");
    }

    // Verify real binary PNG headers + dimensions for every chart type
    assert_valid_png(&fs::read(viz_temp.join("quarterly_revenue.png")).unwrap(), 840, 440, "line");
    for name in [
        "stacked_sales.png",
        "growth_area.png",
        "perf_scatter.png",
        "latency_box.png",
        "latency_violin.png",
        "corr_heatmap.png",
        "market_donut.png",
        "stock_candles.png",
        "order_hist.png",
    ] {
        assert_valid_png(&fs::read(viz_temp.join(name)).unwrap(), 800, 440, name);
    }

    // Verify SVG and interactive HTML features (tooltips, legend filter, zoom/pan, dashboard table)
    let line_html = fs::read_to_string(viz_temp.join("quarterly_revenue.html")).unwrap();
    assert!(
        line_html.contains("<svg")
            && line_html.contains("data-tip=")
            && line_html.contains("sv-leg")
            && line_html.contains("wheel")
            && line_html.contains("Reset Zoom")
            && line_html.contains("Download SVG</button></div>")
    );
    let dash_html = fs::read_to_string(viz_temp.join("gallery_dashboard.html")).unwrap();
    assert!(dash_html.contains("Strand Native Visualization Gallery") && dash_html.contains("sd-table") && dash_html.contains("Export CSV"));
    // Each chart sits in a card whose markup is complete, or the browser shows its labels as text.
    assert_eq!(dash_html.matches("class=\"sv-card\"").count(), 5);
    assert_eq!(dash_html.matches("Download SVG</button></div><div style=\"width:100%;overflow:auto\"><svg").count(), 5);
    let _ = fs::remove_dir_all(&viz_temp);

    // 2) End-to-end compile & run of examples/web_development/dashboard (STRAND_DASH_TEST=1)
    let dash_temp = std::env::temp_dir().join("strand_web_dash_e2e");
    let _ = fs::remove_dir_all(&dash_temp);
    fs::create_dir_all(&dash_temp).unwrap();
    let dash_dir = root().join("examples").join("web_development").join("dashboard");
    fs::copy(dash_dir.join("sales_dashboard.csv"), dash_temp.join("sales_dashboard.csv")).unwrap();

    let dash_exe = dash_temp.join("dash_app.exe");
    compile(&dash_dir.join("main.strand"), &dash_exe);
    let dash_out = Command::new(&dash_exe)
        .current_dir(&dash_temp)
        .env("STRAND_DASH_TEST", "1")
        .output()
        .expect("run dash_app");
    let dash_stdout = String::from_utf8_lossy(&dash_out.stdout).replace("\r\n", "\n");
    assert!(dash_out.status.success(), "dash_app failed: {dash_stdout}");
    for expected in [
        "DASH_ALL_OK=true",
        "DASH_FILTER_OK=true",
        "CSV_EXPORT_OK=true",
        "SVG_LIVE_OK=true",
    ] {
        assert!(dash_stdout.contains(expected), "missing `{expected}` in:\n{dash_stdout}");
    }

    // 3) Live binary HTTP PNG + pie/bar/table-matrix/plasma-heatmap verification
    let live_src = dash_temp.join("live_png.strand");
    let port_file = dash_temp.join("port.txt");
    let stop_file = dash_temp.join("stop.txt");
    fs::write(
        &live_src,
        format!(
            r#"fn handle_png(c: web) {{
    ch = viz.chart('pie', 'Live Pie')
    ch.size(640, 360)
    ch.labels('Alpha,Beta,Gamma')
    ch.add_series('Share', '50,30,20')
    c.send_chart_png(ch)
    ch.free()
}}
fn handle_bar(c: web) {{
    ch = viz.chart('bar', 'Live Bar')
    ch.size(640, 360)
    ch.labels('X,Y')
    ch.add_series('S1', '10,20')
    ch.add_series('S2', '15,25')
    c.send_chart_png(ch)
    ch.free()
}}
fn main() -> i32 {{
    hm = viz.chart('heatmap', 'Plasma')
    hm.palette('plasma')
    hm.col_labels('C1,C2')
    hm.add_row_data('R1', '0.1,0.9')
    hm.add_row_data('R2', '0.5,0.2')
    print(format('PLASMA_OK={{}}', hm.svg().contains('Plasma')))
    hm.free()

    hm2 = viz.chart('heatmap', 'Coolwarm')
    hm2.palette('coolwarm')
    hm2.col_labels('A,B')
    hm2.add_row_data('R1', '-1,1')
    print(format('COOLWARM_OK={{}}', hm2.svg().contains('Coolwarm')))
    hm2.free()

    srv = web.app()
    srv.get('/pie.png', handle_png)
    srv.get('/bar.png', handle_bar)
    port = srv.start(0)
    write_text('{}', to_text(port))
    while !file_exists('{}') {{
        spin = 0
        while spin < 50000 {{
            spin = spin + 1
        }}
    }}
    srv.stop()
    srv.free()
    return 0
}}
"#,
            port_file.display().to_string().replace('\\', "/"),
            stop_file.display().to_string().replace('\\', "/")
        ),
    )
    .unwrap();
    let live_exe = dash_temp.join("live_png.exe");
    compile(&live_src, &live_exe);
    let child = Command::new(&live_exe)
        .current_dir(&dash_temp)
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::piped())
        .spawn()
        .expect("spawn live_png");

    let mut port = 0u16;
    for _ in 0..100 {
        if let Ok(s) = fs::read_to_string(&port_file) {
            if let Ok(p) = s.trim().parse::<u16>() {
                port = p;
                break;
            }
        }
        std::thread::sleep(std::time::Duration::from_millis(25));
    }
    assert!(port > 0, "live_png server did not start");

    use std::io::{Read, Write};
    use std::net::TcpStream;
    for path in ["/pie.png", "/bar.png"] {
        let mut s = TcpStream::connect(("127.0.0.1", port)).expect("connect");
        write!(s, "GET {path} HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n").unwrap();
        let mut raw = Vec::new();
        s.read_to_end(&mut raw).unwrap();
        let sep = raw.windows(4).position(|w| w == b"\r\n\r\n").expect("http header sep");
        let hdr = String::from_utf8_lossy(&raw[..sep]);
        assert!(hdr.contains("200 OK") && hdr.contains("image/png"), "bad headers for {path}:\n{hdr}");
        assert_valid_png(&raw[sep + 4..], 640, 360, path);
    }

    fs::write(&stop_file, "stop").unwrap();
    let live_out = child.wait_with_output().expect("wait live_png");
    let live_stdout = String::from_utf8_lossy(&live_out.stdout).replace("\r\n", "\n");
    assert!(live_out.status.success(), "live_png failed: {live_stdout}");
    assert!(live_stdout.contains("PLASMA_OK=true") && live_stdout.contains("COOLWARM_OK=true"));
    let _ = fs::remove_dir_all(&dash_temp);
}

#[test]
fn native_scientific_computing() {
    let temp = std::env::temp_dir().join("strand_step7_sci_e2e");
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();

    // 1) End-to-end compile & run of examples/scientific_computing/numerical_lab
    let lab_exe = temp.join("numerical_lab.exe");
    compile(
        &root().join("examples").join("scientific_computing").join("numerical_lab").join("main.strand"),
        &lab_exe,
    );
    let lab_out = Command::new(&lab_exe).current_dir(&temp).output().expect("run numerical_lab");
    let lab_stdout = String::from_utf8_lossy(&lab_out.stdout).replace("\r\n", "\n");
    assert!(lab_out.status.success(), "numerical_lab failed:\n{lab_stdout}");
    for expected in [
        "ARRAY_OK=true",
        "LINALG_OK=true",
        "FFT_OK=true",
        "NUMERICS_OK=true",
        "STATS_OK=true",
    ] {
        assert!(lab_stdout.contains(expected), "missing `{expected}` in:\n{lab_stdout}");
    }

    // 2) End-to-end compile & run of examples/scientific_computing/benchmarks/bench_strand.strand
    let bench_exe = temp.join("bench_strand.exe");
    compile(
        &root().join("examples").join("scientific_computing").join("benchmarks").join("bench_strand.strand"),
        &bench_exe,
    );
    let bench_out = Command::new(&bench_exe).current_dir(&temp).output().expect("run bench_strand");
    let bench_stdout = String::from_utf8_lossy(&bench_out.stdout).replace("\r\n", "\n");
    assert!(bench_out.status.success(), "bench_strand failed:\n{bench_stdout}");
    for expected in ["MATMUL_256_X5_MS=", "SOLVE_200_X10_MS=", "FFT_65536_X20_MS=", "QUAD_5000_MS=", "BFGS_500_MS="] {
        assert!(bench_stdout.contains(expected), "missing `{expected}` in:\n{bench_stdout}");
    }

    // 3) Extra coverage: 3D tensors, permute, concat/stack/where, table interop, pinv/lstsq/cond/norm,
    //    fftfreq, interp_linear, ttest_rel, poisson/binom CDF, scalar-array ops & unary negation
    let extra_src = temp.join("sci_extra.strand");
    fs::write(
        &extra_src,
        r#"fn near(a: float, b: float, tol: float) -> bool {
    return abs(a - b) <= tol
}
fn main() -> i32 {
    // 3D tensor + permute + squeeze/unsqueeze + concat/stack/where
    t3 = array.range(0.0, 24.0, 1.0).reshape('2,3,4')
    t3.set3(1, 2, 3, 99.0)
    tp = t3.permute('2,0,1')
    unsq = array.new('1, 2, 3').unsqueeze(0)
    sq = unsq.squeeze()
    cc = array.concat(array.new('1, 2'), array.new('3, 4, 5'), 0)
    st = array.stack(array.new('1, 2, 3'), array.new('4, 5, 6'), 0)
    wh = array.where(array.new('1, 0, 1'), array.new('10, 20, 30'), array.new('-1, -2, -3'))
    neg_a = -array.new('2, -3')
    rsub = 10.0 - array.new('3, 4')
    rdiv = 12.0 / array.new('3, 4')

    // Table <-> array interop
    tbl = t3.slice('0, :, :').to_table('c0,c1,c2,c3')
    back = array.from_table(tbl, 'c0,c3')

    // Linear algebra extras: pinv, lstsq, cond, norm, trace
    a = array.new('1, 1; 1, 2; 1, 3')
    y = array.new('2, 3, 4')
    coef = linalg.lstsq(a, y)
    pinv_a = linalg.pinv(a)
    n1 = linalg.norm(array.new('1, -2; 3, 4'), '1')
    ninf = linalg.norm(array.new('1, -2; 3, 4'), 'inf')
    nfro = linalg.norm(array.new('3, 4'), '2')
    cnd = linalg.cond(array.new('2, 0; 0, 1'))

    // Numerics extras: fftfreq, interp_linear
    freqs = numerics.fftfreq(8, 0.125)
    il = numerics.interp_linear(array.new('0, 2, 4'), array.new('0, 10, 20'), array.new('1, 3'))

    // Stats extras: ttest_rel, poisson, binom_cdf, chi2_ppf
    trel = stats.ttest_rel(array.new('10, 12, 14, 16, 18'), array.new('9, 11, 13, 15, 17'))
    p_cdf = stats.poisson_cdf(2, 2.0)
    b_cdf = stats.binom_cdf(2, 4, 0.5)
    c2_q = stats.chi2_ppf(0.95, 1.0)

    print(format('T3D_OK={}', near(t3.at3(1, 2, 3), 99.0, 1e-12) && tp.shape().eq('4,2,3') && near(tp.at3(3, 1, 2), 99.0, 1e-12)))
    print(format('COMBINE_OK={}', sq.shape().eq('3') && cc.size() == 5 && st.shape().eq('2,3') && near(wh[1], -2.0, 1e-12) && near(neg_a[0], -2.0, 1e-12) && near(rsub[0], 7.0, 1e-12) && near(rdiv[1], 3.0, 1e-12)))
    print(format('INTEROP_OK={}', back.shape().eq('3,2') && near(back[2, 1], 11.0, 1e-12)))
    print(format('LA_EXTRA_OK={}', near(coef[0], 1.0, 1e-10) && near(coef[1], 1.0, 1e-10) && pinv_a.shape().eq('2,3') && near(n1, 6.0, 1e-12) && near(ninf, 7.0, 1e-12) && near(nfro, 5.0, 1e-12) && near(cnd, 2.0, 1e-10)))
    print(format('SCI_EXTRA_OK={}', near(freqs[1], 1.0, 1e-12) && near(freqs[7], -1.0, 1e-12) && near(il[0], 5.0, 1e-12) && near(il[1], 15.0, 1e-12)))
    print(format('STATS_EXTRA_OK={}', trel.num('pvalue') < 0.001 && near(p_cdf, 0.676676416, 1e-5) && near(b_cdf, 0.6875, 1e-10) && near(c2_q, 3.84145882, 1e-4)))
    return 0
}
"#,
    )
    .unwrap();
    let extra_exe = temp.join("sci_extra.exe");
    compile(&extra_src, &extra_exe);
    let extra_out = Command::new(&extra_exe).current_dir(&temp).output().expect("run sci_extra");
    let extra_stdout = String::from_utf8_lossy(&extra_out.stdout).replace("\r\n", "\n");
    assert!(extra_out.status.success(), "sci_extra failed:\n{extra_stdout}");
    for expected in [
        "T3D_OK=true",
        "COMBINE_OK=true",
        "INTEROP_OK=true",
        "LA_EXTRA_OK=true",
        "SCI_EXTRA_OK=true",
        "STATS_EXTRA_OK=true",
    ] {
        assert!(extra_stdout.contains(expected), "missing `{expected}` in:\n{extra_stdout}");
    }
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn native_machine_learning() {
    let temp = std::env::temp_dir().join("strand_step8_ml_e2e");
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();

    // 1. Run Example 5A (ml_pipeline)
    let pipeline_src = root().join("examples/machine_learning/ml_pipeline/main.strand");
    let pipeline_exe = temp.join("ml_pipeline.exe");
    compile(&pipeline_src, &pipeline_exe);
    let pipe_out = Command::new(&pipeline_exe)
        .current_dir(&temp)
        .output()
        .expect("run ml_pipeline");
    let pipe_stdout = String::from_utf8_lossy(&pipe_out.stdout).replace("\r\n", "\n");
    assert!(pipe_out.status.success(), "ml_pipeline failed:\n{pipe_stdout}");
    for expected in [
        "REGRESSION SUITE",
        "CLASSIFICATION SUITE",
        "UNSUPERVISED LEARNING",
        "max_abs_diff=0",
        "exact_match_acc=1",
        "outlier_points_detected=3",
        "All ML pipeline stages completed successfully!",
    ] {
        assert!(
            pipe_stdout.contains(expected),
            "ml_pipeline missing `{expected}` in:\n{pipe_stdout}"
        );
    }

    // 2. Run Example 5B (customer_churn) in temp dir with CSV copied over
    let churn_dir = temp.join("churn");
    fs::create_dir_all(&churn_dir).unwrap();
    fs::copy(
        root().join("examples/machine_learning/customer_churn/churn_customers.csv"),
        churn_dir.join("churn_customers.csv"),
    )
    .unwrap();
    let churn_src = root().join("examples/machine_learning/customer_churn/main.strand");
    let churn_exe = temp.join("customer_churn.exe");
    compile(&churn_src, &churn_exe);
    let churn_out = Command::new(&churn_exe)
        .current_dir(&churn_dir)
        .output()
        .expect("run customer_churn");
    let churn_stdout = String::from_utf8_lossy(&churn_out.stdout).replace("\r\n", "\n");
    assert!(churn_out.status.success(), "customer_churn failed:\n{churn_stdout}");
    for expected in [
        "Loaded 120 customers",
        "Charts written | churn_roc_curve.svg=true  churn_feature_importance.svg=true",
        "Account A (High Risk)   -> class=1",
        "Account C (Low Risk)    -> class=0",
    ] {
        assert!(
            churn_stdout.contains(expected),
            "customer_churn missing `{expected}` in:\n{churn_stdout}"
        );
    }
    assert!(churn_dir.join("churn_roc_curve.svg").exists(), "missing ROC SVG");
    assert!(churn_dir.join("churn_feature_importance.svg").exists(), "missing FI SVG");
    assert!(churn_dir.join("churn_model.smod").exists(), "missing saved .smod model");
    let roc_svg = fs::read_to_string(churn_dir.join("churn_roc_curve.svg")).unwrap();
    assert!(roc_svg.contains("<svg") && roc_svg.contains("RandomForest"));

    // 3. Detailed numerical verification of all 19 ML models, metrics, CV, and .smod persistence
    let verify_src = temp.join("ml_verify.strand");
    fs::write(
        &verify_src,
        r#"
fn near(a: float, b: float, tol: float) -> bool {
    return abs(a - b) <= tol
}

fn main() -> i32 {
    // Regression: y = 5 + 2*x0 - 3*x1 + 0*x2
    random.seed(101)
    Xr = array.zeros('120,3')
    yr = array.zeros('120')
    i = 0
    while i < 120 {
        x0 = random.normal(0.0, 2.0)
        x1 = random.normal(0.0, 2.0)
        x2 = random.normal(0.0, 1.0)
        Xr[i, 0] = x0
        Xr[i, 1] = x1
        Xr[i, 2] = x2
        yr[i] = 5.0 + 2.0 * x0 - 3.0 * x1 + random.normal(0.0, 0.1)
        i += 1
    }
    ols = ml.linear_reg()
    ols.fit(Xr, yr)
    w = ols.weights()
    reg_ols_ok = ols.score(Xr, yr) > 0.995 && near(ols.intercept(), 5.0, 0.1) && near(w[0], 2.0, 0.1) && near(w[1], -3.0, 0.1)

    ridge = ml.ridge()
    ridge.fit(Xr, yr)
    lasso = ml.lasso(0.2, 1000)
    lasso.fit(Xr, yr)
    wl = lasso.weights()
    reg_pen_ok = ridge.score(Xr, yr) > 0.99 && lasso.score(Xr, yr) > 0.98 && abs(wl[2]) < 0.05

    dt_r = ml.decision_tree_reg()
    dt_r.fit(Xr, yr)
    rf_r = ml.random_forest_reg(20, 7, 42)
    rf_r.fit(Xr, yr)
    gb_r = ml.gbdt_reg(50, 0.1, 3)
    gb_r.fit(Xr, yr)
    knn_r = ml.knn_reg()
    knn_r.fit(Xr, yr)
    reg_nl_ok = dt_r.score(Xr, yr) > 0.90 && rf_r.score(Xr, yr) > 0.92 && gb_r.score(Xr, yr) > 0.97 && knn_r.score(Xr, yr) > 0.90

    // Binary + 3-class classification + predict_proba (n, K) shape consistency
    random.seed(202)
    Xc = array.zeros('120,3')
    yc = array.zeros('120')
    i = 0
    while i < 120 {
        c = i % 2
        mu = -2.0
        if c == 1 { mu = 2.0 }
        Xc[i, 0] = random.normal(mu, 0.6)
        Xc[i, 1] = random.normal(mu * 0.8, 0.6)
        Xc[i, 2] = random.normal(0.0, 1.0)
        yc[i] = c as float
        i += 1
    }
    logm = ml.logistic_reg()
    logm.fit(Xc, yc)
    dt_c = ml.decision_tree_clf()
    dt_c.fit(Xc, yc)
    rf_c = ml.random_forest_clf(20, 6, 42)
    rf_c.fit(Xc, yc)
    gb_c = ml.gbdt_clf(30, 0.1, 3)
    gb_c.fit(Xc, yc)
    svm_c = ml.svm_clf()
    svm_c.fit(Xc, yc)
    knn_c = ml.knn_clf()
    knn_c.fit(Xc, yc)
    nb_c = ml.naive_bayes()
    nb_c.fit(Xc, yc)

    p_log = logm.predict_proba(Xc)
    p_rf = rf_c.predict_proba(Xc)
    p_gb = gb_c.predict_proba(Xc)
    p_knn = knn_c.predict_proba(Xc)
    p_nb = nb_c.predict_proba(Xc)
    proba_shapes_ok = p_log.shape().eq('120,2') && p_rf.shape().eq('120,2') && p_gb.shape().eq('120,2') && p_knn.shape().eq('120,2') && p_nb.shape().eq('120,2')
    clf_acc_ok = logm.score(Xc, yc) > 0.95 && dt_c.score(Xc, yc) > 0.95 && rf_c.score(Xc, yc) > 0.95 && gb_c.score(Xc, yc) > 0.95 && svm_c.score(Xc, yc) > 0.95 && knn_c.score(Xc, yc) > 0.95 && nb_c.score(Xc, yc) > 0.95

    auc = ml.roc_auc(yc, p_rf.slice(':, 1'))
    roc = ml.roc_curve(yc, p_rf.slice(':, 1'))
    cm = ml.confusion_matrix(yc, rf_c.predict(Xc))
    rep = ml.classification_report(yc, rf_c.predict(Xc))
    cv = ml.cross_val_score(logm, Xc, yc, 4)
    metrics_ok = auc > 0.98 && roc.ndim() == 2 && cm.shape().eq('2,2') && rep.num('f1') > 0.95 && cv.len() == 4 && cv.mean() > 0.95

    // Unsupervised: KMeans, DBSCAN, PCA, StandardScaler, MinMaxScaler
    random.seed(303)
    Xu = array.zeros('62,3')
    i = 0
    while i < 60 {
        g = i % 2
        cx = -5.0
        if g == 1 { cx = 5.0 }
        Xu[i, 0] = random.normal(cx, 0.3)
        Xu[i, 1] = random.normal(cx * 0.5, 0.3)
        Xu[i, 2] = random.normal(0.0, 0.1)
        i += 1
    }
    Xu[60, 0] = 30.0
    Xu[61, 0] = -30.0

    Xu_clean = Xu.slice('0:60, :')
    km = ml.kmeans(2)
    km.fit(Xu_clean)
    sil = ml.silhouette_score(Xu_clean, km.labels())
    dbs = ml.dbscan(1.5, 4)
    dl = dbs.fit_predict(Xu)
    pca = ml.pca(2)
    pca.fit(Xu_clean)
    Z = pca.transform(Xu_clean)
    Xr_pca = pca.inverse_transform(Z)
    evr = pca.explained_variance_ratio()

    sc = ml.standard_scaler()
    sc.fit(Xu_clean)
    Xs = sc.transform(Xu_clean)
    Xsb = sc.inverse_transform(Xs)

    mm = ml.minmax_scaler()
    mm.fit(Xu_clean)
    Xm = mm.transform(Xu_clean)
    Xmb = mm.inverse_transform(Xm)

    unsup_ok = sil > 0.85 && km.centers().shape().eq('2,3') && dl[60] < 0.0 && dl[61] < 0.0 && Z.shape().eq('60,2') && evr[0] > 0.95 && (Xu_clean - Xr_pca).abs().mean() < 0.15 && (Xu_clean - Xsb).abs().max() < 1e-10 && near(Xm.min(), 0.0, 1e-12) && near(Xm.max(), 1.0, 1e-12) && (Xu_clean - Xmb).abs().max() < 1e-10

    // Save/Load lossless round-trip across diverse model families
    ok1 = ols.save('ols.smod') && rf_c.save('rf.smod') && gb_c.save('gb.smod') && knn_c.save('knn.smod') && nb_c.save('nb.smod') && km.save('km.smod') && pca.save('pca.smod') && sc.save('sc.smod')
    ols2 = ml.load('ols.smod')
    rf2 = ml.load('rf.smod')
    gb2 = ml.load('gb.smod')
    knn2 = ml.load('knn.smod')
    nb2 = ml.load('nb.smod')
    km2 = ml.load('km.smod')
    pca2 = ml.load('pca.smod')
    sc2 = ml.load('sc.smod')

    persist_ok = ok1
        && (ols.predict(Xr) - ols2.predict(Xr)).abs().max() < 1e-12
        && (rf_c.predict_proba(Xc) - rf2.predict_proba(Xc)).abs().max() < 1e-12
        && (gb_c.predict_proba(Xc) - gb2.predict_proba(Xc)).abs().max() < 1e-12
        && (knn_c.predict_proba(Xc) - knn2.predict_proba(Xc)).abs().max() < 1e-12
        && (nb_c.predict_proba(Xc) - nb2.predict_proba(Xc)).abs().max() < 1e-12
        && (km.predict(Xu_clean) - km2.predict(Xu_clean)).abs().max() < 1e-12
        && (pca.transform(Xu_clean) - pca2.transform(Xu_clean)).abs().max() < 1e-12
        && (sc.transform(Xu_clean) - sc2.transform(Xu_clean)).abs().max() < 1e-12

    print(format('REG_OLS_OK={}', reg_ols_ok))
    print(format('REG_PEN_OK={}', reg_pen_ok))
    print(format('REG_NL_OK={}', reg_nl_ok))
    print(format('PROBA_SHAPES_OK={}', proba_shapes_ok))
    print(format('CLF_ACC_OK={}', clf_acc_ok))
    print(format('METRICS_OK={}', metrics_ok))
    print(format('UNSUP_OK={}', unsup_ok))
    print(format('PERSIST_OK={}', persist_ok))
    return 0
}
"#,
    )
    .unwrap();
    let verify_exe = temp.join("ml_verify.exe");
    compile(&verify_src, &verify_exe);
    let verify_out = Command::new(&verify_exe)
        .current_dir(&temp)
        .output()
        .expect("run ml_verify");
    let verify_stdout = String::from_utf8_lossy(&verify_out.stdout).replace("\r\n", "\n");
    assert!(verify_out.status.success(), "ml_verify failed:\n{verify_stdout}");
    for expected in [
        "REG_OLS_OK=true",
        "REG_PEN_OK=true",
        "REG_NL_OK=true",
        "PROBA_SHAPES_OK=true",
        "CLF_ACC_OK=true",
        "METRICS_OK=true",
        "UNSUP_OK=true",
        "PERSIST_OK=true",
    ] {
        assert!(
            verify_stdout.contains(expected),
            "ml_verify missing `{expected}` in:\n{verify_stdout}"
        );
    }

    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn native_deep_learning_and_ai() {
    let temp = std::env::temp_dir().join("strand_step9_dl_e2e");
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();

    // 1. Run Example 9A (neural_workbench: Autograd + MLP + RNN + Transformer + CUDA offload)
    let wb_src = root().join("examples/deep_learning/neural_workbench/main.strand");
    let wb_exe = temp.join("neural_workbench.exe");
    compile(&wb_src, &wb_exe);
    let wb_out = Command::new(&wb_exe).current_dir(&temp).output().expect("run neural_workbench");
    let wb_stdout = String::from_utf8_lossy(&wb_out.stdout).replace("\r\n", "\n");
    assert!(wb_out.status.success(), "neural_workbench failed:\n{wb_stdout}");
    for expected in [
        "Train Acc=1",
        ".snn save=true load=true diff=0",
        "RNN(2->12)+Linear",
        "Transformer(d=16, heads=4)",
        "128x128 GEMM forward+backward OK",
        "All Deep Learning benchmarks completed successfully!",
    ] {
        assert!(wb_stdout.contains(expected), "neural_workbench missing `{expected}` in:\n{wb_stdout}");
    }

    // 2. Run Example 9B (vision_cnn: Image ops + pure-C11 PNG codec + 2D CNN)
    let vis_src = root().join("examples/deep_learning/vision_cnn/main.strand");
    let vis_exe = temp.join("vision_cnn.exe");
    compile(&vis_src, &vis_exe);
    let vis_out = Command::new(&vis_exe).current_dir(&temp).output().expect("run vision_cnn");
    let vis_stdout = String::from_utf8_lossy(&vis_out.stdout).replace("\r\n", "\n");
    assert!(vis_out.status.success(), "vision_cnn failed:\n{vis_stdout}");
    for expected in [
        "saved=true  reloaded=Image(64x64, RGBA)  pixel_match=true",
        "edges_saved=true",
        "rgb_tensor=1,3,32,32  gray_tensor=1,1,32,32  hist_sum=4096",
        "Held-out Test Accuracy=1 (15/15)",
        "All Vision & CNN benchmarks completed successfully!",
    ] {
        assert!(vis_stdout.contains(expected), "vision_cnn missing `{expected}` in:\n{vis_stdout}");
    }

    // 3. Run Example 9C (nlp_semantic_search: Tokenization + TF-IDF + BM25 + Vector Index + Neural Classifier)
    let nlp_src = root().join("examples/deep_learning/nlp_semantic_search/main.strand");
    let nlp_exe = temp.join("nlp_semantic_search.exe");
    compile(&nlp_src, &nlp_exe);
    let nlp_out = Command::new(&nlp_exe).current_dir(&temp).output().expect("run nlp_semantic_search");
    let nlp_stdout = String::from_utf8_lossy(&nlp_out.stdout).replace("\r\n", "\n");
    assert!(nlp_out.status.success(), "nlp_semantic_search failed:\n{nlp_stdout}");
    for expected in [
        "decoded='neural network transformer attention'",
        "Top cosine match: doc_8",
        "Top L2 match: doc_8",
        "Unseen Test Acc=3/3",
    ] {
        assert!(nlp_stdout.contains(expected), "nlp_semantic_search missing `{expected}` in:\n{nlp_stdout}");
    }

    // 4. Focused verification of remaining ops: SGD+momentum, BCE/MAE losses, Dropout train/eval,
    //    Conv2D finite-diff gradcheck, PPM save/load, flip_v/invert/brightness/contrast, custom leaf optimizer
    let verify_src = temp.join("dl_verify.strand");
    fs::write(
        &verify_src,
        r#"
fn near(a: float, b: float, tol: float) -> bool {
    return abs(a - b) <= tol
}

fn main() -> i32 {
    neural.seed(55)
    // A. Custom leaf tensor optimization with SGD + momentum on f(w) = mean((w - 3)^2)
    w = neural.tensor("0.0, -2.0, 5.0", true)
    tgt = neural.tensor("3.0, 3.0, 3.0", false)
    opt = neural.sgd(0.1, 0.8, 0.0)
    opt.add(w)
    i = 0
    while i < 80 {
        opt.zero_grad()
        loss = neural.mse_loss(w, tgt)
        loss.backward()
        opt.step()
        neural.clear_graph()
        i += 1
    }
    sgd_ok = near(w[0], 3.0, 1e-3) && near(w[1], 3.0, 1e-3) && near(w[2], 3.0, 1e-3)

    // B. BCE + MAE + Activations (sigmoid, leaky_relu, silu, tanh, log_softmax, exp, log, sqrt)
    p = neural.tensor("0.8, 0.2", true)
    y = neural.tensor("1.0, 0.0", false)
    bce = neural.bce_loss(p, y)
    bce.backward()
    gp = p.grad()
    p.zero_grad()
    mae = neural.mae_loss(p, y)
    mae.backward()
    gp2 = p.grad()
    a = neural.tensor("-1.0, 2.0", true)
    acts = (a.leaky_relu(0.1) + a.silu() + a.sigmoid() + a.tanh()).sum()
    acts.backward()
    ga = a.grad()
    losses_ok = bce.item() < 0.25 && gp[0] < 0.0 && gp[1] > 0.0 && near(mae.item(), 0.2, 1e-9) && gp2[0] < 0.0 && ga.size() == 2
    neural.clear_graph()

    // C. Conv2D exact finite-difference gradient check on W[0, 0]
    cx = neural.randn("1,1,4,4", 1.0, true)
    conv = neural.conv2d(1, 2, 3, 1, 0)
    closs = conv.forward(cx).pow(2.0).mean()
    closs.backward()
    cw = conv.weight()
    cg = cw.grad()
    ana = cg[0, 0]
    eps = 1e-5
    orig = cw[0, 0]
    cw[0, 0] = orig + eps
    lp = conv.forward(cx).pow(2.0).mean().item()
    cw[0, 0] = orig - eps
    lm = conv.forward(cx).pow(2.0).mean().item()
    cw[0, 0] = orig
    num = (lp - lm) / (2.0 * eps)
    conv_grad_ok = abs(ana - num) < 1e-7
    neural.clear_graph()

    // D. Dropout train vs eval mode
    drop = neural.dropout(0.5)
    drop.train(false)
    dx = neural.ones("20", false)
    eval_sum = drop.forward(dx).sum().item()
    drop_ok = near(eval_sum, 20.0, 1e-9)
    neural.clear_graph()

    // E. Image PPM round-trip + flip_v/invert/brightness/contrast + from_array
    im = img.new(8, 6, 100, 150, 200, 255)
    im.set_pixel(1, 2, 10, 20, 30, 255)
    ok_ppm = im.save_ppm("t.ppm")
    im2 = img.load("t.ppm")
    px = im2.get_pixel(1, 2)
    inv = im2.invert()
    px_inv = inv.get_pixel(1, 2)
    fv = im2.flip_v()
    px_fv = fv.get_pixel(1, 3)
    br = im2.brightness(0.5)
    ct = im2.contrast(1.5)
    arr = im2.to_array()
    im3 = img.from_array(arr)
    img_extra_ok = ok_ppm && im2.width() == 8 && im2.height() == 6 && px.num(0) == 10.0 && px_inv.num(0) == 245.0 && px_fv.num(0) == 10.0 && br.width() == 8 && ct.height() == 6 && im3.width() == 8

    print(format('SGD_OK={}', sgd_ok))
    print(format('LOSSES_OK={}', losses_ok))
    print(format('CONV_GRAD_OK={}', conv_grad_ok))
    print(format('DROP_OK={}', drop_ok))
    print(format('IMG_EXTRA_OK={}', img_extra_ok))
    return 0
}
"#,
    )
    .unwrap();
    let verify_exe = temp.join("dl_verify.exe");
    compile(&verify_src, &verify_exe);
    let verify_out = Command::new(&verify_exe).current_dir(&temp).output().expect("run dl_verify");
    let verify_stdout = String::from_utf8_lossy(&verify_out.stdout).replace("\r\n", "\n");
    assert!(verify_out.status.success(), "dl_verify failed:\n{verify_stdout}");
    for expected in [
        "SGD_OK=true",
        "LOSSES_OK=true",
        "CONV_GRAD_OK=true",
        "DROP_OK=true",
        "IMG_EXTRA_OK=true",
    ] {
        assert!(verify_stdout.contains(expected), "dl_verify missing `{expected}` in:\n{verify_stdout}");
    }

    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn native_etl_and_automation() {
    let temp = std::env::temp_dir().join("strand_step10_etl_auto");
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();

    // 1. Example 4: Production ETL Orchestrator (DAG + Validation + Dedup + CDC + Parquet + HTML/XML + SQL)
    let etl_dir = root().join("examples/data_engineering/etl_orchestrator");
    let etl_exe = temp.join("etl_orchestrator.exe");
    compile(&etl_dir.join("main.strand"), &etl_exe);
    let etl_out = Command::new(&etl_exe).current_dir(&temp).output().expect("run etl_orchestrator");
    let etl_stdout = String::from_utf8_lossy(&etl_out.stdout).replace("\r\n", "\n");
    let etl_stderr = String::from_utf8_lossy(&etl_out.stderr).replace("\r\n", "\n");
    assert!(etl_out.status.success(), "etl_orchestrator failed:\nSTDOUT:\n{etl_stdout}\nSTDERR:\n{etl_stderr}");
    for expected in [
        "Cycle check: false",
        "Pipeline succeeded: true",
        "5 tasks (5 ok, 0 failed, 0 skipped)",
        "valid_magic : true",
        "strand-parquet 1.0",
        "INT64",
        "DOUBLE",
        "BYTE_ARRAY",
        "INSERT",
        "UPDATE",
        "DELETE",
        "html_task_attempts    : 2",
        "clean_orders_staged   : 4",
        "duplicates_removed    : 1",
        "quarantined_rows      : 3",
        "html_catalog_items    : 3",
        "xml_suppliers         : 3",
        "cdc_delta_events      : 3",
        "warehouse_gold_orders : 2",
    ] {
        assert!(etl_stdout.contains(expected), "etl_orchestrator missing `{expected}` in:\n{etl_stdout}");
    }

    // 2. Automation Example: CLI Flags, Terminal UI & Native Test Runner
    let cli_dir = root().join("examples/automation/cli_and_tests");
    let cli_exe = temp.join("cli_and_tests.exe");
    compile(&cli_dir.join("main.strand"), &cli_exe);
    let cli_out = Command::new(&cli_exe).current_dir(&temp).output().expect("run cli_and_tests");
    let cli_stdout = String::from_utf8_lossy(&cli_out.stdout).replace("\r\n", "\n");
    let cli_stderr = String::from_utf8_lossy(&cli_out.stderr).replace("\r\n", "\n");
    assert!(cli_out.status.success(), "cli_and_tests failed:\nSTDOUT:\n{cli_stdout}\nSTDERR:\n{cli_stderr}");
    for expected in [
        "Usage: strand-ops [OPTIONS] [ARGS...]",
        "pipeline    : orders_sync",
        "workers     : 8",
        "ANSI styled -> plain stripped: 'ONLINE'",
        "100.0% (100/100) Complete",
        "SUMMARY: ok=true passed=18 failed=0 total=18",
    ] {
        assert!(cli_stdout.contains(expected), "cli_and_tests missing `{expected}` in:\n{cli_stdout}");
    }

    // 3. Edge-case Verification Suite:
    //    Nullable Parquet, keep="last" dedup, apply_cdc roundtrip, DAG cycle & failure SKIPPED,
    //    HTML table & CSS pseudo-selectors, real process argv parsing, suite failure diagnostics
    let verify_src = temp.join("etl_verify.strand");
    fs::write(
        &verify_src,
        r#"
fn ok_branch(d: dag) -> bool {
    d.set("ok_ran", "yes")
    return true
}

fn failing_task(d: dag) -> bool {
    return false
}

fn downstream_task(d: dag) -> bool {
    d.set("downstream_ran", "yes")
    return true
}

fn main() -> i32 {
    // A. Nullable Parquet round-trip (INT64 + DOUBLE with nulls + BYTE_ARRAY)
    src = "id,score,note\n1,9.5,alpha\n2,,beta\n3,7.25,\n"
    t = table.parse(src)
    pq_ok = parquet.write(t, "nullable.parquet")
    t2 = parquet.read("nullable.parquet")
    info = parquet.info("nullable.parquet")
    pq_roundtrip_ok = pq_ok && info.get("valid_magic").eq("true") && t2.rows() == 4 && t2.cols() == 3 && t2[2, 1].eq("") && t2[3, 1].eq("7.25") && t2[1, 2].eq("alpha")

    // B. Dedup keep="last" + unique schema rule
    dsrc = "k,val\na,1\nb,2\na,9\n"
    dt = table.parse(dsrc)
    dlast = etl.dedup_keep(dt, "k", "last")
    rules = map.new()
    rules.set("k", "required|unique")
    uniq_valid_before = etl.is_valid(dt, rules)
    uniq_valid_after = etl.is_valid(dlast, rules)
    dedup_last_ok = (!uniq_valid_before) && uniq_valid_after && dlast.rows() == 3 && dlast[2, 1].eq("9")

    // C. apply_cdc round-trip: apply_cdc(old, cdc(old, new)) == new
    old_t = table.parse("id,name,qty\n1,pen,10\n2,book,5\n3,lamp,2\n")
    new_t = table.parse("id,name,qty\n1,pen,10\n2,book,8\n4,desk,1\n")
    cdc = etl.cdc(old_t, new_t, "id")
    mat = etl.apply_cdc(old_t, cdc, "id")
    cdc_rt_ok = cdc.rows() == 4 && mat.rows() == 4 && mat[2, 2].eq("8") && mat[3, 1].eq("desk")

    // D. DAG cycle detection
    cyc = dag.new("cyclic")
    cyc.task("a", ok_branch, "b", 0)
    cyc.task("b", ok_branch, "a", 0)
    cyc_ok = cyc.has_cycle() && (!cyc.run(2)) && cyc.order().len() == 0

    // E. DAG failure propagation (upstream FAILED -> downstream SKIPPED, independent SUCCESS)
    fp = dag.new("fail_prop")
    fp.retry_delay(1)
    fp.task("bad", failing_task, "", 1)
    fp.task("child", downstream_task, "bad", 0)
    fp.task("indep", ok_branch, "", 0)
    fp_run = fp.run(2)
    fail_prop_ok = (!fp_run) && fp.status("bad").eq("FAILED") && fp.attempts("bad") == 2 && fp.status("child").eq("SKIPPED") && fp.status("indep").eq("SUCCESS") && fp.get("ok_ran").eq("yes") && (!fp.has("downstream_ran"))

    // F. HTML table extraction & CSS pseudo-selectors + attribute prefix/suffix
    hdoc = html.parse("<html><body><table id='sales'><tr><th>Region</th><th>Rev</th></tr><tr><td>West</td><td>400</td></tr><tr><td>East</td><td>600</td></tr></table><nav><a href='https://a.io'>One</a><a href='http://b.io/x.png'>Two</a><a href='https://c.io'>Three</a></nav></body></html>")
    htbl = hdoc.table("table#sales")
    first_a = hdoc.select_one("nav a:first-child")
    second_a = hdoc.select_one("nav a:nth-child(2)")
    last_a = hdoc.select_one("nav a:last-child")
    https_links = hdoc.select_attr("a[href^=https]", "href")
    png_links = hdoc.select_attr("a[href$=.png]", "href")
    dom_extra_ok = htbl.rows() == 3 && htbl[2, 1].eq("600") && first_a.eq("One") && second_a.eq("Two") && last_a.eq("Three") && https_links.len() == 2 && png_links.len() == 1

    // G. Real OS process argv parsing via cli.parse_argv()
    cp = cli.new("verify", "CLI argv test")
    cp.flag("verbose", "v", "Verbose")
    cp.option("mode", "m", "fast", "Mode")
    argv_ok = cp.parse_argv() && cp.has("verbose") && cp.get("mode").eq("turbo") && cp.positionals().len() == 1 && cp.positionals().get(0).eq("data.parquet")

    // H. Native test suite catches deliberate failures cleanly
    s = testing.new("Failure Check")
    s.assert_eq(2 + 2, 4, "math ok")
    s.assert_eq(2 + 2, 5, "intentional mismatch")
    suite_fail_ok = (!s.ok()) && s.passed() == 1 && s.failed() == 1 && s.total() == 2

    print(format("PQ_ROUNDTRIP_OK={}", pq_roundtrip_ok))
    print(format("DEDUP_LAST_OK={}", dedup_last_ok))
    print(format("CDC_RT_OK={}", cdc_rt_ok))
    print(format("CYC_OK={}", cyc_ok))
    print(format("FAIL_PROP_OK={}", fail_prop_ok))
    print(format("DOM_EXTRA_OK={}", dom_extra_ok))
    print(format("ARGV_OK={}", argv_ok))
    print(format("SUITE_FAIL_OK={}", suite_fail_ok))

    remove_file("nullable.parquet")
    return 0
}
"#,
    )
    .unwrap();
    let verify_exe = temp.join("etl_verify.exe");
    compile(&verify_src, &verify_exe);
    let verify_out = Command::new(&verify_exe)
        .current_dir(&temp)
        .args(["-v", "--mode", "turbo", "data.parquet"])
        .output()
        .expect("run etl_verify");
    let verify_stdout = String::from_utf8_lossy(&verify_out.stdout).replace("\r\n", "\n");
    let verify_stderr = String::from_utf8_lossy(&verify_out.stderr).replace("\r\n", "\n");
    assert!(verify_out.status.success(), "etl_verify failed:\nSTDOUT:\n{verify_stdout}\nSTDERR:\n{verify_stderr}");
    for expected in [
        "PQ_ROUNDTRIP_OK=true",
        "DEDUP_LAST_OK=true",
        "CDC_RT_OK=true",
        "CYC_OK=true",
        "FAIL_PROP_OK=true",
        "DOM_EXTRA_OK=true",
        "ARGV_OK=true",
        "SUITE_FAIL_OK=true",
    ] {
        assert!(verify_stdout.contains(expected), "etl_verify missing `{expected}` in:\n{verify_stdout}");
    }

    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn text_replace_and_text_outside_ascii() {
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let temp = std::env::temp_dir().join(format!("strand-utf8-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    fs::write(temp.join("names.csv"), "name,n\nZoë,2\n").unwrap();
    let src = temp.join("utf8.strand");
    // The letters after é are hex digits, which must not join its C escape.
    fs::write(
        &src,
        "note = 'hello hello'\nprint(note.replace('hello', 'jello'))\n\
         word = 'éabc 日本 😀'\nprint(word)\nprint('é'.len())\nprint(r'C:\\né')\n\
         sheet = open_file('names.csv')\nprint(sheet[1, 0])\n\
         sheet.replace('name', 'Zoë', 'Ada')\nprint(sheet[1, 0])\n",
    )
    .unwrap();
    let exe = temp.join("utf8.exe");
    compile(&src, &exe);
    assert_eq!(run(&exe, &temp), "jello hello\néabc 日本 😀\n2\nC:\\né\nZoë\nAda\n");
    let _ = fs::remove_dir_all(&temp);
}

#[test]
fn notebook_cell_prints_more_than_a_pipe_holds() {
    use std::io::{Read, Write};
    if cc().is_none() {
        eprintln!("skipping run tests: clang is not installed");
        return;
    }
    let source = "for i in range(20000): print(i)\n";
    let mut kernel = Command::new(env!("CARGO_BIN_EXE_strand-nav"))
        .arg("--kernel")
        .stdin(std::process::Stdio::piped())
        .stdout(std::process::Stdio::piped())
        .spawn()
        .expect("start the kernel");
    write!(kernel.stdin.as_mut().unwrap(), "RUN {} 20\n{source}QUIT\n", source.len()).unwrap();
    let mut reply = String::new();
    kernel.stdout.as_mut().unwrap().read_to_string(&mut reply).unwrap();
    kernel.wait().unwrap();
    assert!(reply.contains("\nCODE 0\n"), "{}", &reply[..reply.len().min(400)]);
    assert!(reply.contains("\n19999\n"), "the last line is missing");
}

#[test]
fn runs_nested_colon_blocks_without_indentation_or_braces() {
    let temp = std::env::temp_dir().join(format!("strand-colon-nested-{}", std::process::id()));
    let _ = fs::remove_dir_all(&temp);
    fs::create_dir_all(&temp).unwrap();
    let src = temp.join("nested.strand");
    fs::write(
        &src,
        r#"
enum Mode:
Inc(step: int)
Scale(factor: int)
end

def score(limit: int, mode: Mode) -> int:
total = 0
for i in range(limit):
if i == 0: continue
if i % 2 == 0:
inner = 0
while inner < 2:
total += i
inner += 1
end
elif i == 5:
if total > 0:
total += 100
end
total += 1
else:
total += 1
end
end
match mode:
case Inc(step):
for k in range(3):
if k > 0:
total += step
end
end
case Scale(factor):
total = total * factor
end
return total
end

// Zero indentation, zero braces, top-level script
a = score(6, Inc(5))
b = score(6, Scale(2))
print(format('a={} b={}', a, b))
"#,
    )
    .unwrap();

    // Expected for limit=6:
    // i=0: continue
    // i=1: else -> total = 1
    // i=2: even -> +2+2 = 5
    // i=3: else -> total = 6
    // i=4: even -> +4+4 = 14
    // i=5: elif -> inner if total>0 -> +100 -> 114, then +1 -> 115
    // Inc(5): k=1,2 -> +5+5 = 125
    // Scale(2): 115 * 2 = 230
    let exe = temp.join("nested.exe");
    compile(&src, &exe);
    let out = Command::new(&exe).output().expect("run nested.exe");
    let stdout = String::from_utf8_lossy(&out.stdout).replace("\r\n", "\n");
    assert!(out.status.success(), "nested.exe failed: {}", String::from_utf8_lossy(&out.stderr));
    assert_eq!(stdout.trim(), "a=125 b=230");

    // Entire program on ONE line with ZERO newlines, ZERO indentation, ZERO braces!
    let oneline_src = temp.join("oneline.strand");
    fs::write(
        &oneline_src,
        "def fact(n: int) -> int: acc = 1 i = 1 while i <= n: if i > 0: acc *= i end i += 1 end return acc end print(fact(5))",
    )
    .unwrap();
    let oneline_exe = temp.join("oneline.exe");
    compile(&oneline_src, &oneline_exe);
    let out2 = Command::new(&oneline_exe).output().expect("run oneline.exe");
    let stdout2 = String::from_utf8_lossy(&out2.stdout).replace("\r\n", "\n");
    assert!(out2.status.success(), "oneline.exe failed: {}", String::from_utf8_lossy(&out2.stderr));
    assert_eq!(stdout2.trim(), "120");

    let _ = fs::remove_dir_all(&temp);
}

