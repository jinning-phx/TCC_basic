/*
 * B-28 (S-12): a transaction that has obtained commit permission must not be
 * invalidated by an earlier commit any more.
 *
 * ISCA'04 2.2/4.4: once a transaction obtains commit permission (buffer
 * overflow / I/O / pseudo-overflow) it is guaranteed to commit, so no commit
 * that is ordered before it may invalidate its read set.  Core 0 obtains the
 * permission explicitly with m5_tm_io_begin() and only then reads the shared
 * word, so from that point on it must never be rolled back; core 1 hammers the
 * same word with its own committed read-modify-write transactions.
 *
 * Recorded evidence: core 0 (permission holder) m_tm_aborts == 0 while core 1
 * (ordinary transactions on the same word) is rolled back by core 0's commits;
 * the final word must equal c0 + 1000 * c1.
 *
 * (B-27 covers the same word/conflict pattern without commit permission.)
 *
 * ISCA'04 2.2: read-after-write conflicts are detected through the read set;
 * write-after-read and write-after-write conflicts are resolved by the order
 * in which transactions obtain commit permission, i.e. no transaction may
 * commit a write that a later-ordered commit has already overwritten, and no
 * transaction may commit on top of a read set that a committed write has
 * invalidated.
 *
 * Two cores update one shared word with different deltas:
 *   core 0:  begin; v = X; (deliberately long window) X = v + 1;     c0++; commit;
 *   core 1:  begin;            X = X + 1000;                         c1++; commit;
 * Both cores write X (WAW) and core 1 overwrites the word core 0 has read
 * (WAR).  Each core counts its own commits inside its transaction, so the
 * counts are exactly the number of committed transactions.  If WAR or WAW
 * were mishandled (a lost update, or a stale read committed on top of a newer
 * value), the final word could not equal  c0 + 1000 * c1.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#ifndef TXNS
#define TXNS 1500
#endif

struct shared_state {
    volatile uint64_t x;
    uint8_t pad0[56];
    volatile uint64_t c0;
    uint8_t pad1[56];
    volatile uint64_t c1;
    uint8_t pad2[56];
    volatile uint64_t start;
    uint8_t pad3[56];
    volatile uint64_t child_done;
    uint8_t pad4[56];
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

/* core 0: read-modify-write with a long window between read and commit */
static void
run_read_write(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        /* Take commit permission first: from here the transaction is
         * guaranteed to commit and must not be invalidated (S-12). */
        while (!m5_tm_io_begin()) {
        }
        uint64_t v = shared.x;
        for (volatile unsigned d = 0; d < 64; ++d) {
        }
        shared.x = v + 1;
        shared.c0 = shared.c0 + 1;
        while (!m5_tm_commit()) {
        }
    }
}

/* core 1: blind write of the same word */
static void
run_write(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        shared.x = shared.x + 1000;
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
    run_write();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;
    run_read_write();
    while (!shared.child_done) {
    }

    if (shared.c0 != TXNS || shared.c1 != TXNS) {
        static const char fail[] =
            "FAIL: S-12 test: a transaction did not commit exactly once\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    if (shared.x != shared.c0 + 1000 * shared.c1) {
        static const char fail[] =
            "FAIL: commit-permission holder (S-12) lost an update\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: commit-permission holder was never invalidated (S-12), no lost update\n";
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
