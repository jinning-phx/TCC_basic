/*
 * Acquire I/O commit permission before reading input.
 */

#include "riscv_testlib.h"

static volatile uint64_t input = 41;
static volatile uint64_t output;

void
_start(void)
{
    m5_tm_begin();
    while (!m5_tm_io_begin()) {
    }
    const uint64_t value = input;
    output = value + 1;
    while (!m5_tm_commit()) {
    }

    if (output != 42) {
        static const char fail[] =
            "FAIL: RISC-V I/O transaction produced a wrong result\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V I/O permission acquired before input\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}
