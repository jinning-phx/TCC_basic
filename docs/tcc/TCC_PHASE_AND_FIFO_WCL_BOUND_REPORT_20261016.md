# TCC 分阶段与 FIFO 最坏提交延迟上界验证报告

日期：2026-10-16  
基线提交：`4fb7150 tcc: check static token hold bound`  
分支：`tcc-v25-migration`

## 1. 本阶段目标

上一阶段只检查了成功、非溢出事务持有全局提交 token 的总时间
`H_actual <= H_bound`。本阶段把这一结论细化并扩展为三层运行时检查：

1. 检查 token 持有期内 packet、collect、install、L1 publish、publish、
   release 和 control 七个阶段的独立上界；
2. 检查严格 FIFO 在有积压请求时从一次 token release 到下一次 grant 的
   服务间隔 `P_actual <= P_bound`；
3. 检查每个成功、非溢出、非有序事务从第一次提交尝试到提交结束的完整
   最坏延迟 `L_commit <= WCL_bound`。

## 2. 静态上界公式

令：

- `N`：TCC 核数；
- `Wmax`：非溢出事务允许的最大写集行数；
- `B`：cache line 字节数；
- `A`：地址元数据字节数；
- `BW`：commit packet 每周期传输字节数；
- `O`：packet 固定开销；
- `Ccollect/Cinstall/Cl1/Crelease`：配置的各服务上界；
- `Ccontrol`：不属于四个显式消息阶段的固定控制余量。

代码使用以下保守公式：

```text
Hpacket    = O + ceil(Wmax * (B + A) / BW)
Hcollect   = Wmax * Ccollect
Hinstall   = Wmax * Cinstall
Hl1        = Wmax * N * Cl1
Hpublish   = max(Hinstall, Hl1)
Hrelease   = Wmax * Crelease
Hbound     = Hpacket + Hcollect + Hpublish + Hrelease + Ccontrol

WCLbound   = 1 + (N - 1) * (Hbound + Pbound) + Hbound
```

`Hpublish` 取两条并行 ACK 路径的最大值，而不是相加。`1` 是请求进入
FIFO 的注册边界周期。公式的前提是：每核最多一个未完成提交请求、严格
FIFO 无饥饿、目标请求之前最多 `N-1` 个请求、没有尚未计入公式的提交前
deferral。

## 3. 代码实现

### 3.1 配置与前提检查

- `configs/ruby/TCC.py` 和 `src/mem/ruby/system/Sequencer.py` 增加：
  - `--tcc-fifo-wcl-bound-check`
  - `--tcc-bound-release-to-grant-cycles`
- 启用 FIFO WCL 检查时，构造函数强制要求：
  - 已启用 token-hold bound 检查；
  - 仲裁器为 strict fair FIFO；
  - `P_bound` 非零；
  - conflict-aware commit deferral 和 retry-priority deferral 均关闭。

### 3.2 分阶段检查

`TCCSequencer::tokenHoldBudget()` 统一计算七个组成项与 `H_bound`。
真实时间直接取自既有提交状态机事件：

- packet：commit packet 序列化定时器完成；
- collect：最后一个 commit-data ACK；
- install：最后一个 directory install ACK；
- L1 publish：最后一个 multicast L1 ACK；
- publish：上述两条并行路径都完成；
- release：最后一个 atomic-release ACK；
- control：`token_hold - packet - collect - publish - release`。

每个成功且未触发写集溢出的事务检查七个分量和总 `H`。install 与 L1
publish 是 publish 的子路径，因此只把合并后的 publish 加入 token-hold
时间分解，避免重复计数。

### 3.3 P 与 WCL 检查

`TCCSequencer::tccRecordFifoReleaseToGrant()` 在 RubySystem 已记录的
“有积压 release -> 下一次 FIFO grant”事件上检查 `P_bound`。

`TCCSequencer::finishCommitWait(true)` 在成功提交结束时检查静态
`WCL_bound`。写集溢出事务和 ordered 事务分别计入 exclusion 统计，不被
错误地套用普通 FIFO 公式；abort 的失败尝试也不计入成功提交 WCL。

## 4. 构建验证

三套协议二进制均重新生成成功：

```text
scons -j8 build/X86_TCC/gem5.opt \
          build/X86_TCC_OPT/gem5.opt \
          build/X86_TCC_ADAPT/gem5.opt
```

这验证了新增 SimObject 参数与 C++ 代码同时兼容 Basic、FIFO 和 Adaptive
三个构建目标。

## 5. 正向实验

命令：

```text
RESULT_ROOT=/home/bxcui/gem5/benchmarks/results/\
tcc_phase_fifo_wcl_bound_calibrated_v25_20261016 \
CORES="4 8 16" RUN_TIMEOUT=5m \
INSTALL_CYCLES_PER_LINE=9 CONTROL_CYCLES=32 \
RELEASE_TO_GRANT_CYCLES=16 \
bash util/tcc_experiments/run_tcc_static_token_bound.sh
```

