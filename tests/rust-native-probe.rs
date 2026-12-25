// SPDX-License-Identifier: GPL-2.0-only
#![no_std]
#![no_main]
use core::{arch::asm, panic::PanicInfo, hint::black_box};
fn syscall(n: usize,a: usize,b: usize,c: usize)->isize{
    let r:isize;
    unsafe {asm!("syscall",inlateout("rax") n=>r,in("rdi") a,in("rsi") b,in("rdx") c,
        lateout("rcx") _,lateout("r11") _,options(nostack));}
    r
}
fn exit(code:usize)->!{syscall(60,code,0,0);loop{core::hint::spin_loop();}}
#[panic_handler] fn panic(_: &PanicInfo)->!{exit(2)}
#[unsafe(no_mangle)]
pub extern "C" fn _start()->!{
    let mut state=black_box(0x13579bdfu32);
    let mut hash=black_box(0u32);
    for i in 0..500000u32{
        state=state.wrapping_mul(1664525).wrapping_add(1013904223);
        hash=hash.rotate_left(3)^state.wrapping_add(i);
    }
    if black_box(hash)!=0xf78fa915{exit(1)}
    let s=b"BASICOS_NATIVE_RUST_CHECKSUM_OK\n";
    if syscall(1,1,s.as_ptr() as usize,s.len())!=s.len() as isize{exit(3)}
    exit(0)
}
