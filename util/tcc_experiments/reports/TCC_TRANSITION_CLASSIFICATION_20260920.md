# TCC 协议迁移逐条分类（2026-09-20）

## 结论

已对当前 SLICC 声明的 **L1Cache 43 条**和 **Directory 8 条**转换建立逐条、机器可校验的分类。分类清单位于 `util/tcc_verify/protocol_transition_classification.json`；覆盖工具会检查清单是否漏项、是否包含不存在的转换，以及“已观测”标签是否与 ProtocolTrace 一致。

## 分类结果

| 机器 | 已观测可达 | 可达但未覆盖 | 防御性/可达性未证 | 当前拓扑不可达 | 冗余 | 合计 |
|---|---:|---:|---:|---:|---:|---:|
| L1Cache | 18 | 9 | 15 | 0 | 1 | 43 |
| Directory | 8 | 0 | 0 | 0 | 0 | 8 |

## 关键判断

1. **18 条 L1 和 8 条 Directory 转换有真实 ProtocolTrace 证据**，不是仅凭源码推测。
2. 普通非事务写已经同时发送到所有 L1 和映射 Directory；Directory 以 `WRITE -> W -> MemoryAck` 路径发出真实 timing memory write。
3. 普通写按本次 CPU 请求的字节偏移和长度更新内存，而不是回写整个可能过期的缓存行；Store miss 的范围保存在 IW TBE 中。
4. 新增双核同缓存行不同字段并发写微基准，最终两个字段均保持，最小语义回归为 **11/11 PASS**。
5. 定向读写碰撞已命中 `W + Read -> W`，因此 Directory 的 8 条声明转换现已全部获得动态证据。
6. `I + Replacement -> I` 仍判定为冗余；15 条 L1 碰撞/Busy 防御转换仍不冒充已证明可达。

## 这一步证明了什么

- 源码声明的 43/8 条迁移仍被完整枚举和分类。
- 普通写不再绕过 Ruby：数据、网络、Directory W 状态和 MemoryAck 均进入真实事件路径。
- ProtocolTrace 覆盖由 L1 17/43、Directory 3/8 提升为 **18/43、8/8**。
- 新微基准证明当前部分写实现不会因整行回写而丢失同一行另一字段。
- 这仍不证明事务 commit data 已成为论文式的原子数据提交包；事务提交数据目前仍通过 `functionalAccess` 原子安装，Ruby 中传播的是提交控制消息。

## 下一步

1. 继续补齐 L1 的 9 条可达未覆盖转换。
2. 把 concrete ProtocolTrace 投影到抽象参考模型并自动比较。
3. 为事务 commit data 设计“收集数据分片后一次发布”的 Directory/Memory 协议，避免逐行公开破坏多行原子性。

## 复现

```bash
python3 util/tcc_verify/protocol_transition_coverage.py \
  --l1 src/mem/ruby/protocol/TCC-cache.sm \
  --directory src/mem/ruby/protocol/TCC-dir.sm \
  --trace-root results/tcc_protocol_coverage_suite \
  --classification util/tcc_verify/protocol_transition_classification.json \
  --json results/tcc_protocol_coverage_suite/classified_coverage.json
```
