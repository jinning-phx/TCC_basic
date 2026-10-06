#include <stdint.h>
#include "m5op.h"

/*
 * The default TCC L1D is 64 KiB, two-way, with 64-byte lines.  Addresses
 * 32 KiB apart therefore map to the same one of 512 sets.  Three compulsory
 * loads must evict one valid line and exercise V + Replacement -> I.
 */
#define SAME_SET_STRIDE (32 * 1024)
#define CONFLICTING_LINES 3

static volatile uint8_t data[CONFLICTING_LINES * SAME_SET_STRIDE]
    __attribute__((aligned(SAME_SET_STRIDE)));

static long
syscall3(long n, long a, long b, long c)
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

static void
print(const char *text, uint64_t length)
{
    syscall3(1, 1, (long)text, length);
}

static void __attribute__((noreturn))
done(long code)
{
    syscall3(60, code, 0, 0);
    __builtin_unreachable();
}

void
_start(void)
{
    volatile uint64_t sum = 0;
    for (unsigned i = 0; i < CONFLICTING_LINES; ++i)
        sum += data[i * SAME_SET_STRIDE];

    if (sum == 0) {
        static const char pass[] =
            "PASS: same-set accesses completed after L1 replacement\n";
        print(pass, sizeof(pass) - 1);
        m5_exit(0);
        done(0);
    }

    static const char fail[] = "FAIL: unexpected replacement checksum\n";
    print(fail, sizeof(fail) - 1);
    m5_fail(0, 1);
    done(1);
}
