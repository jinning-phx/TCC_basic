/*
 * P-7 phase API regression: two threads execute one transaction in each
 * barrier-delimited phase.  The public log must contain two zeroes followed
 * by two ones, irrespective of within-phase arbitration order.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)

struct Shared {
    volatile uint64_t start;
    volatile uint64_t count;
    volatile uint64_t log[4];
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
    __asm__ volatile("syscall" : "+a"(rax)
                     : "D"(rdi), "S"(rsi), "d"(rdx),
                       "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return rax;
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

static void
phase_write(uint64_t phase)
{
    m5_tm_begin_phase();
    const uint64_t index = shared.count;
    shared.log[index] = phase;
    shared.count = index + 1;
    while (!m5_tm_commit()) {
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    phase_write(0);
    m5_tm_phase_barrier();
    phase_write(1);
    m5_tm_phase_barrier();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;
    phase_write(0);
    m5_tm_phase_barrier();
    phase_write(1);
    m5_tm_phase_barrier();
    while (!shared.child_done) {
    }
    if (shared.count != 4 || shared.log[0] != 0 ||
        shared.log[1] != 0 || shared.log[2] != 1 ||
        shared.log[3] != 1) {
        static const char fail[] = "FAIL: phase API order or data\n";
        syscall6(SYS_write, 1, (long)fail, sizeof(fail) - 1, 0, 0, 0);
        finish(1);
    }
    static const char pass[] = "PASS: phase API barrier and data\n";
    syscall6(SYS_write, 1, (long)pass, sizeof(pass) - 1, 0, 0, 0);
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
    m5_tm_barrier_init(2);
    clone_split();
}
