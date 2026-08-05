#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CLONE_PTHREAD_FLAGS 0x10f00
#define CHILD_STACK_BYTES (64 * 1024)

struct Pair {
    volatile uint64_t first;
    volatile uint64_t second;
} __attribute__((aligned(64)));

static struct Pair pair = {1, 2};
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
    uint64_t before_first;
    uint64_t before_second;
    uint64_t after_first;
    uint64_t after_second;
    uint64_t check_time = rpns() + 2000;

    {
        static const char stage[] = "stage: observer scheduled pre-commit read\n";
        out(stage, sizeof(stage) - 1);
    }
    while (rpns() < check_time) {
    }

    before_first = pair.first;
    before_second = pair.second;
    if (before_first != 1 || before_second != 2) {
        static const char fail[] =
            "FAIL: another CPU observed speculative writes before commit\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    {
        static const char stage[] = "stage: observer saw old values\n";
        out(stage, sizeof(stage) - 1);
    }
    check_time = rpns() + 8000;
    while (rpns() < check_time) {
    }

    after_first = pair.first;
    after_second = pair.second;
    if (after_first != 101 || after_second != 202) {
        static const char fail[] =
            "FAIL: committed writes were not globally visible\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    {
        static const char pass[] =
            "PASS: speculative writes hidden before commit and visible after commit\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t commit_time = rpns() + 5000;
    while (rpns() < commit_time - 4900) {
    }

    m5_tm_begin();
    pair.first = 101;
    pair.second = 202;
    {
        static const char stage[] = "stage: writer buffered new values\n";
        out(stage, sizeof(stage) - 1);
    }

    while (rpns() < commit_time) {
    }

    while (!m5_tm_commit()) {
    }
    {
        static const char stage[] = "stage: writer committed\n";
        out(stage, sizeof(stage) - 1);
    }
    while (1) {
    }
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
