# gem5 v25 TCC：普通锁原子操作修复与 SPLASH-3 正式实验报告

日期：2026-08-10

分支：`tcc-v25-migration`

gem5：25.1.0.1

## 1. 执行摘要

本轮修复了 TCC 独立缓存模型在运行 pthread/SPLASH-3 时的一个关键兼容性错误：普通（非显式 TCC 事务）x86 locked read-modify-write 操作此前没有跨核心的全局互斥语义，多个核心可能从各自的 clean/shared 副本读取旧值并并发更新，最终破坏 pthread mutex。另一个相邻错误是原子操作完成后错误地公开 Packet 中的旧值，而不是 Ruby `DataBlock` 中的新值。

修复后：

- 三种 TCC 构建（Basic、FIFO、Adaptive）均重新编译成功；
- 局部写、强制 RAW 冲突/回滚微基准通过；
- SPLASH-3 LU 与 FFT 的 2/4/8/16 核、MESI/Basic/FIFO/Adaptive 共 32/32 通过；
- Radix 的 Basic/FIFO/Adaptive、2/4/8/16 核共 12/12 重新通过；结合不受该修复影响且配置未变的 MESI 4 点，Radix 对比矩阵为 16/16 可用。

这些结果证明当前模型能够运行三个真实多线程程序，并保持 pthread 同步及已覆盖的 TCC 提交/冲突回滚行为。它们尚不能证明普通兼容性写入具有完整的周期精确网络建模，也不能证明 FIFO/Adaptive 仲裁在现有低冲突工作负载上显著优于 Basic。

## 2. 错误表现、根因和修复

### 2.1 错误表现

修复前，LU 在多核 TCC 配置下出现超时或 glibc 断言：

```text
pthread_mutex_lock.c:94: __pthread_mutex_cond_lock:
Assertion 'mutex->__data.__owner == 0' failed
```

MESI 的同一程序和输入能够通过，因此问题定位在 TCC 独立缓存路径，而不是 LU 输入或 pthread 程序本身。

### 2.2 两层根因

1. gem5 原子读改写完成后，Packet 保存要返回 CPU 的旧值，更新后的值位于 Ruby `DataBlock`。若把 Packet 数据公开到物理内存，会把旧值写回。
2. TCC 缓存行保持 clean/shared，不具备 MESI 的 Exclusive/Modified 所有权。普通 x86 locked RMW 仅在单个 Sequencer 内执行时，不能阻止另一个核心同时从陈旧副本启动同一缓存行的 locked RMW。

### 2.3 代码修复

- `Sequencer::hitCallback` 在更新 Ruby `DataBlock` 后，将 `DataBlock` 和 `llscSuccess` 传给 TCC 后处理钩子：`src/mem/ruby/system/Sequencer.cc:770-785`。
- `TCCSequencer::tccPostDataAccess` 从更新后的 `DataBlock` 提取写入字节；失败的 store-conditional 不公开数据：`src/mem/ruby/system/TCCSequencer.cc:303-326`。
- 新增按缓存行索引的全局兼容性 locked-RMW owner 表：`src/mem/ruby/system/TCCSequencer.cc:19-20`、`TCCSequencer.hh:58-59`。
- locked read 在发出前获得行所有权，并丢弃本地可能陈旧的 I/D cache 副本；其他核心返回 `RequestStatus_BufferFull`，由 RubyPort retry 机制等待：`TCCSequencer.cc:218-249`。
- paired locked write 只能由 owner 发出；完成后释放 owner 并唤醒所有 TCC Sequencer 的等待请求：`TCCSequencer.cc:252-255,328-337`。
- Sequencer 析构时清理由自己持有的兼容性锁：`TCCSequencer.cc:66-78`。

显式 TCC 事务内的 LL/SC、AMO、locked RMW 和 swap 仍被明确拒绝，不会被这条兼容路径静默处理：`TCCSequencer.cc:261-264`。

## 3. 正确性回归

