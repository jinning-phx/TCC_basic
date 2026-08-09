#include <stdint.h>
#include "m5op.h"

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

static void print(const char *s, uint64_t n) { syscall3(1, 1, (long)s, n); }
static void __attribute__((noreturn)) done(long c)
{
    syscall3(60, c, 0, 0);
    __builtin_unreachable();
}

struct Line {
    volatile uint64_t value[8];
} __attribute__((aligned(64)));

static struct Line line;

void
_start(void)
{
    uint64_t i;

    /* Make the complete line dirty outside a transaction first. */
    for (i = 0; i < 8; ++i)
        line.value[i] = 100 + i;

    /* Repeatedly update only one word per transaction. */
    for (i = 0; i < 32; ++i) {
        uint64_t index = i & 7;
        m5_tm_begin();
        line.value[index] = line.value[index] + 1;
        while (!m5_tm_commit()) {}
    }

    for (i = 0; i < 8; ++i) {
        if (line.value[i] != 104 + i) {
            static const char e[] =
                "FAIL: successive partial-line commits lost data\n";
            print(e, sizeof(e) - 1);
            done(1);
        }
    }

    {
        static const char p[] =
            "PASS: successive partial-line commits preserved data\n";
        print(p, sizeof(p) - 1);
    }
    done(0);
}
