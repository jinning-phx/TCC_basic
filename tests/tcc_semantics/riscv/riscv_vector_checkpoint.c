/*
 * RVV vector-register and vector-control-state checkpoint test.
 */

#include "riscv_testlib.h"

#ifndef TXNS
#define TXNS 100
#endif

#define VEC_CLEAN 0x123456789abcdef0ULL
#define VEC_POISON 0xfedcba9876543210ULL
#define VEC_CLEAN_VTYPE 0xd8ULL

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
read_vl(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, vl" : "=r"(value));
    return value;
}

static inline uint64_t
read_vtype(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, vtype" : "=r"(value));
    return value;
}

static inline uint64_t
read_v0(void)
{
    uint64_t value;
    __asm__ volatile("vmv.x.s %0, v0" : "=r"(value));
    return value;
}

static inline void
set_clean_vector(void)
{
    __asm__ volatile("vsetivli t0, 4, e64, m1, ta, ma\n\t"
                     "vmv.v.x v0, %0"
                     :
                     : "r"(VEC_CLEAN)
                     : "t0", "memory");
}

static inline void
set_poison_vector(void)
{
    __asm__ volatile("vsetivli t0, 2, e32, mf2, ta, ma\n\t"
                     "vmv.v.x v0, %0"
                     :
                     : "r"(VEC_POISON)
                     : "t0", "memory");
}

static void
run_transactions(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        set_clean_vector();

        m5_tm_begin();
        if (read_vl() != 4 || read_vtype() != VEC_CLEAN_VTYPE ||
            read_v0() != VEC_CLEAN) {
            shared.bad = 1;
        }

        set_poison_vector();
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
            "FAIL: RISC-V rollback leaked vector register or CSR state\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }
    if (shared.counter != 2 * TXNS) {
        static const char fail[] =
            "FAIL: RISC-V vector checkpoint test lost an update\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V vector register and control state restored\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
