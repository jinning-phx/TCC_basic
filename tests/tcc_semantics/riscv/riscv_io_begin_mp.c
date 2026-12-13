/*
 * Two-core I/O permission test: a token-holding reader must not roll back
 * when another core attempts to commit a write to the same input.
 */

#include "riscv_testlib.h"

struct Shared
{
    volatile uint64_t start;
    volatile uint64_t input;
    volatile uint64_t io_result;
    volatile uint64_t child_done;
} __attribute__((aligned(64)));

static struct Shared shared = {0, 7, 0, 0};
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    rv_spin(5000);
    m5_tm_begin();
    shared.input = 42;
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
    m5_tm_begin();
    while (!m5_tm_io_begin()) {
    }
    const uint64_t value = shared.input;
    rv_spin(20000);
    shared.io_result = value;
    while (!m5_tm_commit()) {
    }
    while (!shared.child_done) {
    }

    if (shared.io_result != 7 || shared.input != 42) {
        static const char fail[] =
            "FAIL: RISC-V I/O transaction rolled back or ordered wrongly\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V I/O transaction held permission without rollback\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE(child_main, parent_main, clone_failed, child_stack);
