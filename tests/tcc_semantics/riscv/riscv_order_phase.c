/*
 * Ordered sequence/phase commit test.
 */

#include "riscv_testlib.h"

#define SEQ 1

struct Shared
{
    volatile uint64_t start;
    volatile uint64_t counter;
    volatile uint64_t log[2];
    volatile uint64_t child_done;
} __attribute__((aligned(64)));

static struct Shared shared;
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    rv_spin(5000);
    m5_tm_begin_ordered(SEQ, 1);
    const uint64_t index = shared.counter;
    shared.log[index] = 1;
    shared.counter = index + 1;
    while (!m5_tm_commit()) {
    }
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;
    m5_tm_begin_ordered(SEQ, 0);
    const uint64_t index = shared.counter;
    shared.log[index] = 0;
    shared.counter = index + 1;
    rv_spin(20000);
    while (!m5_tm_commit()) {
    }
    while (!shared.child_done) {
    }

    if (shared.log[0] != 0 || shared.log[1] != 1 ||
        shared.counter != 2) {
        static const char fail[] =
            "FAIL: RISC-V ordered phases committed out of order\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V ordered phases committed in order\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
