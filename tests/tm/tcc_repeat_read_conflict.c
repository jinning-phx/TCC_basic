#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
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
    __asm__ volatile("syscall" : "+a"(rax) : "D"(rdi), "S"(rsi), "d"(rdx),
                     "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return rax;
}

static void out(const char *s, uint64_t n)
{ syscall6(SYS_write, 1, (long)s, n, 0, 0, 0); }

static void __attribute__((noreturn)) done(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn)) child_main(void)
{
    uint64_t first;
    uint64_t second;
    uint64_t resume_ns;

    m5_tm_begin();
    first = shared_value;
    resume_ns = rpns() + 2000;
    while (rpns() < resume_ns) {}
    second = shared_value;
    if (first != second) {
        static const char msg[] = "FAIL: one transaction observed mixed versions\n";
        out(msg, sizeof(msg) - 1);
        m5_fail(0, 20);
    }
    shared_value = second + 10;
    while (!m5_tm_commit()) {}

    if (first != 5 || second != 5 || shared_value != 15) {
        static const char msg[] = "FAIL: restarted transaction used wrong snapshot\n";
        out(msg, sizeof(msg) - 1);
        m5_fail(0, 21);
    }
    { static const char msg[] = "PASS: conflict restarted before a mixed-version reread\n";
      out(msg, sizeof(msg) - 1); }
    m5_exit(0);
    done(0);
}

void __attribute__((noreturn)) parent_main(void)
{
    uint64_t start_ns = rpns() + 100;
    while (rpns() < start_ns) {}
    m5_tm_begin();
    shared_value = 5;
    while (!m5_tm_commit()) {}
    while (1) {}
}

void __attribute__((noreturn)) clone_failed(void) { done(11); }

__asm__(
    ".global _start\n.type _start,@function\n_start:\n"
    "mov $56,%rax\nmov $0x10f00,%rdi\nlea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\nxor %r10d,%r10d\nxor %r8d,%r8d\nxor %r9d,%r9d\n"
    "syscall\ntest %rax,%rax\njs 1f\njz 2f\nsub $8,%rsp\njmp parent_main\n"
    "2: sub $8,%rsp\njmp child_main\n1: sub $8,%rsp\njmp clone_failed\n"
    ".size _start,.-_start\n");
