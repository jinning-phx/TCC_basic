#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell target;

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

void __attribute__((noreturn))
test_main(void)
{
    target.value = 0;
    m5_tm_begin();
    target.value = UINT64_C(0x1122334455667788);

    while (!m5_tm_commit()) {
        static const char fail[] =
            "FAIL: CPU executed beyond a waiting TCOMMIT boundary\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    if (target.value != UINT64_C(0x1122334455667788)) {
        static const char fail[] =
            "FAIL: blocking commit published an incorrect value\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    static const char pass[] =
        "PASS: TCOMMIT blocked until collect/publish/release completed\n";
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
