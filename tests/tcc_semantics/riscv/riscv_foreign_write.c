/*
 * A nontransactional write hitting an active transaction's read set must doom
 * that transaction and force it to re-execute.
 */

#include "riscv_testlib.h"

#define PARENT_DELAY 100000u
#define CHILD_WINDOW 1000000u
#define FOREIGN_DELTA 1000u
#define EXPECTED (FOREIGN_DELTA + 1u)

struct Shared
{
    volatile uint64_t x;
    uint8_t pad0[56];
    volatile uint64_t y;
    uint8_t pad1[56];
    volatile uint64_t start;
    uint8_t pad2[56];
    volatile uint64_t child_done;
    uint8_t pad3[56];
} __attribute__((aligned(64)));

static struct Shared shared;
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    m5_tm_begin();
    const uint64_t value = shared.x;
    rv_spin(CHILD_WINDOW);
    shared.x = value + 1;
    shared.y = value + 1;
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
    rv_spin(PARENT_DELAY);
    shared.x = shared.x + FOREIGN_DELTA;
    while (!shared.child_done) {
    }

    if (shared.x != EXPECTED || shared.y != EXPECTED) {
        static const char fail[] =
            "FAIL: RISC-V foreign write was not honoured (x=";
        rv_out(fail, sizeof(fail) - 1);
        rv_out_u64(shared.x);
        rv_out(", y=", 4);
        rv_out_u64(shared.y);
        rv_out(")\n", 2);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V foreign write doomed the active transaction\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
