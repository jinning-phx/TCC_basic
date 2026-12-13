/*
 * Shared freestanding helpers for RV64 TCC semantic tests.
 */

#ifndef __TCC_SEMANTICS_RISCV_TESTLIB_H__
#define __TCC_SEMANTICS_RISCV_TESTLIB_H__

#include <stdint.h>

#include <gem5/m5ops.h>

#define RV_SYS_write 64
#define RV_SYS_exit 93
#define RV_CHILD_STACK_BYTES (64 * 1024)
#define RV_CLONE_SHARED_FLAGS 0x10f00

static inline long
rv_syscall6(long number, long a0, long a1, long a2, long a3, long a4,
            long a5)
{
    register long r_a0 __asm__("a0") = a0;
    register long r_a1 __asm__("a1") = a1;
    register long r_a2 __asm__("a2") = a2;
    register long r_a3 __asm__("a3") = a3;
    register long r_a4 __asm__("a4") = a4;
    register long r_a5 __asm__("a5") = a5;
    register long r_a7 __asm__("a7") = number;
    __asm__ volatile("ecall"
                     : "+r"(r_a0)
                     : "r"(r_a1), "r"(r_a2), "r"(r_a3), "r"(r_a4),
                       "r"(r_a5), "r"(r_a7)
                     : "memory");
    return r_a0;
}

static inline void
rv_out(const char *message, uint64_t length)
{
    rv_syscall6(RV_SYS_write, 1, (long)message, length, 0, 0, 0);
}

static inline void
rv_out_u64(uint64_t value)
{
    char buffer[21];
    unsigned index = sizeof(buffer);
    buffer[--index] = '\0';
    do {
        buffer[--index] = '0' + value % 10;
        value /= 10;
    } while (value);
    rv_out(buffer + index, sizeof(buffer) - index - 1);
}

static inline void __attribute__((noreturn))
rv_finish(long status)
{
    if (status == 0)
        m5_exit(0);
    else
        m5_fail(0, status);
    rv_syscall6(RV_SYS_exit, status, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

/* Register-only delay: no memory traffic and no system calls. */
static void __attribute__((noinline))
rv_spin(uint64_t iterations)
{
    while (iterations) {
        __asm__ volatile("addi %0, %0, -1" : "+r"(iterations));
    }
}

/*
 * The clone syscall returns twice.  A C wrapper cannot return through the
 * parent's old stack frame after the child switches stacks, so branch directly
 * to the parent or child entry from assembly.
 */
#define RV_DEFINE_CLONE_SPLIT( \
    child_entry, parent_entry, failure_entry, stack_symbol) \
    void __attribute__((naked, noreturn)) clone_split(void) \
    { \
        __asm__ volatile( \
            ".option push\n" \
            ".option norelax\n" \
            "lla gp, __global_pointer$\n" \
            ".option pop\n" \
            "li a7, 220\n" \
            "li a0, 0x10f00\n" \
            "lla a1, " #stack_symbol "\n" \
            "li t0, 65536\n" \
            "add a1, a1, t0\n" \
            "li a2, 0\n" \
            "li a3, 0\n" \
            "li a4, 0\n" \
            "ecall\n" \
            "bltz a0, 3f\n" \
            "beqz a0, 2f\n" \
            "tail " #parent_entry "\n" \
            "2: tail " #child_entry "\n" \
            "3: tail " #failure_entry "\n"); \
    }

#define RV_DEFINE_CLONE( \
    child_entry, parent_entry, failure_entry, stack_symbol) \
    RV_DEFINE_CLONE_SPLIT( \
        child_entry, parent_entry, failure_entry, stack_symbol) \
    void _start(void) \
    { \
        clone_split(); \
    }

#endif
