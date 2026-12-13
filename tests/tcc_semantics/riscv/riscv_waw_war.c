/*
 * WAW/WAR conflicts must be resolved by commit order.
 */

#include "riscv_testlib.h"

#ifndef TXNS
#define TXNS 200
#endif

struct Shared
{
    volatile uint64_t x;
    uint8_t pad0[56];
    volatile uint64_t c0;
    uint8_t pad1[56];
    volatile uint64_t c1;
    uint8_t pad2[56];
    volatile uint64_t start;
    uint8_t pad3[56];
    volatile uint64_t child_done;
    uint8_t pad4[56];
} __attribute__((aligned(64)));

static struct Shared shared;
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static void
run_read_write(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        const uint64_t value = shared.x;
        rv_spin(64);
        shared.x = value + 1;
        shared.c0 = shared.c0 + 1;
        while (!m5_tm_commit()) {
        }
    }
}

static void
run_write(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        shared.x = shared.x + 1000;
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
    run_write();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;
    run_read_write();
    while (!shared.child_done) {
    }

    if (shared.c0 != TXNS || shared.c1 != TXNS) {
        static const char fail[] =
            "FAIL: RISC-V WAR/WAW transaction did not commit once\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }
    if (shared.x != shared.c0 + 1000 * shared.c1) {
        static const char fail[] =
            "FAIL: RISC-V WAR/WAW handling lost an update\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V WAR/WAW conflicts resolved by commit order\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
