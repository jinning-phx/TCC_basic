#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CELL_COUNT 8

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell cells[CELL_COUNT];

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

static void __attribute__((noreturn))
fail(const char *message, uint64_t length, uint64_t code)
{
    out(message, length);
    m5_fail(0, code);
    finish(code);
}

void
_start(void)
{
    uint64_t i;

    for (i = 0; i < CELL_COUNT; ++i)
        cells[i].value = 100 + i;

    m5_tm_begin();
    for (i = 0; i < CELL_COUNT; ++i)
        cells[i].value = 1000 + i;
    for (i = 0; i < CELL_COUNT; ++i) {
        if (cells[i].value != 1000 + i) {
            static const char msg[] =
                "FAIL: overflowed transaction lost read-own-write data\n";
            fail(msg, sizeof(msg) - 1, 1);
        }
    }
    m5_tm_abort();

    for (i = 0; i < CELL_COUNT; ++i) {
        if (cells[i].value != 100 + i) {
            static const char msg[] =
                "FAIL: abort did not restore overflow write-through data\n";
            fail(msg, sizeof(msg) - 1, 2);
        }
    }

    m5_tm_begin();
    for (i = 0; i < CELL_COUNT; ++i)
        cells[i].value = 2000 + i;
    while (!m5_tm_commit()) {
    }

    for (i = 0; i < CELL_COUNT; ++i) {
        if (cells[i].value != 2000 + i) {
            static const char msg[] =
                "FAIL: committed overflow write-through data is incorrect\n";
            fail(msg, sizeof(msg) - 1, 3);
        }
    }

    {
        static const char msg[] =
            "PASS: bounded TCC buffer, overflow write-through, undo rollback, and commit\n";
        out(msg, sizeof(msg) - 1);
    }
    finish(0);
}
