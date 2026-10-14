#include <stdint.h>

#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CHILD_STACK_BYTES (64 * 1024)

struct Cell {
    volatile uint64_t value;
    uint8_t pad[56];
} __attribute__((aligned(64)));

static struct Cell input = {1, {0}};
static struct Cell output = {0, {0}};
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

void __attribute__((noreturn))
child_main(void)
{
    uint64_t seen;
    uint64_t delay;

    m5_tm_begin();
    seen = input.value;
    if (seen < 5) {
        delay = rpns() + 5000;
        while (rpns() < delay) {
        }
    }
    output.value = seen + 100;
    while (!m5_tm_commit()) {
    }

    if (seen != 5 || output.value != 105) {
        static const char fail[] =
            "FAIL: transaction committed across a nontransactional RAW write\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    {
        static const char pass[] =
            "PASS: nontransactional writer forced stale transaction retry\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t start = rpns() + 200;

    while (rpns() < start) {
    }
    /* Deliberately outside a transaction. */
    input.value = 5;
    while (1) {
    }
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(11);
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
