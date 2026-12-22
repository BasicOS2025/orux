use std::{fs, io::{Read, Write, IoSlice}, os::unix::net::UnixStream, thread, path::PathBuf};
fn main() -> std::io::Result<()> {
    let p: PathBuf = std::env::args_os().nth(1).expect("temp directory").into();
    let file = p.join("io");
    fs::write(&file, b"orux")?;
    let (mut a, mut b) = UnixStream::pair()?;
    let t = thread::spawn(move || -> std::io::Result<()> {
        let data = fs::read(file)?;
        let mut f = [0; 4];
        b.read_exact(&mut f)?;
        assert_eq!(&data, &f);
        b.write_all(&f)
    });
    let mut slices = [IoSlice::new(b"or"), IoSlice::new(b"ux")];
    let mut remaining = &mut slices[..];
    while !remaining.is_empty() {
        let n = a.write_vectored(remaining)?;
        assert!(n > 0);
        IoSlice::advance_slices(&mut remaining, n);
    }
    let mut out = [0; 4];
    a.read_exact(&mut out)?;
    t.join().expect("worker")?;
    assert_eq!(&out, b"orux");
    println!("RUST_IO_OK");
    Ok(())
}
