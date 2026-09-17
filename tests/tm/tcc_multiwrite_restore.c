#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_clone 56
#define CLONE_PTHREAD_FLAGS 0x10f00
#define CHILD_STACK_BYTES (64 * 1024)

struct Cell { volatile uint64_t value; uint8_t pad[56]; }
    __attribute__((aligned(64)));
static struct Cell input = {1, {0}};
static struct Cell output = {0, {0}};
static uint8_t child_stack[CHILD_STACK_BYTES] __attribute__((aligned(16), used));

static long syscall6(long n,long a,long b,long c,long d,long e,long f)
{
    register long rax __asm__("rax")=n;
    register long rdi __asm__("rdi")=a;
    register long rsi __asm__("rsi")=b;
    register long rdx __asm__("rdx")=c;
    register long r10 __asm__("r10")=d;
    register long r8 __asm__("r8")=e;
    register long r9 __asm__("r9")=f;
    __asm__ volatile("syscall":"+a"(rax):"D"(rdi),"S"(rsi),"d"(rdx),
                     "r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return rax;
}
static void out(const char*s,uint64_t n){syscall6(SYS_write,1,(long)s,n,0,0,0);}
static void __attribute__((noreturn)) done(long c)
{ syscall6(SYS_exit,c,0,0,0,0,0); __builtin_unreachable(); }

void __attribute__((noreturn)) child_main(void)
{
    register uint64_t seen;
    register uint64_t marker;
    uint64_t until;
    m5_tm_begin();
    seen = input.value;
    marker = seen ^ UINT64_C(0x5a5a5a5a5a5a5a5a);
    output.value = 10;
    output.value = 20;
    output.value = seen + 29;   /* Only this final value may be published. */
    until = rpns() + 2500;
    while (rpns() < until) {}
    while (!m5_tm_commit()) {}
    if (seen != 5 || marker != (UINT64_C(5) ^ UINT64_C(0x5a5a5a5a5a5a5a5a)) ||
        input.value != 5 || output.value != 34) {
        static const char e[] = "FAIL: register/PC restore or multiwrite coalescing\n";
        out(e, sizeof(e)-1); m5_fail(0, 42); done(1);
    }
    { static const char p[] = "PASS: rollback restored execution and published final repeated write\n";
      out(p, sizeof(p)-1); }
    m5_exit(0); done(0);
}

void __attribute__((noreturn)) parent_main(void)
{
    uint64_t start = rpns() + 200;
    while (rpns() < start) {}
    m5_tm_begin(); input.value = 5; while (!m5_tm_commit()) {}
    while (1) {}
}

void __attribute__((noreturn)) clone_failed(void){done(11);}
__asm__(
    ".global _start\n.type _start,@function\n_start:\n"
    "mov $56,%rax\nmov $0x10f00,%rdi\nlea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\nxor %r10d,%r10d\nxor %r8d,%r8d\nxor %r9d,%r9d\n"
    "syscall\ntest %rax,%rax\njs 1f\njz 2f\nsub $8,%rsp\njmp parent_main\n"
    "2: sub $8,%rsp\njmp child_main\n1: sub $8,%rsp\njmp clone_failed\n"
    ".size _start,.-_start\n");
