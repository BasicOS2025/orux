// SPDX-License-Identifier: GPL-2.0-only
#![no_std]
#![no_main]
use core::arch::asm;
#[link_section=".data"]
static mut MSG: [u8; 25] = *b"NATIVE_RUST_ELF_RING3_OK\n";
unsafe fn call(n:u64,a:u64,b:u64)->i64 {
    let mut result=n;
    asm!("syscall", inout("rax") result, in("rdi") a, in("rsi") b, lateout("rcx") _,lateout("r11") _,options(nostack));
    result as i64
}
unsafe fn exit(code:u64)->! {call(60,code,0);asm!("ud2",options(noreturn))}
#[no_mangle]
pub extern "C" fn _start()->! {
 unsafe {
    let data=0x40002040 as *mut u8;
    if call(4097,core::ptr::read_volatile(data) as u64,0)!=0 {exit(1)}
    core::ptr::write_volatile(data,0xa7);
    let p=core::ptr::addr_of!(MSG) as u64;
    if call(1,p,25)!=25||call(1,0x100000,1)!=-14||call(1,0x40002fff,2)!=-14 {exit(2)}
    exit(0)
 }
}
#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>)->! {unsafe{exit(3)}}
