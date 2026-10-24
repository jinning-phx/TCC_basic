/*
 * B-20 (M-04b): write-buffer overflow.
 *
 * One transaction writes 256 distinct cache lines x 64 bytes = 16 KB, which
 * exceeds the default 8 KB write buffer.  The overflowing transaction must
 * hold the broadcast network and write through for the remainder; after
 * commit every byte must be correct.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#ifndef LINES
#define LINES 256
#endif
#define LINE_BYTES 64

static volatile uint8_t data[LINES * LINE_BYTES] __attribute__((aligned(64)));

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
    for (uint64_t i = 0; i < LINES; ++i) {
        for (uint64_t j = 0; j < LINE_BYTES; ++j)
            data[i * LINE_BYTES + j] = (uint8_t)(i + j);
    }
    while (!m5_tm_commit()) {
    }

    for (uint64_t i = 0; i < LINES; ++i) {
        for (uint64_t j = 0; j < LINE_BYTES; ++j) {
            if (data[i * LINE_BYTES + j] != (uint8_t)(i + j)) {
                static const char fail[] =
                    "FAIL: write-buffer overflow corrupted transaction data\n";
                out(fail, sizeof(fail) - 1);
                finish(1);
            }
        }
    }
    {
        static const char pass[] =
            "PASS: write-buffer overflow handled correctly\n";
        out(pass, sizeof(pass) - 1);
    }
    finish(0);
}
