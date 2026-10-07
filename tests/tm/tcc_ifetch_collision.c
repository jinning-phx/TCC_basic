#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_mmap 9
#define SYS_exit 60
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 0x20
#define CHILD_STACK_BYTES (64 * 1024)
#define CODE_BYTES 4096
#ifndef ITERATIONS
#define ITERATIONS 48
#endif
#ifndef WRITER_DELAY
#define WRITER_DELAY 24
#endif
#ifndef CHILD_DELAY_STEP
#define CHILD_DELAY_STEP 2
#endif

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static uint8_t *code_region;
static struct Cell child_ready;
static struct Cell iteration_go;
static struct Cell child_done;
static struct Cell parent_done;
static struct Cell invalid_values;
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
    syscall3(SYS_write, 1, (long)message, length);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall3(SYS_exit, code, 0, 0);
    __builtin_unreachable();
}

void
setup_code(void)
{
    long mapping = syscall6(SYS_mmap, 0, CODE_BYTES,
                            PROT_READ | PROT_WRITE | PROT_EXEC,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping < 0)
        finish(11);
    code_region = (uint8_t *)mapping;

    for (uint64_t iteration = 0; iteration < ITERATIONS; ++iteration) {
        uint8_t *target = code_region + iteration * 64;
        uint32_t value = UINT32_C(0x12340000) + (uint32_t)iteration;
        for (uint64_t byte = 0; byte < 64; ++byte)
            target[byte] = 0x90;
        target[0] = 0xb8; /* mov imm32, %eax */
        target[1] = (uint8_t)value;
        target[2] = (uint8_t)(value >> 8);
        target[3] = (uint8_t)(value >> 16);
        target[4] = (uint8_t)(value >> 24);
        target[5] = 0xc3; /* ret */
    }
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t invalid = 0;

    child_ready.value = 1;
    for (uint64_t iteration = 0; iteration < ITERATIONS; ++iteration) {
        typedef uint32_t (*target_fn)(void);
        const uint64_t phase = iteration + 1;
        target_fn target = (target_fn)(code_region + iteration * 64);
        uint32_t value;

        while (iteration_go.value != phase) {
        }
#ifdef TCC_COMMIT_WRITER
        for (volatile uint64_t delay = 0;
             delay < iteration * CHILD_DELAY_STEP; ++delay) {
            __asm__ volatile("" ::: "memory");
        }
#endif
        value = target();
        if (value != UINT32_C(0x12340000) + (uint32_t)iteration)
            ++invalid;
        child_done.value = phase;
    }

    while (!parent_done.value) {
    }
    invalid += invalid_values.value;
    if (invalid != 0) {
        static const char fail[] =
            "FAIL: instruction/write race changed target execution\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    static const char pass[] =
#ifdef TCC_COMMIT_WRITER
        "PASS: instruction misses serialized with remote transaction commits\n";
#else
        "PASS: instruction misses serialized with remote writes\n";
#endif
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
        volatile uint8_t *padding = code_region + iteration * 64 + 32;

        /* Retain the target in this core's D-cache before the racing store. */
        if (*padding != 0x90)
            ++invalid;
        iteration_go.value = phase;
#ifdef TCC_COMMIT_WRITER
        m5_tm_begin();
        *padding = 0x90;
        while (!m5_tm_commit()) {
        }
#else
        for (volatile uint64_t delay = 0; delay < WRITER_DELAY; ++delay)
            __asm__ volatile("" ::: "memory");
        *padding = 0x90;
#endif
        while (child_done.value != phase) {
        }
    }

    invalid_values.value = invalid;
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
    "call setup_code\n"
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
