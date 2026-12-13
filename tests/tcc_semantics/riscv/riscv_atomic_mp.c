/*
 * Two-core RISC-V compatibility-path AMO stress.
 *
 * Both threads issue AMOADD.D operations on one clean TCC cache line. The
 * sequencer's per-line compatibility-RMW serialization must prevent either
 * core from computing the update from the same stale clean snapshot.
 */

#include <stdint.h>

#include <gem5/m5ops.h>

#define SYS_write 64
#define SYS_exit 93
#define SYS_clone 220
#define TXNS 64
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
run_amos(void)
{
    for (uint64_t i = 0; i < TXNS; ++i) {
        __atomic_fetch_add(&counter, 1, __ATOMIC_SEQ_CST);
    }
}

void __attribute__((noreturn))
child_main(void)
{
    run_amos();
    child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    run_amos();
    while (!child_done) {
    }

    if (counter != 2 * TXNS) {
        static const char fail[] =
            "FAIL: two-core RISC-V AMOs lost an update\n";
        output(fail, sizeof(fail) - 1);
        finish(2);
    }

    static const char pass[] =
        "PASS: two-core RISC-V AMO serialization correct\n";
    output(pass, sizeof(pass) - 1);
    finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    static const char fail[] = "FAIL: RISC-V atomic clone failed\n";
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