工作负载为 `tests/tm/tcc_arbiter_pthread_v25.c`：每线程执行 32 个互不
冲突事务，每个事务更新 32 条私有 cache line。它适合持续制造同时提交
请求，同时排除数据冲突回滚对仲裁时延的干扰。

### 5.1 总体结果

| 核数 | commits | aborts | max H / H_bound | max P / P_bound | max WCL / WCL_bound | 结果 |
|---:|---:|---:|---:|---:|---:|:---:|
| 4  | 128 | 0 | 1120 / 3812 | 9 / 16  | 1610 / 15297 | PASS |
| 8  | 256 | 0 | 1220 / 3812 | 10 / 16 | 2990 / 30609 | PASS |
| 16 | 512 | 0 | 1410 / 4708 | 10 / 16 | 7280 / 75569 | PASS |

总计 896 次成功提交；H、P、WCL violation 均为 0；静态 WCL 公式在三种
核数下均由分析脚本重新计算并匹配配置统计。

### 5.2 分阶段最大值/上界

| 核数 | packet | collect | install | L1 publish | publish | release | control |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 4  | 150/580 | 177/1024 | 746/1152 | 107/512 | 746/1152 | 43/1024 | 22/32 |
| 8  | 150/580 | 188/1024 | 846/1152 | 180/1024 | 846/1152 | 50/1024 | 22/32 |
| 16 | 150/580 | 221/1024 | 1047/1152 | 326/2048 | 1047/2048 | 56/1024 | 27/32 |

每项格式均为 `max_actual / configured_bound`。全部阶段 violation 为 0。

## 6. 校准过程与负控

### 6.1 首轮保守假设不足

首轮使用 `Cinstall=8 cycles/line`、`Ccontrol=16`。程序三点都正确结束，
H/P/WCL 总上界也通过，但分阶段检查发现：

- control 最大 22/22/27 周期，高于 16；
- 16 核 install 最大 1047 周期，高于 `128*8=1024`。

因此正向复现脚本默认值改为 `Cinstall=9 cycles/line`、`Ccontrol=32`。
首轮失败结果保留在：

```text
/home/bxcui/gem5/benchmarks/results/
tcc_phase_fifo_wcl_bound_v25_20261016
```

这说明分阶段检查能够发现“总 H 仍通过、局部服务假设已失效”的问题。

### 6.2 phase/P 负控

目录：

```text
/home/bxcui/gem5/benchmarks/results/
tcc_phase_fifo_wcl_negative_control_v25_20261016
```

程序仍有 128 commits、0 abort 且功能 PASS，但检查器得到：

- 896 次 phase 检查，262 次 violation；
- 47 次 P 检查，40 次 violation；
- 分析器退出码 1（预期失败）。

### 6.3 WCL 专用负控

将 `Wmax` 设为程序实际写集 32 行，并故意设置 packet/service/P 的极小
预算。目录：

```text
/home/bxcui/gem5/benchmarks/results/
tcc_phase_fifo_wcl_negative_wcl_v25_20261016
```

结果：

| 指标 | 静态上界 | 实测最大 | violations |
|---|---:|---:|---:|
| H | 193 | 830 | 128 |
| P | 1 | 8 | 22 |
| WCL | 776 | 1170 | 9 |

程序功能仍 PASS，但分析器退出码为 1。该负控直接证明 WCL 检查不是恒真。

## 7. 默认关闭回归

结果目录：

```text
/home/bxcui/gem5/benchmarks/results/
tcc_phase_fifo_wcl_default_off_smoke_v25_20261016
```

Basic 2 核和 Adaptive 2 核均为 64 commits、0 abort、程序 PASS；新增的
phase/P/WCL check 统计之和均为 0，证明检查器默认关闭，不改变其他仲裁
模式的行为。

## 8. 能证明与不能证明的内容

本实验能够证明：

- 运行时统计与提交状态机的真实 packet/ACK/release/FIFO 事件相连；
- 在给定配置和微基准覆盖范围内，校准后的每阶段、H、P、WCL 静态上界
  均未被违反；
- 检查器可由独立负控触发，且能区分功能正确与时延假设错误；
- 完整 FIFO WCL 公式由配置参数计算，而不是由同一次运行的最大值回填。

本实验不能证明：

- 任意工作负载、任意网络拥塞和任意 gem5 参数下都满足当前数值上界；
- conflict-aware/retry-priority/timestamp/ordered/overflow 路径满足该普通
  FIFO WCL 公式；
- 当前 gem5 事件级模型已经等价于未来 SystemC/RTL 的逐周期实现。

下一步应在真实 STAMP 工作负载上验证各服务假设，尤其检查 16 核以上的
directory install 尾延迟；随后把每个预算映射为 SystemC/RTL 队列深度、
仲裁周期和有限状态机服务周期，形成可综合实现的时序契约。
