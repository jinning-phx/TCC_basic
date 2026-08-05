#include <stdint.h>
#include "m5op.h"
static long syscall3(long n,long a,long b,long c){register long x __asm__("rax")=n;register long d __asm__("rdi")=a;register long s __asm__("rsi")=b;register long q __asm__("rdx")=c;__asm__ volatile("syscall":"+a"(x):"D"(d),"S"(s),"d"(q):"rcx","r11","memory");return x;}
static void out(const char*s,uint64_t n){syscall3(1,1,(long)s,n);} static void __attribute__((noreturn)) done(long c){syscall3(60,c,0,0);__builtin_unreachable();}
volatile uint64_t shared_line __attribute__((aligned(64)));
void _start(void){volatile uint64_t i;uint64_t value;m5_tm_begin_ordered(19,1);value=shared_line;for(i=0;i<4000;i++)__asm__ volatile("":::"memory");shared_line=value+1;while(!m5_tm_commit()){}static const char p[]="PASS: ordered consumer committed\n";out(p,sizeof(p)-1);done(0);}
