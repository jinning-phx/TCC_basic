#include <stdint.h>

#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CLONE_PTHREAD_FLAGS 0x10f00
#define CHILD_STACK_BYTES (64 * 1024)

static volatile uint64_t shared_value __attribute__((aligned(64))) = 1;
static uint8_t child_stack[CHILD_STACK_BYTES] __attribute__((aligned(16)));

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
        : "D"(rdi), "S"(rsi), "d"(rdx), "r"(r10), "r"(r8), "r"(r9)
        : "rcx", "r11", "memory");
    return rax;
}

static void
out(const char *message, uint64_t length)
{
    syscall6(SYS_write, 1, (long)message, length, 0, 0, 0);
}

static void __attribute__((noreturn))
done(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t seen;
    uint64_t start_ns = rpns() + 100;

    while (rpns() < start_ns) {
    }
    m5_tm_begin_ordered(31, 1);
    seen = shared_value;
    while (!m5_tm_commit()) {
    }
    if (seen != 5 || shared_value != 5) {
        static const char fail[] =
            "FAIL: commit-ready reader did not restart after phase-0 write\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 22);
    }
    {
        static const char pass[] =
            "PASS: earlier commit-ready reader was bounded then restarted\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    done(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t commit_ns;

    m5_tm_begin_ordered(31, 0);
    commit_ns = rpns() + 2000;
    while (rpns() < commit_ns) {
    }
    shared_value = 5;
    while (!m5_tm_commit()) {
    }
    while (1) {
    }
}

void __attribute__((noreturn))
clone_failed(void)
{
    done(11);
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
