/*
 * B-26 (R-4): a system call inside a transaction takes the paper's
 * pseudo-overflow path.
 *
 * ISCA'04 2.1/2.2 assumes transactions run all the time, and a system call is
 * applied immediately by the kernel (here: the system call emulation), so a
 * rollback could not undo it.  The paper therefore ends the transaction first
 * (pseudo-overflow); in this model the transaction obtains commit permission
 * before the call runs, so it is guaranteed to commit and cannot roll back
 * afterwards.
 *
 * Observable: every transaction creates one uniquely named file with
 * open(O_CREAT|O_EXCL).  A transaction that rolled back *after* the system
 * call would re-execute the open for the same name and get EEXIST, which the
 * check inside the transaction turns into a failure.  The criterion therefore
 * does not depend on any assumption about the simulator's allocator or on any
 * fairness property:
 *
 *   - every open must succeed;
 *   - every transaction must apply exactly once (final counter);
 *   - the per-context m_tm_aborts statistics are the evidence that the
 *     conflicting core is rolled back while the system call core is not
 *     (recorded in the run's stats.txt).
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_close 3
#define SYS_open 2
#define SYS_exit 60
#define SYS_unlink 87

#define O_WRONLY 1
#define O_CREAT 0x40
#define O_EXCL 0x80

#ifndef TXNS
#define TXNS 60
#endif
#ifndef CHILD_TXNS
#define CHILD_TXNS 200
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
static char path[32];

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

/* "tmprobe<nn>.bin" */
static char *
probe_path(unsigned i)
{
    static const char prefix[] = "tmprobe";
    unsigned n = 0;
    for (; n < 7; ++n)
        path[n] = prefix[n];
    path[7] = '0' + (i / 10) % 10;
    path[8] = '0' + i % 10;
    path[9] = '.';
    path[10] = 'b';
    path[11] = 'i';
    path[12] = 'n';
    path[13] = '\0';
    return path;
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    for (uint64_t i = 0; i < CHILD_TXNS; ++i) {
        m5_tm_begin();
        shared.counter = shared.counter + 1;
        for (volatile unsigned d = 0; d < 16; ++d) {
        }
        while (!m5_tm_commit()) {
        }
    }
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    /* Remove leftovers from a previous (possibly killed) run, then run the
     * system call transactions. */
    for (unsigned i = 0; i < TXNS; ++i)
        syscall3(SYS_unlink, (long)probe_path(i), 0, 0);

    shared.start = 1;
    for (unsigned i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        long fd = syscall3(SYS_open, (long)probe_path(i),
                           O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0)
            shared.bad = 1;     /* the mapping ran twice: retry after the call */
        else
            syscall3(SYS_close, fd, 0, 0);
        /* Long window between the system call and the commit: without the
         * pseudo-overflow rule a conflicting committed write lands here and
         * dooms this transaction, which then re-executes the system call. */
        for (volatile unsigned d = 0; d < (i == 0 ? 1000 : 20); ++d) {
        }
        shared.counter = shared.counter + 1;
        while (!m5_tm_commit()) {
        }
        /* Outside the transaction: give the conflicting core a token free
         * window to commit.  (No fairness mechanism is assumed or required -
         * pseudo-barriers are an optional paper feature that is not part of
         * basic TCC.) */
        for (volatile unsigned d = 0; d < 400; ++d) {
        }
    }
    while (!shared.child_done) {
    }

    for (unsigned i = 0; i < TXNS; ++i)
        syscall3(SYS_unlink, (long)probe_path(i), 0, 0);

    if (shared.bad) {
        static const char fail[] =
            "FAIL: a transaction re-executed the system call after a rollback\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    if (shared.counter != (uint64_t)TXNS + CHILD_TXNS) {
        static const char fail[] =
            "FAIL: transactions around the system call lost an update\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: system call inside a transaction took the pseudo-overflow "
            "path and applied exactly once\n";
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
