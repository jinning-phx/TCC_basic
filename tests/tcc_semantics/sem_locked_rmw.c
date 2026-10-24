/*
 * B-25 (R-1): locked read-modify-write instructions inside a transaction.
 *
 * ISCA'04 2.2: in basic TCC *every* load and *every* store is speculative and
 * buffered, so a locked RMW is just "speculative read + speculative write +
 * ALU" and needs no lock primitive in the model.  x86 emits "lock xadd" as a
 * LockedRMWReadReq followed by a LockedRMWWriteReq, which the sequencer has to
 * accept as an ordinary speculative read/write pair.
 *
 * Phase A (single core, no conflicts)
 *   - N transactions, each one "lock xadd $1" on a shared counter: the old
 *     values returned must be 0..N-1 (sum = N(N-1)/2) and the final counter
 *     must be N, i.e. the RMW applied exactly once with the old value
 *     returned to the CPU.
 *   - a transaction stores a value and then locked-xadds the same address:
 *     the locked read must observe the transaction's own speculative store
 *     (write buffer overlay), exactly like an ordinary load, and the buffered
 *     result must become visible at commit.
 * Phase B (two cores, conflicts)
 *   - both cores run locked-xadd transactions on the same counter with a
 *     delay after the RMW, so the younger transaction is repeatedly doomed and
 *     rolled back; the final counter must still be 2*N, i.e. no lost update
 *     and no trace of the aborted attempts (S-06/S-12/S-13).
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

#ifndef TXNS_A
#define TXNS_A 2000
#endif
#ifndef TXNS_B
#define TXNS_B 1500
#endif

struct shared_state {
    volatile uint64_t counter;
    uint8_t pad0[56];
    volatile uint64_t start;
    uint8_t pad1[56];
    volatile uint64_t child_done;
    uint8_t pad2[56];
    volatile uint64_t bad;
    uint8_t pad3[56];
};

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

/* xadd: the old value is returned in the source register. */
static inline uint64_t
locked_xadd(volatile uint64_t *p, uint64_t inc)
{
    uint64_t old = inc;
    __asm__ volatile("lock xaddq %0, %1"
                     : "+r"(old), "+m"(*p)
                     :
                     : "cc", "memory");
    return old;
}

static int
phase_a(void)
{
    uint64_t sum = 0;

    shared.counter = 0;
    for (uint64_t i = 0; i < TXNS_A; ++i) {
        m5_tm_begin();
        sum += locked_xadd(&shared.counter, 1);
        while (!m5_tm_commit()) {
        }
    }
    if (shared.counter != TXNS_A ||
            sum != (uint64_t)TXNS_A * (TXNS_A - 1) / 2) {
        static const char fail[] =
            "FAIL: locked RMW in a transaction was not applied exactly once "
            "or returned a wrong old value\n";
        out(fail, sizeof(fail) - 1);
        return 1;
    }

    /* The locked read has to observe this transaction's own speculative
     * store, and the result of the RMW is published by the commit. */
    shared.counter = 7;
    shared.bad = 0;
    m5_tm_begin();
    shared.counter = 100;
    if (locked_xadd(&shared.counter, 1) != 100)
        shared.bad = 1;
    while (!m5_tm_commit()) {
    }
    if (shared.bad || shared.counter != 101) {
        static const char fail[] =
            "FAIL: locked read did not see the speculative write buffer "
            "overlay / result was not published at commit\n";
        out(fail, sizeof(fail) - 1);
        return 1;
    }
    return 0;
}

static void
phase_b(void)
{
    for (uint64_t i = 0; i < TXNS_B; ++i) {
        m5_tm_begin();
        locked_xadd(&shared.counter, 1);
        for (volatile unsigned d = 0; d < 32; ++d) {
        }
        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    phase_b();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    if (phase_a())
        finish(1);

    shared.counter = 0;
    shared.start = 1;
    phase_b();
    while (!shared.child_done) {
    }

    if (shared.counter != 2 * (uint64_t)TXNS_B) {
        static const char fail[] =
            "FAIL: locked RMW transactions lost an update under conflicts\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: locked read-modify-write transactions (old value, overlay, "
            "exactly once under rollback)\n";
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
