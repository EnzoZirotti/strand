fn main() {
    let builder = std::thread::Builder::new()
        .name("strandc-main".into())
        .stack_size(16 * 1024 * 1024);
    let result = match builder.spawn(|| strandc::drive_args(std::env::args().skip(1))) {
        Ok(handle) => match handle.join() {
            Ok(res) => res,
            Err(_) => std::process::exit(1),
        },
        Err(_) => strandc::drive_args(std::env::args().skip(1)),
    };
    if let Err(err) = result {
        eprintln!("{err}");
        std::process::exit(1);
    }
}
