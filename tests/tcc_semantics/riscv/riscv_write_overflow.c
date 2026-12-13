/*
 * Write-buffer overflow test: write 256 complete lines, exceeding the default
 * private write-buffer capacity.
 */

#include "riscv_testlib.h"

#ifndef LINES
#define LINES 256
#endif

#define LINE_BYTES 64

static volatile uint8_t data[LINES * LINE_BYTES]
    __attribute__((aligned(64)));

void
_start(void)
{
    m5_tm_begin();
    for (uint64_t i = 0; i < LINES; ++i) {
        for (uint64_t j = 0; j < LINE_BYTES; ++j)
            data[i * LINE_BYTES + j] = (uint8_t)(i + j);
    }
    while (!m5_tm_commit()) {
    }

    for (uint64_t i = 0; i < LINES; ++i) {
        for (uint64_t j = 0; j < LINE_BYTES; ++j) {
            if (data[i * LINE_BYTES + j] != (uint8_t)(i + j)) {
                static const char fail[] =
                    "FAIL: RISC-V write overflow corrupted transaction data\n";
                rv_out(fail, sizeof(fail) - 1);
                rv_finish(1);
            }
        }
    }

    static const char pass[] =
        "PASS: RISC-V write-buffer overflow handled correctly\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}
