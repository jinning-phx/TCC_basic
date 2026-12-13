/*
 * Two-core RISC-V TCC commit/conflict test.
 *
 * Both threads run read-modify-write transactions on one counter. Rollback
 * must restore the RV64 integer checkpoint and the final value must equal
 * twice the per-thread transaction count.
 */

#include <stdint.h>

#include <gem5/m5ops.h>

#define SYS_write 64
#define SYS_exit 93
#define SYS_clone 220
#define TXNS 32
#define CHILD_STACK_BYTES (64 * 1024)
#define CLONE_SHARED_FLAGS 0x10f00

static volatile uint64_t counter;
static volatile uint64_t child_done;
static unsigned char child_stack[CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static long
syscall5(long number, long arg0, long arg1, long arg2, long arg3, long arg4)
{
    register long a0 __asm__("a0") = arg0;
    register long a1 __asm__("a1") = arg1;
    register long a2 __asm__("a2") = arg2;
    register long a3 __asm__("a3") = arg3;
    register long a4 __asm__("a4") = arg4;
    register long a7 __asm__("a7") = number;
    __asm__ volatile("ecall"
                     : "+r"(a0)
                     : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a7)
                     : "memory");
    return a0;
}

static void
output(const char *message, uint64_t length)
{
    syscall5(SYS_write, 1, (long)message, length, 0, 0);
}

static void __attribute__((noreturn))
finish(long status)
{
    m5_exit(0);
    syscall5(SYS_exit, status, 0, 0, 0, 0);
    __builtin_unreachable();
}

static void
run_transactions(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        m5_tm_begin();
        const uint64_t value = counter;
        counter = value + 1;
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
    run_transactions();
    while (!child_done) {
    }

    if (counter != 2 * TXNS) {
        static const char fail[] =
            "FAIL: two-core RISC-V transactions lost an update\n";
        output(fail, sizeof(fail) - 1);
        finish(2);
    }

    static const char pass[] =
        "PASS: two-core RISC-V TCC commit and rollback correct\n";
    output(pass, sizeof(pass) - 1);
    finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    static const char fail[] = "FAIL: RISC-V clone failed\n";
    output(fail, sizeof(fail) - 1);
    finish(1);
}

/*
 * The clone syscall returns twice.  The child has a new stack, so it must not
 * return through the C wrapper's parent-stack frame.
 */
void __attribute__((naked, noreturn))
clone_split(void)
{
    __asm__ volatile(
        ".option push\n"
        ".option norelax\n"
        "lla gp, __global_pointer$\n"
        ".option pop\n"
        "li a7, 220\n"
        "li a0, 0x10f00\n"
        "lla a1, child_stack\n"
        "li t0, 65536\n"
        "add a1, a1, t0\n"
        "li a2, 0\n"
        "li a3, 0\n"
        "li a4, 0\n"
        "ecall\n"
        "bltz a0, 3f\n"
        "beqz a0, 2f\n"
        "tail parent_main\n"
        "2: tail child_main\n"
        "3: tail clone_failed\n");
}

void
_start(void)
{
    clone_split();
}
