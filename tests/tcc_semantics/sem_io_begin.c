/*
 * B-15a (S-15a): request commit permission before reading input.
 *
 * The transaction calls m5_tm_io_begin() (pseudo-overflow: acquire and hold
 * commit permission) before reading the input value, then commits.  After
 * permission is obtained the transaction must not roll back.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

static volatile uint64_t input = 41;
static volatile uint64_t output;

static long
syscall3(long nr, long a0, long a1, long a2)
{
    register long rax __asm__("rax") = nr;
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    __asm__ volatile("syscall"
                     : "+a"(rax)
                     : "D"(rdi), "S"(rsi), "d"(rdx)
                     : "rcx", "r11", "memory");
    return rax;
}

static void
out(const char *message, uint64_t length)
{
    syscall3(SYS_write, 1, (long)message, length);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall3(SYS_exit, code, 0, 0);
    __builtin_unreachable();
}

void
_start(void)
{
    m5_tm_begin();
    while (!m5_tm_io_begin()) {
    }
    const uint64_t value = input;  // input read after commit permission
    output = value + 1;
    while (!m5_tm_commit()) {
    }

    if (output != 42) {
        static const char fail[] =
            "FAIL: I/O transaction produced a wrong result\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: I/O permission acquired before input and commit succeeded\n";
        out(pass, sizeof(pass) - 1);
    }
    finish(0);
}
