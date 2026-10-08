# 严格 TCC 提交边界验证报告（2026-10-08）

## 目的

本阶段把 TCOMMIT 明确定义为体系结构阻塞边界：提交核心从发起 TCOMMIT
开始，经过 token 仲裁、collect、publish 和 release，直到提交完成前不得继续
取指或发出新的 load/store。目标是消除旧 polling 路径在提交中途继续执行造成
的同核自别名死锁，并量化严格语义相对历史轮询实现的开销。

## 实现

- 新增语义配置 `--tcc-strict-commit-boundary`；
- 该配置复用已经修复的全阶段事件驱动提交路径；
- 兼容开关 `--tcc-event-driven-commit` 保留，两者都令
  `TCCSequencer.tcc_event_driven_commit=true`；
- 不带选项的 polling 模式只用于历史性能对照，不作为严格语义验证配置；
- 定向边界测试已改用严格配置名，防止配置入口与实际机制脱节。

## 正确性验证

### 定向状态转换回归

命令：

```bash
RESULT_ROOT=results/tcc_protocol_transition_strict_20261007 \
  util/tcc_verify/run_protocol_transition_directed.sh
```

全部测试通过，覆盖 L1 replacement、Directory collect/publish/release 并发、
普通读写与提交碰撞、指令/数据 miss 碰撞，以及阻塞 TCOMMIT 边界。严格边界
用例确认提交阶段没有出现 `V/IL/II + OwnCommit`。

分类工具仍诚实报告原始动态覆盖 `L1Cache 29/63`、`Directory 21/32`。
在严格边界不变量下，三条 polling-only 的 `V/IL/II + OwnCommit` 被归为
`redundant`；分类结果为：

- L1Cache：29 条 observed、30 条 defensive、4 条 redundant、
  **0 条 reachable_uncovered**；
- Directory：21 条 observed、11 条 defensive、
  **0 条 reachable_uncovered**。

这表示声明转换已经完成语义分类，不表示 95 条转换全部得到动态执行。

### 随机线性化对照

脚本：`util/tcc_verify/run_strict_commit_boundary_compare.sh`

配置：2 个 TimingSimpleCPU、Basic TCC、每核 64 个成功事务、随机种子
1/19/73；每点同时检查程序 PASS、gem5 trace 投影、独立线性化 checker、
严格 OwnCommit 边界和 `config.ini` 实际参数。6/6 点全部通过。

结果目录：`results/tcc_strict_commit_compare_20261008_r2`。
版本化原始汇总：`STRICT_COMMIT_BOUNDARY_RESULTS_20261008.tsv`。

## 性能结果

定义：

```text
strict speedup = polling_simTicks / strict_simTicks - 1
```

| Seed | Polling simTicks | Strict simTicks | Strict speedup | 指令减少 | 等待周期减少 | Abort 变化 |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 53,058,000 | 52,236,000 | 1.574% | 11.482% | 28.308% | +7 |
| 19 | 59,027,000 | 57,087,500 | 3.397% | 12.973% | 25.715% | -5 |
| 73 | 58,768,500 | 53,577,000 | 9.690% | 19.257% | 28.371% | -10 |

三组相加后，polling/strict 分别为 170,853,500/162,900,500 ticks；按总和
计算 strict 提升 4.882%。模拟指令减少 14.705%，token retry 从 181 降至
36（减少 80.110%），commit wait cycles 从 70,512 降至 51,142（减少
27.471%），abort 总数从 118 降至 110。

严格模式每个种子均完成 128 个事务，`event_commits=128`。挂起次数略高于
事务数是因为冲突回滚后同一逻辑事务可能再次进入提交等待；wakeups 还包括各
提交阶段的状态推进通知，不能与提交数一一对应。

## 结论与限制

严格边界同时修复了语义漏洞，并在该高冲突随机微基准中消除了 guest polling，
因此没有观察到性能惩罚，反而获得 1.574%–9.690% 的 simTicks 改善。但严格
模式改变了竞争时序，abort 数随种子可增可减；不能把本微基准结果直接外推到
STAMP 或 SPLASH-3。下一步应在 Kmeans-low/high 与 SSCA2 上把 strict 作为
正式 TCC 配置，与 polling 历史结果分开报告，并继续检查最大提交等待时间。
