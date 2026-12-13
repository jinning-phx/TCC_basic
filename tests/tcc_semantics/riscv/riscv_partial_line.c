/*
 * Partial-line, unaligned and false-sharing updates.
 */

#include <stddef.h>

#include "riscv_testlib.h"

#ifndef TXNS
#define TXNS 200
#endif

struct Shared
{
    volatile uint64_t a;
    volatile uint64_t b;
    uint8_t pad0[48];
    volatile uint64_t c0;
    uint8_t pad1[56];
    volatile uint64_t c1;
    uint8_t pad2[56];
    volatile uint64_t start;
    uint8_t pad3[56];
    volatile uint64_t child_done;
    uint8_t pad4[56];
    volatile uint8_t u[128] __attribute__((aligned(64)));
} __attribute__((aligned(64)));

struct Shared shared;
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static inline void
store_split_64(uint64_t value)
{
    const uint32_t low = value;
    const uint32_t high = value >> 32;
    __asm__ volatile("lla t1, shared\n\t"
                     "sw %0, %2(t1)\n\t"
                     "sw %1, %3(t1)"
                     :
                     : "r"(low), "r"(high),
                       "i"(offsetof(struct Shared, u) + 60),
                       "i"(offsetof(struct Shared, u) + 64)
                     : "t1", "memory");
}

static inline void
store_64(uint64_t value)
{
    __asm__ volatile("lla t1, shared\n\t"
                     "sd %0, %1(t1)"
                     :
                     : "r"(value), "i"(offsetof(struct Shared, u) + 68)
                     : "t1", "memory");
}

static void
run_core0(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        shared.a = shared.a + 1;
        store_split_64(0xa5a5a5a5a5a5a5a5ULL);
        shared.c0 = shared.c0 + 1;
        while (!m5_tm_commit()) {
        }
    }
}

static void
run_core1(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        shared.b = shared.b + 1;
        store_64(0x5a5a5a5a5a5a5a5aULL);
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
    run_core1();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    for (unsigned i = 0; i < 128; ++i)
        shared.u[i] = 0;

    shared.start = 1;
    run_core0();
    while (!shared.child_done) {
    }

    if (shared.a != shared.c0 || shared.b != shared.c1 ||
        shared.c0 != TXNS || shared.c1 != TXNS) {
        static const char fail[] =
            "FAIL: same-line RISC-V updates lost an update\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }
    for (unsigned i = 60; i < 68; ++i) {
        if (shared.u[i] != 0xa5) {
            static const char fail[] =
                "FAIL: straddling RISC-V store was torn\n";
            rv_out(fail, sizeof(fail) - 1);
            rv_finish(1);
        }
    }
    for (unsigned i = 68; i < 76; ++i) {
        if (shared.u[i] != 0x5a) {
            static const char fail[] =
                "FAIL: same-line RISC-V store was lost\n";
            rv_out(fail, sizeof(fail) - 1);
            rv_finish(1);
        }
    }

    static const char pass[] =
        "PASS: RISC-V partial-line and false-sharing updates preserved\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
