fn main() {
    if let Err(err) = strandc::drive_args(std::env::args().skip(1)) {
        eprintln!("{err}");
        std::process::exit(1);
    }
}
