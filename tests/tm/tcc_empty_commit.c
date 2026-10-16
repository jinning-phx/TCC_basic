#include <stdint.h>

#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

static volatile uint64_t value;

static long
syscall3(long n, long a, long b, long c)
{
    register long rax __asm__("rax") = n;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    __asm__ volatile("syscall" : "+a"(rax) :
                     "D"(rdi), "S"(rsi), "d"(rdx) :
                     "rcx", "r11", "memory");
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

static void __attribute__((noreturn))
fail(const char *message, uint64_t length, uint64_t code)
{
    out(message, length);
    m5_fail(0, code);
    finish(code);
}

void __attribute__((noreturn))
test_main(void)
{
    value = 0;

    m5_tm_begin();
    if (!m5_tm_commit()) {
        static const char message[] =
            "FAIL: empty transaction did not commit at its boundary\n";
        fail(message, sizeof(message) - 1, 1);
    }
    if (value != 0) {
        static const char message[] =
            "FAIL: empty transaction changed memory\n";
        fail(message, sizeof(message) - 1, 2);
    }

    m5_tm_begin();
    value = UINT64_C(0x1122334455667788);
    if (!m5_tm_commit()) {
        static const char message[] =
            "FAIL: nonempty transaction after empty commit did not finish\n";
        fail(message, sizeof(message) - 1, 3);
    }
    if (value != UINT64_C(0x1122334455667788)) {
        static const char message[] =
            "FAIL: packet state leaked across empty commit\n";
        fail(message, sizeof(message) - 1, 4);
    }

    static const char pass[] =
        "PASS: empty and following nonempty commits completed correctly\n";
    out(pass, sizeof(pass) - 1);
    m5_exit(0);
    finish(0);
}

__asm__(
    ".global _start\n"
    ".type _start,@function\n"
    "_start:\n"
    "and $-16,%rsp\n"
    "call test_main\n"
    ".size _start,.-_start\n");
