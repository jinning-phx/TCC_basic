# TCC 按写集规模自适应提交传播实验报告

日期：2026-08-25
平台：gem5 25，`X86_TCC`，Ruby，`TimingSimpleCPU`
分支：`tcc-v25-migration`

## 1. 优化目的

已有“选择性提交传播”会根据 Ruby 维护的读共享者信息，只把事务提交数据发送给可能需要观察该写入的处理器，而不是无条件发送给全部处理器。该方法能显著减少接收者和网络消息，但 Water-Nsquared 64 molecules/16 核实验表明，总是采用选择性传播会改变并发时序，使 abort 从 129 次上升到 156 次，最终 `simTicks` 反而增加 0.079%。

本轮增加一个保守的按事务写集规模选择策略：

- 小事务：继续使用完整提交广播，避免为了很小的数据包改变高冲突程序的提交时序；
- 大事务：使用基于读共享者的选择性传播，降低广播扇出和网络通信量；
- 决策条件：`write_set_lines >= tcc_selective_commit_min_lines`；
- 默认阈值为 1，保持原有选择性传播功能的兼容语义；未开启选择性传播时，TCC 行为不变。

该优化是一项写集大小感知的传播策略，不改变事务原子提交、冲突检测、abort 或 rollback 语义。

## 2. 代码实现与接入路径

### 2.1 配置参数

- `configs/ruby/TCC.py:44`：增加命令行参数 `--tcc-selective-commit-min-lines`；
- `configs/ruby/TCC.py:148`：把参数传入每个 `TCCSequencer`；
- `src/mem/ruby/system/Sequencer.py:173`：定义 SimObject 参数 `tcc_selective_commit_min_lines`，默认值为 1。

### 2.2 提交路径

- `src/mem/ruby/system/TCCSequencer.hh:108`：保存每个 sequencer 的阈值；
- `src/mem/ruby/system/TCCSequencer.cc:887-888`：在 `TCCSequencer::tmCommit()` 中比较当前事务的 `m_write_lines.size()` 与阈值；
- `src/mem/ruby/system/TCCSequencer.cc:901`：把本次事务的选择结果传给 `RubySystem::tccCommitDestinations()`；
- 达到阈值时使用选择性目标集合；未达到阈值时退回原有全广播目标集合。

### 2.3 新增统计

- `m_tcc_selective_commit_packets`：真正采用选择性传播的提交包数量；
- `m_tcc_selective_commit_lines`：这些选择性提交包包含的缓存行总数；
- `m_tcc_selective_fallback_packets`：因写集小于阈值而退回全广播的提交包数量。

统计定义位于 `src/mem/ruby/system/TCCSequencer.hh:186-188`，注册和更新位于 `src/mem/ruby/system/TCCSequencer.cc:92-96, 890-893`。

### 2.4 实验脚本

- `util/tcc_experiments/run_radix_selective_wide.sh`：支持 `label:selective:min_lines` 格式的阈值矩阵，并采集提交包、接收者和网络消息；
- `util/tcc_experiments/run_water_selective_commit.sh`：同样支持阈值矩阵，并额外检查 Water 的 XTT、abort rate 和控制消息。

## 3. 固定实验配置

所有对比使用相同的：

- gem5 二进制：`build/X86_TCC/gem5.opt`；
- 配置：`configs/deprecated/example/se.py --ruby`；
- CPU：`TimingSimpleCPU`；
- TCC：eager conflict abort；
- conflict-aware backoff：base 256 cycles，max 2048 cycles，core skew 15 cycles；
- commit overhead：1 cycle；
- commit bandwidth：64 B/cycle；
- 仅改变是否选择性传播以及最小写集阈值。

性能收益统一按以下公式计算：

```text
speedup(%) = (full_broadcast_simTicks / adaptive_simTicks - 1) * 100
```

正数表示自适应方案更快。`host_seconds` 只用于估计实验耗时，不用于目标机性能结论。

## 4. 正确性验证

### 4.1 小事务 fallback 与真实回滚

微基准 `tcc_clone_conflict_v25`，2 核，阈值 4：

- 最终值为 15，测试通过；
- 2 次 commit、1 次冲突 abort，并发生真实 rollback/retry；
- 两个提交包均进入 fallback，选择性提交包为 0。

