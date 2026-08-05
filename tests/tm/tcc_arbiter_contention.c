#include <stdint.h>

#include "m5op.h"

#define TRANSACTIONS 32
#define WRITE_LINES 32

#ifndef COUNTER_INDEX
#define COUNTER_INDEX 0
#endif

struct AlignedCounter {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct AlignedCounter counters[4][WRITE_LINES];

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
    unsigned transaction;
    unsigned line;

    for (transaction = 0; transaction < TRANSACTIONS; ++transaction) {
        m5_tm_begin();
        for (line = 0; line < WRITE_LINES; ++line) {
            counters[COUNTER_INDEX][line].value =
                counters[COUNTER_INDEX][line].value + 1;
        }
        while (!m5_tm_commit()) {
        }
    }

    for (line = 0; line < WRITE_LINES; ++line) {
        if (counters[COUNTER_INDEX][line].value != TRANSACTIONS) {
            static const char fail[] =
                "FAIL: commit retries re-executed the transaction body\n";
            print(fail, sizeof(fail) - 1);
            finish(1);
        }
    }

    {
        static const char msg[] =
            "PASS: independent process completed 32 large contended commits\n";
        print(msg, sizeof(msg) - 1);
    }
    finish(0);
}
