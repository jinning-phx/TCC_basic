/*
 * 误判违规（false violation）实测 —— 便宜版。
 *
 * 背景（ISCA'04 §2.2）：论文基础实现每行只有一个读位，因此「同一缓存行内不同字」
 * 的读写也会被判为违规；论文把这类判定列为 false violation，并提供两个**可选**的
 * 消除办法（每行多个读位、写侧 renamed bits）。本课题按计划不实现这些可选项，
 * 所以该行为与论文基础实现一致——本测试把「它确实会发生」变成可复跑的实证。
 *
 * 两段对照（同一份源码编两个二进制，只有写者的目标地址不同）：
 *   默认（sem_false_violation）    ：写者改的是 **同一行** 的另一个字 ⇒ 应观察到读者被作废
 *   -DFV_CONTROL（..._ctl）        ：写者改的是 **另一行** 的字       ⇒ 应观察到 0 次作废
 *
 * 读者与写者都不做「事务内握手」（那会引入与本问题无关的真冲突），而是：
 *   读者：事务内读 w0，再用固定长度自旋把窗口撑开（无共享写）⇒ 让写者的提交落在窗口内
 *   写者：事务内更新自己的目标字 + 私有计数
 * 判据：终值无丢失（w1/other == ROUNDS、两边计数 == ROUNDS）⇒ PASS/FAIL 在程序内判定；
 *       作废次数由 gem5 统计（m_tm_conflict_aborts / m_tcc_violation_notifications）读出。
 */
#include <stdint.h>
#include "m5op.h"

#define SYS_write 1
#define SYS_exit 60

#ifndef ROUNDS
#define ROUNDS 2000
#endif
#ifndef READER_SPIN
#define READER_SPIN 400
#endif

struct shared_state {
    volatile uint64_t w0;            /* 读者读这个字（行 L） */
    volatile uint64_t w1;            /* 写者改这个字——与 w0 同一行（默认模式） */
    uint8_t pad0[48];                /* 让 L 恰好是一个 64 B 行 */
    volatile uint64_t other;         /* 写者的另一行（对照模式目标） */
    uint8_t pad1[56];
    volatile uint64_t r_count;       /* 读者私有计数（自己一行） */
    uint8_t pad2[56];
    volatile uint64_t w_count;       /* 写者私有计数（自己一行） */
    uint8_t pad3[56];
    volatile uint64_t start;
    uint8_t pad4[56];
    volatile uint64_t child_done;
    uint8_t pad5[56];
} __attribute__((aligned(64)));

static struct shared_state shared;
static uint8_t child_stack[65536];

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

static void
run_reader(void)
{
    for (uint64_t i = 0; i < ROUNDS; ++i) {
        m5_tm_begin();
        volatile uint64_t sink = shared.w0;      /* 投机读：行 L 进入读集 */
        (void)sink;
        for (volatile int k = 0; k < READER_SPIN; ++k) {
            /* 撑开事务窗口，让写者的提交落在其中；不碰任何共享内存 */
        }
        shared.r_count = shared.r_count + 1;     /* 自己一行，与写者无互动 */
        while (!m5_tm_commit()) {
        }
    }
}

static void
run_writer(void)
{
    for (uint64_t i = 0; i < ROUNDS; ++i) {
        m5_tm_begin();
#ifdef FV_CONTROL
        shared.other = shared.other + 1;         /* 另一行：不应让读者作废 */
#else
        shared.w1 = shared.w1 + 1;               /* 同行不同字：会让读者被误判作废 */
#endif
        shared.w_count = shared.w_count + 1;
        while (!m5_tm_commit()) {
        }
    }
}

void __attribute__((noreturn))
child_main(void)
{
    while (!shared.start) {
    }
    run_writer();
    shared.child_done = 1;
    while (1) {
    }
}

void __attribute__((noreturn))
parent_main(void)
{
    shared.start = 1;                            /* 此时任何核都还没进事务 */
    run_reader();
    while (!shared.child_done) {
    }

    if (shared.r_count != ROUNDS || shared.w_count != ROUNDS) {
        static const char fail[] =
            "FAIL: per-core counters do not match ROUNDS\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
#ifdef FV_CONTROL
    if (shared.other != ROUNDS) {
        static const char fail[] =
            "FAIL: control (other-line) updates lost\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    static const char pass[] =
        "PASS: false-violation control run correct (expect 0 aborts in stats)\n";
#else
    if (shared.w1 != ROUNDS) {
        static const char fail[] =
            "FAIL: same-line updates lost (no update survived)\n";
        out(fail, sizeof(fail) - 1);
        finish(1);
    }
    static const char pass[] =
        "PASS: same-line cross-word run correct (expect >0 false-violation aborts in stats)\n";
#endif
    out(pass, sizeof(pass) - 1);
    m5_exit(0);
    finish(0);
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
