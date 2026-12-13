/*
 * FP register and frm checkpoint test under repeated transaction rollback.
 */

#include "riscv_testlib.h"

#ifndef TXNS
#define TXNS 100
#endif

#define FP_CLEAN 0x123456789abcdef0ULL
#define FP_POISON 0xfedcba9876543210ULL

struct Shared
{
    volatile uint64_t counter;
    volatile uint64_t bad;
    volatile uint64_t start;
    volatile uint64_t child_done;
} __attribute__((aligned(64)));

static struct Shared shared;
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static inline uint64_t
read_frm(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, frm" : "=r"(value));
    return value;
}

static inline void
write_frm(uint64_t value)
{
    __asm__ volatile("csrw frm, %0" : : "r"(value) : "memory");
}

static inline uint64_t
read_fs0(void)
{
    uint64_t value;
    __asm__ volatile("fmv.x.d %0, fs0" : "=r"(value));
    return value;
}

static inline void
write_fs0(uint64_t value)
{
    __asm__ volatile("fmv.d.x fs0, %0" : : "r"(value) : "memory");
}

static void
run_transactions(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        write_frm(0);
        write_fs0(FP_CLEAN);

        m5_tm_begin();
        if (read_frm() != 0 || read_fs0() != FP_CLEAN)
            shared.bad = 1;

        write_frm(3);
        write_fs0(FP_POISON);
        const uint64_t value = shared.counter;
        rv_spin(64);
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
    shared.start = 1;
    run_transactions();
    while (!shared.child_done) {
    }

    if (shared.bad) {
        static const char fail[] =
            "FAIL: RISC-V rollback leaked frm or FP register state\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }
    if (shared.counter != 2 * TXNS) {
        static const char fail[] =
            "FAIL: RISC-V FP checkpoint test lost an update\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V FP register and frm checkpoint restored\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
