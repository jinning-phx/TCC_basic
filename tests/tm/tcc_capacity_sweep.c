#include <stdint.h>

#include "m5op.h"

#ifndef ENABLE_TM
#define ENABLE_TM 1
#endif

#ifndef ACCESS_MODE
#define ACCESS_MODE 0
#endif

#ifndef WORKING_LINES
#define WORKING_LINES 32
#endif

/*
 * WORKING_LINES counts payload lines only.  The m5 pseudo-instruction call
 * path also writes a live control-stack line before TCOMMIT, so validation
 * must use m_tm_max_write_set_lines rather than equating this macro with the
 * complete architectural transaction write set.
 */

#ifndef TRANSACTIONS
#define TRANSACTIONS 64
#endif

#if ACCESS_MODE != 0 && ACCESS_MODE != 1
#error "ACCESS_MODE must be 0 (read) or 1 (write)"
#endif

#if WORKING_LINES < 1
#error "WORKING_LINES must be positive"
#endif

#if TRANSACTIONS < 1
#error "TRANSACTIONS must be positive"
#endif

struct AlignedCounter {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct AlignedCounter counters[WORKING_LINES];

static long
syscall3(long number, long arg0, long arg1, long arg2)
{
    register long rax __asm__("rax") = number;
    register long rdi __asm__("rdi") = arg0;
    register long rsi __asm__("rsi") = arg1;
    register long rdx __asm__("rdx") = arg2;
    __asm__ volatile(
        "syscall"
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
    uint64_t checksum = 0;
    unsigned transaction;
    unsigned line;

    for (transaction = 0; transaction < TRANSACTIONS; ++transaction) {
        uint64_t transaction_sum = 0;
#if ENABLE_TM
        m5_tm_begin();
#endif
        for (line = 0; line < WORKING_LINES; ++line) {
#if ACCESS_MODE == 0
            transaction_sum += counters[line].value;
#else
            counters[line].value = counters[line].value + 1;
#endif
        }
#if ENABLE_TM
        while (!m5_tm_commit()) {
        }
#endif
        checksum += transaction_sum;
    }

#if ACCESS_MODE == 0
    if (checksum != 0) {
        static const char failure[] =
            "FAIL: read-capacity checksum changed\n";
        print(failure, sizeof(failure) - 1);
        finish(1);
    }
#else
    for (line = 0; line < WORKING_LINES; ++line) {
        if (counters[line].value != TRANSACTIONS) {
            static const char failure[] =
                "FAIL: write-capacity final value changed\n";
            print(failure, sizeof(failure) - 1);
            finish(2);
        }
    }
#endif

    {
        static const char success[] =
            "PASS: capacity sweep workload completed\n";
        print(success, sizeof(success) - 1);
    }
    finish(0);
}
