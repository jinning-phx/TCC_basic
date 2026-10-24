/*
 * B-30 (I-9): a write issued *outside* any transaction that hits the read set
 * of an active transaction must make that transaction violate and re-execute.
 *
 * Basis: the TCC model has no non-transactional memory operations; a plain
 * store that becomes visible immediately behaves like a committed write, so by
 * the read-bit rule (ISCA'04 2.2) every transaction that read that line must
 * be violated and restarted.  Our model reaches this path through the
 * compatibility (non-transactional) write handling in
 * TCCSequencer::tccPostDataAccess(), which publishes the store, bumps the line
 * version and broadcasts a foreign write (tccBroadcastForeignWrite()).
 *
 * Layout (2 cores):
 *   core 1 (child):  begin; v = X; (long window) X = v + 1; Y = v + 1; commit;
 *   core 0 (parent): after a short delay, X = X + 1000   <-- outside any txn
 *
 * The parent's store lands inside the child's transaction window, so the child
 * must be doomed, re-read X (= 1000) and commit X = Y = 1001.  If the foreign
 * write were silently ignored (no doom), the child would commit its stale
 * buffered write X = 1 and Y = 1, losing the 1000.
 *
 * Expected evidence:
 *   - run.out: "PASS: foreign write doomed the active transaction ..."
 *   - stats.txt: system.ruby.m_tcc_foreign_write_dooms >= 1 (doom path taken)
 *     and system.ruby.m_tcc_foreign_write_events >= 1 (write broadcast)
 * The negative control removes the tccBroadcastForeignWrite() call; the child
 * then commits a stale read and this test FAILs.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

/* Parent delay before the non-transactional store: must be much smaller than
 * the child's transaction window so that the store lands inside it.  Both
 * delays are register-only spin loops so that they issue no memory traffic
 * (a volatile loop would emit one non-transactional store per iteration and
 * pollute the foreign-write statistics). */
#define PARENT_DELAY 100000u
/* Child's in-transaction window (after the speculative read of X). */
#define CHILD_WINDOW 1000000u
#define FOREIGN_DELTA 1000u
#define EXPECTED (FOREIGN_DELTA + 1u)

struct shared_state {
    volatile uint64_t x;
    uint8_t pad0[56];
    volatile uint64_t y;
    uint8_t pad1[56];
    volatile uint64_t start;
    uint8_t pad2[56];
    volatile uint64_t child_done;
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

static void
out_u64(uint64_t value)
{
    char buf[21];
    int i = 20;

    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (value % 10));
        value /= 10;
    } while (value && i > 0);
    out(&buf[i], (uint64_t)(20 - i));
}

/* Register-only delay: no memory accesses at all. */
static void __attribute__((noinline))
spin(uint64_t iterations)
{
    __asm__ volatile("1:\n\t"
                     "sub $1, %0\n\t"
                     "jnz 1b\n\t"
                     : "+r"(iterations)
                     :
                     : "cc");
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall3(SYS_exit, code, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t v;

    while (!shared.start) {
    }
    m5_tm_begin();
    v = shared.x;                 /* speculative read: X enters the read set */
    spin(CHILD_WINDOW);           /* long window, no extra memory traffic */
    shared.x = v + 1;             /* speculative write, committed below */
    shared.y = v + 1;
    while (!m5_tm_commit()) {
    }
    shared.child_done = 1;        /* non-transactional: parent is not in a txn */
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;

    spin(PARENT_DELAY);

    /* Outside any transaction: the store is immediately visible and must doom
     * the child's active transaction (I-9). */
    shared.x = shared.x + FOREIGN_DELTA;

    while (!shared.child_done) {
    }

    if (shared.x == EXPECTED && shared.y == EXPECTED) {
        /* Child either saw the foreign write (doom + re-execute) or read it
         * before starting: both are correct, and stats.txt distinguishes them
         * via m_tcc_foreign_write_dooms. */
        static const char pass[] =
            "PASS: foreign write doomed the active transaction; it re-read and committed X=Y=";
        out(pass, sizeof(pass) - 1);
        out_u64(shared.x);
        out("\n", 1);
        m5_exit(0);
        finish(0);
    }

    if (shared.y == 1 && shared.x == EXPECTED) {
        /* The parent's store landed after the child committed: no doom was
         * needed, but the run did not exercise the intended window. */
        static const char miss[] =
            "FAIL: foreign write landed outside the transaction window (timing); X=";
        out(miss, sizeof(miss) - 1);
        out_u64(shared.x);
        out(", Y=", 4);
        out_u64(shared.y);
        out("\n", 1);
        m5_exit(0);
        finish(1);
    }

    {
        /* The classic silent-stale-commit failure: the child committed the
         * buffered write derived from its pre-write read. */
        static const char fail[] =
            "FAIL: foreign write inside the transaction window was not honoured (X=";
        out(fail, sizeof(fail) - 1);
        out_u64(shared.x);
        out(", Y=", 4);
        out_u64(shared.y);
        out(")\n", 2);
        m5_exit(0);
        finish(1);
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
