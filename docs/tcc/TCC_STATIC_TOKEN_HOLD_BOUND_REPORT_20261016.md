# TCC 静态提交令牌持有上界实现与验证报告

日期：2026-10-16

分支：`tcc-v25-migration`

基线提交：`eadf665`（`tcc: bound write-set lines for predictable commits`）

## 1. 本阶段目的

上一阶段已经把非溢出事务的最大写集显式限制为 `W` 条缓存行。本阶段在此基础上，不再把历史观测到的最大 token 持有时间当作静态证明，而是：

1. 根据写集容量、提交包带宽和各提交阶段的服务假设计算静态 `H_bound`；
2. 对每个成功且未发生容量溢出的事务逐一检查 `H_actual <= H_bound`；
3. 对溢出事务单独计数并排除在该上界的适用域之外；
4. 用正向矩阵和故意低估上界的负控验证检查器。

## 2. 上界公式

设：

- `W`：配置的最大非溢出写集行数；
- `B`：缓存行字节数；
- `A`：一个地址字段的字节数；
- `N`：TCC Sequencer/核心数；
- `C_collect`：每条写集行的 collect 最坏服务周期假设；
- `C_install`：每条写集行的目录安装最坏服务周期假设；
- `C_ack`：每条 L1 发布确认的最坏服务周期假设；
- `C_release`：每条写集行的原子释放最坏服务周期假设；
- `C_ctrl`：时钟对齐、状态切换等固定控制余量。

提交包串行化上界：

```text
S_packet(W) = commit_overhead
            + ceil(W * (B + A) / commit_bytes_per_cycle)
```

静态 token 持有上界：

```text
H_bound = S_packet(W)
        + W * C_collect
        + max(W * C_install, W * N * C_ack)
        + W * C_release
        + C_ctrl
```

publish 阶段取 `max(...)`，因为目录安装与 L1 发布是并行分支，提交必须等待较慢的一支。L1 项采用 `W * N` 而不是观测到的实际接收者数量，因此对全广播是保守估计。

本轮认证配置为：

```text
W=128 lines, B=64 bytes, A=8 bytes
commit_overhead=4 cycles, commit_bytes_per_cycle=16
C_collect=8, C_install=8, C_ack=1, C_release=8, C_ctrl=16
```

## 3. 代码实现

### 3.1 配置入口

`configs/ruby/TCC.py` 与 `src/mem/ruby/system/Sequencer.py` 新增：

- `--tcc-token-hold-bound-check`
- `--tcc-bound-collect-cycles-per-line`
- `--tcc-bound-install-cycles-per-line`
- `--tcc-bound-l1-ack-cycles-per-message`
- `--tcc-bound-release-cycles-per-line`
- `--tcc-bound-control-cycles`

检查开启时，四项阶段服务假设必须非零；控制余量允许为零。

### 3.2 模型与运行时检查

- `RubySystem::tccCommitPacketSerializationCycles()` 统一提交包串行化公式，运行模型和静态上界共用同一实现，并进行整数溢出保护。
- `TCCSequencer::tokenHoldBoundCycles()` 使用容量上限而不是当前事务的实际写集，计算配置级静态上界。
- `TCCSequencer::finishTokenHold(bool committed)` 只对成功提交进行认证；写缓冲或写集容量溢出的成功事务记入 exclusion，不冒充有界事务。
- abort 通过 `clearTransaction(false)` 结束，成功提交通过 `clearTransaction(true)` 结束，避免把失败尝试误计为上界认证样本。

新增统计：

- `m_tcc_configured_token_hold_bound_cycles`
- `m_tcc_token_hold_bound_checks`
- `m_tcc_token_hold_bound_violations`
- `m_tcc_token_hold_bound_overflow_exclusions`
- `m_tcc_max_checked_token_hold_cycles`

### 3.3 自动汇总与一键复现

- `run_tcc_arbiter_scaling.sh` 支持 `EXTRA_GEM5_ARGS`，参数不再需要硬编码进实验脚本。
- `summarize_tcc_fifo_predictability.py` 检查提交覆盖守恒关系：

```text
commits == bound_checks + overflow_exclusions
```

并要求 `bound_checks > 0` 且 `bound_violations == 0`，否则退出码为 1。
- `run_tcc_static_token_bound.sh` 提供默认 4/8/16 核一键复现入口。

## 4. 构建验证

以下三个 gem5 v25 二进制均成功构建：

```text
build/X86_TCC/gem5.opt
build/X86_TCC_OPT/gem5.opt
build/X86_TCC_ADAPT/gem5.opt
```

## 5. 正向实验

工作负载：`tests/tm/tcc_arbiter_pthread_v25`

CPU：`TimingSimpleCPU`

协议：FIFO (`X86_TCC_OPT`)

核心数：4、8、16

结果目录：`/home/bxcui/gem5/benchmarks/results/tcc_static_h_bound_20261016`

| 核数 | 提交 | abort | 检查 | 违规 | 溢出排除 | 最大实际持有 | `H_bound` | 最小余量 | 最大提交等待 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 4 | 128 | 0 | 128 | 0 | 0 | 1120 | 3668 | 2548 | 1610 |
| 8 | 256 | 0 | 256 | 0 | 0 | 1220 | 3668 | 2448 | 2990 |
| 16 | 512 | 0 | 512 | 0 | 0 | 1410 | 4692 | 3282 | 7280 |

3/3 点程序输出正确，逐事务上界覆盖率均为 100%，没有观测到上界违规。

跨模式 2 核烟测：

| 模式 | 提交 | 检查 | 违规 | `H_bound` | 最大实际持有 |
|---|---:|---:|---:|---:|---:|
| Basic | 64 | 64 | 0 | 3668 | 460 |
| Adaptive | 64 | 64 | 0 | 3668 | 460 |

结果目录：`/home/bxcui/gem5/benchmarks/results/tcc_static_h_bound_cross_mode_20261016`

## 6. 负控实验

为了验证检查器能够检错，故意使用明显过小的认证假设：`W=32`，四项阶段服务均为 1 周期，提交包带宽改为 65536 B/cycle、固定开销为 0。

结果目录：`/home/bxcui/gem5/benchmarks/results/tcc_static_h_bound_negative_20261016`

```text
commits=128
bound_checks=128
bound_violations=128
overflow_exclusions=0
configured H_bound=193 cycles
maximum checked hold=830 cycles
analyzer exit=1
```

程序本身仍计算正确，但认证汇总按预期失败，证明检查器并非恒真。

## 7. 结论与边界

本阶段完成的是“**给定服务上界假设时，非溢出成功事务的 token 持有时间可计算并可逐事务验证**”。它比使用历史最大值更接近静态时间分析，也明确了容量溢出不在普通 `H_bound` 的适用域中。

但当前 `8/8/1/8/16` 仍是待认证的 Ruby/网络服务假设。本轮实验只能证明所有已运行轨迹满足这些假设导出的总上界，不能单独构成对任意流量下 NoC 与目录最坏服务时间的形式化证明。

下一步应给各阶段增加独立预算检查，或在可综合 SystemC/RTL 中采用固定时隙/有界仲裁，使 `C_collect`、`C_install`、`C_ack` 与 `C_release` 从“实验假设”变成“架构保证”；随后再将静态 `H_bound` 与 FIFO 的 `P_bound` 组合，形成完整单事务最坏提交延迟：

```text
WCL <= 1 + (N - 1) * (H_bound + P_bound) + H_bound
```
