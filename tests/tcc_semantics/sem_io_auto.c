/*
 * B-15c (S-15): automatic I/O detection.
 *
 * The program reads a file *inside* a transaction and never calls the
 * explicit m5_tm_io_begin() helper.  Per ISCA'04 4.4 the model must acquire
 * commit permission by itself before the input is read, so that the
 * transaction can never roll back after consuming the input.
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_read 0
#define SYS_open 2
#define SYS_close 3
#define SYS_write 1
#define SYS_exit 60

static long
syscall3(long nr, long a0, long a1, long a2)
{
    register long rax __asm__("rax") = nr;
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    __asm__ volatile("syscall"
                     : "+a"(rax)
                     : "D"(rdi), "S"(rsi), "d"(rdx)
                     : "rcx", "r11", "memory");
    return rax;
}

static void
out(const char *message, uint64_t length)
{
    syscall3(SYS_write, 1, (long)message, length);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall3(SYS_exit, code, 0, 0);
    __builtin_unreachable();
}

static const char path[] = "tcc_io_probe.bin";
static char buf[16];
static volatile uint64_t sink;

void
_start(void)
{
    long fd = syscall3(SYS_open, (long)path, 0 /* O_RDONLY */, 0);
    if (fd < 0) {
        static const char fail[] = "FAIL: cannot open I/O probe file\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }

    long n = 0;
    m5_tm_begin();
    n = syscall3(SYS_read, fd, (long)buf, 9);
    for (volatile unsigned k = 0; k < 32; ++k) {
    }
    sink = sink + 1;
    while (!m5_tm_commit()) {
    }

    syscall3(SYS_close, fd, 0, 0);

    if (n != 9 || buf[0] != 'T' || buf[4] != 'O' || buf[8] != 'S') {
        static const char fail[] =
            "FAIL: transaction did not read the input correctly\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    {
        static const char pass[] =
            "PASS: input read inside a transaction acquired commit permission automatically\n";
        out(pass, sizeof(pass) - 1);
    }
    finish(0);
}
