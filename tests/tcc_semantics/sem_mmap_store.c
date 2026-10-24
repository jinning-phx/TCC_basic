/*
 * M-2 写侧检查：事务内对【文件映射】的 store 是否仍受写缓冲约束（A-4）
 *
 * 背景：M-2 的读侧检查发现文件映射由宿主文件支撑（src/sim/vma.cc:139），
 *   普通 load 能读到文件内容。那么同一机制的另一面必须查：
 *   事务内对映射的 store 是否仍然"留在写缓冲、提交前不生效、中止即丢弃"（A-4）。
 *
 * 判定（中止后观察）：
 *   - 事务内在映射上写 'X'，随后 abort；
 *   - 若事务外再读映射仍是原值 'O' ⇒ store 被正确丢弃（符合 A-4）→ PASS；
 *   - 若读到 'X' ⇒ store 逃逸出写缓冲、中止未能回滚 → FAIL（真实的 A-4 偏离）。
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_read   0
#define SYS_write  1
#define SYS_open   2
#define SYS_close  3
#define SYS_mmap   9
#define SYS_exit   60

#define O_RDWR      2
#define O_CREAT     0100
#define O_TRUNC     01000
#define PROT_READ   1
#define PROT_WRITE  2
#define MAP_SHARED  1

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

static long
syscall6(long nr, long a0, long a1, long a2, long a3, long a4, long a5)
{
    register long rax __asm__("rax") = nr;
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    register long r10 __asm__("r10") = a3;
    register long r8  __asm__("r8")  = a4;
    register long r9  __asm__("r9")  = a5;
    __asm__ volatile("syscall"
                     : "+a"(rax)
                     : "D"(rdi), "S"(rsi), "d"(rdx), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return rax;
}

static void
out(const char *m, uint64_t n)
{
    syscall3(SYS_write, 1, (long)m, n);
}

static void
out_dec(const char *prefix, uint64_t n)
{
    char b[32];
    uint64_t i = sizeof(b);
    b[--i] = '\n';
    do { b[--i] = (char)('0' + (n % 10)); n /= 10; } while (n);
    uint64_t plen = 0;
    while (prefix[plen]) { ++plen; }
    out(prefix, plen);
    out(&b[i], sizeof(b) - i);
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall3(SYS_exit, code, 0, 0);
    __builtin_unreachable();
}

static const char path[] = "tcc_mmap_store.bin";
static const char payload[] = "ORIGINAL_DATA_0123456789";

void
_start(void)
{
    /* 1. 自造内容已知的文件 */
    long fd = syscall3(SYS_open, (long)path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        static const char m[] = "FAIL: cannot create file\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    syscall3(SYS_write, fd, (long)payload, sizeof(payload) - 1);
    syscall3(SYS_close, fd, 0, 0);

    /* 2. 以 MAP_SHARED + 读写权限映射 */
    fd = syscall3(SYS_open, (long)path, O_RDWR, 0);
    if (fd < 0) {
        static const char m[] = "FAIL: cannot reopen file\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    long addr = syscall6(SYS_mmap, 0, 4096, PROT_READ | PROT_WRITE,
                         MAP_SHARED, fd, 0);
    if (addr < 0) {
        static const char m[] = "FAIL: mmap failed\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }

    volatile unsigned char *p = (volatile unsigned char *)addr;
    unsigned char before = p[0];   /* 事务外读：应为 'O' */

    /* 3. 事务内写映射，然后中止 */
    m5_tm_begin();
    p[0] = (unsigned char)'X';
    m5_tm_abort();

    /* 4. 事务外再读映射 */
    unsigned char after = p[0];

    out_dec("M2W before=", before);
    out_dec("M2W after =", after);

    syscall3(SYS_close, fd, 0, 0);

    if (before != (unsigned char)'O') {
        static const char m[] = "FAIL: unexpected initial mapping content\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    if (after == (unsigned char)'X') {
        static const char m[] =
            "FAIL: store to a file mapping survived tm_abort (escaped the write buffer)\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    if (after != (unsigned char)'O') {
        static const char m[] = "FAIL: mapping changed to an unexpected value\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    static const char pass[] =
        "PASS: store to a file mapping inside a transaction was discarded on abort\n";
    out(pass, sizeof(pass) - 1);
    finish(0);
}
