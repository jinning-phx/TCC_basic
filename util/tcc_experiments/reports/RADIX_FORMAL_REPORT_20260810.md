# gem5 v25 TCC：SPLASH-3 Radix 正式实验报告

日期：2026-08-10

## 1. 实验目的

本次实验用于验证普通写发布路径修复后，Basic TCC、FIFO 提交仲裁和自适应提交仲裁能否在 2/4/8/16 核上完成真实并行负载，并与 MESI_Two_Level 基线比较执行周期。同时检查原先 16 核 Ruby 请求长期不完成、触发 deadlock watchdog 的问题是否消失。

## 2. 代码版本与修复

- 仓库：`/home/bxcui/gem5/gem5_v25_tcc`
- 分支：`tcc-v25-migration`
- 实验开始时的提交：`366fdaa168ee`
- gem5：25.1.0.1（由正式运行日志记录）
- 修复位置：
  - `src/mem/ruby/system/TCCSequencer.cc:258-275`
  - `src/mem/ruby/protocol/TCC-cache.sm:266-273`
- 修复含义：普通、非事务 store 只把本次请求实际修改的字节发布到共享内存，并提升该缓存行的 TCC 版本；Ruby 网络仍向所有 L1 广播该行的失效控制消息，不再把完整 DataBlk 发送到目录并等待目录写回。
- 修复原因：发布完整缓存行时，如果两个处理器在失效消息到达前修改同一行的不同字节，后发布者会把自己旧副本中的其他字节覆盖回内存，产生 lost update；目录还会把高频同步写串行化，导致 16 核请求长期不完成。

显式事务的私有写缓冲和 commit packet 路径未由此修改。

## 3. 实验配置

- CPU：`TimingSimpleCPU`
- 核数：2、4、8、16
- 系统时钟：1 GHz（`config.ini` 中 `clock=1000` ticks，1 tick=1 ps）
- 内存系统：Ruby
- 缓存行：64 B
- 地址范围：512 MiB
- 每核 L1I：32 KiB，2-way
- 每核 L1D：64 KiB，2-way
- MESI 基线额外配置共享 L2：2 MiB，8-way
- TCC 网络：5 个 virtual networks；MESI：3 个 virtual networks
- 负载：SPLASH-3 Radix
- 参数：`-n262144 -r1024 -m67108864 -t`
- 事务化版本：局部 histogram 更新，`TCC_RADIX_GRAIN=32`
- 四种配置：MESI_Two_Level、Basic TCC、FIFO TCC、Adaptive TCC
- 每个数据点运行一次；程序必须退出码为 0 且输出 `PASSED: All keys in place.` 才记为 PASS。

运行脚本：`util/tcc_experiments/run_radix_tcc_fixed_mode.sh`。每个结果目录保存 `command.txt`、`console.log`、`stats.txt`、`config.ini`、`config.json`、`host_time.txt` 和 `exit_code.txt`。

## 4. 正确性结果

四种配置、四种核数共 16 个数据点全部通过（16/16 PASS）。所有数据点退出码均为 0，Radix 最终 key 排序校验均通过。Basic、FIFO 和 Adaptive 的 16 核运行均未再触发 Ruby deadlock watchdog。

额外短回归：

- `tcc_successive_partial_line_o2`：PASS，验证连续部分缓存行提交不会破坏未写字节。
- 两核小规模 Radix（32768 keys，grain=128）：PASS，验证修复后的按字节发布不会破坏 pthread/benchmark 控制数据。

## 5. 正式数据

### 5.1 执行周期与相对 MESI 性能

定义：`speedup_vs_MESI = MESI_simTicks / TCC_simTicks`。小于 1 表示 TCC 比 MESI 慢。

| 核数 | MESI simTicks | Basic simTicks | Basic/MESI | FIFO simTicks | FIFO/MESI | Adaptive simTicks | Adaptive/MESI |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 2 | 68,329,370,000 | 93,484,143,500 | 0.7309 | 93,484,143,500 | 0.7309 | 93,484,143,500 | 0.7309 |
| 4 | 38,183,325,500 | 51,635,590,000 | 0.7395 | 51,566,129,500 | 0.7405 | 51,593,750,500 | 0.7401 |
| 8 | 23,349,364,000 | 31,405,034,500 | 0.7435 | 31,351,115,500 | 0.7448 | 31,377,788,000 | 0.7441 |
| 16 | 16,452,070,500 | 21,444,168,500 | 0.7672 | 21,437,703,500 | 0.7674 | 21,472,153,500 | 0.7662 |