这证明小事务不会绕过原有冲突与回滚机制，阈值判断也确实进入执行路径。

### 4.2 大事务选择性路径

微基准 `tcc_arbiter_pthread_v25 --options=2`，2 核，阈值 4：

- 64 次 commit、0 abort，测试通过；
- 64 个提交包全部采用选择性传播；
- 共 2048 个选择性提交缓存行，fallback 为 0。

这证明达到阈值的大事务会进入选择性传播路径。

## 5. Radix 实验

工作负载：SPLASH-3 Radix 的事务化 histogram 版本 `RADIX_HIST_TX_FIXED`。参数为 262144 keys、radix 1024、max key 67108864。排序结果必须出现 `PASSED: All keys in place.`，且日志不得包含 fatal、panic 或非零模拟退出。

### 5.1 总是选择性传播的基线

| 核数 | 全广播 simTicks | 总是选择性 simTicks | 性能收益 | abort |
|---:|---:|---:|---:|---:|
| 2 | 93,377,478,500 | 93,377,478,500 | 0.000% | 0 |
| 4 | 51,485,377,000 | 51,478,553,500 | 0.013% | 0 |
| 8 | 31,310,811,000 | 31,284,437,000 | 0.084% | 0 |
| 16 | 21,496,369,000 | 21,385,496,000 | 0.518% | 0 |

所有点均排序正确。收益随核心数增加，说明减少广播扇出的价值主要出现在较大并行规模。

### 5.2 16 核阈值搜索

| 策略 | 阈值 | simTicks | 相对全广播收益 | 选择性包 | fallback 包 | 网络消息 |
|---|---:|---:|---:|---:|---:|---:|
| 总是选择性 | 1 | 21,385,496,000 | 0.518% | 26,112 | 0 | 166,435,802 |
| 自适应 | 4 | 21,387,873,500 | 0.507% | 26,109 | 3 | 166,436,178 |
| 自适应 | 8 | 21,380,087,000 | 0.544% | 17,941 | 8,171 | 167,893,100 |
| 自适应 | 16 | 21,384,756,000 | 0.522% | 16,384 | 9,728 | 168,328,364 |
| 自适应 | 32 | 21,378,078,000 | 0.553% | 230 | 25,882 | 182,991,582 |

若只看 `simTicks`，阈值 32 是当前已测点中的最佳值，相对全广播提升 0.553%。但它只选择性传播 230/26,112 个事务，接收者只减少 1.40%，网络消息只减少 0.146%。阈值 8 的执行时间仅比阈值 32 多 0.0094%，却把接收者减少 91.28%、网络消息减少 8.39%，因此它是当前更合理的“性能—通信量”平衡点。该结果同时说明最小网络流量不必然对应最小执行时间，单个工作负载上的最小 `simTicks` 也不必然是最有推广价值的参数。

### 5.3 阈值 8 的核心数扩展

| 核数 | 全广播 simTicks | 阈值 8 simTicks | 性能收益 | 接收者减少 | 网络消息减少 | PASS |
|---:|---:|---:|---:|---:|---:|:---:|
| 2 | 93,377,478,500 | 93,377,478,500 | 0.000% | 91.08% | 7.06% | 是 |
| 4 | 51,485,377,000 | 51,478,553,500 | 0.013% | 91.11% | 8.02% | 是 |
| 8 | 31,310,811,000 | 31,283,685,000 | 0.087% | 91.16% | 8.45% | 是 |
| 16 | 21,496,369,000 | 21,380,087,000 | 0.544% | 91.28% | 8.39% | 是 |

4/4 核数点通过，排序结果正确，abort 均为 0。当前证据支持“阈值 8 对 Radix 不造成低核退化，并在 16 核产生约 0.54% 收益”。

## 6. Water-Nsquared 保护实验

### 6.1 高冲突点：64 molecules、3 timesteps、16 核

| 策略 | 阈值 | simTicks | commit | abort | abort rate | 选择性包 | fallback 包 | XTT |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 全广播 | - | 7,046,541,000 | 2560 | 129 | 4.797% | 0 | 0 | 10.0248 |
| 总是选择性 | 1 | 7,052,138,000 | 2560 | 156 | 5.744% | 2560 | 0 | 10.0248 |
| 自适应 | 4 | 7,046,541,000 | 2560 | 129 | 4.797% | 0 | 2560 | 10.0248 |
| 自适应 | 8 | 7,046,541,000 | 2560 | 129 | 4.797% | 0 | 2560 | 10.0248 |

