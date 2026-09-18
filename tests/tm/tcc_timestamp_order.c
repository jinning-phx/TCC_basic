#include <stdint.h>
#include "m5op.h"
#define SYS_write 1
#define SYS_exit 60
#define CHILD_STACK_BYTES (64 * 1024)
struct Cell { volatile uint64_t value; uint8_t pad[56]; }
    __attribute__((aligned(64)));
static struct Cell marker = {0, {0}};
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
    uint64_t start=rpns()+1000;
    while(rpns()<start){}
    m5_tm_begin();
    marker.value=2;
    while(!m5_tm_commit()){}
    start=rpns()+15000;
    while(rpns()<start){}
    if(marker.value!=2){
        static const char e[]="FAIL: younger transaction committed first\n";
        out(e,sizeof(e)-1); m5_fail(0,51); done(1);
    }
    { static const char p[]=
        "PASS: timestamp order forced older commit before younger commit\n";
      out(p,sizeof(p)-1); }
    m5_exit(0); done(0);
}
void __attribute__((noreturn)) parent_main(void)
{
    uint64_t finish;
    m5_tm_begin();
    marker.value=1;
    finish=rpns()+10000;
    while(rpns()<finish){}
    while(!m5_tm_commit()){}
    while(1){}
}
void __attribute__((noreturn)) clone_failed(void){done(11);}
__asm__(
    ".global _start\n.type _start,@function\n_start:\n"
    "mov $56,%rax\nmov $0x10f00,%rdi\nlea child_stack+65536(%rip),%rsi\n"
    "xor %edx,%edx\nxor %r10d,%r10d\nxor %r8d,%r8d\nxor %r9d,%r9d\n"
    "syscall\ntest %rax,%rax\njs 1f\njz 2f\nsub $8,%rsp\njmp parent_main\n"
    "2: sub $8,%rsp\njmp child_main\n1: sub $8,%rsp\njmp clone_failed\n"
    ".size _start,.-_start\n");
