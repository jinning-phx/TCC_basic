/*
 * B-07 (S-10/S-11): ordered sequence/phase commit ordering.
 *
 * One sequence, two phases: core 0 runs phase 0 (oldest), core 1 runs
 * phase 1 (younger, started after a delay).  The younger transaction reaches
 * commit first but must wait for the oldest phase.  The shared log must show
 * phase 0 committed before phase 1, and the run must not deadlock.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)
#define SEQ 1

struct Shared {
    volatile uint64_t start;
    volatile uint64_t counter;
    volatile uint64_t log[2];
    volatile uint64_t child_done;
} __attribute__((aligned(64)));

static struct Shared shared;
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
    delay(5000);  // ensure phase 0 is registered first
    m5_tm_begin_ordered(SEQ, 1);
    const uint64_t idx = shared.counter;
    shared.log[idx] = 1;
    shared.counter = idx + 1;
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
    m5_tm_begin_ordered(SEQ, 0);
    const uint64_t idx = shared.counter;
    shared.log[idx] = 0;
    shared.counter = idx + 1;
    delay(20000);  // keep phase 0 active while phase 1 tries to commit
    while (!m5_tm_commit()) {
    }
    while (!shared.child_done) {
    }
    if (shared.log[0] != 0 || shared.log[1] != 1 || shared.counter != 2) {
        static const char fail[] =
            "FAIL: ordered phases committed out of order\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: ordered phases committed in order without deadlock\n";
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
