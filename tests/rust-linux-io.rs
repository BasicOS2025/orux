// SPDX-License-Identifier: GPL-2.0-only
// A bounded no_std Rust Linux-ABI application probe, not a Rust std runtime.
#![no_std]
#![no_main]
use core::{arch::asm, panic::PanicInfo};

#[inline(always)]
unsafe fn sys(n: usize, a: usize, b: usize, c: usize, d: usize, e: usize, f: usize) -> isize {
    let r: isize;
    unsafe { asm!("syscall", inlateout("rax") n => r, in("rdi") a, in("rsi") b,
         in("rdx") c, in("r10") d, in("r8") e, in("r9") f,
         lateout("rcx") _, lateout("r11") _, options(nostack)); }
    r
}
fn call(n: usize, a: usize, b: usize, c: usize) -> isize {
    unsafe { sys(n,a,b,c,0,0,0) }
}
fn output(s: &[u8]) { let _=call(1,1,s.as_ptr() as usize,s.len()); }
fn exit(code: usize) -> ! { unsafe { sys(60,code,0,0,0,0,0); } loop { core::hint::spin_loop(); } }
#[panic_handler]
fn panic(_: &PanicInfo) -> ! { output(b"RUST_IO_PANIC\n");exit(2); }
fn fail(s: &[u8]) -> ! {output(s);exit(1);}
fn write_all(fd: usize, mut p: &[u8]) -> bool {
    while !p.is_empty() {
        let n=call(1,fd,p.as_ptr() as usize,p.len());
        if n<=0||n as usize>p.len(){return false} p=&p[n as usize..];
    } true
}
fn file_probe() {
    let path=b"/tmp/basicos-rust-io-probe.bin\0";
    let fd=unsafe{sys(257,(-100isize) as usize,path.as_ptr() as usize,0xc2,0o600,0,0)};
    if fd<0 {fail(b"RUST_IO_OPEN_FAIL\n")}
    let fd=fd as usize;
    let mut data=[0u8;4096];
    for (i,v) in data.iter_mut().enumerate(){*v=(i.wrapping_mul(17).wrapping_add(9)) as u8;}
    let mut read=[0u8;4096];
    if !write_all(fd,&data)||call(8,fd,0,0)!=0 {fail(b"RUST_IO_WRITE_SEEK_FAIL\n")}
    let mut used=0;
    while used<read.len(){
        let n=call(0,fd,read[used..].as_mut_ptr() as usize,read.len()-used);
        if n<=0||n as usize>read.len()-used {fail(b"RUST_IO_READ_FAIL\n")}
        used+=n as usize;
    }
    let mut st=[0u8;144];
    if call(5,fd,st.as_mut_ptr() as usize,0)!=0 {fail(b"RUST_IO_STAT_FAIL\n")}
    let mut sz=[0u8;8];sz.copy_from_slice(&st[48..56]);
    if u64::from_le_bytes(sz)!=4096||data!=read {fail(b"RUST_IO_CONTENT_FAIL\n")}
    if call(3,fd,0,0)!=0||unsafe{sys(263,(-100isize) as usize,path.as_ptr() as usize,0,0,0,0)}!=0 {
        fail(b"RUST_IO_CLOSE_UNLINK_FAIL\n")
    }
    output(b"RUST_LINUX_FILE_IO_OK\n");
}
fn time_probe() {
    let mut ts=[0u64;2];
    let mut random=[0u8;16];
    if call(228,1,ts.as_mut_ptr() as usize,0)!=0||ts[1]>=1_000_000_000 {fail(b"RUST_IO_CLOCK_FAIL\n")}
    if call(318,random.as_mut_ptr() as usize,random.len(),0)!=16||random.iter().all(|x|*x==0) {fail(b"RUST_IO_RNG_FAIL\n")}
    output(b"RUST_LINUX_TIME_RANDOM_OK\n");
}
fn http_probe() {
    let fd=call(41,2,1,0);
    if fd<0 {fail(b"RUST_IO_SOCKET_FAIL\n")}
    let fd=fd as usize;
    let addr=[2u8,0,0x99,0x11,10,0,2,2,0,0,0,0,0,0,0,0]; // 10.0.2.2:39185
    if call(42,fd,addr.as_ptr() as usize,addr.len())!=0 {fail(b"RUST_IO_CONNECT_FAIL\n")}
    let req=b"GET /payload.bin HTTP/1.1\r\nHost: 10.0.2.2:39185\r\nConnection: close\r\n\r\n";
    if !write_all(fd,req){fail(b"RUST_IO_HTTP_SEND_FAIL\n")}
    let mut chunk=[0u8;4096];let mut header=[0u8;1024];let mut h=0usize;let mut body=0usize;let mut in_body=false;
    loop {
        let n=call(0,fd,chunk.as_mut_ptr() as usize,chunk.len());
        if n==0{break} if n<0||n as usize>chunk.len(){fail(b"RUST_IO_HTTP_READ_FAIL\n")}
        for byte in &chunk[..n as usize]{
            if !in_body{
                if h>=header.len(){fail(b"RUST_IO_HTTP_HEADER_FAIL\n")}
                header[h]=*byte;h+=1;
                if h>=4&&&header[h-4..h]==b"\r\n\r\n"{
                    if !header[..h].starts_with(b"HTTP/1.1 200")||!header[..h].windows(21).any(|x|x==b"Content-Length: 65536"){
                        fail(b"RUST_IO_HTTP_STATUS_FAIL\n")
                    }
                    in_body=true;
                }
            }else{
                if body>=65536||*byte!=(body.wrapping_mul(17).wrapping_add(9)) as u8 {fail(b"RUST_IO_HTTP_CONTENT_FAIL\n")}
                body+=1;
            }
        }
        if body==65536{break}
    }
    if call(3,fd,0,0)!=0||body!=65536 {fail(b"RUST_IO_HTTP_LENGTH_FAIL\n")}
    output(b"RUST_LINUX_HTTP_65536_OK\n");
}
fn ms() -> u64 {
    let mut ts=[0u64;2];if call(228,1,ts.as_mut_ptr() as usize,0)!=0 {fail(b"RUST_IO_CLOCK_FAIL\n")}
    ts[0]*1000+ts[1]/1_000_000
}
fn socket_wait_probe(){
    let fd=call(41,2,1,0);
    if fd<0{fail(b"RUST_IO_WAIT_SOCKET_FAIL\n")} let fd=fd as usize;
    let mut byte=0u8;
    if call(0,fd,&mut byte as *mut u8 as usize,1)!=-107 {fail(b"RUST_IO_UNCONNECTED_FAIL\n")}
    let addr=[2u8,0,0x99,0x11,10,0,2,2,0,0,0,0,0,0,0,0];
    if call(42,fd,addr.as_ptr() as usize,addr.len())!=0 {fail(b"RUST_IO_WAIT_CONNECT_FAIL\n")}
    let tv=[0u64,100000u64]; let mut got=[0u64;2];let mut len=16u32;
    if unsafe{sys(54,fd,1,20,tv.as_ptr() as usize,16,0)}!=0||
       unsafe{sys(55,fd,1,20,got.as_mut_ptr() as usize,&mut len as *mut u32 as usize,0)}!=0||
       got!=tv||len!=16{fail(b"RUST_IO_TIMEOUT_OPTION_FAIL\n")}
    if !write_all(fd,b"GET /delay HTTP/1.1\r\nHost: 10.0.2.2:39185\r\nConnection: close\r\n\r\n"){
        fail(b"RUST_IO_WAIT_SEND_FAIL\n")
    }
    if unsafe{sys(45,fd,&mut byte as *mut u8 as usize,1,0x40,0,0)}!=-11 {fail(b"RUST_IO_DONTWAIT_FAIL\n")}
    let start=ms();
    if call(0,fd,&mut byte as *mut u8 as usize,1)!=-11||ms().saturating_sub(start)<80 {fail(b"RUST_IO_BLOCK_TIMEOUT_FAIL\n")}
    if call(72,fd,4,0x800)!=0 {fail(b"RUST_IO_NONBLOCK_SET_FAIL\n")}
    if call(0,fd,&mut byte as *mut u8 as usize,1)!=-11 {fail(b"RUST_IO_NONBLOCK_READ_FAIL\n")}
    if call(3,fd,0,0)!=0 {fail(b"RUST_IO_WAIT_CLOSE_FAIL\n")}
    output(b"RUST_LINUX_BLOCKING_TIMEOUT_NONBLOCK_OK\n");
}
#[unsafe(no_mangle)]
pub extern "C" fn _start() -> ! {
    file_probe();time_probe();http_probe();socket_wait_probe();output(b"RUST_LINUX_IO_ALL_OK\n");exit(0);
}
