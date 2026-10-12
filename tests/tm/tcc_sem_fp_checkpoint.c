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

static struct Cell input = {1, {0}};
static struct Cell output = {0, {0}};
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
snapshot_fp_flags(uint32_t *mxcsr, uint16_t *fcw, uint64_t *rflags)
{
    __asm__ volatile(
        "stmxcsr %0\n\t"
        "fnstcw %1\n\t"
        "pushfq\n\t"
        "popq %2"
        : "=m"(*mxcsr), "=m"(*fcw), "=r"(*rflags)
        :
        : "memory");
}

static inline __attribute__((always_inline)) uint32_t
read_mxcsr(void)
{
    uint32_t value;
    __asm__ volatile("stmxcsr %0" : "=m"(value));
    return value;
}

static inline __attribute__((always_inline)) uint16_t
read_fcw(void)
{
    uint16_t value;
    __asm__ volatile("fnstcw %0" : "=m"(value));
    return value;
}

static inline __attribute__((always_inline)) uint64_t
read_rflags(void)
{
    uint64_t value;
    __asm__ volatile("pushfq; popq %0" : "=r"(value));
    return value;
}

static inline __attribute__((always_inline, noreturn)) void
poison_and_wait(uint32_t mxcsr, uint16_t fcw, uint64_t rflags)
{
    /*
     * After POPFQ, PAUSE and JMP do not change status flags.  A remote
     * conflicting commit is therefore the only way out of this loop, and
     * the retry must restore all three values before executing C code again.
     */
    __asm__ volatile(
        "ldmxcsr %0\n\t"
        "fldcw %1\n\t"
        "pushq %2\n\t"
        "popfq\n"
        "1:\n\t"
        "pause\n\t"
        "jmp 1b"
        :
        : "m"(mxcsr), "m"(fcw), "r"(rflags)
        : "cc", "memory");
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    register uint32_t baseline_mxcsr __asm__("r13") = read_mxcsr();
    register uint16_t baseline_fcw __asm__("r14") = read_fcw();
    register uint64_t baseline_rflags __asm__("r15") = read_rflags();
    uint32_t observed_mxcsr;
    uint16_t observed_fcw;
    uint64_t observed_rflags;
    uint64_t seen;
    int leaked;

    m5_tm_begin();

    /* This is deliberately the first state observation after every retry. */
    snapshot_fp_flags(&observed_mxcsr, &observed_fcw, &observed_rflags);
    leaked = observed_mxcsr != baseline_mxcsr ||
             observed_fcw != baseline_fcw ||
             ((observed_rflags ^ baseline_rflags) & UINT64_C(0x8d5)) != 0;

    seen = input.value;
    if (!leaked && seen < 5) {
        const uint32_t poison_mxcsr =
            (baseline_mxcsr & ~(3U << 13)) | (3U << 13);
        const uint16_t poison_fcw =
            (baseline_fcw & ~(3U << 10)) | (3U << 10);
        const uint64_t poison_rflags =
            (baseline_rflags & ~UINT64_C(0x8d5)) | UINT64_C(0x8d5);
        poison_and_wait(poison_mxcsr, poison_fcw, poison_rflags);
    }

    output.value = seen + 100;
    while (!m5_tm_commit()) {
    }

    if (leaked || seen != 5 || output.value != 105) {
        static const char fail[] =
            "FAIL: rollback leaked MXCSR/FCW/RFLAGS state\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    {
        static const char pass[] =
            "PASS: conflict rollback restored MXCSR/FCW/RFLAGS state\n";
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
