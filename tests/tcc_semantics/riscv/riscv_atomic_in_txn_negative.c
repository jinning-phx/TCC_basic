/*
 * Negative boundary test: an atomic RMW inside an active TCC transaction must
 * be rejected explicitly rather than applied irreversibly.
 */

#include "riscv_testlib.h"

static volatile uint64_t value = 1;

void
_start(void)
{
    m5_tm_begin();
    __atomic_fetch_add(&value, 1, __ATOMIC_SEQ_CST);
    m5_tm_abort();

    static const char fail[] =
        "FAIL: RISC-V atomic operation was allowed inside a transaction\n";
    rv_out(fail, sizeof(fail) - 1);
    rv_finish(1);
}
