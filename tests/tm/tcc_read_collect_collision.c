#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)
#ifndef ITERATIONS
#define ITERATIONS 32
#endif
#ifndef ODD_READ_DELAY
#define ODD_READ_DELAY 4
#endif
struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell targets[ITERATIONS];
static struct Cell child_ready;
static struct Cell iteration_go;
static struct Cell read_started;
static struct Cell read_done;
#ifdef VERIFY_POST_COMMIT
static struct Cell commit_done;
#endif
static uint8_t child_stack[CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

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

void __attribute__((noreturn))
child_main(void)
{
    uint64_t invalid = 0;

    child_ready.value = 1;
    for (uint64_t iteration = 0; iteration < ITERATIONS; ++iteration) {
        const uint64_t phase = iteration + 1;
        uint64_t snapshot;
        while (iteration_go.value != phase) {
        }
        /*
         * The marker is deliberately not consumed by the parent.  Its
         * independent compatibility write gives the cold read and collect
         * two reproducible network arrival orders without adding a barrier.
         */
        read_started.value = phase;
        if (iteration & 1) {
            for (volatile uint64_t delay = 0;
                 delay < ODD_READ_DELAY; ++delay) {
                __asm__ volatile("" ::: "memory");
            }
        }
        snapshot = targets[iteration].value;
        if (snapshot != 0 && snapshot != phase)
            ++invalid;

#ifdef VERIFY_POST_COMMIT
        /* A completed remote commit must not leave a stale refill in V. */
        while (commit_done.value != phase) {
        }
        snapshot = targets[iteration].value;
        if (snapshot != phase)
            ++invalid;
#endif
        read_done.value = phase;
    }

    if (invalid != 0) {
        static const char fail[] =
            "FAIL: cold read observed a non-serializable value\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    static const char pass[] =
        "PASS: cold reads serialized with commit-data collection\n";
    out(pass, sizeof(pass) - 1);
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    while (!child_ready.value) {
    }

    for (uint64_t iteration = 0; iteration < ITERATIONS; ++iteration) {
        const uint64_t phase = iteration + 1;
        iteration_go.value = phase;

        m5_tm_begin();
        targets[iteration].value = phase;
        while (!m5_tm_commit()) {
        }
#ifdef VERIFY_POST_COMMIT
        commit_done.value = phase;
#endif

        while (read_done.value != phase) {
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
    "js clone_failed\n"
    "jz 1f\n"
    "sub $8,%rsp\n"
    "jmp parent_main\n"
    "1: sub $8,%rsp\n"
    "jmp child_main\n"
    ".size _start,.-_start\n");
