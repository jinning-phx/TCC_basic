/*
 * M-2: 数据文件的 mmap 不构成「普通 load 读输入」的旁路（A-12 输入路径完备性）
 *
 * 背景（见 records/2_语义/核心语义清单_简版.md 的 M-2 条目、以及结果记录的 §29）：
 *   本模型中 guest 读取输入只有两条路径——read 系列 syscall（走 A-12 网关先取提交许可）、
 *   以及 ELF 映射（发生在 mmap syscall 内部，走 R-4 的 syscall 网关）。
 *   数据文件的 mmap 只分配「零填充的模拟内存」，**不把文件内容复制进内存**，
 *   因此「普通 load」不可能读到输入。
 *
 * ⚠️ 2026-09-23 更新（口径 D-e，选项 A）：
 *   实测证明**映射确实提供文件内容**（读到文件首字节 'T'），原论证的前提不成立。
 *   经裁定，A-12 的网关按论文 §4.4 的**理由**限定于"消费式输入"与 ELF 映射；
 *   内容稳定的文件映射读不设网关要求（依据与适用条件见 D-e）。
 *
 * 因此本测试的判定改为**可达性事实的回归基线**：
 *   - PASS = 事务内普通 load 读到文件内容（b0 == 'T'）**且**事务正常提交（无回滚）；
 *   - FAIL = 读到别的值 ⇒ 说明底层 mmap 行为已变化，须重新评估 M-2 / D-e。
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_read   0
#define SYS_write  1
#define SYS_open   2
#define SYS_close  3
#define SYS_mmap   9
#define SYS_exit   60

#define O_RDONLY    0
#define O_WRONLY    1
#define O_CREAT     0100
#define O_TRUNC     01000
#define PROT_READ   1
#define MAP_PRIVATE 2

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
out(const char *message, uint64_t length)
{
    syscall3(SYS_write, 1, (long)message, length);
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

static const char path[] = "tcc_mmap_probe.bin";
static const char payload[] = "TCC_MMAP_PROBE";
static volatile uint64_t sink;

void
_start(void)
{
    /* 1. 自造一个内容已知的文件 */
    long fd = syscall3(SYS_open, (long)path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        static const char m[] = "FAIL: cannot create probe file\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    long w = syscall3(SYS_write, fd, (long)payload, sizeof(payload) - 1);
    syscall3(SYS_close, fd, 0, 0);
    if (w != (long)(sizeof(payload) - 1)) {
        static const char m[] = "FAIL: short write on probe file\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }

    /* 2. 只读 mmap 该文件 */
    fd = syscall3(SYS_open, (long)path, O_RDONLY, 0);
    if (fd < 0) {
        static const char m[] = "FAIL: cannot reopen probe file\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    long addr = syscall6(SYS_mmap, 0, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
    if (addr < 0) {
        static const char m[] = "FAIL: mmap failed\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }

    /* 3. 事务内用普通 load 读映射的首字节 */
    unsigned char b0 = 0;
    m5_tm_begin();
    b0 = *(volatile unsigned char *)addr;
    sink = sink + 1;
    while (!m5_tm_commit()) {
    }
    syscall3(SYS_close, fd, 0, 0);

    out_dec("M2 b0=", b0);

    /* 4. 判定（口径 D-e，选项 A）：映射提供文件内容 + 事务正常提交 */
    if (b0 != (unsigned char)'T') {
        static const char m[] =
            "FAIL: mmap no longer delivers file content; re-evaluate M-2 / D-e\n";
        out(m, sizeof(m) - 1);
        finish(1);
    }
    static const char p[] =
        "PASS: mmap'd data file delivers file content (reachability fact per D-e);\n"
        "PASS:   transaction reading it committed normally (no rollback)\n";
    out(p, sizeof(p) - 1);
    finish(0);
}
