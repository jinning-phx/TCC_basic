/*
 * Two-thread random transaction tester with a deterministic final state.
 */

#include "riscv_testlib.h"

#define NW 64

#ifndef TXNS
#define TXNS 200
#endif

#ifndef TXN_SALT
#define TXN_SALT 0
#endif

struct Shared
{
    volatile uint64_t counters[NW];
    uint8_t pad0[64];
    volatile uint64_t start;
    uint8_t pad1[56];
    volatile uint64_t child_done;
    uint8_t pad2[56];
    volatile uint64_t txn_count[16];
} __attribute__((aligned(64)));

static struct Shared shared;
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static inline uint64_t
mix(uint64_t value)
{
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

static inline uint64_t
txn_seed(unsigned thread, uint64_t transaction)
{
    return mix((((uint64_t)thread) << 32) ^ (transaction + 1) ^
               (uint64_t)TXN_SALT);
}

static void
run_transactions(unsigned thread)
{
    for (uint64_t transaction = 0; transaction < TXNS; ++transaction) {
        uint64_t seed = txn_seed(thread, transaction);
        const unsigned accesses = 1 + (seed & 15u);
        m5_tm_begin();
        for (unsigned j = 0; j < accesses; ++j) {
            seed = mix(seed + j + 1);
            const uint64_t index = seed & (NW - 1);
            const uint64_t value = shared.counters[index];
            rv_spin(16);
            shared.counters[index] = value + 1;
        }
        shared.txn_count[thread * 8] =
            shared.txn_count[thread * 8] + 1;
        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    run_transactions(1);
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t expected[NW];
    for (unsigned i = 0; i < NW; ++i)
        expected[i] = 0;

    shared.start = 1;
    run_transactions(0);
    while (!shared.child_done) {
    }

    for (unsigned thread = 0; thread < 2; ++thread) {
        for (uint64_t transaction = 0; transaction < TXNS; ++transaction) {
            uint64_t seed = txn_seed(thread, transaction);
            const unsigned accesses = 1 + (seed & 15u);
            for (unsigned j = 0; j < accesses; ++j) {
                seed = mix(seed + j + 1);
                ++expected[seed & (NW - 1)];
            }
        }
    }

    for (unsigned i = 0; i < NW; ++i) {
        if (shared.counters[i] != expected[i]) {
            static const char fail[] =
                "FAIL: RISC-V random tester found a lost update\n";
            rv_out(fail, sizeof(fail) - 1);
            rv_finish(1);
        }
    }
    if (shared.txn_count[0] != TXNS ||
        shared.txn_count[8] != TXNS) {
        static const char fail[] =
            "FAIL: RISC-V random tester transaction count mismatch\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V random transaction tester\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
