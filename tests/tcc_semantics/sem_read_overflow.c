/*
 * B-19 (M-04a): read-set overflow.
 *
 * A single transaction reads 512 distinct cache lines.  The primary read
 * set holds 192 lines and the victim buffer another 192; beyond that the
 * transaction must fall back to "stall and hold commit permission", after
 * which read tracking is no longer required.  The computed sum must still
 * be exact.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#ifndef LINES
#define LINES 512
#endif

static volatile uint64_t values[LINES * 8] __attribute__((aligned(64)));
static volatile uint64_t total;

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
    for (uint64_t i = 0; i < LINES; ++i)
        values[i * 8] = i + 1;

    m5_tm_begin();
    uint64_t sum = 0;
    for (uint64_t i = 0; i < LINES; ++i)
        sum += values[i * 8];
    total = sum;
    while (!m5_tm_commit()) {
    }

    if (total != (LINES * (LINES + 1)) / 2) {
        static const char fail[] =
            "FAIL: read-set overflow corrupted the transaction\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: read-set overflow handled correctly\n";
        out(pass, sizeof(pass) - 1);
    }
    finish(0);
}
