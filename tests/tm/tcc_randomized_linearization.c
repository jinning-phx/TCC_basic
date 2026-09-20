#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CHILD_STACK_BYTES (64 * 1024)
#ifndef ITERATIONS
#define ITERATIONS 128
#endif
#ifndef RANDOM_SEED
#define RANDOM_SEED 1
#endif
#define CELL_COUNT 8

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell cells[CELL_COUNT];
static struct Cell parent_ready;
static struct Cell child_ready;
static struct Cell parent_done;
static uint8_t child_stack[CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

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

static uint64_t
next_random(uint64_t value)
{
    value ^= value << 13;
    value ^= value >> 7;
    value ^= value << 17;
    return value;
}

static void
run_transactions(uint64_t seed)
{
    uint64_t iteration;

    for (iteration = 0; iteration < ITERATIONS; ++iteration) {
        uint64_t first;
        uint64_t second;
        uint64_t first_value;
        uint64_t second_value;
        uint64_t delay;

        seed = next_random(seed);
        first = seed & (CELL_COUNT - 1);
        seed = next_random(seed);
        second = seed & (CELL_COUNT - 1);
        if (second == first)
            second = (second + 1) & (CELL_COUNT - 1);

        /*
         * Choices are made before BEGIN.  A conflict restart therefore retries
         * exactly the same logical transaction.
         */
        m5_tm_begin();
        first_value = cells[first].value;
        second_value = cells[second].value;
        for (delay = 0; delay < ((seed >> 8) & 63); ++delay)
            __asm__ volatile("" ::: "memory");
        cells[first].value = first_value + 1;
        cells[second].value = second_value + 1;
        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t total = 0;
    uint64_t index;
    const uint64_t expected = UINT64_C(4) * ITERATIONS;

    child_ready.value = 1;
    while (!parent_ready.value) {
    }

    run_transactions(((uint64_t)RANDOM_SEED) ^ UINT64_C(0xd1b54a32d192ed03));
    while (!parent_done.value) {
    }

    for (index = 0; index < CELL_COUNT; ++index)
        total += cells[index].value;

    if (total != expected) {
        static const char fail[] =
            "FAIL: randomized transactions lost or duplicated updates\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    {
        static const char pass[] =
            "PASS: randomized transactions preserved serial final state\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    parent_ready.value = 1;
    while (!child_ready.value) {
    }

    run_transactions(((uint64_t)RANDOM_SEED) ^ UINT64_C(0x9e3779b97f4a7c15));
    parent_done.value = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(10);
}

__asm__(
    ".global _start\n"
    ".type _start,@function\n"
    "_start:\n"
    "mov $56,%rax\n"
    "mov $0x10f00,%rdi\n"
    "lea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\n"
    "xor %r10d,%r10d\n"
    "xor %r8d,%r8d\n"
    "xor %r9d,%r9d\n"
    "syscall\n"
    "test %rax,%rax\n"
    "js 1f\n"
    "jz 2f\n"
    "sub $8,%rsp\n"
    "jmp parent_main\n"
    "2: sub $8,%rsp\n"
    "jmp child_main\n"
    "1: sub $8,%rsp\n"
    "jmp clone_failed\n"
    ".size _start,.-_start\n");
