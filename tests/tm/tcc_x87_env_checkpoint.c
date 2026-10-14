#include <stdint.h>

#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CHILD_STACK_BYTES (64 * 1024)

struct Cell {
    volatile uint64_t value;
    uint8_t pad[56];
} __attribute__((aligned(64)));

/* Legacy FXSAVE layout exposes the user-visible x87 environment fields. */
struct FxSaveState {
    uint16_t fcw;
    uint16_t fsw;
    uint8_t ftw;
    uint8_t reserved0;
    uint16_t fop;
    uint32_t fip;
    uint16_t fcs;
    uint16_t reserved1;
    uint32_t fdp;
    uint16_t fds;
    uint16_t reserved2;
    uint32_t mxcsr;
    uint32_t mxcsr_mask;
    uint8_t rest[480];
} __attribute__((packed, aligned(16)));

/* 32-bit x87 environment layout used by gem5's FLDENV/FNSTENV macroops. */
struct X87Environment {
    uint16_t fcw;
    uint16_t reserved0;
    uint16_t fsw;
    uint16_t reserved1;
    uint16_t ftw;
    uint16_t reserved2;
    uint32_t fip;
    uint16_t fcs;
    uint16_t fop;
    uint32_t fdp;
    uint16_t fds;
    uint16_t reserved3;
} __attribute__((packed));

_Static_assert(sizeof(struct FxSaveState) == 512,
               "FXSAVE area must be 512 bytes");
_Static_assert(sizeof(struct X87Environment) == 28,
               "FLDENV area must be 28 bytes");

static struct Cell input = {1, {0}};
static struct Cell output = {0, {0}};
static struct FxSaveState baseline __attribute__((aligned(16)));
static struct FxSaveState observed __attribute__((aligned(16)));
static struct FxSaveState poisoned __attribute__((aligned(16)));
static const struct X87Environment poison_environment
    __attribute__((aligned(16))) = {
    .fcw = UINT16_C(0x037f),
    .fsw = UINT16_C(0x0041),
    .ftw = UINT16_C(0x5555),
    .fip = UINT32_C(0x13579bdf),
    .fcs = UINT16_C(0x2468),
    .fop = UINT16_C(0x05aa),
    .fdp = UINT32_C(0x89abcdef),
    .fds = UINT16_C(0x3579),
};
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

static inline __attribute__((always_inline)) void
save_x87_environment(struct FxSaveState *state)
{
    __asm__ volatile("fxsave %0" : "=m"(*state) : : "memory");
}

static inline __attribute__((always_inline)) int
x87_environment_equal(const struct FxSaveState *left,
                      const struct FxSaveState *right)
{
    return left->fsw == right->fsw &&
           left->ftw == right->ftw &&
           left->fop == right->fop &&
           left->fip == right->fip &&
           left->fcs == right->fcs &&
           left->fdp == right->fdp &&
           left->fds == right->fds;
}

static inline __attribute__((always_inline)) int
x87_poison_activated(const struct FxSaveState *clean,
                     const struct FxSaveState *dirty)
{
    const uint16_t fsw_delta = clean->fsw ^ dirty->fsw;

    return (fsw_delta & UINT16_C(0x3800)) != 0 &&
           (fsw_delta & UINT16_C(0xc7ff)) != 0 &&
           clean->ftw != dirty->ftw &&
           clean->fop != dirty->fop &&
           clean->fip != dirty->fip &&
           clean->fcs != dirty->fcs &&
           clean->fdp != dirty->fdp &&
           clean->fds != dirty->fds;
}

