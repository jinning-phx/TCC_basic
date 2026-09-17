#include <stdint.h>
#include "m5op.h"

#define BINS 1024
#define KEYS 32768
#define GRAIN 32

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

static uint32_t keys[KEYS] __attribute__((aligned(4096)));
static uint64_t bins[BINS] __attribute__((aligned(4096)));

void _start(void)
{
    uint64_t i, start, sum = 0;

    for (i = 0; i < KEYS; ++i)
        keys[i] = (uint32_t)((i * 73 + i / 11) & (BINS - 1));
    for (i = 0; i < BINS; ++i)
        bins[i] = 0;

    for (start = 0; start < KEYS; start += GRAIN) {
        m5_tm_begin();
        for (i = start; i < start + GRAIN; ++i)
            bins[keys[i]]++;
        while (!m5_tm_commit()) {}
    }

    for (i = 0; i < BINS; ++i)
        sum += bins[i];

    if (sum != KEYS) {
        static const char e[] = "FAIL: chunked histogram lost updates\n";
        print(e, sizeof(e) - 1);
        done(1);
    }
    {
        static const char p[] = "PASS: chunked histogram preserved updates\n";
        print(p, sizeof(p) - 1);
    }
    done(0);
}
