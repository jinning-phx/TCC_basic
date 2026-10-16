# STAMP FIFO 静态提交时间界验证报告（2026-10-16）

## 1. 本阶段目标

把上一阶段只在合成微基准中检查的提交阶段界和 FIFO 最坏提交延迟（WCL）检查迁移到真实 STAMP 应用。验证同时要求：

1. 应用专用 oracle 通过；
2. 真实运行中存在成功提交，并允许发生真实 abort/retry；
3. 每个成功、非溢出、非 ordered 的 FIFO 提交均被 H、分阶段和 WCL 检查覆盖；
4. 所有越界计数为 0；
5. 统计中的 WCL 配置值与解析公式完全一致。

本报告验证的是成功 FIFO 提交尝试的静态界，不把 abort 后任意次数的重试时间混入同一个 WCL 结论。

## 2. 代码改动

- `src/mem/ruby/system/TCCSequencer.cc`
  - 即使实际运行没有背靠背 release→grant 样本，也记录配置的 `P_bound` 和由它计算出的 `WCL_bound`，避免“没有拥塞样本”被误判成“公式未配置”。
- `util/tcc_experiments/stamp/run_stamp_all_basic.sh`
  - 增加 `EXTRA_GEM5_ARGS`，允许复现实验直接注入边界检查参数；
  - 增加 `SSCA2_SCALE`，使 SSCA2 验证规模可控并写入 README。
- `util/tcc_experiments/stamp/summarize_stamp_fifo_bounds.py`
  - 汇总应用 oracle、abort rate、H/P/WCL、七阶段检查和覆盖关系；
  - abort 本身不再被错误地判为边界失败；
  - 被 timeout 终止或缺少完整 `simTicks` 的目录输出为显式 `INCOMPLETE/FAIL`，而不是令汇总器异常退出。

## 3. 模型和公式

采用 FIFO arbiter，每核最多一个未完成提交请求。对成功、非溢出、非 ordered 的目标请求：

```text
H_bound = packet + collect + max(install, L1-publish) + release + control
WCL_bound(N) = 1 + (N - 1) * (H_bound + P_bound) + H_bound
```

其中：

- `H_bound`：一次成功提交持有全局 token 的静态上界；
- `P_bound`：前一提交释放 token 到下一 FIFO 请求获得 token 的静态接口间隔；
- `1`：提交请求在仲裁器采样/入队所占的 admission 周期；
- `N-1`：公平 FIFO 下目标请求之前最多存在的请求数。

本轮统一参数为：

```text
collect/line = 8 cycles
install/line = 9 cycles
L1 ACK/message = 1 cycle
release/line = 8 cycles
control = 256 cycles
P_bound = 16 cycles
```

写集容量参与容量型 H 计算，因此 4/8 核 `H_bound=4036`，16 核因最坏 L1 广播接收者数增加而为 `H_bound=4932`。对应：

```text
N=4:  WCL_bound = 16193 cycles
N=8:  WCL_bound = 32401 cycles
N=16: WCL_bound = 79153 cycles
```

## 4. 实验配置

- gem5：当前 `tcc-v25-migration` 分支，`X86_TCC_OPT/gem5.opt`；
- CPU：`TimingSimpleCPU`；
- 内存系统：Ruby；
- TCC：strict commit boundary，FIFO arbiter；
- 应用：STAMP Kmeans、Genome、SSCA2；
- 核数：4、8、16；
- Kmeans：color100，`-m4 -n4 -t0.05 -r1`；
- Genome：`-g64 -s8 -n64`；
- SSCA2：`scale=12`，`-r0 -i1.0 -u1.0 -l3 -p3`；
- 每个应用使用项目中加入的 `TCC_ORACLE` 判断最终结果正确性。

结果目录：

```text
/home/bxcui/gem5/benchmarks/results/
  stamp_fifo_static_bounds_oracle_control256_s12_8_16c_20261016/
```

最终机器可读表：

```text
fifo_static_bounds.tsv
```

## 5. 最终结果（统一配置，9/9 PASS）

