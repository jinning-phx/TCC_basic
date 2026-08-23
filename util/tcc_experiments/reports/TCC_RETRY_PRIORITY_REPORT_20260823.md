# TCC 冲突回退与重试优先优化报告（2026-08-23）

## 1. 执行结论

本阶段完成了冲突进度测量、固定 backoff 公平敏感性实验，以及三轮 writer-side retry-priority 优化。所有正式 Water 点均正确退出并保持 `XTT=10.0248`，无冲突微基准也通过。

结论是：当前 Water-Nsquared 64 molecules、3 timesteps、16 核配置中，已有 `base=256/max=2048/skew=15` 指数回退仍是测得的最佳固定参数。新增的提交者延期机制虽然有严格优先级和周期上限，但无论保护整个重试事务、提高触发阈值，还是只保护到上次冲突进度点，都增加了 abort 或总执行周期。因此该功能保留为默认关闭的实验机制，不能宣称为性能优化。

下一优化重点不应继续扩大 writer deferral 或固定 backoff 参数，而应剖析提交令牌、commit packet、barrier/同步关键路径。证据是：不同回退配置可将 abort 从 316 降到 69，但 `simTicks` 只在约 0.26% 范围内变化，说明冲突回滚不是当前总开销的主要决定因素。

## 2. 实现内容与代码证据

### 2.1 重试优先仲裁

- 配置入口：`configs/ruby/TCC.py:55-70`。
- SimObject 参数：`src/mem/ruby/system/Sequencer.py:182-193`。
- 每核状态和统计：`src/mem/ruby/system/TCCSequencer.hh`。
- 全局候选选择：`RubySystem::tccShouldDeferForRetry()`，位于 `src/mem/ruby/system/RubySystem.cc`。
- 提交路径接入：`TCCSequencer::tmCommit()` 在获取 commit token 前调用全局判断，位于 `src/mem/ruby/system/TCCSequencer.cc:823-835`。
- 冲突谓词：`TCCSequencer::tccRetryPriorityReadConflict()`，位于 `src/mem/ruby/system/TCCSequencer.cc:623-645`。

全局候选采用确定性的总优先级：连续 conflict abort 次数更多者优先；相同时，retry begin tick 更早者优先；仍相同时，context ID 更小者优先。当前 token owner 被排除，最大延期周期提供强制进展上限，避免形成循环等待。

### 2.2 进度门控

首次冲突位置由 `recordConflictProgress()` 记录，包含事务开始后经历的周期和指令数，代码位于 `src/mem/ruby/system/TCCSequencer.cc:544-567`。最终成功重试在 `recordCommitProgress()` 中配对，代码位于 `src/mem/ruby/system/TCCSequencer.cc:569-608`。

进度门控比较：

```text
current retry instructions <= first conflict age instructions + margin
```

只有尚未越过该位置的 retry 才能受保护。参数 `--tcc-retry-priority-progress-margin-instructions` 控制额外保护的指令数。该机制不改变 read/write set、commit packet、版本校验或 rollback 语义。

### 2.3 可复现实验脚本

- `util/tcc_experiments/run_water_retry_priority.sh`：Basic 与 retry-priority/progress-gated 对照。
- `util/tcc_experiments/run_water_conflict_backoff.sh`：固定 backoff 参数矩阵；新增可选 `EAGER_CONFLICT_ABORT`、`COMMIT_OVERHEAD_CYCLES` 和 `COMMIT_BYTES_PER_CYCLE`，默认值保持历史脚本行为。

## 3. 公平实验配置

共同配置：

- gem5 v25 TCC 构建：`build/X86_TCC/gem5.opt`；
- CPU：`TimingSimpleCPU`；
- 核数：16；
- Ruby TCC；
- workload：事务化 SPLASH-3 Water-Nsquared；
- 输入：64 molecules、3 timesteps；
- eager conflict abort：开启；
- commit packet 固定开销：1 cycle；
- commit 带宽：64 B/cycle；
- 基准 backoff：base 256、max 2048、core skew 15；
- 正确性：进程退出码 0、正常 gem5 exit、Water `XTT=10.0248`。

性能公式：

```text
relative_change = (candidate_simTicks / basic_simTicks - 1) * 100%
speedup = basic_simTicks / candidate_simTicks
```

正的 `relative_change` 表示候选更慢。

## 4. 正确性验证

### 4.1 构建和静态检查

- `git diff --check`：通过；
- `python3 -m py_compile configs/ruby/TCC.py src/mem/ruby/system/Sequencer.py`：通过；
- 两个实验脚本 `bash -n`：通过；
- `scons build/X86_TCC/gem5.opt -j1`：通过。

### 4.2 无冲突微基准

程序：`tests/tm/tcc_arbiter_pthread_v25 --options=2`，2 核。

结果目录：`/home/bxcui/gem5/benchmarks/results/tcc_progress_priority_no_conflict_micro_20260823`。

结果：每核 32 commits，共 64 commits；0 conflict abort；所有 retry-priority checks/transactions/cycles/overrides 均为 0；`simTicks=169684000`；程序报告 PASS。

