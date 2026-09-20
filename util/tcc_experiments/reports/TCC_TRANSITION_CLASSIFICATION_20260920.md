# TCC 协议迁移逐条分类（2026-09-20）

## 结论

已对当前 SLICC 声明的 **L1Cache 43 条**和 **Directory 8 条**转换建立逐条、机器可校验的分类。分类清单位于 `util/tcc_verify/protocol_transition_classification.json`；覆盖工具会检查清单是否漏项、是否包含不存在的转换，以及“已观测”标签是否与 ProtocolTrace 一致。

## 分类结果

| 机器 | 已观测可达 | 可达但未覆盖 | 防御性/可达性未证 | 当前拓扑不可达 | 冗余 | 合计 |
|---|---:|---:|---:|---:|---:|---:|
| L1Cache | 17 | 10 | 15 | 0 | 1 | 43 |
| Directory | 3 | 0 | 0 | 5 | 0 | 8 |

## 关键判断

1. **17 条 L1 和 3 条 Directory 转换有真实 ProtocolTrace 证据**，不是仅凭源码推测。
2. **10 条 L1 转换存在明确消息生产者和合法时序，但测试尚未命中**。其中包括容量替换、提交/普通写与瞬态 miss 的碰撞，以及延迟的本地提交通知。
3. **15 条 L1 转换是防御性处理**。它们处理同一地址的二次处理器请求、Busy 行替换或极窄的自写碰撞；Sequencer 和替换策略可能在消息进入 SLICC 前就阻止这些组合，因此目前不把它们错误地称为“已证明可达”。
4. **`I + Replacement -> I` 被判定为冗余**：只有在 `cacheAvail == false` 时才调用 `cacheProbe`，此时同步选出的 victim 应是已分配行，不会以 I 状态触发 Replacement。
5. **Directory 的 5 条写相关转换在当前拓扑不可达**：`sendWrite` 的目的集合仅为 `MachineType:L1Cache`，没有任何当前消息生产者把 WRITE 送给 Directory；因此 W 状态没有可达前驱。

## 这一步证明了什么

- 证明了源码声明迁移已经被完整枚举：分类文件与 SLICC 展开结果集合完全相等。
- 证明了哪些迁移具有当前实验的动态证据。
- 证明了 Directory 写路径缺少拓扑入口。
- 没有证明 15 条防御性转换可达，也没有把“未观测”误写成“错误”。

## 下一步

下一优先项应处理 Directory 写路径。考虑到事务提交数据目前通过 `functionalAccess` 直接安装，建议不要仅为了提高覆盖率伪造 Directory WRITE；应先决定目标层次：

- 若维持功能/事件级模型：删除 Directory 的 W 状态、写 TBE/action 和 5 条死转换；
- 若转向可综合/周期可预测模型：让普通写与事务 commit data 真正进入 Directory/Memory 请求路径，再验证 W、MemoryAck、带宽和有限缓冲。

## 复现

```bash
python3 util/tcc_verify/protocol_transition_coverage.py \
  --l1 src/mem/ruby/protocol/TCC-cache.sm \
  --directory src/mem/ruby/protocol/TCC-dir.sm \
  --trace-root results/tcc_protocol_coverage_suite \
  --classification util/tcc_verify/protocol_transition_classification.json \
  --json results/tcc_protocol_coverage_suite/classified_coverage.json
```
