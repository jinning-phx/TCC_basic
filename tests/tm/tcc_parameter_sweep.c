#include <stdint.h>

#include "m5op.h"

#ifndef ENABLE_TM
#define ENABLE_TM 1
#endif

#ifndef PROCESS_SLOT
#define PROCESS_SLOT 0
#endif

#ifndef TRANSACTIONS
#define TRANSACTIONS 128
#endif

#ifndef WRITE_LINES
#define WRITE_LINES 8
#endif

#if WRITE_LINES < 1
#error "WRITE_LINES must be positive"
#endif

struct AlignedCounter {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct AlignedCounter counters[WRITE_LINES];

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

static void
print_u64(uint64_t value)
{
    char digits[24];
    uint64_t index = sizeof(digits);

    do {
        digits[--index] = '0' + value % 10;
        value /= 10;
    } while (value != 0);
    print(digits + index, sizeof(digits) - index);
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
#if ENABLE_TM
        m5_tm_begin();
#endif
        for (line = 0; line < WRITE_LINES; ++line)
            counters[line].value = counters[line].value + 1;
#if ENABLE_TM
        while (!m5_tm_commit()) {
        }
#endif
    }

    for (line = 0; line < WRITE_LINES; ++line) {
        if (counters[line].value != TRANSACTIONS) {
            static const char failure[] =
                "FAIL: parameter sweep final value actual=";
            static const char expected[] = " expected=";
            static const char newline[] = "\n";
            print(failure, sizeof(failure) - 1);
            print_u64(counters[line].value);
            print(expected, sizeof(expected) - 1);
            print_u64(TRANSACTIONS);
            print(newline, sizeof(newline) - 1);
            finish(1);
        }
    }

    {
        static const char success[] =
            "PASS: parameterized transaction workload completed\n";
        print(success, sizeof(success) - 1);
    }
    finish(0);
}