| 测试 | 结果 | 关键证据 |
|---|---:|---|
| successive partial-line write | PASS | `simTicks=2,878,000` |
| shared clone RAW conflict | PASS | core0 commit=1；core1 commit=1、abort=1、conflict_abort=1、remote_conflict=1；回滚后重新读取 5，最终提交 15 |
| LU 4 核 Basic 预检 | PASS | `simTicks=8,280,487,000` |
| LU 8 核 Basic 预检 | PASS | `simTicks=7,208,116,500` |
| LU 4/8 核 FIFO、Adaptive 预检 | PASS | 输出正确，未再触发 pthread mutex 断言 |

冲突微基准的终端信息为：

```text
PASS: shared clone conflict rolled back, reread 5, and committed 15
```

该测试是本轮“冲突确实导致 abort/rollback/retry，而非只增加统计计数”的直接证据。真实应用矩阵中的 abort 均为 0，不能用真实应用矩阵本身证明回滚路径。

## 4. 正式实验配置

- CPU：`TimingSimpleCPU`
- 内存系统：Ruby
- 核数：2、4、8、16
- 应用：SPLASH-3 LU、FFT、Radix
- LU：`n=128`、`b=16`、`-t`
- FFT：`m=12`、`-t`
- 配置：MESI、TCC Basic、TCC FIFO、TCC Adaptive
- MESI 程序：原始 `/home/bxcui/gem5/benchmarks/Splash-3`
- TCC 程序：事务化 `/home/bxcui/gem5/benchmarks/Splash-3-TCC`
- LU/FFT 结果：`/home/bxcui/gem5/benchmarks/results/splash3_lu_fft_global_locked_rmw_20260810`
- Radix 重跑结果：`/home/bxcui/gem5/benchmarks/results/splash3_radix_global_locked_rmw_20260810`
- LU/FFT 运行脚本：`util/tcc_experiments/run_splash3_lu_fft_formal_mode.sh`

每个点目前只运行一次。性能主指标采用 `simTicks`；hostSeconds 只反映模拟器宿主运行时间，不作为被模拟程序性能结论。

计算公式：

```text
TCC overhead = (TCC_simTicks / MESI_simTicks - 1) * 100%
arbiter gain = (Basic_simTicks / Variant_simTicks - 1) * 100%
```

## 5. LU/FFT 实验结果

### 5.1 simTicks

| 应用 | 核数 | MESI | Basic | FIFO | Adaptive |
|---|---:|---:|---:|---:|---:|
| LU | 2 | 10,110,458,500 | 10,321,523,000 | 10,321,523,000 | 10,321,523,000 |
| LU | 4 | 8,017,959,500 | 8,280,487,000 | 8,280,487,000 | 8,280,487,000 |
| LU | 8 | 6,889,871,500 | 7,208,116,500 | 7,208,116,500 | 7,208,116,500 |
| LU | 16 | 6,207,168,000 | 6,632,708,500 | 6,632,708,500 | 6,632,708,500 |
| FFT | 2 | 5,209,648,500 | 5,472,481,500 | 5,472,481,500 | 5,472,481,500 |
| FFT | 4 | 3,956,062,500 | 4,157,866,000 | 4,157,866,000 | 4,157,866,000 |
| FFT | 8 | 3,349,601,000 | 3,546,477,500 | 3,548,494,000 | 3,549,440,000 |
| FFT | 16 | 3,147,094,500 | 3,505,727,500 | 3,496,657,000 | 3,501,356,500 |

### 5.2 相对 MESI 开销

| 应用/配置 | 2 核 | 4 核 | 8 核 | 16 核 |
|---|---:|---:|---:|---:|
| LU Basic/FIFO/Adaptive | 2.09% | 3.27% | 4.62% | 6.86% |
| FFT Basic | 5.05% | 5.10% | 5.88% | 11.40% |
| FFT FIFO | 5.05% | 5.10% | 5.94% | 11.11% |
| FFT Adaptive | 5.05% | 5.10% | 5.97% | 11.26% |