该测试证明默认事务提交路径和无冲突行为未被进度门控误触发。

## 5. 固定 backoff 公平敏感性

结果目录：`/home/bxcui/gem5/benchmarks/results/water_backoff_fair_n64_s3_p16_20260823`。

| base/max | simTicks | aborts | abort rate | backoff cycles | 相对 b256 |
|---|---:|---:|---:|---:|---:|
| 64/2048 | 7,064,934,500 | 316 | 10.987% | 141,585 | +0.261% |
| 128/2048 | 7,055,023,000 | 183 | 6.672% | 82,584 | +0.120% |
| **256/2048** | **7,046,541,000** | **129** | **4.797%** | **84,019** | **0%** |
| 512/4096 | 7,054,737,500 | 119 | 4.442% | 110,408 | +0.116% |
| 1024/4096 | 7,054,015,000 | 69 | 2.625% | 132,451 | +0.106% |

所有 5 点 PASS。最低 abort 的 b1024 并非最快；b256 的 `simTicks` 最低。该实验直接证明不能用 abort 数替代性能指标。

## 6. Retry-priority 实验结果

### 6.1 第一轮：首次失败即保护整个重试事务

结果目录：`/home/bxcui/gem5/benchmarks/results/water_retry_priority_n64_s3_p16_20260823`。

| 配置 | simTicks | aborts | repeated aborts | priority cycles | 相对 Basic |
|---|---:|---:|---:|---:|---:|
| Basic | 7,046,541,000 | 129 | 66 | 0 | 0% |
| bound 32 | 7,048,115,500 | 179 | 97 | 1,632 | +0.022% |
| bound 64 | 7,054,327,000 | 173 | 90 | 2,944 | +0.111% |
| bound 128 | 7,057,148,500 | 271 | 161 | 8,244 | +0.151% |

所有保护事务在 32/64 周期配置中都到达强制上限，说明保护窗口过宽。

### 6.2 第二轮：只保护连续失败事务

结果目录：`/home/bxcui/gem5/benchmarks/results/water_retry_priority_refined_n64_s3_p16_20260823`。

| 配置 | simTicks | aborts | repeated aborts | priority cycles | 相对 Basic |
|---|---:|---:|---:|---:|---:|
| Basic | 7,046,541,000 | 129 | 66 | 0 | 0% |
| min 2 / bound 128 | 7,063,975,500 | 250 | 149 | 4,905 | +0.247% |
| min 2 / bound 256 | 7,048,403,000 | 187 | 102 | 4,171 | +0.026% |
| min 3 / bound 256 | 7,054,737,500 | 161 | 82 | 2,032 | +0.116% |

提高阈值减少了干预次数，但仍没有同时降低 abort 和总周期。

### 6.3 第三轮：只保护到首次冲突进度点

结果目录：`/home/bxcui/gem5/benchmarks/results/water_progress_priority_n64_s3_p16_20260823`。

| 配置 | simTicks | aborts | repeated aborts | priority cycles | 相对 Basic |
|---|---:|---:|---:|---:|---:|
| Basic | 7,046,541,000 | 129 | 66 | 0 | 0% |
| min 1 / margin 0 | 7,057,148,500 | 249 | 152 | 7,678 | +0.151% |
| min 1 / margin 1 | 7,056,189,000 | 288 | 178 | 8,392 | +0.137% |
| min 2 / margin 0 | 7,049,362,000 | 176 | 100 | 3,981 | +0.040% |

所有 4 点 PASS，但全部比 Basic 慢，且 abort/repeated abort 均增加。缩短保护窗口没有解决提交者延期造成的相位扰动。

## 7. 可信度与限制

- 数据来自当前 gem5 v25 TCC 二进制的重新运行，不是仅复用历史结果。
- 每个矩阵内部 CPU、核数、输入、TCC 配置、commit packet 参数一致，可做公平相对比较。
- 每点当前只有一次确定性仿真；由于没有正收益候选，没有继续 Water216 或多次重复运行。
- 本报告证明这些 writer-side deferral 方案在当前 Water64/16 配置下无效；不能证明它们对所有 workload 都无效。
- 该结果不能替代 MESI/TCC 总体公平比较，也不能证明 TCC 总开销全部来自提交路径。

## 8. 下一步优先级

1. **提交关键路径分解**：分开统计 commit token 等待、packet 带宽等待、barrier 前尾部等待和普通事务执行周期，确认 Water 总开销的主因。
2. **事件驱动 token handoff 对照**：在完全相同的 64/216 molecules、16 核配置下比较 polling commit 与已有 event-driven commit，先证明唤醒路径能否减少 retries 和关键路径周期。
3. **仅在证据支持时编码下一优化**：若 token handoff 占主导，优化直接移交/批量唤醒；若 packet 占主导，研究写集合并、目的节点过滤或 commit packet 流水化。停止继续扩大固定 backoff 和 writer-side retry protection。

当前可以对外汇报：冲突回退敏感性和三代 retry-priority 方案已实现、构建并完成正确性/性能验证；结果为明确的负结果，Basic 的 256/2048 backoff 仍是当前最佳点，下一阶段转向提交与同步关键路径优化。
