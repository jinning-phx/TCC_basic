/*
 * B-09 (S-12): read-modify-write within one transaction.
 *
 * A transaction reads a shared value and writes it back.  Its own commit
 * bumps the line version; the commit-completion gating must not re-check
 * the pre-commit read version against that self-bump (which would trip the
 * S-12 invariant assertion).
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define TXNS 2000

static volatile uint64_t counter;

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
    for (uint64_t i = 0; i < TXNS; ++i) {
        uint64_t value;
        m5_tm_begin();
        value = counter;
        for (volatile unsigned k = 0; k < 16; ++k) {
        }
        counter = value + 1;
        while (!m5_tm_commit()) {
        }
    }

    if (counter != TXNS) {
        static const char fail[] =
            "FAIL: read-modify-write transaction lost an update\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: read-modify-write transactions committed correctly\n";
        out(pass, sizeof(pass) - 1);
    }
    finish(0);
}
