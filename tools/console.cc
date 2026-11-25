// SPDX-License-Identifier: GPL-2.0-only
// A freestanding C++ program that uses the small Linux ABI provided by Orux.
namespace {
constexpr char message[] = "BasicOS: freestanding C++ console program\n";
}

extern "C" [[noreturn]] void _start() {
#ifdef __x86_64__
    asm volatile("syscall" : : "a"(1), "D"(1), "S"(message), "d"(sizeof(message)-1) : "rcx", "r11", "memory");
    asm volatile("syscall" : : "a"(60), "D"(0) : "rcx", "r11", "memory");
#else
    asm volatile("int $0x80" : : "a"(4), "b"(1), "c"(message), "d"(sizeof(message)-1) : "memory");
    asm volatile("int $0x80" : : "a"(1), "b"(0) : "memory");
#endif
    __builtin_unreachable();
}