LU 三种仲裁的 simTicks 完全相同。FFT 16 核时 FIFO 相对 Basic 改善约 0.259%，Adaptive 改善约 0.125%；其余差异接近零或略为负向。以单次运行结果不能宣称统计显著。

### 5.3 事务与仲裁统计

- LU 每个点：204 commits、0 aborts；commit packet bytes 约 489 KB；commit retries 随核心数约为 78、140、192、94。
- FFT Basic commits：2/4/8/16 核分别为 1152、1920、3456、6528；全部 0 abort。
- FFT Basic commit retries：98、265、1491、5480；commit wait cycles：76,678、84,378、94,758、177,242。
- FFT 16 核 FIFO：6528 commits、6656 retries、186,473 wait cycles。
- FFT 16 核 Adaptive：6528 commits、5635 retries、178,468 wait cycles。

这说明核心数增加后提交竞争明显上升，但当前提交等待只占总 simTicks 的很小部分，所以改变仲裁策略对总执行时间影响有限。

## 6. Radix 修复后重跑

| 核数 | MESI（既有、配置未变） | Basic（新） | FIFO（新） | Adaptive（新） |
|---:|---:|---:|---:|---:|
| 2 | 68,329,370,000 | 93,437,175,000 | 93,437,175,000 | 93,437,175,000 |
| 4 | 38,183,325,500 | 51,574,311,500 | 51,563,559,500 | 51,603,512,000 |
| 8 | 23,349,364,000 | 31,347,045,000 | 31,326,508,500 | 31,334,295,000 |
| 16 | 16,452,070,500 | 21,403,055,000 | 21,426,804,500 | 21,401,615,000 |

Basic 相对 MESI 开销为 36.75%、35.07%、34.25%、30.09%。FIFO/Adaptive 相对 Basic 的差异均小于 0.12%，现有 Radix 边界也没有形成足够强的仲裁策略区分度。

## 7. 结果能证明与不能证明的内容

### 可以证明

- 修复后的独立 TCC 缓存路径能够正确运行 LU、FFT、Radix 的 2/4/8/16 核测试。
- 普通 pthread 锁所依赖的 locked RMW 不再因各核心 clean/shared 副本而破坏互斥。
- 已覆盖的显式 TCC RAW 冲突会产生真实 abort、rollback、重新读取和再提交。
- Basic/FIFO/Adaptive 的提交、等待、重试与 commit packet 统计均在真实应用中发生。

### 不能证明

- 不能证明所有原子指令、系统调用、异常、缓存替换和缓冲区满场景都已完备。
- 兼容性普通写仍通过 `functionalAccess` 直接更新物理数据；失效控制在时序路径中，但数据公开没有完整占用 Ruby/NoC 带宽。因此它不是完全周期精确的普通写/原子通信模型。
- 新增的全局 locked-RMW owner 是功能正确性序列化模型；等待通过 CPU retry 体现，但尚无专用互连锁消息及明确的锁消息带宽统计。
- 当前 MESI 有 2 MiB L2，而 TCC 配置没有同构 L2；因此本文数字是“当前完整配置”的比较，不能将全部开销归因于 TCC 协议本身。
- 每点只有一次运行，不能给出误差条或统计显著性。
- 真实应用边界均为 0 abort，不能评价高冲突下三种仲裁与回退策略。

## 8. 下一步最小工作

1. 将普通兼容性写和 locked-RMW 从物理 `functionalAccess` 改成完整的 timed Ruby 消息路径，并统计数据包、失效包和锁相关流量。
2. 创建缓存层级完全匹配的 MESI/TCC 配置，至少重复 3 次，报告均值和波动，再做公平性能归因。
3. 为真实应用构造可控冲突版本，系统扫描冲突率、事务粒度和提交延迟，让 Basic/FIFO/Adaptive 的区别可测。
