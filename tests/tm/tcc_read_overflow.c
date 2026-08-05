#include <stdint.h>
#include "m5op.h"

static volatile uint64_t lines[16] __attribute__((aligned(64))) = {1, 0, 0, 0, 0, 0, 0, 0, 2};

static long syscall3(long nr, long a0, long a1, long a2)
{
    register long rax __asm__("rax") = nr;
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    __asm__ volatile("syscall" : "+a"(rax) :
                     "D"(rdi), "S"(rsi), "d"(rdx) :
                     "rcx", "r11", "memory");
    return rax;
}

static void print(const char *message, uint64_t length)
{
    syscall3(1, 1, (long)message, length);
}

static void __attribute__((noreturn)) finish(long code)
{
    syscall3(60, code, 0, 0);
    __builtin_unreachable();
}

void _start(void)
{
    volatile uint64_t sum;
    m5_tm_begin();
    sum = lines[0] + lines[8];
    if (sum != 3) {
        static const char msg[] = "FAIL: speculative reads returned bad data\n";
        print(msg, sizeof(msg) - 1);
        finish(1);
    }
    while (!m5_tm_commit()) {}
    {
        static const char msg[] = "PASS: TCC read-set overflow spilled and committed\n";
        print(msg, sizeof(msg) - 1);
    }
    finish(0);
}
