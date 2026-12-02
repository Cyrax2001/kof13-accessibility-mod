#include <windows.h>
#include <stdint.h>

// Minimal runtime symbols so we can link cleanly with -nostdlib + msvcrt.dll on x86
extern "C" {

int _fltused = 0;

// __chkstk helper for stack frames > 4KB on x86 MSVC ABI
__attribute__((naked)) void _chkstk() {
    __asm__ volatile(
        "push %ecx\n"
        "lea 8(%esp), %ecx\n"
        "cmp $0x1000, %eax\n"
        "jb 2f\n"
        "1:\n"
        "sub $0x1000, %ecx\n"
        "orl $0, (%ecx)\n"
        "sub $0x1000, %eax\n"
        "cmp $0x1000, %eax\n"
        "jae 1b\n"
        "2:\n"
        "sub %eax, %ecx\n"
        "orl $0, (%ecx)\n"
        "mov %esp, %eax\n"
        "mov %ecx, %esp\n"
        "mov (%eax), %ecx\n"
        "mov 4(%eax), %eax\n"
        "jmp *%eax\n"
    );
}

} // extern "C"
