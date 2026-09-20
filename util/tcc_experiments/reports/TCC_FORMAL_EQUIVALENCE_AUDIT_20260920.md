# TCC 状态穷举与形式化等价审计（2026-09-20）

## 结论

当前不能声称：

1. “已穷举所有 TCC 状态与状态转换”；
2. “已形式化证明实现与论文完全等价”。

目前可以严格成立的表述是：

> 当前 gem5 实现是 Basic TCC 核心语义在明确受限范围内的功能级细化：显式事务、TimingSimpleCPU、私有投机写、提交令牌、读版本验证、冲突回滚和重试。抽象双核单地址模型已完成有界状态穷举；真实 Ruby 状态机尚未达到全迁移覆盖，提交数据路径也不是论文硬件提交包的周期精确实现。

## 1. 静态状态空间

### L1 TCC cache

证据：`src/mem/ruby/protocol/TCC-cache.sm:26-48`、`:365-474`。

状态：

- `I`：无有效副本；
- `V`：有效已提交副本；
- `IL`：Load miss 等待；
- `II`：Ifetch miss 等待；
- `IW`：Store miss 等待。

解析 SLICC transition 声明并展开集合后，共得到 **43 个状态/事件/后继状态组合**。

### Directory

证据：`src/mem/ruby/protocol/TCC-dir.sm:20-35`、`:221-246`。

状态：`I`、`R`、`W`。展开后共 **8 个迁移组合**。

## 2. 动态迁移覆盖

工具：`util/tcc_verify/protocol_transition_coverage.py`。

输入：12 类最小测试产生的 ProtocolTrace：WAW/WAR、同地址多次写、提交前私有可见性、checkpoint/rollback、buffered store、atomic snapshot、cross dirty line、普通写同一行不同字段并发更新、写集容量 127/128/129、randomized linearization。

| 状态机 | 已声明迁移 | 已观测 | 覆盖率 |
|---|---:|---:|---:|
| L1Cache | 43 | 18 | 41.9% |
| Directory | 8 | 8 | 100.0% |

因此，测试没有穷举全部 Ruby 迁移。缺失清单由工具输出到 `results/tcc_protocol_coverage_suite/coverage.json`。未覆盖不自动等于错误，必须进一步分类为“可达但缺测试”“防御性自环”“在当前拓扑不可达”“冗余/死代码”。

## 3. 已发现的具体缺漏

### 3.1 Directory 普通写路径已接通，但事务提交数据仍未接通

普通非事务写现在同时发往 L1 广播目标和映射 Directory（`TCC-cache.sm:269-298`）。命中请求直接携带字节范围；Store miss 在 IW TBE 保存范围（`:53-58`、`:339-344`），避免从已出队的 mandatory request 取错元数据。Directory 保存数据和范围并发出部分 MemoryMsg（`TCC-dir.sm:152-185`），MemoryAck 按行地址匹配 TBE（`:128-136`）。

ProtocolTrace 已观察 Directory 的全部 8 条转换；第二阶段定向写/读碰撞命中了 `W + Read -> W`。双核 `tcc_compat_partial_write.c` 验证两个核心并发修改同一缓存行的不同字段不会丢失更新；完整最小回归 11/11 PASS。

该改动只接通 ordinary compatibility write。显式事务的多行提交仍需保持原子可见，因此没有草率地改成逐行 timing write。

### 3.2 提交数据没有作为真实 Ruby commit packet 传输

`TCCSequencer::tmCommit`：

- 以 `packet_bytes` 调用 `tccCommitPacketReady` 计入分析性网络等待（`TCCSequencer.cc:983-990`）；
- 把 write buffer 通过 `functionalAccess` 直接写入物理内存（`:999-1016`）；
- 再逐行注入只携带地址/源/顺序等元数据的控制提交消息（入口为 `:897-902`）。

所以功能原子性和冲突语义可以验证，网络时延和包大小有近似建模；但“写数据逐拍经过 Ruby 网络、被接收端安装并确认”的硬件数据通路并未实现。它不是论文提交包微架构的周期精确等价模型。

