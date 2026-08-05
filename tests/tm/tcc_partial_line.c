#include <stdint.h>
#include "m5op.h"

static long syscall3(long n, long a, long b, long c)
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

static void print(const char *s, uint64_t n) { syscall3(1, 1, (long)s, n); }
static void __attribute__((noreturn)) done(long c)
{
    syscall3(60, c, 0, 0);
    __builtin_unreachable();
}

struct Pair {
    volatile uint64_t keep;
    volatile uint64_t update;
} __attribute__((aligned(64)));

static struct Pair pair = {1, 2};

void _start(void)
{
    pair.keep = 7;
    m5_tm_begin();
    pair.update = 9;
    while (!m5_tm_commit()) {}
    if (pair.keep != 7 || pair.update != 9) {
        static const char e[] = "FAIL: partial-line commit lost existing bytes\n";
        print(e, sizeof(e) - 1);
        done(1);
    }
    {
        static const char p[] = "PASS: partial-line commit preserved existing bytes\n";
        print(p, sizeof(p) - 1);
    }
    done(0);
}
