/*
 * Conflicting two-core transactional AMOs.
 *
 * Both cores update one counter in independent transactions.  TCC must
 * serialize successful commits and roll back every younger attempt so the
 * final counter reflects exactly one AMO per successful transaction.
 */

#include <stdint.h>

#include "riscv_testlib.h"

#define TXNS 64

static volatile uint64_t counter __attribute__((aligned(8)));
static volatile uint64_t start;
static volatile uint64_t child_done;
static unsigned char child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static void
run_transactions(void)
{
    while (!start) {
    }
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        const uint64_t increment = 1;
        __atomic_fetch_add(&counter, increment, __ATOMIC_SEQ_CST);
        for (volatile unsigned delay = 0; delay < 32; ++delay) {
        }
        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    run_transactions();
    child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    counter = 0;
    start = 1;
    run_transactions();
    while (!child_done) {
    }
    if (counter != 2 * (uint64_t)TXNS) {
        static const char message[] =
            "FAIL: conflicting transactional AMOs lost an update; counter=";
        rv_out(message, sizeof(message) - 1);
        rv_out_u64(counter);
        rv_out("\n", 1);
        rv_finish(1);
    }

    static const char message[] =
        "PASS: conflicting transactional AMOs commit exactly once\n";
    rv_out(message, sizeof(message) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    static const char message[] =
        "FAIL: transactional atomic clone failed\n";
    rv_out(message, sizeof(message) - 1);
    rv_finish(2);
}

RV_DEFINE_CLONE(
    child_main, parent_main, clone_failed, child_stack)
