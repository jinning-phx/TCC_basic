#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CLONE_PTHREAD_FLAGS 0x10f00
#define CHILD_STACK_BYTES (64 * 1024)
#ifndef ITERATIONS
#define ITERATIONS 128
#endif

#ifndef OBSERVER_SAMPLES
#define OBSERVER_SAMPLES 64
#endif

#ifndef READER_DELAY
#define READER_DELAY 64
#endif

#ifndef WRITER_DELAY
#define WRITER_DELAY 128
#endif

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell left_cell;
static struct Cell right_cell;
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

static void
out_u64(uint64_t value)
{
    char digits[24];
    uint64_t index = sizeof(digits);
    do {
        digits[--index] = '0' + value % 10;
        value /= 10;
    } while (value != 0);
    out(digits + index, sizeof(digits) - index);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t samples = 0;

    while (samples < OBSERVER_SAMPLES) {
        uint64_t left;
        uint64_t right;
        uint64_t delay;

        m5_tm_begin();
        left = left_cell.value;
        for (delay = 0; delay < READER_DELAY; ++delay)
            __asm__ volatile("" ::: "memory");
        right = right_cell.value;
        while (!m5_tm_commit()) {
        }

        if (left != right) {
            static const char fail[] =
                "FAIL: a successful read transaction observed a torn commit\n";
            out(fail, sizeof(fail) - 1);
            m5_fail(0, 1);
            finish(1);
        }
        ++samples;
    }

    while (left_cell.value != ITERATIONS ||
           right_cell.value != ITERATIONS) {
    }

    if (samples != OBSERVER_SAMPLES) {
        static const char fail[] =
            "FAIL: final state or observer sample count was invalid\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    {
        static const char prefix[] =
            "PASS: no torn snapshot across two cache lines; successful samples=";
        static const char newline[] = "\n";
        out(prefix, sizeof(prefix) - 1);
        out_u64(samples);
        out(newline, sizeof(newline) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t epoch;
    uint64_t start_time = rpns() + 100;
    while (rpns() < start_time) {
    }

    for (epoch = 1; epoch <= ITERATIONS; ++epoch) {
        uint64_t delay;
        m5_tm_begin();
        left_cell.value = epoch;
        for (delay = 0; delay < WRITER_DELAY; ++delay)
            __asm__ volatile("" ::: "memory");
        right_cell.value = epoch;
        while (!m5_tm_commit()) {
        }
    }

    while (1) {
    }
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(10);
}

void clone_split(void);
__asm__(
    ".global clone_split\n"
    ".type clone_split,@function\n"
    "clone_split:\n"
    "mov $56,%rax\n"
    "mov $0x10f00,%rdi\n"
    "lea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\n"
    "xor %r10d,%r10d\n"
    "xor %r8d,%r8d\n"
    "xor %r9d,%r9d\n"
    "syscall\n"
    "test %rax,%rax\n"
    "js clone_failed\n"
    "jz 1f\n"
    "jmp parent_main\n"
    "1: sub $8,%rsp\n"
    "jmp child_main\n"
    ".size clone_split,.-clone_split\n");

void
_start(void)
{
    clone_split();
}
