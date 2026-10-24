/*
 * M-2 / D-e 行为证据：事务读文件映射 → 被强制回滚 → 重执行 → 仍正确提交
 *
 * 场景（2 核）：
 *   核 0：mmap 内容已知的文件；事务内
 *           ① 读共享行 shared.trigger（埋点：让核 1 的提交能把本事务作废）
 *           ② 读映射首字节（输入）
 *           ③ 等待核 1 提交（读同一行）
 *           ④ 提交，把提交前读到的字节写进 shared.observed（事务外写）
 *   核 1：等核 0 就绪后，事务内写 shared.trigger 并提交 ⇒ 使核 0 读过的那行失效 ⇒ 核 0 必须回滚重执行。
 *
 * 判定：核 0 最终观察到的字节 == 文件首字节 'T'（84）
 *   ⇒ 回滚重执行没有让"输入"错位或丢失（这正是 D-e 允许 mmap 读不设网关的理由）。
 * 回滚是否真的发生，由运行后 stats 的违规/回滚计数确认（见记录），不由本程序断言。
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60
#define SYS_open 2
#define SYS_close 3
#define SYS_mmap 9
#define O_RDWR 2
#define O_CREAT 0100
#define O_TRUNC 01000
#define PROT_READ 1
#define MAP_PRIVATE 2
#define CHILD_STACK_BYTES (64 * 1024)

struct Shared {
    volatile uint64_t start;
    volatile uint64_t trigger;   /* 核 0 事务内读、核 1 事务内写 → 违规点 */
    volatile uint64_t observed;  /* 核 0 提交后的观察值 */
} __attribute__((aligned(64)));

static struct Shared shared = {0, 0, 0};
static volatile uint64_t child_done __attribute__((aligned(64))) = 0;
static uint8_t child_stack[CHILD_STACK_BYTES] __attribute__((aligned(16), used));
static const char path[] = "tcc_mmap_replay.bin";
static const char payload[] = "TCC_MMAP_REPLAY";

static long
syscall6(long n, long a, long b, long c, long d, long e, long f)
{
    register long rax __asm__("rax") = n;
    register long rdi __asm__("rdi") = a;
    register long rsi __asm__("rsi") = b;
    register long rdx __asm__("rdx") = c;
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    __asm__ volatile("syscall"
                     : "+a"(rax)
                     : "D"(rdi), "S"(rsi), "d"(rdx),
                       "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return rax;
}

static void
out(const char *m, uint64_t n)
{
    syscall6(SYS_write, 1, (long)m, n, 0, 0, 0);
}

static void
delay(uint64_t cycles)
{
    const uint64_t until = rpns() + cycles;
    while (rpns() < until) {
    }
}

static void __attribute__((noreturn))
finish(long code)
{
    syscall6(SYS_exit, code, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    delay(5000);                        /* 让核 0 先读到共享行与映射 */
    m5_tm_begin();
    shared.trigger = 1;                 /* 写核 0 读过的那一行 */
    while (!m5_tm_commit()) {
    }
    child_done = 1;                     /* 事务外写，且在另一条 cache line 上 */
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    long fd = syscall6(SYS_open, (long)path, O_RDWR | O_CREAT | O_TRUNC, 0644, 0, 0, 0);
    if (fd < 0) {
        static const char m[] = "FAIL: cannot create probe file\n";
        out(m, sizeof(m) - 1);
        m5_exit(1);
    }
    syscall6(SYS_write, fd, (long)payload, sizeof(payload) - 1, 0, 0, 0);
    syscall6(SYS_close, fd, 0, 0, 0, 0, 0);

    fd = syscall6(SYS_open, (long)path, O_RDWR, 0, 0, 0, 0);
    long addr = syscall6(SYS_mmap, 0, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
    if (addr < 0) {
        static const char m[] = "FAIL: mmap failed\n";
        out(m, sizeof(m) - 1);
        m5_exit(1);
    }
    volatile unsigned char *p = (volatile unsigned char *)addr;

    shared.start = 1;

    m5_tm_begin();
    volatile uint64_t seen = shared.trigger;      /* 埋点：读共享行 */
    unsigned char b = p[0];                        /* 读映射（输入） */
    delay(20000);                                  /* 保持事务开放，让核 1 先提交 */
    (void)seen;
    (void)shared.trigger;
    while (!m5_tm_commit()) {
    }
    shared.observed = b;

    while (!child_done) {
    }

    syscall6(SYS_close, fd, 0, 0, 0, 0, 0);

    if (b != (unsigned char)'T' || shared.observed != (unsigned char)'T') {
        static const char m[] =
            "FAIL: mapped input not observed correctly after forced rollback\n";
        out(m, sizeof(m) - 1);
        m5_exit(1);
    }
    static const char pass[] =
        "PASS: mmap'd input still correct after a forced rollback and replay\n";
    out(pass, sizeof(pass) - 1);
    m5_exit(0);
}

void __attribute__((noreturn))
clone_failed(void)
{
    finish(22);
}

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

void
_start(void)
{
    clone_split();
}
