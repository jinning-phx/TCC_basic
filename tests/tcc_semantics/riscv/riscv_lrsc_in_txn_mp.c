/*
 * Conflicting two-core transactional LR/SC updates.
 *
 * A failed SC restarts the transaction.  Successful LR/SC pairs still become
 * private TCC reads and writes, so commit arbitration and conflict rollback
 * must preserve one increment per transaction.
 */

#include <stdint.h>

#include "riscv_testlib.h"

#define TXNS 64

static volatile uint64_t counter __attribute__((aligned(8)));
static volatile uint64_t start;
static volatile uint64_t child_done;
static unsigned char child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static uint64_t
load_reserved(volatile uint64_t *address)
{
    uint64_t result;
    __asm__ volatile("lr.d %0, (%1)"
                     : "=r"(result) : "r"(address) : "memory");
    return result;
}

static uint64_t
store_conditional(volatile uint64_t *address, uint64_t new_value)
{
    uint64_t result;
    __asm__ volatile("sc.d %0, %2, (%1)"
                     : "=&r"(result)
                     : "r"(address), "r"(new_value)
                     : "memory");
    return result;
}

static void
run_transactions(void)
{
    while (!start) {
    }
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        const uint64_t old = load_reserved(&counter);
        if (store_conditional(&counter, old + 1) != 0)
            m5_tm_restart();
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
            "FAIL: transactional LR/SC lost an update; counter=";
        rv_out(message, sizeof(message) - 1);
        rv_out_u64(counter);
        rv_out("\n", 1);
        rv_finish(1);
    }

    static const char message[] =
        "PASS: transactional LR/SC updates commit exactly once\n";
    rv_out(message, sizeof(message) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    static const char message[] =
        "FAIL: transactional LR/SC clone failed\n";
    rv_out(message, sizeof(message) - 1);
    rv_finish(2);
}

RV_DEFINE_CLONE(
    child_main, parent_main, clone_failed, child_stack)