### 3.3 checkpoint 范围受限

`TmRegisterCheckpoint` 保存 PC 和普通 ISA register classes，但跳过 `MiscRegClass`（`src/sim/pseudo_inst.cc:122-151`）。中断、异常、系统调用、I/O、控制寄存器副作用不在已经证明的事务语义范围内。

### 3.4 其他尚未证明或不支持的范围

- 嵌套事务；
- 事务内 atomic/locked 请求（代码显式拒绝，见 `TCCSequencer.cc:425`）；
- Full System、DMA、设备访问；
- TimingSimpleCPU 以外 CPU；
- 有限硬件 read/write set 的真实溢出状态；
- 无界活性、无饥饿和无限执行上的最终提交；
- 论文中所有有序/无序事务扩展及不同互连拓扑。

## 4. 已完成的有界形式验证

工具：`util/tcc_verify/model_check_basic_tcc.py`。

模型范围：2 核、1 个共享地址、每核一个 read-modify-write 事务、私有 store、单一全局提交 token、提交时版本验证、冲突事务 abort/retry。

```
PASS: states=52 transitions=70 terminal=4 max_aborts=1
```

已验证不变量：

1. 私有写在提交前不改变 committed memory；
2. token 至多一个 owner；
3. 只有版本验证成功者提交；
4. 冲突交错触发 abort/retry；
5. 所有终止状态的最终值为 2，两个事务各恰好线性化一次。

这是抽象模型的有限域证明，不是 C++/SLICC 实现与论文之间的机器检查等价证明。

## 5. 论文一致性的正确证明结构

不应证明“所有实现细节与论文逐字相同”，因为论文允许仲裁器、缓存组织等实现选择。应分三层：

1. **规范层**：提取不可变语义义务：未提交写保持私有；成功提交形成全局顺序；读集与更早提交写集相交时回滚；单事务写集以原子效果公开；回滚恢复处理器状态并丢弃投机写。
2. **细化层**：为每个代码事件建立到抽象事件的映射，并证明每个 concrete step 保持抽象不变量或对应一个合法 abstract step。
3. **覆盖层**：状态/迁移覆盖、随机压力测试、真实应用输出只能补充实现证据，不能替代细化证明。

Basic、FIFO、Timestamp 是提交顺序选择策略。只要满足唯一提交、无非法提前可见、冲突验证与规定的活性假设，它们可以是同一 TCC 规范的不同合法实现，不要求彼此逐周期等价。

## 6. 下一步按优先级

已完成的细化步骤：gem5 `TCC_TRACE` 现在由
`project_gem5_tcc_trace.py` 自动投影为六类抽象事件；投影器检查 tick 单调、
组件/核心对应、事件结构，并把 BEGIN/COMMIT_END/ABORT 与 `stats.txt` 交叉核对。
历史 9 组仲裁日志及新运行 3 组均通过投影和抽象 checker。证据见
`TCC_TRACE_REFINEMENT_REPORT_20260920.md`。

后续优先级调整为：

1. 设计具有收集/发布屏障的事务 commit-data 协议，保持多行原子可见；
2. 把抽象模型扩展到双地址、多行事务、容量边界及 Basic/FIFO/Timestamp；
3. 继续补齐 L1 可达未覆盖转换，并把新路径纳入自动细化检查；
4. 面向可综合 RTL/周期可预测性，显式建模 commit 分片、带宽、接收、安装、ack 和有限缓冲。

## 7. 可复现命令

```bash
python3 util/tcc_verify/model_check_basic_tcc.py

python3 util/tcc_verify/protocol_transition_coverage.py \
  --l1 src/mem/ruby/protocol/TCC-cache.sm \
  --directory src/mem/ruby/protocol/TCC-dir.sm \
  --trace-root results/tcc_protocol_coverage_suite \
  --json results/tcc_protocol_coverage_suite/coverage.json
```
