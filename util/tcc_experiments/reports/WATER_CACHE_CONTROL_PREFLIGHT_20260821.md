# Water-Nsquared 缓存层次控制预检

日期：2026-08-21

平台：gem5 25.1.0.1，Ruby，`TimingSimpleCPU`，2 核
输入：Water-Nsquared，64 molecules，1 timestep，`NPRINT=1`

## 目的

此前 MESI 基线使用共享 2 MiB L2，而 TCC 为每核 L1I/L1D 直接连接目录/内存。为避免将缓存层次差异误归因于 TCC，本预检建立两类控制：

1. MESI 的 L2 容量敏感性；
2. 在完全相同 TCC 缓存层次下运行原始非事务程序（`tcc-plain`）与事务化 Basic TCC 程序（`tcc-basic`）。

新增可复现脚本：`util/tcc_experiments/run_water_cache_hierarchy_controls.sh`。

## 结果

| 控制配置 | 程序 | L2 | simTicks | XTT | PASS |
|---|---|---:|---:|---:|---:|
| `mesi-l2-2MiB` | 原始 Water | 2 MiB，8-way | 10,586,042,000 | 10.0255 | 是 |
| `mesi-l2-4KiB` | 原始 Water | 4 KiB，2-way | 33,779,691,000 | 10.0255 | 是 |
| `tcc-plain` | 原始 Water | 无共享 L2 | 11,148,999,000 | 10.0255 | 是 |
| `tcc-basic` | 事务化 Water | 无共享 L2 | 11,126,946,000 | 10.0255 | 是 |

`tcc-basic` 额外记录 270 commits、0 abort、4,192 commit wait cycles 和 22,640 commit packet bytes；`tcc-plain` 没有事务提交或回滚。

## 解释

- 4 KiB L2 相对 2 MiB L2 使 MESI `simTicks` 增加约 219.1%，表明 Water 对共享 L2 容量高度敏感。
- `tcc-basic` 相对 `tcc-plain` 快约 0.20%。但两者使用不同程序版本：原始程序使用锁，事务化程序将部分临界区替换为显式事务。因此该差异是“锁实现与事务实现的端到端差异”，不能被表述为纯粹的 TM 指令或 TCC 协议开销。
- `tcc-plain` 相对默认 MESI 慢约 5.32%，`tcc-basic` 相对默认 MESI 慢约 5.11%。这两个数只能说明当前整体配置的差异，不能据此分离 L2、协议和应用改写的独立贡献。

## 配置约束

- 将 MESI L2 缩为 64 B 时，Ruby `CacheMemory` 因少于两个 set 在 tick 0 断言失败。
- 128 B、1-way L2 虽通过 set 数检查，但在初始访问阶段触发 Ruby 内部向量越界。
- 4 KiB、2-way 是本预检中可稳定运行的最小 L2 容量；它是容量敏感性下界，不是“无 L2 MESI”。

## 当前结论与下一步

本预检完成了可复现的缓存敏感性和 TCC 同层次控制，但尚未实现严格的 L1-only MESI 基线。严格公平比较仍需要一个带独立 L1I/L1D、目录一致性和无共享 L2 的新 MESI 参考协议，或为 TCC 实现语义等价的共享 L2。

优先选择前者：实现 L1-only MESI reference protocol。该工作完成前，TCC Basic、FIFO、Adaptive 和后续 backoff 的内部比较仍然有效；与 MESI 的绝对开销必须保持“当前配置端到端差异”的表述。
