# TCC 提交网络隔离阶段报告（2026-10-21）

## 1. 阶段目标与结论

本阶段把 TCC 的提交请求和确认消息从普通 Ruby 请求/响应虚拟网络中拆出，并为时间可预测配置增加显式准入检查。运行结果表明：

- 提交数据、提交发布、释放和 L1 发布确认走 vnet 0；
- 目录 collect/install/release 确认走 vnet 1；
- 普通 READ/WRITE/IFETCH 仍走 vnet 2，普通 DATA 仍走 vnet 4；
- `SimpleNetwork + Crossbar + --simple-physical-channels` 为每个 vnet 建立独立物理通道，因此提交链路不再与普通 Ruby 流量共享同一链路服务队列；
- 单核提交和双核冲突/回滚均正确，专用消息缓冲具有非零流量；
- 不满足已分析网络条件的配置会在启动阶段拒绝，而不是无提示地退化为无保证配置。

这关闭的是“提交消息与普通 Ruby 流量共享链路队列”这一可预测性缺口。它**尚未**关闭目录到内存控制器的共享服务缺口，因而不能据此宣称完整系统已经具有无条件的最坏提交时延保证。

## 2. 代码实现

### 2.1 配置与准入

文件：`configs/ruby/TCC.py`

- 新增 `--tcc-isolated-commit-network`；
- 启用该选项时强制要求：
  - `--network=simple`；
  - `--simple-physical-channels`；
  - `--topology=Crossbar`；
  - `--tcc-fail-stop-protected-service-deadlines`；
- 为每个 L1 控制器连接三个专用缓冲：
  - `commitRequestFromCache`；
  - `commitRequestToCache`；
  - `commitResponseToCache`；
- 为目录控制器连接两个专用缓冲：
  - `commitRequestToDir`；
  - `commitResponseFromDir`；
- 补充 `from m5.util import panic`，使已有和新增的错误配置分支能够输出预期诊断。

### 2.2 L1 控制器路径

文件：`src/mem/ruby/protocol/TCC-cache.sm`

- `TCC_COMMIT_DATA`、`TCC_COMMIT`、`TCC_RELEASE` 和 `TCC_COMMIT_ACK` 改走 vnet 0；
- `TCC_COLLECT_ACK`、`TCC_INSTALL_ACK`、`TCC_RELEASE_ACK` 改走 vnet 1；
- 普通 `WRITE` 留在 vnet 2，普通 `DATA` 留在 vnet 4；
- 专用提交响应输入端口 rank=3，专用提交请求输入端口 rank=2，普通响应 rank=1，普通请求/CPU 请求 rank=0；
- 为专用端口分别增加 dequeue 和消息延迟统计，避免把提交消息错误计入普通 vnet。

### 2.3 目录控制器路径

文件：`src/mem/ruby/protocol/TCC-dir.sm`

- commit collect/publish/release 从专用 vnet 0 输入；
- collect/install/release ACK 从专用 vnet 1 输出；
- 内存完成 rank=3、提交输入 rank=2、普通目录请求 rank=0；这既让提交优先于普通请求，也保证内存完成能够推进状态并唤醒被阻塞的提交端口；
- commit 请求拥有独立的 pop/stall 路径；
- 普通兼容写和事务发布写分别使用 `queueWrite` 与 `queueCommitWrite`，确保每个动作读取正确的输入端口。

目录发布仍通过 `requestToMemory` 向内存写入，并等待 `MemoryAck` 后发送 install ACK。这条内存服务路径仍与普通内存请求共享。

## 3. 验证方法

一键脚本：

```bash
bash util/tcc_experiments/run_tcc_isolated_commit_network.sh
```

输出目录：

```text
results/tcc_isolated_commit_network/
```

矩阵包含五项：

