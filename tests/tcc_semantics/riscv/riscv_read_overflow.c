/*
 * Read-set overflow test: the transaction reads more distinct lines than the
 * tracked primary and victim read sets can hold.
 */

#include "riscv_testlib.h"

#ifndef LINES
#define LINES 512
#endif

static volatile uint64_t values[LINES * 8] __attribute__((aligned(64)));
static volatile uint64_t total;

void
_start(void)
{
    for (uint64_t i = 0; i < LINES; ++i)
        values[i * 8] = i + 1;

    m5_tm_begin();
    uint64_t sum = 0;
    for (uint64_t i = 0; i < LINES; ++i)
        sum += values[i * 8];
    total = sum;
    while (!m5_tm_commit()) {
    }

    if (total != (LINES * (LINES + 1)) / 2) {
        static const char fail[] =
            "FAIL: RISC-V read-set overflow corrupted the transaction\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V read-set overflow handled correctly\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}
