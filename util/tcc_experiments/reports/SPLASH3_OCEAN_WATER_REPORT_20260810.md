# gem5 v25 TCC：新增 SPLASH-3 Ocean 与 Water-Nsquared 实验报告

日期：2026-08-10

分支：`tcc-v25-migration`

gem5：25.1.0.1

## 1. 本轮工作与结论

本轮在已有 LU、FFT、Radix 之外新增两个 SPLASH-3 应用：Ocean（连续分区）和 Water-Nsquared。两者均提供原始 MESI 程序和显式事务化 TCC 程序，测试 Basic、FIFO、Adaptive 三种提交仲裁以及 2/4/8/16 核。

- Ocean：16/16 PASS。
- Water-Nsquared：16/16 PASS。
- 两个新增矩阵合计 32/32 PASS。
- Water 所有配置和核数的最终数值均为 `XTT=10.0248`。
- Water 在真实应用中产生 1、12、68、549 次冲突 abort，补充了此前真实应用全部 0 abort 的证据空缺。

Ocean 的 TCC 开销较高，且在 16 核发生性能倒退；Water 的 TCC 开销为 3.98%–9.79%，并保持数值结果一致。三种仲裁在 Water 上的 simTicks 完全相同，在 Ocean 上差异也不超过 0.4%，尚不能证明 FIFO 或 Adaptive 带来显著收益。

## 2. 事务化方法

### 2.1 Ocean

事务化覆盖层：

- `util/tcc_experiments/splash3_overlay/codes/apps/ocean/contiguous_partitions/decs.h.in`
- `util/tcc_experiments/splash3_overlay/codes/apps/ocean/contiguous_partitions/multi.c.in`

`decs.h.in` 定义 `TCC_TRANSACTION`，调用 `m5_tm_begin()` 和 `m5_tm_commit()`。`multi.c.in` 在 multigrid 的数据更新阶段设置四组事务边界。pthread barrier 与控制同步保持不变。

### 2.2 Water-Nsquared

Water 原程序通过锁保护共享归约和分子力更新。本轮将这些临界区等价替换为短 TCC 事务：

| 文件 | 事务化内容 |
|---|---|
| `global.h.in` | 定义 `TCC_TRANSACTION` |
| `interf.c.in` | `InterfVir` 归约；每个 molecule 的共享 force 更新 |
| `intraf.c.in` | `IntrafVir` 归约 |
| `kineti.c.in` | 三个方向的 kinetic sum 更新 |
| `poteng.c.in` | `POTA/POTR/POTRF` 共享归约 |

线程 ID 分配的 `IndexLock`、线程创建和 barrier 仍使用 pthread，避免把线程运行时管理放入显式事务。计算主体和私有局部计算不被无意义地包成超大事务。

覆盖层路径：`util/tcc_experiments/splash3_overlay/codes/apps/water-nsquared/`。

构建入口 `util/tcc_experiments/prepare_splash3_tcc.sh` 已加入 Ocean 与 Water 源文件复制及静态链接构建步骤。

## 3. 实验配置

- CPU：`TimingSimpleCPU`
- 内存系统：Ruby
- 核数：2、4、8、16
- 配置：MESI、TCC Basic、TCC FIFO、TCC Adaptive
- Ocean：连续分区，`-n66 -pN -s`
- Water-Nsquared：64 molecules、3 timesteps、processor count 与 gem5 核数一致
- 每个实验点运行一次
- 性能指标：`simTicks`
- 正确性：程序正常退出、无 fatal/panic/guest error；Water 额外比较最终 `XTT`

运行脚本：

- `util/tcc_experiments/run_splash3_ocean_formal_mode.sh`
- `util/tcc_experiments/run_splash3_water_nsquared_formal_mode.sh`

结果目录：

- `/home/bxcui/gem5/benchmarks/results/splash3_ocean_n66_formal_20260810`
- `/home/bxcui/gem5/benchmarks/results/splash3_water_nsquared_n64_formal_20260810`

四种 mode 并行运行，因此 `hostSeconds` 受宿主资源竞争影响，不用于性能比较。被模拟时间 `simTicks` 不受该宿主并行方式直接替代或混用。

开销计算：

```text
TCC overhead = (TCC_simTicks / MESI_simTicks - 1) * 100%
abort rate = aborts / (commits + aborts) * 100%
```

## 4. Ocean 结果

### 4.1 simTicks

| 核数 | MESI | Basic | FIFO | Adaptive |
|---:|---:|---:|---:|---:|
| 2 | 26,942,603,000 | 40,080,778,500 | 40,080,778,500 | 40,080,778,500 |
| 4 | 15,433,064,000 | 24,706,539,000 | 24,802,670,000 | 24,705,400,000 |
| 8 | 10,234,947,000 | 17,822,303,000 | 17,849,249,000 | 17,837,875,500 |
| 16 | 10,263,999,000 | 21,707,790,000 | 21,685,561,000 | 21,697,447,000 |

