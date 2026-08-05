#include <stdint.h>
#include "m5op.h"
static long syscall3(long n,long a,long b,long c){register long x __asm__("rax")=n;register long d __asm__("rdi")=a;register long s __asm__("rsi")=b;register long q __asm__("rdx")=c;__asm__ volatile("syscall":"+a"(x):"D"(d),"S"(s),"d"(q):"rcx","r11","memory");return x;}
static void out(const char*s,uint64_t n){syscall3(1,1,(long)s,n);} static void __attribute__((noreturn)) done(long c){syscall3(60,c,0,0);__builtin_unreachable();}
void _start(void){volatile uint64_t i;uint64_t waits=0;for(i=0;i<50;i++)__asm__ volatile("":::"memory");m5_tm_begin_ordered(7,1);while(!m5_tm_commit())waits++;if(!waits){static const char e[]="FAIL: phase 1 committed without waiting\n";out(e,sizeof(e)-1);done(2);}static const char p[]="PASS: ordered phase 1 waited then committed\n";out(p,sizeof(p)-1);done(0);}
