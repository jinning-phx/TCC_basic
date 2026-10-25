/*
 * Method A (PMSI-style): transaction-level random tester.
 *
 * Two threads run concurrent random read-modify-write transactions over a
 * shared counter array.  The set of counters touched by transaction n of
 * thread t is a *pure function* of (t, n), so the interleaving of the two
 * threads (and any abort/retry) cannot change the expected final state:
 *
 *   counters[i] == number of (thread, transaction, slot) triples that map to i
 *   txn_count[t] == TXNS  (every transaction commits exactly once)
 *
 * Any lost update, leaked speculative write, duplicated application of an
 * aborted attempt, or non-atomic commit shows up as a mismatch, so a single
 * run covers all interleavings the scheduler happens to exercise.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

#define NW 64       /* number of shared counters (8 cache lines) */
#ifndef TXNS
#define TXNS 3000   /* transactions per thread */
#endif

struct shared_state {
    volatile uint64_t counters[NW];
    uint8_t pad0[64];
    volatile uint64_t start;
    uint8_t pad1[56];
    volatile uint64_t child_done;
    uint8_t pad2[56];
    volatile uint64_t txn_count[16];   /* [0] and [8] are 64 B apart */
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

static void
out_digits(uint64_t value)
{
    static const char digits[] = "0123456789";
    if (value >= 10)
        out_digits(value / 10);
    out(digits + value % 10, 1);
}

static void
out_u64(uint64_t value)
{
    static const char newline[] = "\n";
    out_digits(value);
    out(newline, 1);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall3(SYS_exit, code, 0, 0);
    __builtin_unreachable();
}

static inline uint64_t
mix(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/* Identical derivation in the transaction body and in the checker. */
#ifndef TXN_SALT
#define TXN_SALT 0
#endif
static inline uint64_t
txn_seed(unsigned t, uint64_t n)
{
    return mix((((uint64_t)t) << 32) ^ (n + 1) ^ (uint64_t)TXN_SALT);
}

static void
run_transactions(unsigned t)
{
    for (uint64_t n = 0; n < TXNS; ++n) {
        uint64_t s = txn_seed(t, n);
        unsigned k = 1 + (unsigned)(s & 15u);
        m5_tm_begin();
        for (unsigned j = 0; j < k; ++j) {
            s = mix(s + j + 1);
            uint64_t i = s & (NW - 1);
            uint64_t value = shared.counters[i];
            for (volatile unsigned d = 0; d < 16; ++d) {
            }
            shared.counters[i] = value + 1;
        }
        shared.txn_count[t * 8] = shared.txn_count[t * 8] + 1;
        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    run_transactions(1);
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t expected[NW];
    for (unsigned i = 0; i < NW; ++i)
        expected[i] = 0;

    shared.start = 1;
    run_transactions(0);

    while (!shared.child_done) {
    }

    for (unsigned t = 0; t < 2; ++t) {
        for (uint64_t n = 0; n < TXNS; ++n) {
            uint64_t s = txn_seed(t, n);
            unsigned k = 1 + (unsigned)(s & 15u);
            for (unsigned j = 0; j < k; ++j) {
                s = mix(s + j + 1);
                expected[s & (NW - 1)] += 1;
            }
        }
    }

    for (unsigned i = 0; i < NW; ++i) {
        if (shared.counters[i] != expected[i]) {
            static const char fail[] =
                "FAIL: random transaction tester found a lost/leaked update\n";
            out(fail, sizeof(fail) - 1);
            out_u64(i);
            out_u64(shared.counters[i]);
            out_u64(expected[i]);
            m5_exit(1);
            finish(1);
        }
    }
    if (shared.txn_count[0] != TXNS || shared.txn_count[8] != TXNS) {
        static const char fail[] =
            "FAIL: random transaction tester: transaction applied != once\n";
        out(fail, sizeof(fail) - 1);
        out_u64(shared.txn_count[0]);
        out_u64(shared.txn_count[8]);
        m5_exit(1);
        finish(1);
    }

    {
        static const char pass[] =
            "PASS: transaction-level random tester (exactly-once, no lost updates)\n";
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
