#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

static volatile uint64_t value = 1;

static long
syscall6(long n, long a, long b, long c, long d, long e, long f)
{
    register long rax __asm__("rax") = n;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    __asm__ volatile(
        "syscall"
        : "+a"(rax)
        : "D"(rdi), "S"(rsi), "d"(rdx),
          "r"(r10), "r"(r8), "r"(r9)
        : "rcx", "r11", "memory");
    return rax;
}

static void
out(const char *message, uint64_t length)
{
    syscall6(SYS_write, 1, (long)message, length, 0, 0, 0);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn))
test_main(void)
{
    register uint64_t attempts __asm__("r12") = 0;
    register uint64_t deadline __asm__("r13") = rpns() + 500;

    /*
     * Every restart must return to the instruction after begin, discard the
     * private write, and restore fixed registers.  The monotonic simulator
     * clock eventually passes deadline, allowing the final attempt to commit.
     */
    m5_tm_begin();
    ++attempts;
    value = 99;
    if (rpns() < deadline) {
        m5_tm_restart();
        {
            static const char fail[] =
                "FAIL: explicit restart returned without rollback\n";
            out(fail, sizeof(fail) - 1);
        }
        m5_fail(0, 1);
        finish(1);
    }

    while (!m5_tm_commit()) {
    }

    if (attempts != 1 || value != 99) {
        static const char fail[] =
            "FAIL: explicit restart did not restore PC/register state\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    {
        static const char pass[] =
            "PASS: explicit restart restored checkpoint and committed\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

__asm__(
    ".global _start\n"
    ".type _start,@function\n"
    "_start:\n"
    "sub $8,%rsp\n"
    "jmp test_main\n"
    ".size _start,.-_start\n");
