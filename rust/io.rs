use flate2::bufread::GzDecoder;
use std::{
    ffi::{c_char, CStr},
    fs::File,
    io::{self, BufRead, BufReader, Read, Seek},
    os::unix::ffi::OsStrExt,
    sync::mpsc::{sync_channel, Receiver, SyncSender},
    thread::{self, JoinHandle},
};
type Gz = GzDecoder<BufReader<File>>;
struct Decoder {
    gz: Option<Gz>,
    start: u64,
    bytes: u64,
    bgzf: bool,
}
fn invalid() -> io::Error {
    io::ErrorKind::InvalidData.into()
}
impl Read for Decoder {
    fn read(&mut self, dst: &mut [u8]) -> io::Result<usize> {
        while let Some(g) = self.gz.as_mut() {
            let n = g.read(dst)?;
            self.bytes += n as u64;
            if n > 0 {
                return Ok(n);
            }
            let mut fields = g.header().ok_or_else(invalid)?.extra().unwrap_or_default();
            let mut bsize = None;
            while fields.len() >= 4 {
                let len = u16::from_le_bytes([fields[2], fields[3]]) as usize;
                if len + 4 > fields.len() {
                    return Err(invalid());
                }
                if &fields[..2] == b"BC" {
                    if len != 2 || bsize.is_some() {
                        return Err(invalid());
                    }
                    bsize = Some(1 + u16::from_le_bytes([fields[4], fields[5]]) as u64);
                }
                fields = &fields[len + 4..];
            }
            let mut file = self.gz.take().ok_or_else(invalid)?.into_inner();
            let end = file.stream_position()?;
            if let Some(sz) = bsize {
                self.bgzf = true;
                if self.bytes > 65536 || end - self.start != sz {
                    return Err(invalid());
                }
            }
            if file.fill_buf()?.is_empty() {
                if self.bgzf && !(bsize == Some(28) && self.bytes == 0) {
                    return Err(invalid());
                }
                break;
            }
            self.start = end;
            self.bytes = 0;
            self.gz = Some(GzDecoder::new(file));
        }
        Ok(0)
    }
}
const BLOCK: usize = 65536;
type Pull = unsafe extern "C" fn(usize, *mut u8, usize) -> isize;
struct Cpp(usize, Pull);
impl Read for Cpp {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        let n = unsafe { (self.1)(self.0, b.as_mut_ptr(), b.len()) };
        if n < 0 {
            Err(invalid())
        } else {
            Ok(n as usize)
        }
    }
}
type Source = Box<dyn Read + Send>;
struct Queue {
    rx: Receiver<io::Result<Vec<u8>>>,
    free: SyncSender<Vec<u8>>,
    worker: JoinHandle<()>,
    eof: bool,
}
enum Mode {
    Direct(Source),
    Prefetch(Queue),
}
fn make(path: &CStr, ctx: usize, cb: Pull, parallel: bool) -> io::Result<Mode> {
    let mut src: Source = if ctx != 0 {
        Box::new(Cpp(ctx, cb))
    } else {
        let file = BufReader::with_capacity(
            BLOCK,
            File::open(std::ffi::OsStr::from_bytes(path.to_bytes()))?,
        );
        Box::new(Decoder {
            gz: Some(GzDecoder::new(file)),
            start: 0,
            bytes: 0,
            bgzf: false,
        })
    };
    if !parallel {
        return Ok(Mode::Direct(src));
    }
    let (tx, rx) = sync_channel(4);
    let (free, spare) = sync_channel::<Vec<u8>>(6);
    let worker = thread::Builder::new()
        .name("pg-io".into())
        .spawn(move || loop {
            let mut b = spare
                .try_recv()
                .unwrap_or_else(|_| Vec::with_capacity(BLOCK));
            b.resize(BLOCK, 0);
            match src.read(&mut b) {
                Ok(n) => {
                    b.truncate(n);
                    if tx.send(Ok(b)).is_err() || n == 0 {
                        break;
                    }
                }
                Err(e) => {
                    let _ = tx.send(Err(e));
                    break;
                }
            }
        })?;
    Ok(Mode::Prefetch(Queue { rx, free, worker, eof: false }))
}
#[no_mangle]
pub unsafe extern "C" fn pg_open(
    name: *const c_char,
    ctx: usize,
    cb: Pull,
    parallel: bool,
) -> *mut std::ffi::c_void {
    match make(CStr::from_ptr(name), ctx, cb, parallel) {
        Ok(m) => Box::into_raw(Box::new(m)).cast(),
        Err(_) => std::ptr::null_mut(),
    }
}
#[no_mangle]
pub unsafe extern "C" fn pg_read(handle: *mut std::ffi::c_void, p: *mut u8) -> isize {
    let dst = std::slice::from_raw_parts_mut(p, BLOCK);
    match &mut *handle.cast::<Mode>() {
        Mode::Direct(r) => r.read(dst).map(|n| n as isize).unwrap_or(-1),
        Mode::Prefetch(q) if q.eof => 0,
        Mode::Prefetch(q) => match q.rx.recv() {
            Ok(Ok(b)) => {
                let n = b.len();
                // Only an explicit empty block indicates a clean end of input.
                if n == 0 {
                    q.eof = true;
                    return 0;
                }
                dst[..n].copy_from_slice(&b);
                let _ = q.free.try_send(b);
                n as isize
            }
            _ => -1,
        },
    }
}
#[no_mangle]
pub unsafe extern "C" fn pg_close(handle: *mut std::ffi::c_void) {
    if let Mode::Prefetch(q) = *Box::from_raw(handle.cast::<Mode>()) {
        drop(q.rx);
        drop(q.free);
        let _ = q.worker.join();
    }
}
