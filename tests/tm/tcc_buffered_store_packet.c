#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define TCC_LINES 8
#define STORE_ROUNDS 128

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell cells[TCC_LINES];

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

void
_start(void)
{
    uint64_t round;
    uint64_t line;
    uint64_t settle;

    /*
     * Exclude binary loading and process startup. In this window the program
     * performs exactly 8 * 128 = 1024 transactional stores to eight lines.
     */
    m5_reset_stats(0, 0);

    do {
        m5_tm_begin();
        for (round = 0; round < STORE_ROUNDS; ++round) {
            for (line = 0; line < TCC_LINES; ++line)
                cells[line].value = round * TCC_LINES + line + 1;
        }
    } while (!m5_tm_commit());

    /* Let the modeled broadcast reach every L1 before ending simulation. */
    for (settle = 0; settle < 10000; ++settle)
        __asm__ volatile("" ::: "memory");

    for (line = 0; line < TCC_LINES; ++line) {
        uint64_t expected =
            (STORE_ROUNDS - 1) * TCC_LINES + line + 1;
        if (cells[line].value != expected) {
            static const char fail[] =
                "FAIL: coalesced TCC commit published incorrect data\n";
            out(fail, sizeof(fail) - 1);
            finish(1);
        }
    }

    {
        static const char pass[] =
            "PASS: 1024 transactional stores coalesced into one 8-line commit\n";
        out(pass, sizeof(pass) - 1);
    }
    finish(0);
}
