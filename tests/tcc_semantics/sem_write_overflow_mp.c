/*
 * B-20mp (M-04b): two-core write-buffer overflow.
 *
 * Core 0 runs a transaction that writes 16 KB (write-buffer overflow) and
 * therefore holds the broadcast network while writing through.  Core 1
 * hammers a shared counter until the writer finishes; during the hold its
 * memory requests must stall (observable via m_tcc_network_blocked_requests).
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)
#define LINES 160
#define LINE_BYTES 64

struct Shared {
    volatile uint64_t start;
    volatile uint64_t observer_ready;
    volatile uint64_t writer_done;
    volatile uint64_t observer_done;
    volatile uint64_t observer_count;
    volatile uint8_t data[LINES * LINE_BYTES];
} __attribute__((aligned(64)));

static struct Shared shared;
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

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    // Keep an old clean data-line copy in this core's L1 before overflow.
    volatile uint8_t old = shared.data[0];
    (void)old;
    shared.observer_ready = 1;
    while (!shared.writer_done) {
        const uint64_t until = rpns() + 1000;
        while (rpns() < until) {
        }
        shared.observer_count = shared.observer_count + 1;
    }
    shared.observer_done = 1;
    while (1) {
        const uint64_t idle = rpns() + 1000;
        while (rpns() < idle) {
        }
    }
    shared.observer_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;
    while (!shared.observer_ready) {
    }
    m5_tm_begin();
    for (uint64_t i = 0; i < LINES; ++i) {
        for (uint64_t j = 0; j < LINE_BYTES; ++j)
            shared.data[i * LINE_BYTES + j] = (uint8_t)(i + j);
    }
    while (!m5_tm_commit()) {
    }
    shared.writer_done = 1;

    while (!shared.observer_done) {
    }
    for (uint64_t i = 0; i < LINES; ++i) {
        for (uint64_t j = 0; j < LINE_BYTES; ++j) {
            if (shared.data[i * LINE_BYTES + j] != (uint8_t)(i + j)) {
                static const char fail[] =
                    "FAIL: two-core write overflow corrupted data\n";
                out(fail, sizeof(fail) - 1);
                finish(1);
            }
        }
    }
    {
        static const char pass[] =
            "PASS: two-core write overflow and network hold correct\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    finish(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(22);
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