### 4.2 相对 MESI 开销

| 模式 | 2 核 | 4 核 | 8 核 | 16 核 |
|---|---:|---:|---:|---:|
| Basic | 48.76% | 60.09% | 74.13% | 111.49% |
| FIFO | 48.76% | 60.71% | 74.40% | 111.28% |
| Adaptive | 48.76% | 60.08% | 74.28% | 111.39% |

Ocean 16 核相对 8 核发生性能倒退。Basic 的提交统计从 2 核 20,384 commits、245 retries、509,096 wait cycles，增长到 16 核 81,536 commits、18,041 retries、1,210,312 wait cycles。所有 Ocean 点均为 0 abort，因此主要代价来自事务边界、提交序列化、兼容性访存和缓存/网络配置，而不是回滚。

FIFO 相对 Basic 在 16 核仅改善 0.103%，Adaptive 仅改善 0.048%；单次运行不能将其解释为统计显著收益。

## 5. Water-Nsquared 结果

### 5.1 simTicks 与数值结果

| 核数 | MESI | Basic | FIFO | Adaptive | 全部配置 XTT |
|---:|---:|---:|---:|---:|---:|
| 2 | 16,226,410,500 | 16,872,156,000 | 16,872,156,000 | 16,872,156,000 | 10.0248 |
| 4 | 9,942,228,000 | 10,568,497,000 | 10,568,497,000 | 10,568,497,000 | 10.0248 |
| 8 | 7,294,970,500 | 7,841,632,000 | 7,841,632,000 | 7,841,632,000 | 10.0248 |
| 16 | 6,432,348,000 | 7,061,801,500 | 7,061,801,500 | 7,061,801,500 | 10.0248 |

### 5.2 性能与冲突

| 核数 | TCC 开销 | commits | aborts | abort rate | retries | wait cycles |
|---:|---:|---:|---:|---:|---:|---:|
| 2 | 3.98% | 544 | 1 | 0.18% | 0 | 8,416 |
| 4 | 6.30% | 832 | 12 | 1.42% | 23 | 12,920 |
| 8 | 7.49% | 1,408 | 68 | 4.61% | 32 | 21,632 |
| 16 | 9.79% | 2,560 | 549 | 17.66% | 146 | 39,840 |

Basic 的 conflict-abort 统计分别为 1、12、68、549，说明表中 abort 均来自冲突。16 核的独立 `remote_conflicts` 计数为 548，比 conflict abort 少 1；仅凭现有统计不能进一步确定这一事件的细分类别。尽管 abort rate 随核数明显上升，最终 XTT 始终与 MESI 相同，证明已覆盖的事务回滚没有破坏应用数值结果。

Basic/FIFO/Adaptive 的 simTicks 完全相同。该程序的短事务主要受实际数据冲突决定，提交队列选择没有形成足以改变关键路径的差异。

## 6. 结果解释与限制

本轮可以证明：

- 新版 gem5 TCC 已能运行五个事务化 SPLASH-3 程序：LU、FFT、Radix、Ocean、Water-Nsquared。
- Ocean 与 Water 的 2/4/8/16 核新增矩阵全部通过。
- Water 中真实冲突会触发 abort/rollback，同时保持与 MESI 相同的最终数值。
- 当前三种仲裁在这些工作负载上的总性能差异很小。

仍需注意：

- MESI 配置包含 2 MiB L2，而当前 TCC 配置没有同构 L2，不能将全部开销归因于 TCC 协议本身。
- 普通兼容性写的数据公开仍包含 `functionalAccess` 路径，不是完整周期精确的数据网络模型。
- Ocean 默认不输出独立数值校验量；其 PASS 依据是完成 multigrid 收敛流程、正常退出且无最大工作量错误。Water 提供更强的 XTT 一致性证据。
- 每点只运行一次，尚无误差条。
- Water 当前使用 64 molecules 的受控小输入，适合机制验证，不代表大规模应用性能。

## 7. 下一步建议

1. 对 Water 扫描 64/125/216 molecules；这些规模分别为 4³、5³、6³，满足规则晶格初始化要求。观察 abort rate 和 TCC 开销随问题规模变化。
2. 为 MESI/TCC 建立完全匹配的 L1/L2/内存配置并重复至少 3 次。
3. 针对 Water 的高冲突短事务设计 conflict-aware backoff 或仲裁策略；Water 16 核 17.66% abort rate 是比 Ocean 更合适的优化验证对象。
