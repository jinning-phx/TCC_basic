#include <stdint.h>
#include "m5op.h"
static long syscall3(long n,long a,long b,long c){register long x __asm__("rax")=n;register long d __asm__("rdi")=a;register long s __asm__("rsi")=b;register long q __asm__("rdx")=c;__asm__ volatile("syscall":"+a"(x):"D"(d),"S"(s),"d"(q):"rcx","r11","memory");return x;}
static void out(const char*s,uint64_t n){syscall3(1,1,(long)s,n);} static void __attribute__((noreturn)) done(long c){syscall3(60,c,0,0);__builtin_unreachable();}
static volatile uint64_t value;
static void commit(void){while(!m5_tm_commit()){} }
void _start(void){m5_tm_begin();value=1;commit();value=2;commit();if(value!=2){static const char e[]="FAIL: continuous transaction value mismatch\n";out(e,sizeof(e)-1);done(1);}static const char p[]="PASS: one begin produced two continuous commits\n";out(p,sizeof(p)-1);done(0);}
