#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)
#define CELL_COUNT 8
#define ORIGINAL_LAST 107
#define TRANSIENT_LAST 1007

struct Cell {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct Cell cells[CELL_COUNT] = {
    {100, {0}}, {101, {0}}, {102, {0}}, {103, {0}},
    {104, {0}}, {105, {0}}, {106, {0}}, {107, {0}}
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
    __asm__ volatile("syscall"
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

static void
out_u64(uint64_t value)
{
    char digits[24];
    uint64_t index = sizeof(digits);
    do {
        digits[--index] = '0' + value % 10;
        value /= 10;
    } while (value != 0);
    out(digits + index, sizeof(digits) - index);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    uint64_t seen;
    uint64_t delay;
    uint64_t start_ns = rpns() + 5000;
    while (rpns() < start_ns) {
    }

    m5_tm_begin();
    seen = cells[CELL_COUNT - 1].value;
    if (seen == TRANSIENT_LAST) {
        static const char trace[] =
            "TRACE: observer loaded the writer's transient write-through value\n";
        out(trace, sizeof(trace) - 1);
    }
    for (delay = 0; delay < 200000; ++delay)
        __asm__ volatile("" ::: "memory");
    while (!m5_tm_commit()) {
    }

    if (seen != ORIGINAL_LAST) {
        static const char fail[] =
            "FAIL: observer committed a transient value after writer rollback\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 1);
        finish(1);
    }

    {
        static const char pass[] =
            "PASS: transient reader was rolled back and committed only restored data\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
parent_main(void)
{
    uint64_t i;
    uint64_t delay;
    uint64_t start_ns = rpns() + 100;
    while (rpns() < start_ns) {
    }

    m5_tm_begin();
    for (i = 0; i < CELL_COUNT; ++i)
        cells[i].value = 1000 + i;

    for (delay = 0; delay < 100000; ++delay)
        __asm__ volatile("" ::: "memory");
    m5_tm_abort();

    for (i = 0; i < CELL_COUNT; ++i) {
        if (cells[i].value != 100 + i) {
            static const char prefix[] =
                "FAIL: writer rollback mismatch at cell ";
            static const char middle[] = ", observed ";
            static const char newline[] = "\n";
            out(prefix, sizeof(prefix) - 1);
            out_u64(i);
            out(middle, sizeof(middle) - 1);
            out_u64(cells[i].value);
            out(newline, sizeof(newline) - 1);
            m5_fail(0, 2);
            finish(2);
        }
    }
    while (1) {
    }
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(10);
}

void clone_split(void);
__asm__(
    ".global clone_split\n"
    ".type clone_split,@function\n"
    "clone_split:\n"
    "mov $56,%rax\n"
    "mov $0x10f00,%rdi\n"
    "lea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\n"
    "xor %r10d,%r10d\n"
    "xor %r8d,%r8d\n"
    "xor %r9d,%r9d\n"
    "syscall\n"
    "test %rax,%rax\n"
    "js clone_failed\n"
    "jz 1f\n"
    "jmp parent_main\n"
    "1: sub $8,%rsp\n"
    "jmp child_main\n"
    ".size clone_split,.-clone_split\n");

void
_start(void)
{
    clone_split();
}
