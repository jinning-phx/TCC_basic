#include <stdint.h>
#include "m5op.h"

#define CHILD_STACK_BYTES (64 * 1024)

static long syscall3(long n, long a, long b, long c)
{
    register long rax __asm__("rax") = n;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    __asm__ volatile("syscall" : "+a"(rax) :
                     "D"(rdi), "S"(rsi), "d"(rdx) :
                     "rcx", "r11", "memory");
    return rax;
}

static void print(const char *s, uint64_t n) { syscall3(1, 1, (long)s, n); }
static void __attribute__((noreturn)) done(long c)
{
    syscall3(60, c, 0, 0);
    __builtin_unreachable();
}

struct Pair {
    volatile uint64_t keep;
    volatile uint64_t update;
} __attribute__((aligned(64)));

static struct Pair pair = {1, 2};
static struct Pair owner_transfer = {3, 4};
static uint8_t child_stack[CHILD_STACK_BYTES] __attribute__((aligned(16)));

void __attribute__((noreturn)) child_main(void)
{
    m5_tm_begin();
    pair.update = 9;
    while (!m5_tm_commit()) {}
    if (pair.keep != 7 || pair.update != 9) {
        static const char e[] = "FAIL: cross-core partial commit lost dirty bytes\n";
        print(e, sizeof(e) - 1);
        m5_fail(0, 1);
    }

    /* Exercise the M->I owner transfer path independently of the TCC line. */
    owner_transfer.update = 21;
    if (owner_transfer.keep != 13 || owner_transfer.update != 21) {
        static const char e[] = "FAIL: dirty owner transfer lost cache-line data\n";
        print(e, sizeof(e) - 1);
        m5_fail(0, 2);
    }
    {
        static const char p[] = "PASS: TCC partial commit and dirty owner transfers preserved data\n";
        print(p, sizeof(p) - 1);
    }
    m5_exit(0);
    done(0);
}

void __attribute__((noreturn)) parent_main(void) { while (1) {} }
void __attribute__((noreturn)) clone_failed(void) { done(2); }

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

void _start(void)
{
    pair.keep = 7;
    owner_transfer.keep = 13;
    clone_split();
}
