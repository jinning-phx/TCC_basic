/*
 * B-23 (S-13 / R-3): a transaction checkpoint must cover the architectural
 * state that the ISA keeps in the miscellaneous register file.
 *
 * On x86 the floating point control/status words (MXCSR, FCW, ...) and RFLAGS
 * are misc registers, and user level code modifies them: SSE/x87 arithmetic
 * updates the status words, ldmxcsr/fldcw write the control words, and every
 * arithmetic instruction writes RFLAGS.  ISCA'04 2.2 requires the processor
 * to "checkpoint its register state at each commit point", so a rollback has
 * to restore them as well.
 *
 * Two threads run conflicting read-modify-write transactions on one shared
 * counter, which makes both of them roll back and re-execute repeatedly.
 * Every attempt starts with a probe and then poisons the registers before the
 * conflicting access:
 *
 *   - MXCSR/FCW are set to a known value *outside* the transaction, so a
 *     retry has to observe exactly that value.  Observing the poison instead
 *     means the rollback leaked speculative FP control/status state.
 *   - RFLAGS cannot be pre-set (the compiler owns the flags between C
 *     statements), so a sentinel pattern that no ordinary instruction
 *     sequence can produce (CF=PF=AF=ZF=SF=OF=1, impossible because ZF=1
 *     implies SF=0) is written inside the transaction.  A retry that observes
 *     the sentinel proves the rollback did not restore RFLAGS.
 *
 * The probe result is written with an ordinary speculative store, so it only
 * becomes visible if the transaction commits (exactly once), and the shared
 * counter must still end up at 2*TXNS (no lost update).
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

#define TXNS 1200

/* Rounding control bits only: every FP exception stays masked, so the
 * poisoned control words can never raise a signal. */
#define MXCSR_POISON(clean) ((clean) | 0x6000u)   /* RC = truncate */
#define FCW_POISON(clean)   ((clean) | 0x0c00u)   /* RC = truncate */
#define FLAGS_PATTERN 0x8d5ULL                    /* CF|PF|AF|ZF|SF|OF */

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

static uint32_t mxcsr_clean;
static uint16_t fcw_clean;
static uint64_t flags_sentinel;
static int flags_probe;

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

/* --- architectural register access ------------------------------------ */

static inline uint32_t
rd_mxcsr(void)
{
    uint32_t value;
    __asm__ volatile("stmxcsr %0" : "=m"(value));
    return value;
}

static inline void
wr_mxcsr(uint32_t value)
{
    __asm__ volatile("ldmxcsr %0" : : "m"(value) : "memory");
}

static inline uint16_t
rd_fcw(void)
{
    uint16_t value;
    __asm__ volatile("fnstcw %0" : "=m"(value));
    return value;
}

static inline void
wr_fcw(uint16_t value)
{
    __asm__ volatile("fldcw %0" : : "m"(value) : "memory");
}

static inline uint64_t
rd_flags(void)
{
    uint64_t value;
    __asm__ volatile("pushfq\n\tpopq %0" : "=r"(value) : : "cc", "memory");
    return value;
}

static inline void
wr_flags(uint64_t value)
{
    __asm__ volatile("pushq %0\n\tpopfq" : : "r"(value) : "cc", "memory");
}

static uint64_t
flags_roundtrip(uint64_t pattern)
{
    uint64_t value;
    __asm__ volatile("pushq %1\n\tpopfq\n\tpushfq\n\tpopq %0"
                     : "=r"(value) : "r"(pattern) : "cc", "memory");
    return value;
}

/* --- the conflicting transaction -------------------------------------- */

static void
run_transactions(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        /* Known FP control state for this transaction, set outside of it. */
        wr_mxcsr(mxcsr_clean);
        wr_fcw(fcw_clean);

        m5_tm_begin();

        /* A rolled back attempt re-enters here: the checkpoint must have
         * restored the registers, so nothing speculative may be visible. */
        if (rd_mxcsr() != mxcsr_clean || rd_fcw() != fcw_clean ||
                (flags_probe && rd_flags() == flags_sentinel))
            shared.bad = 1;

        /* Poison the state speculatively and then touch the conflicting
         * line; the other thread's commit aborts this attempt. */
        wr_mxcsr(MXCSR_POISON(mxcsr_clean));
        wr_fcw(FCW_POISON(fcw_clean));
        wr_flags(flags_sentinel);

        uint64_t value = shared.counter;
        for (volatile unsigned d = 0; d < 64; ++d) {
        }
        shared.counter = value + 1;

        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    run_transactions();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    mxcsr_clean = rd_mxcsr();
    fcw_clean = rd_fcw();
    flags_sentinel = flags_roundtrip(FLAGS_PATTERN);
    /* RFLAGS with ZF=1 and SF=1 at the same time cannot be produced by any
     * ordinary instruction (ZF=1 means the result was zero, so SF=0).  Only
     * write such a sentinel if the machine really stored it. */
    flags_probe = ((flags_sentinel & 0xc1ULL) == 0xc1ULL);

    shared.start = 1;
    run_transactions();

    while (!shared.child_done) {
    }

    if (shared.counter != 2 * TXNS) {
        static const char fail[] =
            "FAIL: FP checkpoint tester lost an update on the shared counter\n";
        out(fail, sizeof(fail) - 1);
        m5_exit(1);
        finish(1);
    }
    if (shared.bad) {
        static const char fail[] =
            "FAIL: rollback leaked speculative MXCSR/FCW/RFLAGS state\n";
        out(fail, sizeof(fail) - 1);
        m5_exit(1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: checkpoint restores misc register state (MXCSR/FCW/RFLAGS)\n";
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