static void
report_missing_poison_fields(const struct FxSaveState *clean,
                             const struct FxSaveState *dirty)
{
    const uint16_t fsw_delta = clean->fsw ^ dirty->fsw;
    static const char top[] = "NO-POISON: X87Top\n";
    static const char fsw[] = "NO-POISON: FSW status\n";
    static const char ftw[] = "NO-POISON: FTW\n";
    static const char fop[] = "NO-POISON: FOP\n";
    static const char fip[] = "NO-POISON: FIP\n";
    static const char fcs[] = "NO-POISON: FCS\n";
    static const char fdp[] = "NO-POISON: FDP\n";
    static const char fds[] = "NO-POISON: FDS\n";

    if ((fsw_delta & UINT16_C(0x3800)) == 0)
        out(top, sizeof(top) - 1);
    if ((fsw_delta & UINT16_C(0xc7ff)) == 0)
        out(fsw, sizeof(fsw) - 1);
    if (clean->ftw == dirty->ftw)
        out(ftw, sizeof(ftw) - 1);
    if (clean->fop == dirty->fop)
        out(fop, sizeof(fop) - 1);
    if (clean->fip == dirty->fip)
        out(fip, sizeof(fip) - 1);
    if (clean->fcs == dirty->fcs)
        out(fcs, sizeof(fcs) - 1);
    if (clean->fdp == dirty->fdp)
        out(fdp, sizeof(fdp) - 1);
    if (clean->fds == dirty->fds)
        out(fds, sizeof(fds) - 1);
}

static inline __attribute__((always_inline)) void
poison_x87(void)
{
    /*
     * gem5's FLDENV microcode writes FSW, FTW, FIOFF, FISEG, FOP, FOOFF,
     * and FOSEG from this explicit 28-byte image.  FLDZ additionally changes
     * X87Top.  FXSAVE below confirms that every field claimed by this test
     * was actually changed before a remote commit triggers rollback.
     */
    __asm__ volatile(
        "fldenv %0\n\t"
        "fldz\n"
        :
        : "m"(poison_environment)
        : "memory");
}

static inline __attribute__((always_inline, noreturn)) void
wait_for_conflict(void)
{
    __asm__ volatile(
        "1:\n\t"
        "pause\n\t"
        "jmp 1b"
        :
        :
        : "memory");
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t seen;
    int leaked;

    /* Establish a deterministic empty x87 baseline before the checkpoint. */
    __asm__ volatile("fninit" : : : "memory");
    save_x87_environment(&baseline);

    m5_tm_begin();

    /* FXSAVE is the first x87 observation after every initial run/retry. */
    save_x87_environment(&observed);
    leaked = !x87_environment_equal(&observed, &baseline);

    seen = input.value;
    if (!leaked && seen < 5) {
        poison_x87();
        save_x87_environment(&poisoned);
        if (!x87_poison_activated(&baseline, &poisoned)) {
            static const char fail[] =
                "FAIL: x87 poison did not activate every checked field\n";
            report_missing_poison_fields(&baseline, &poisoned);
            out(fail, sizeof(fail) - 1);
            m5_fail(0, 3);
            finish(3);
        }
        wait_for_conflict();
    }

    output.value = seen + 100;
    while (!m5_tm_commit()) {
    }

    if (leaked || seen != 5 || output.value != 105) {
        static const char fail[] =
            "FAIL: rollback leaked x87 environment state\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    {
        static const char pass[] =
            "PASS: conflict rollback restored x87 environment state\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t value;
    uint64_t start = rpns() + 200;

    while (rpns() < start) {
    }
    for (value = 2; value <= 5; ++value) {
        uint64_t delay;
        m5_tm_begin();
        input.value = value;
        while (!m5_tm_commit()) {
        }
        delay = rpns() + 2500;
        while (rpns() < delay) {
        }
    }
    while (1) {
    }
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(11);
}

__asm__(
    ".global _start\n"
    ".type _start,@function\n"
    "_start:\n"
    "mov $56,%rax\n"
    "mov $0x10f00,%rdi\n"
    "lea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\n"
    "xor %r10d,%r10d\n"
    "xor %r8d,%r8d\n"
    "xor %r9d,%r9d\n"
    "syscall\n"
    "test %rax,%rax\n"
    "js 1f\n"
    "jz 2f\n"
    "sub $8,%rsp\n"
    "jmp parent_main\n"
    "2: sub $8,%rsp\n"
    "jmp child_main\n"
    "1: sub $8,%rsp\n"
    "jmp clone_failed\n"
    ".size _start,.-_start\n");
