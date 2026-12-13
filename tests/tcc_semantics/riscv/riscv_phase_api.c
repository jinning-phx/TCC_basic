/*
 * Public phase API barrier test.
 */

#include "riscv_testlib.h"

struct Shared
{
    volatile uint64_t start;
    volatile uint64_t count;
    volatile uint64_t log[4];
    volatile uint64_t child_done;
} __attribute__((aligned(64)));

static struct Shared shared;
static uint8_t child_stack[RV_CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static void
phase_write(uint64_t phase)
{
    m5_tm_begin_phase();
    const uint64_t index = shared.count;
    shared.log[index] = phase;
    shared.count = index + 1;
    while (!m5_tm_commit()) {
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    phase_write(0);
    m5_tm_phase_barrier();
    phase_write(1);
    m5_tm_phase_barrier();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;
    phase_write(0);
    m5_tm_phase_barrier();
    phase_write(1);
    m5_tm_phase_barrier();
    while (!shared.child_done) {
    }

    if (shared.count != 4 || shared.log[0] != 0 ||
        shared.log[1] != 0 || shared.log[2] != 1 ||
        shared.log[3] != 1) {
        static const char fail[] =
            "FAIL: RISC-V phase API order or data\n";
        rv_out(fail, sizeof(fail) - 1);
        rv_finish(1);
    }

    static const char pass[] =
        "PASS: RISC-V phase API barrier and data\n";
    rv_out(pass, sizeof(pass) - 1);
    rv_finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    rv_finish(22);
}

RV_DEFINE_CLONE_SPLIT(
    child_main, parent_main, clone_failed, child_stack);

/*
 * RV_DEFINE_CLONE emits _start.  Barrier initialization must happen before
 * clone, so override the generated behavior with a local entry function.
 */
void
_start(void)
{
    m5_tm_barrier_init(2);
    clone_split();
}
