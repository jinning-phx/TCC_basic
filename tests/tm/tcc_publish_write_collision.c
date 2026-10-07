#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)
#ifndef ITERATIONS
#define ITERATIONS 32
#endif
#ifndef STORE_DELAY
#define STORE_DELAY 1
#endif
#ifndef FINE_NOPS
#define FINE_NOPS 0
#endif

#define STRINGIFY_INNER(value) #value
#define STRINGIFY(value) STRINGIFY_INNER(value)

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell targets[ITERATIONS];
static struct Cell child_ready;
static struct Cell iteration_go;
static struct Cell child_armed;
static struct Cell child_done;
static struct Cell parent_verified;
static struct Cell parent_invalid;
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

static void
delay_store(void)
{
    for (volatile uint64_t delay = 0; delay < STORE_DELAY; ++delay) {
        __asm__ volatile("" ::: "memory");
    }
    __asm__ volatile(
        ".rept " STRINGIFY(FINE_NOPS) "\n"
        "nop\n"
        ".endr\n"
        ::: "memory");
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t invalid = 0;

    child_ready.value = 1;
    for (uint64_t iteration = 0; iteration < ITERATIONS; ++iteration) {
        const uint64_t phase = iteration + 1;
        const uint64_t child_value = UINT64_C(0xc000000000000000) + phase;

        while (iteration_go.value != phase) {
        }

        /* Prime V so the timed store emits Write rather than Read+Write. */
        if (targets[iteration].value != 0)
            ++invalid;
        child_armed.value = phase;
        delay_store();
        targets[iteration].value = child_value;
        child_done.value = phase;
    }

    while (!parent_verified.value) {
    }
    invalid += parent_invalid.value;
    if (invalid != 0) {
        static const char fail[] =
            "FAIL: write/publish race produced a non-serializable value\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    static const char pass[] =
        "PASS: delayed writes serialized with publish and release\n";
    out(pass, sizeof(pass) - 1);
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t invalid = 0;

    while (!child_ready.value) {
    }

    for (uint64_t iteration = 0; iteration < ITERATIONS; ++iteration) {
        const uint64_t phase = iteration + 1;
        const uint64_t child_value = UINT64_C(0xc000000000000000) + phase;
        uint64_t final_value;

        iteration_go.value = phase;
        while (child_armed.value != phase) {
        }

        m5_tm_begin();
        targets[iteration].value = phase;
        while (!m5_tm_commit()) {
        }

        while (child_done.value != phase) {
        }
        final_value = targets[iteration].value;
        if (final_value != phase && final_value != child_value)
            ++invalid;
    }

    parent_invalid.value = invalid;
    parent_verified.value = 1;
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
