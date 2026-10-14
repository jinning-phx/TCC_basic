#include <stdint.h>

#include "m5op.h"

#define SYS_write 1
#define SYS_clone 56
#define SYS_exit 60
#define SYS_arch_prctl 158

#define ARCH_SET_GS 0x1001
#define ARCH_SET_FS 0x1002

#define CHILD_STACK_BYTES (64 * 1024)

struct Cell {
    volatile uint64_t value;
    uint8_t pad[56];
} __attribute__((aligned(64)));

struct SegmentProbe {
    uint64_t marker;
    uint8_t pad[56];
} __attribute__((aligned(64)));

static struct Cell input = {1, {0}};
static struct Cell output = {0, {0}};
static struct SegmentProbe baseline_fs = {
    UINT64_C(0x46535f4241534501), {0}
};
static struct SegmentProbe baseline_gs = {
    UINT64_C(0x47535f4241534502), {0}
};
static struct SegmentProbe poison_fs = {
    UINT64_C(0x46535f504f495301), {0}
};
static struct SegmentProbe poison_gs = {
    UINT64_C(0x47535f504f495302), {0}
};
static uint8_t child_stack[CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

static long
syscall6(long n, long a, long b, long c, long d, long e, long f)
{
    register long rax __asm__("rax") = n;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    __asm__ volatile(
        "syscall"
        : "+a"(rax)
        : "D"(rdi), "S"(rsi), "d"(rdx),
          "r"(r10), "r"(r8), "r"(r9)
        : "rcx", "r11", "memory");
    return rax;
}

static void
out(const char *message, uint64_t length)
{
    syscall6(SYS_write, 1, (long)message, length, 0, 0, 0);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

static inline __attribute__((always_inline)) uint64_t
read_fs_marker(void)
{
    uint64_t value;
    __asm__ volatile("movq %%fs:0, %0" : "=r"(value) : : "memory");
    return value;
}

static inline __attribute__((always_inline)) uint64_t
read_gs_marker(void)
{
    uint64_t value;
    __asm__ volatile("movq %%gs:0, %0" : "=r"(value) : : "memory");
    return value;
}

static inline __attribute__((always_inline)) int
set_segment_bases(struct SegmentProbe *fs, struct SegmentProbe *gs)
{
    long fs_status = syscall6(
        SYS_arch_prctl, ARCH_SET_FS, (long)fs, 0, 0, 0, 0);
    long gs_status = syscall6(
        SYS_arch_prctl, ARCH_SET_GS, (long)gs, 0, 0, 0, 0);
    return fs_status == 0 && gs_status == 0;
}

static inline __attribute__((always_inline, noreturn)) void
wait_for_conflict(void)
{
    __asm__ volatile(
        "1:\n\t"
        "pause\n\t"
        "jmp 1b"
        :
        :
        : "memory");
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t seen;
    uint64_t fs_value;
    uint64_t gs_value;
    int leaked;

    /*
     * gem5 v25 does not implement the user-mode FSGSBASE instructions.
     * arch_prctl is used only as a test stimulus to modify the two registers;
     * the activation and restore oracles are real FS/GS-relative loads.
     */
    if (!set_segment_bases(&baseline_fs, &baseline_gs) ||
        read_fs_marker() != baseline_fs.marker ||
        read_gs_marker() != baseline_gs.marker) {
        static const char fail[] =
            "FAIL: could not establish baseline FS/GS bases\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 4);
        finish(4);
    }

    m5_tm_begin();

    /* These are the first segment-base observations on every run/retry. */
    fs_value = read_fs_marker();
    gs_value = read_gs_marker();
    leaked = fs_value != baseline_fs.marker ||
             gs_value != baseline_gs.marker;

    seen = input.value;
    if (!leaked && seen < 5) {
        if (!set_segment_bases(&poison_fs, &poison_gs) ||
            read_fs_marker() != poison_fs.marker ||
            read_gs_marker() != poison_gs.marker) {
            static const char fail[] =
                "FAIL: FS/GS poison did not become architecturally visible\n";
            out(fail, sizeof(fail) - 1);
            m5_fail(0, 3);
            finish(3);
        }
        wait_for_conflict();
    }

    output.value = seen + 100;
    while (!m5_tm_commit()) {
    }

    if (leaked || seen != 5 || output.value != 105) {
        static const char fail[] =
            "FAIL: rollback leaked FS/GS base state\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 2);
        finish(2);
    }

    {
        static const char pass[] =
            "PASS: conflict rollback restored FS/GS base state\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t value;
    uint64_t start = rpns() + 200;

    while (rpns() < start) {
    }
    for (value = 2; value <= 5; ++value) {
        uint64_t delay;
        m5_tm_begin();
        input.value = value;
        while (!m5_tm_commit()) {
        }
        delay = rpns() + 2500;
        while (rpns() < delay) {
        }
    }
    while (1) {
    }
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(11);
}

__asm__(
    ".global _start\n"
    ".type _start,@function\n"
    "_start:\n"
    "mov $56,%rax\n"
    "mov $0x10f00,%rdi\n"
    "lea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\n"
    "xor %r10d,%r10d\n"
    "xor %r8d,%r8d\n"
    "xor %r9d,%r9d\n"
    "syscall\n"
    "test %rax,%rax\n"
    "js 1f\n"
    "jz 2f\n"
    "sub $8,%rsp\n"
    "jmp parent_main\n"
    "2: sub $8,%rsp\n"
    "jmp child_main\n"
    "1: sub $8,%rsp\n"
    "jmp clone_failed\n"
    ".size _start,.-_start\n");