| 应用 | 核 | commits | aborts | abort rate | H actual / bound | WCL actual / bound | 最紧阶段（利用率） | 结论 |
|---|---:|---:|---:|---:|---:|---:|---|---|
| Genome | 4 | 385 | 18 | 4.47% | 350 / 4036 | 543 / 16193 | packet (19.31%) | PASS |
| Genome | 8 | 384 | 48 | 11.11% | 327 / 4036 | 841 / 32401 | control (42.58%) | PASS |
| Genome | 16 | 392 | 97 | 19.84% | 612 / 4932 | 1155 / 79153 | control (77.34%) | PASS |
| Kmeans | 4 | 137 | 42 | 23.46% | 132 / 4036 | 262 / 16193 | L1-publish (6.05%) | PASS |
| Kmeans | 8 | 141 | 113 | 44.49% | 183 / 4036 | 252 / 32401 | collect (8.89%) | PASS |
| Kmeans | 16 | 149 | 189 | 55.92% | 710 / 4932 | 861 / 79153 | collect (61.13%) | PASS |
| SSCA2 | 4 | 23647 | 39 | 0.16% | 230 / 4036 | 419 / 16193 | collect (14.06%) | PASS |
| SSCA2 | 8 | 23655 | 102 | 0.43% | 784 / 4036 | 842 / 32401 | collect (68.16%) | PASS |
| SSCA2 | 16 | 23671 | 371 | 1.54% | 831 / 4932 | 1704 / 79153 | collect (72.75%) | PASS |

汇总：

- 72,561 次成功提交全部进入 H 与 WCL 覆盖关系；
- 1,019 次 abort 证明结果不是无冲突特例；
- 507,927 次阶段检查（每次成功提交 7 项）全部覆盖；
- 49,761 个 release→grant 样本全部被 P 检查覆盖；
- write overflow、H violation、phase violation、P violation、WCL violation 均为 0；
- 每个点的应用 oracle、覆盖关系和 WCL 公式检查均为 PASS。

## 6. 检查器发现并排除的问题

### 6.1 错误的刺激—oracle 配对

第一次使用了不含 `TCC_ORACLE` 的 STAMP 二进制树。程序虽然退出 0 且产生提交，但驱动正确地将其判为 FAIL。该目录只保留为负面证据，不计入通过结果：

```text
/home/bxcui/gem5/benchmarks/results/stamp_fifo_static_bounds_4c_20261016
```

### 6.2 32 周期 control 参数在真实应用上不成立

初始 8/16 核运行中，Genome 的最终结果、H 和 WCL 均通过，但 residual control 分别观察到 109 和 198 周期，超过微基准使用的 32 周期设置。检查器分别报告 2 次阶段越界，没有把应用正常退出误报为边界通过。

代码路径表明 residual control 包含 Ruby ACK 到达后，经 `notifyTmCommitReady` 唤醒 CPU、由 CPU 再次执行提交入口的控制往返。因此本轮对 ≤16 核运行包络采用保守的 256 周期配置，并重新运行统一矩阵。256 是当前 gem5 接口的实验验证参数，尚不是可综合 RTL 的形式化推导值。

### 6.3 SSCA2 scale=13 的 8/16 核首轮超时

两个点在 5 分钟保护时限到达时退出码为 124，日志中没有 fatal/panic，但没有完整 stats，故被显式记录为 `INCOMPLETE/FAIL`，不能作为机制失败或通过证据。随后用相同程序和 oracle、较小的 `scale=12` 完成统一 4/8/16 核矩阵。

## 7. 当前能够证明与不能证明的内容

能够证明（在上述配置和输入上）：

- 三个真实 STAMP 应用在 4/8/16 核下结果正确；
- 真实冲突能够触发 abort/retry，重试后 oracle 仍正确；
- 每个成功提交都经过当前检查器的 H、七阶段和 FIFO WCL 覆盖；
- 观测值未超过所配置的静态界；
- 配置的 WCL 数值确实按代码中的 FIFO 公式生成。

不能证明：

- 对所有程序、所有输入和任意硬件参数的形式完备性；
- 包含任意次数冲突回滚的端到端事务响应时间上界；
- write-set overflow、ordered transaction 等排除路径的 STAMP 覆盖；
- 256 周期 control 参数已是 RTL 可证明的硬上界；
- 当前较宽松的容量型 H/WCL 已经足够紧，或代表性能最优。

## 8. 下一步优先级

1. 把 ACK 后的提交推进从“唤醒 CPU 后重新进入伪指令”进一步抽象为明确的硬件提交 FSM 握手，或者为该 CPU↔TCC 往返推导可证明接口界，消除经验型 control 常数；
2. 将 residual control 拆分为 collect→publish、publish→release、release→finish 三个控制间隙，并追踪具体阻塞者；
3. 在成功提交 WCL 之外，单独建立有界冲突/有限重试假设下的端到端事务响应时间公式和负控实验。
