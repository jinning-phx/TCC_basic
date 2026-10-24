/*
 * B-29: partial-line writes, unaligned accesses and two words of the same
 * cache line written by different cores (false sharing).
 *
 * The TCC model tracks conflicts per cache line (ISCA'04 2.2: read/modified
 * bits per line).  Two cores that write different words of the *same* line,
 * and stores that straddle a line boundary, must therefore still be handled
 * correctly: every committed transaction's effect has to survive, and a
 * straddling store must not be torn or partially lost.
 *
 * core 0:  begin; a++; store 8 bytes at u+60 (straddles the 64 B boundary); c0++; commit;
 * core 1:  begin; b++; store 8 bytes at u+68;                              c1++; commit;
 *
 * Checks: a == c0 == N, b == c1 == N (no lost update between the two halves
 * of the shared line), and the straddling stores are intact byte for byte.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define TXNS 1200

struct shared_state {
    volatile uint64_t a;                 /* core 0 word  (same line as b)   */
    volatile uint64_t b;                 /* core 1 word                     */
    uint8_t pad0[48];
    volatile uint64_t c0;
    uint8_t pad1[56];
    volatile uint64_t c1;
    uint8_t pad2[56];
    volatile uint64_t start;
    uint8_t pad3[56];
    volatile uint64_t child_done;
    uint8_t pad4[56];
    volatile uint8_t u[128] __attribute__((aligned(64)));  /* straddle target */
} __attribute__((aligned(64)));

static struct shared_state shared;
static uint8_t child_stack[65536];

static long
syscall3(long nr, long a0, long a1, long a2)
{
    register long rax __asm__("rax") = nr;
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    __asm__ volatile("syscall"
                     : "+a"(rax)
                     : "D"(rdi), "S"(rsi), "d"(rdx)
                     : "rcx", "r11", "memory");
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

/* 8 byte store that does not require alignment (may straddle a line) */
static inline void
store64(void *p, uint64_t v)
{
    __asm__ volatile("movq %0, %1" : : "r"(v), "m"(*(uint64_t *)p) : "memory");
}

static void
run_core0(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        shared.a = shared.a + 1;
        store64((void *)&shared.u[60], 0xa5a5a5a5a5a5a5a5ULL);
        shared.c0 = shared.c0 + 1;
        while (!m5_tm_commit()) {
        }
    }
}

static void
run_core1(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        shared.b = shared.b + 1;
        store64((void *)&shared.u[68], 0x5a5a5a5a5a5a5a5aULL);
        shared.c1 = shared.c1 + 1;
        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    run_core1();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    for (unsigned i = 0; i < 128; ++i)
        shared.u[i] = 0;

    shared.start = 1;
    run_core0();
    while (!shared.child_done) {
    }

    if (shared.a != shared.c0 || shared.b != shared.c1 ||
        shared.c0 != TXNS || shared.c1 != TXNS) {
        static const char fail[] =
            "FAIL: same-line multi-word updates lost an update\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    for (unsigned i = 60; i < 68; ++i) {
        if (shared.u[i] != 0xa5) {
            static const char fail[] =
                "FAIL: straddling store was torn or partially lost\n";
            out(fail, sizeof(fail) - 1);
            finish(1);
        }
    }
    for (unsigned i = 68; i < 76; ++i) {
        if (shared.u[i] != 0x5a) {
            static const char fail[] =
                "FAIL: straddling store was torn or partially lost\n";
            out(fail, sizeof(fail) - 1);
            finish(1);
        }
    }
    {
        static const char pass[] =
            "PASS: partial-line, unaligned and false-sharing updates preserved\n";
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