换算成 TCC 相对 MESI 的周期开销：Basic 为 36.81%、35.23%、34.50%、30.34%；FIFO 为 36.81%、35.05%、34.27%、30.30%；Adaptive 为 36.81%、35.12%、34.38%、30.51%。

### 5.2 TCC 事件统计

| 模式 | 核数 | commits | aborts | commit retries | commit wait cycles | commit packet bytes |
|---|---:|---:|---:|---:|---:|---:|
| Basic | 2 | 24,768 | 0 | 731 | 849,768 | 9,718,664 |
| Basic | 4 | 24,960 | 0 | 1,929 | 867,399 | 9,830,792 |
| Basic | 8 | 25,344 | 0 | 4,460 | 905,021 | 10,055,048 |
| Basic | 16 | 26,112 | 0 | 8,662 | 972,985 | 10,503,560 |
| FIFO | 2 | 24,768 | 0 | 731 | 849,768 | 9,718,664 |
| FIFO | 4 | 24,960 | 0 | 1,915 | 867,262 | 9,830,792 |
| FIFO | 8 | 25,344 | 0 | 4,097 | 902,041 | 10,055,048 |
| FIFO | 16 | 26,112 | 0 | 8,945 | 975,277 | 10,503,560 |
| Adaptive | 2 | 24,768 | 0 | 731 | 849,768 | 9,718,664 |
| Adaptive | 4 | 24,960 | 0 | 2,073 | 868,777 | 9,830,792 |
| Adaptive | 8 | 25,344 | 0 | 4,323 | 903,861 | 10,055,048 |
| Adaptive | 16 | 26,112 | 0 | 9,038 | 976,921 | 10,503,560 |

这里的 retry 是提交令牌/仲裁重试，不是事务回滚。abort 全为 0 是因为当前事务化区域把各线程的局部 histogram chunk 作为主要写集，冲突很低；这批实验不能证明 RAW 冲突回滚路径。

### 5.3 仲裁策略比较

定义：`gain_vs_basic = Basic_simTicks / candidate_simTicks - 1`。

- FIFO 相对 Basic：2 核 0%，4 核 +0.135%，8 核 +0.172%，16 核 +0.030%。
- Adaptive 相对 Basic：2 核 0%，4 核 +0.081%，8 核 +0.087%，16 核 -0.130%。

因此在该低冲突 Radix 负载上，FIFO 只有极小的稳定正收益；Adaptive 没有稳定优于 FIFO 或 Basic。差异不足 0.2%，且每点只运行一次，不能作为统计显著性结论。

## 6. 可以证明与不能证明的结论

可以证明：

1. 修复后的三个 TCC 版本都能在 2/4/8/16 核完成该事务化 Radix 数据集，最终内存结果正确。
2. 原先 16 核普通写/目录路径导致的 watchdog 失败在该矩阵中不再复现。
3. commit、仲裁重试、等待周期和 commit packet 字节统计随核数增长，且被实际运行更新。
4. 对该负载而言，FIFO/Adaptive 仲裁的影响远小于 TCC 相对 MESI 的总体开销。

不能证明：

1. 不能证明冲突检测和 rollback 在真实应用中正确，因为本负载 0 abort。
2. 不能把 30%~37% 周期开销解释为“纯 TCC 协议开销”：MESI 配置有 2 MiB L2，而当前 TCC 配置没有同构 L2，比较条件并非只改变一致性机制。
3. 当前普通兼容写的数据更新使用 `functionalAccess`，数据字节本身不经过定时内存请求；Ruby 只对失效控制消息计时。因此当前结果适合功能验证和近似性能趋势，不是严格的周期精确带宽结论。
4. 单次运行不能判断不足 0.2% 的仲裁差异是否显著。
5. 该结果不覆盖其他 SPLASH-3 应用、SPEC、写缓冲溢出、缓存替换、中断/I/O 或有序事务。

## 7. 下一步建议

1. 把普通兼容写改为携带 byte mask/offset 的真正 Ruby 定时消息，在目录/内存侧按字节合并，并保留失效广播；重新跑本矩阵，消除 `functionalAccess` 的性能偏差。
2. 建立同构缓存层次的 MESI/TCC 对照，至少保证 L1、L2、内存、频率、互连带宽完全相同，再报告协议开销。
3. 增加必然 RAW 冲突和共享 histogram 的应用实验，使 abort/rollback 非零；每个点至少重复 3 次，并给出均值、标准差或置信区间。

## 8. 结果位置

统一结果根目录：

`/home/bxcui/gem5/benchmarks/results/splash3_radix_formal_fixed_20260810`

汇总文件：

- `mesi/summary.tsv`
- `basic/summary.tsv`
- `fifo/summary.tsv`
- `adaptive/summary.tsv`
