/*
 * RISC-V compatibility-path test outside a TCC transaction.
 *
 * The first operation lowers to LR/SC and the second to AMOADD.D.  Both must
 * remain atomic and observable while the TCC cache/directory protocol performs
 * clean-line write-through updates.
 */

#include <stdint.h>

#include <gem5/m5ops.h>

#define SYS_write 64
#define SYS_exit 93

static volatile uint64_t value = 10;

static long
syscall3(long number, long arg0, long arg1, long arg2)
{
    register long a0 __asm__("a0") = arg0;
    register long a1 __asm__("a1") = arg1;
    register long a2 __asm__("a2") = arg2;
    register long a7 __asm__("a7") = number;
    __asm__ volatile("ecall"
                     : "+r"(a0)
                     : "r"(a1), "r"(a2), "r"(a7)
                     : "memory");
    return a0;
}

static void
output(const char *message, uint64_t length)
{
    syscall3(SYS_write, 1, (long)message, length);
}

static void __attribute__((noreturn))
finish(long status)
{
    m5_exit(0);
    syscall3(SYS_exit, status, 0, 0);
    __builtin_unreachable();
}

void
_start(void)
{
    uint64_t expected = 10;
    if (!__atomic_compare_exchange_n(
            &value, &expected, 11, 0, __ATOMIC_SEQ_CST,
            __ATOMIC_SEQ_CST)) {
        static const char fail[] =
            "FAIL: RISC-V LR/SC compare-exchange did not succeed\n";
        output(fail, sizeof(fail) - 1);
        finish(1);
    }

    const uint64_t old = __atomic_fetch_add(
        &value, 5, __ATOMIC_SEQ_CST);
    if (old != 11 || value != 16) {
        static const char fail[] =
            "FAIL: RISC-V AMO did not return or install the expected value\n";
        output(fail, sizeof(fail) - 1);
        finish(2);
    }

    static const char pass[] =
        "PASS: RISC-V LR/SC and AMO compatibility path correct\n";
    output(pass, sizeof(pass) - 1);
    finish(0);
}
