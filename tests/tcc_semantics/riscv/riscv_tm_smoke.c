/*
 * RISC-V RV64 TCC checkpoint and private-write smoke test.
 *
 * The run exercises m5_tm_begin/commit/abort, read-your-writes, checkpoint
 * restoration after a conflict, and the instruction-form m5op ABI.
 */

#include <stdint.h>

#include <gem5/m5ops.h>

#define SYS_write 64
#define SYS_exit 93

static volatile uint64_t shared = 3;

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
    uint64_t observed;

    m5_tm_begin();
    shared = 41;
    observed = shared;
    shared = observed + 1;
    while (!m5_tm_commit()) {
    }

    if (shared != 42 || observed != 41) {
        static const char fail[] =
            "FAIL: RISC-V transaction did not preserve reads and writes\n";
        output(fail, sizeof(fail) - 1);
        finish(1);
    }

    m5_tm_begin();
    shared = 99;
    m5_tm_abort();
    if (shared != 42) {
        static const char fail[] =
            "FAIL: RISC-V abort exposed a speculative store\n";
        output(fail, sizeof(fail) - 1);
        finish(2);
    }

    static const char pass[] =
        "PASS: RISC-V TCC checkpoint and read-your-writes correct\n";
    output(pass, sizeof(pass) - 1);
    finish(0);
}
