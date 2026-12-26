#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CHILD_STACK_BYTES (64 * 1024)
#ifndef ITERATIONS
#define ITERATIONS 32
#endif
#ifndef ACCESS_MODE
#define ACCESS_MODE 1
#endif
#ifndef COMMIT_LINES
#define COMMIT_LINES 4
#endif

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell targets[COMMIT_LINES];
static struct Cell child_ready;
static struct Cell parent_done;
static struct Cell child_operations;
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
    __asm__ volatile("syscall" : "+a"(rax) :
                     "D"(rdi), "S"(rsi), "d"(rdx),
                     "r"(r10), "r"(r8), "r"(r9) :
                     "rcx", "r11", "memory");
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

void __attribute__((noreturn))
child_main(void)
{
    uint64_t operations = 0;
    uint64_t value = 1;

    child_ready.value = 1;
    while (!parent_done.value) {
#if ACCESS_MODE == 0
        volatile uint64_t snapshot = targets[0].value;
        (void)snapshot;
        ++operations;
#else
        targets[0].value = value++;
        operations += targets[0].value != 0;
#endif
    }
    child_operations.value = operations;

    if (!operations) {
        static const char fail[] = "FAIL: compatibility core made no progress\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    static const char pass[] =
        "PASS: compatibility accesses overlapped phased commits\n";
    out(pass, sizeof(pass) - 1);
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    while (!child_ready.value) {
    }

    for (uint64_t iteration = 1; iteration <= ITERATIONS; ++iteration) {
        m5_tm_begin();
        for (uint64_t line = 0; line < COMMIT_LINES; ++line) {
            targets[line].value =
                UINT64_C(0x100000000) + (line << 32) + iteration;
        }
        while (!m5_tm_commit()) {
        }
    }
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
    "js clone_failed\n"
    "jz 1f\n"
    "sub $8,%rsp\n"
    "jmp parent_main\n"
    "1: sub $8,%rsp\n"
    "jmp child_main\n"
    ".size _start,.-_start\n");
