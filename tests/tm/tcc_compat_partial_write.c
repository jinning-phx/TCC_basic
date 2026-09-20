#include <stdint.h>
#include "m5op.h"

#define CHILD_STACK_BYTES (64 * 1024)
#define SPIN_LIMIT 1000000UL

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
static void __attribute__((noreturn)) done(long code)
{
    syscall3(60, code, 0, 0);
    __builtin_unreachable();
}

struct Pair {
    volatile uint64_t first;
    volatile uint64_t second;
} __attribute__((aligned(64)));

struct Flag {
    volatile uint64_t value;
    uint8_t pad[56];
} __attribute__((aligned(64)));

static struct Pair pair = {1, 2};
static struct Flag parent_ready;
static struct Flag child_ready;
static struct Flag parent_done;
static struct Flag read_phase_ready;
static volatile uint64_t collision_target __attribute__((aligned(64))) = 3;
static uint8_t child_stack[CHILD_STACK_BYTES]
    __attribute__((used, aligned(16)));

static void wait_nonzero(volatile uint64_t *value)
{
    while (!*value) {
        __asm__ volatile("pause" ::: "memory");
    }
}

void __attribute__((noreturn)) child_main(void)
{
    volatile uint64_t snapshot = pair.first + pair.second + collision_target;
    (void)snapshot;
    child_ready.value = 1;
    wait_nonzero(&parent_ready.value);

    pair.second = 0x2222222222222222ULL;
    wait_nonzero(&parent_done.value);

    for (unsigned long i = 0; i < SPIN_LIMIT; ++i) {
        if (pair.first == 0x1111111111111111ULL &&
            pair.second == 0x2222222222222222ULL) {
            read_phase_ready.value = 1;
            for (unsigned long j = 0; j < SPIN_LIMIT; ++j) {
                if (collision_target == 0x3333333333333333ULL) {
                    static const char pass[] =
                        "PASS: partial writes and write/read collision preserved data\n";
                    print(pass, sizeof(pass) - 1);
                    m5_exit(0);
                    done(0);
                }
            }
            break;
        }
    }

    {
        static const char fail[] =
            "FAIL: partial-write or write/read collision lost data\n";
        print(fail, sizeof(fail) - 1);
    }
    m5_fail(0, 1);
    done(1);
}

void __attribute__((noreturn)) parent_main(void)
{
    volatile uint64_t snapshot = pair.first + pair.second + collision_target;
    (void)snapshot;
    parent_ready.value = 1;
    wait_nonzero(&child_ready.value);
    pair.first = 0x1111111111111111ULL;
    parent_done.value = 1;
    wait_nonzero(&read_phase_ready.value);
    collision_target = 0x3333333333333333ULL;
    while (1) {
        __asm__ volatile("pause" ::: "memory");
    }
}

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

void _start(void) { clone_split(); }