1. `positive`：单核空事务与非空事务连续提交；
2. `two_core_conflict`：两个核心发生确定冲突，验证 abort/rollback/retry；
3. `phase_collision`：普通兼容写与 phased commit 反复争用同一批行，覆盖提交端口 stall、内存完成和 wakeup；
4. `network_negative`：请求 Garnet 时必须拒绝；
5. `physical_channel_negative`：只有逻辑 vnet、未启用物理通道时必须拒绝。

此外重跑上一阶段：

```bash
bash util/tcc_experiments/run_tcc_protected_service_deadlines.sh
```

结果仍为 `4/4 PASS`。

## 4. 实验结果

### 4.1 隔离网络矩阵

结果：`5/5 PASS`。

| 用例 | simTicks | commit | abort | 关键结论 |
|---|---:|---:|---:|---|
| positive | 914,500 | 2 | 0 | 两次提交完成，专用 vnet 0/1 均有流量 |
| two_core_conflict | 2,975,000 | 2 | 1 | 冲突事务真实回滚并重试，最终两次提交 |
| phase_collision | 6,574,000 | 64 | 0 | 普通写与提交阶段反复重叠，stall/wakeup 后全部完成 |
| network_negative | 不进入仿真 | - | - | Garnet 被准入规则拒绝 |
| physical_channel_negative | 不进入仿真 | - | - | 缺少物理 vnet 通道被拒绝 |

`positive` 专用消息缓冲计数：

- directory `commitRequestToDir`: 3；
- directory `commitResponseFromDir`: 3；
- L1 `commitRequestFromCache`: 4；
- L1 `commitRequestToCache`: 2；
- L1 `commitResponseToCache`: 3。

`config.ini` 记录：

```text
physical_vnets_channels=1 1 1 1 1
```

`phase_collision` 完成 64 次事务提交；目录端 commit request/response 均为 192 条消息，最大 token 持有时间为 115 cycles。该用例为本阶段端口优先级和唤醒规则提供了直接运行证据。

`positive` 的最大 token 持有时间为 104 cycles，2 次受保护 token 截止期和 5 个阶段截止期均完成；`two_core_conflict` 中普通提交者的受保护 token 最大持有时间为 126 cycles，恢复提交按既定模型不计入普通无冲突界。

### 4.2 构建结果

以下三个目标均编译成功：

```text
build/X86_TCC/gem5.opt
build/X86_TCC_OPT/gem5.opt
build/X86_TCC_ADAPT/gem5.opt
```

编译器完整重新生成并编译了三个协议变体的 L1/Directory SLICC 控制器。

## 5. 当前可证明与不可证明的内容

### 可以证明

- 提交消息在协议定义和实际运行统计中使用专用 vnet 0/1；
- 在指定 SimpleNetwork/Crossbar/physical-vnet 配置下，提交消息不与普通 vnet 2/4 共用同一物理 vnet 服务通道；
- 提交消息在 L1 和目录输入仲裁中具有高于普通请求的端口 rank；
- 拆分后正常提交、冲突回滚和重试语义没有被破坏；
- 错误网络配置会被显式拒绝。

### 仍不能证明

- 任意 Ruby 拓扑或 Garnet 下具有相同隔离性质；
- `H_install` 不受普通内存请求影响；
- DRAM/内存控制器服务时间已经有硬件级上界；
- 当前测得 104/126 cycles 就是所有程序和参数下的通用 WCL；
- 中断、异常、I/O 或 full-system 模式已经纳入该时间界。

## 6. 下一最小工作

下一阶段应处理提交发布的目录到内存路径：

1. 给 commit publish memory write 建立可识别的请求类别；
2. 在目录到内存队列或内存控制器入口实施固定优先级/保留槽/TDMA 中的一种明确策略；
3. 增加普通内存流量干扰微基准；
4. 比较隔离前后 install 阶段最大延迟，并设置 fail-stop 负控；
5. 只有内存服务假设也被机制化后，才把 `H_install` 从“配置假设”提升为“受实现保护的界”。
