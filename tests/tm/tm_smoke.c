#include <stdint.h>
#include "m5op.h"

static volatile uint64_t value = 1;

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
print(const char *message, uint64_t length)
{
    syscall3(1, 1, (long)message, length);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall3(60, code, 0, 0);
    __builtin_unreachable();
}

void
_start(void)
{
    m5_tm_begin();
    value = 42;
    if (value != 42) {
        static const char msg[] =
            "FAIL: transaction did not read its own write\n";
        print(msg, sizeof(msg) - 1);
        finish(1);
    }
    m5_tm_abort();
    if (value != 1) {
        static const char msg[] =
            "FAIL: explicit abort exposed a speculative write\n";
        print(msg, sizeof(msg) - 1);
        finish(2);
    }

    do {
        m5_tm_begin();
        value = 7;
        if (value != 7) {
            static const char msg[] =
                "FAIL: buffered value changed before commit\n";
            print(msg, sizeof(msg) - 1);
            finish(3);
        }
    } while (!m5_tm_commit());

    if (value != 7) {
        static const char msg[] =
            "FAIL: committed value is not globally visible\n";
        print(msg, sizeof(msg) - 1);
        finish(4);
    }

    {
        static const char msg[] =
            "PASS: TM buffering, abort, read-own-write and commit\n";
        print(msg, sizeof(msg) - 1);
    }
    finish(0);
}