Water 该点的 2560 个事务写集均小于 4 行。因此阈值 4/8 全部 fallback，并逐项复现全广播的 simTicks、指令数、abort、retry 和等待周期。它消除了总是选择性传播带来的 0.079% 退化。

### 6.2 低冲突点：216 molecules、1 timestep、16 核

阈值 8 实验结果：

- PASS，XTT = 9.21751；
- `simTicks = 33,483,279,000`；
- 4000 commit、29 abort，abort rate 0.7198%；
- 4000 个事务全部 fallback，选择性包为 0；
- 结果与相同配置的历史全广播控制点逐项一致。

该点说明阈值 8 不仅保护 64 molecules 高冲突场景，也保护更大问题规模的低冲突场景。但由于选择性路径没有在 Water 中被触发，本结果只能证明“无退化保护”，不能证明 Water 获得了传播优化收益。

## 7. 构建与静态检查

- `scons build/X86_TCC/gem5.opt -j1`：通过；
- Python 配置文件语法检查：通过；
- 两个 shell 实验脚本语法检查：通过；
- `git diff --check`：通过；
- 两个微基准、Radix 2/4/8/16 核、Water 64 与 216 molecules 的目标点均通过结果校验。

## 8. 结论与证据边界

本轮得到的结论是：

1. 写集大小阈值能够把“降低通信”和“避免小事务时序扰动”结合起来；
2. 阈值 32 是 Radix 16 核的纯性能最佳点，相对全广播提升 0.553%；阈值 8 是更均衡的候选，相对全广播提升 0.544%，2/4/8 核无性能退化；
3. Radix 阈值 8 将提交接收者减少约 91%，将 Ruby 网络消息减少约 7.1%～8.5%；
4. Water 的事务写集很小，阈值 8 自动退回全广播，修复了总是选择性传播造成的 0.079% 高冲突点退化；
5. 所有正确性检查均通过，Water 最终物理量与控制点一致。

当前不能声称：

- 该机制对所有 SPLASH-3 应用都有性能收益；
- 0.544%～0.553% 已达到统计意义上的稳定收益，目前尚未进行多次重复运行；
- Ruby 的共享者目录查询、目录容量和硬件实现成本为零。当前模型复用了已有目录状态，尚未单独建模查表能耗、有限目录容量或额外元数据开销；
- 该结果可以直接替代与公平 MESI/基础 TM 配置的最终总体比较。

## 9. 下一步最小工作

优先级建议：

1. 在 LU、FFT、Ocean 上各运行 8/16 核的 full 与阈值 8，确认跨应用不退化；
2. 对 Radix 16 核的 full、阈值 8 各重复至少 3 次。gem5 目标机 `simTicks` 通常是确定的；重复实验主要用于排除脚本、输入和构建变化；
3. 为选择性传播增加可配置目录查询延迟，并做 0/1/2 cycles 敏感性分析，防止把目录选择成本隐含为免费；
4. 如果阈值 8 在跨应用中稳定，再考虑用近期事务大小或冲突历史动态调整阈值，而不是继续硬编码单一常数。

## 10. 结果位置

- Radix 全广播/总是选择性：`/home/bxcui/gem5/benchmarks/results/radix_selective_wide_p{2,4,8,16}_20260825/`；
- Radix 阈值 4/8：`/home/bxcui/gem5/benchmarks/results/radix_adaptive_selective_p16_20260825/`；
- Radix 阈值 16/32：`/home/bxcui/gem5/benchmarks/results/radix_adaptive_selective_thresholds16_32_20260825/`；
- Radix 阈值 8 扩展：`/home/bxcui/gem5/benchmarks/results/radix_adaptive_selective_scaling_20260825/`；
- Water 64：`/home/bxcui/gem5/benchmarks/results/water_adaptive_selective_n64_s3_p16_20260825/`；
- Water 216：`/home/bxcui/gem5/benchmarks/results/water_adaptive_selective_n216_s1_p16_20260825/`；
- 微基准：`/home/bxcui/gem5/benchmarks/results/tcc_adaptive_selective_micro_20260825/`。
