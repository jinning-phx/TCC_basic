#include <stdint.h>

#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CLONE_PTHREAD_FLAGS 0x10f00
#define CHILD_STACK_BYTES (64 * 1024)

struct SharedLine {
    volatile uint64_t ordinary_word;
    volatile uint64_t transaction_word;
    uint8_t pad[48];
} __attribute__((aligned(64)));

static struct SharedLine shared_line = {0x1111, 0x2222, {0}};
static volatile uint64_t writer_done __attribute__((aligned(64)));
static uint8_t child_stack[CHILD_STACK_BYTES]
    __attribute__((aligned(16), used));

/* M5OP_RESERVED1 (0x55) is a verification-only state query in this build. */
static __inline__ __attribute__((always_inline)) uint64_t
tcc_test_pretoken_ready(uint64_t context_id)
{
    uint64_t result;
    register uint64_t rdi __asm__("rdi") = context_id;
    __asm__ __volatile__(".byte 0x0f, 0x04; .word 0x55"
                         : "=a"(result) : "D"(rdi) : "memory");
    return result;
}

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
done(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    const uint64_t deadline = rpns() + 5000000;

    while (!tcc_test_pretoken_ready(0)) {
        if (rpns() > deadline) {
            static const char fail[] =
                "FAIL: pre-token verification gate was not observed\n";
            out(fail, sizeof(fail) - 1);
            m5_fail(0, 31);
            done(31);
        }
    }

    /* Update a byte range absent from the transaction's private write set. */
    shared_line.ordinary_word = 0xaaaa;
    __asm__ volatile("mfence" ::: "memory");
    writer_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    m5_tm_begin();
    shared_line.transaction_word = 0xbbbb;
    while (!m5_tm_commit()) {
    }

    while (!writer_done) {
    }
    if (shared_line.ordinary_word != 0xaaaa ||
        shared_line.transaction_word != 0xbbbb) {
        static const char fail[] =
            "FAIL: partial-line commit lost a post-snapshot ordinary write\n";
        out(fail, sizeof(fail) - 1);
        m5_fail(0, 32);
        done(32);
    }

    {
        static const char pass[] =
            "PASS: stale partial-line snapshot was rebuilt before token grant\n";
        out(pass, sizeof(pass) - 1);
    }
    m5_exit(0);
    done(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    done(11);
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
