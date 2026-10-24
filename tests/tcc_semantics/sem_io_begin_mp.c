/*
 * B-15b (S-15a/S-12): two-core I/O no-rollback.
 *
 * Core 0 acquires I/O permission (holds the commit token), reads the input
 * value and keeps the transaction open.  Core 1 tries to commit a write to
 * the same input; it must wait for core 0, whose read must not be rolled
 * back.  Final: io_result == old input, input == new value.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)

struct Shared {
    volatile uint64_t start;
    volatile uint64_t input;
    volatile uint64_t io_result;
    volatile uint64_t child_done;
} __attribute__((aligned(64)));

static struct Shared shared = {0, 7, 0, 0};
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

static void
delay(uint64_t cycles)
{
    const uint64_t until = rpns() + cycles;
    while (rpns() < until) {
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    delay(5000);
    m5_tm_begin();
    shared.input = 42;
    while (!m5_tm_commit()) {
    }
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;
    m5_tm_begin();
    while (!m5_tm_io_begin()) {
    }
    const uint64_t value = shared.input;
    delay(20000);  // keep the permission while the other core wants to commit
    shared.io_result = value;
    while (!m5_tm_commit()) {
    }
    while (!shared.child_done) {
    }
    if (shared.io_result != 7 || shared.input != 42) {
        static const char fail[] =
            "FAIL: I/O transaction rolled back or ordering wrong\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: I/O transaction did not roll back; other core waited\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(22);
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
