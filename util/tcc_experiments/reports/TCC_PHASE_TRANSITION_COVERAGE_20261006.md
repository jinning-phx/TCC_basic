# TCC 分阶段提交状态转换覆盖报告（2026-10-06）

## 结论

collect/publish/release 协议加入后，SLICC 声明已经从旧版的 L1 43 条、Directory 8 条扩展为 **L1 63 条、Directory 32 条**。旧分类表没有同步更新，覆盖工具因此正确报告了 44 条未分类转换。本轮已修复该验证漂移，并增加单元测试保证今后修改 SLICC 协议时，分类表缺项会立即失败。

合并历史定向 ProtocolTrace 与当前分阶段随机事务 trace 后，已取得动态证据的转换为：

- L1Cache：**29/63**；
- Directory：**21/32**；
- 新提交主路径：`I --CommitData--> C --Publish--> P --MemoryAck--> A --Release--> I` 全部观察到；
- 新 L1 ACK 路径：`V + CommitDataAck` 以及 `I + CommitInstallAck/CommitPublishAck/CommitReleaseAck` 全部观察到。

未观察到的转换不等于实现错误。清单严格区分：有合法并发顺序但尚未命中的 `reachable_uncovered`，以及为错误/窄碰撞保留但当前可达性未证的 `defensive_unproven`。

## 为什么 ACK 出现在 V 或 I

collect 阶段只把完整提交行复制到 Directory 私有 TBE，尚未公开或失效本地缓存，所以 `CommitDataAck` 正常在 V 状态返回。publish 开始前，`TCCSequencer::tmCommit()` 显式移除提交者自己的缓存行，然后发送提交传播消息；因此 install、remote-L1 publish 和 release ACK 正常在 I 状态返回。这与代码阶段顺序一致，不是偶然统计现象。

## Directory 分类原则

Directory 的提交线状态为：

1. `C`：已私有收集，未写入共享内存；
2. `P`：正在通过 timing memory port 安装；
3. `A`：所有字节已安装，但读取仍被阻塞；
4. `I`：release 后可被后续请求读取。

`R/W + CommitData` 以及 `C/P/A + Read/Write` 的合法并发顺序均已由定向测试命中。相反，`C/P + Release`、`P/A + Publish` 等会违反 Sequencer 的 ACK 屏障和全局 token 顺序，目前列为防御路径，不冒充动态覆盖或形式不可达证明。

## 动态复现

```bash
LD_LIBRARY_PATH=/home/bxcui/miniconda3/lib \
build/X86_TCC/gem5.opt \
  --debug-flags=ProtocolTrace,RubySequencer \
  --debug-file=protocol.log \
  -d /tmp/tcc_protocol_phase_current \
  configs/deprecated/example/se.py --ruby \
  --cpu-type=TimingSimpleCPU --num-cpus=2 \
  --cmd=tests/tm/tcc_randomized_linearization_v25

python3 util/tcc_verify/protocol_transition_coverage.py \
  --l1 src/mem/ruby/protocol/TCC-cache.sm \
  --directory src/mem/ruby/protocol/TCC-dir.sm \
  --trace-root results/tcc_protocol_coverage_suite \
  --trace-root results/tcc_directory_write_trace \
  --trace-root results/tcc_protocol_coverage \
  --trace /tmp/tcc_protocol_phase_current/protocol.log \
  --classification util/tcc_verify/protocol_transition_classification.json
```

随机事务程序正常退出并打印：

```text
PASS: randomized transactions preserved serial final state
```

## 下一步

已增加 `tests/tm/tcc_l1_replacement.c` 与
`util/tcc_verify/run_protocol_transition_directed.sh`。默认 L1D 为 64 KiB、
2 路、64 B 行，因此相隔 32 KiB 的地址落入同一 set。测试读取三个此类地址，
稳定观察到：

```text
396500  0  L1Cache  Replacement  V>I  [0x3000, line 0x3000]
```

容量驱逐验证完成后，继续用下述 Directory 分阶段碰撞测试检查普通访问与
collect/publish/release 的并发排序。

## Directory 分阶段碰撞定向测试

`tests/tm/tcc_phase_collision.c` 让一个核心持续执行同一行的普通读写，另一个
核心对该行反复执行事务提交。连续三次独立运行均正常结束，且每次得到相同的
关键转换计数：

| 转换 | 每次观察次数 | 含义 |
|---|---:|---|
| `W + CommitData -> W` | 4 | collect 等待在途普通写完成 |
| `C + Write -> C` | 63 | 普通写等待私有 collect 阶段结束 |
| `A + Read -> A` | 64 | 普通读等待已安装数据被统一 release |

因此这三条转换现在具有可复现的动态证据。Directory 尚未动态覆盖的合法并发
重点缩小为 `R + CommitData`、`C + Read`、`P + Read/Write` 和 `A + Write`。

同一测试还观察到 `I + CommitDataAck -> I`：普通写在 collect ACK 返回前
失效了提交者的缓存副本，而 ACK 仍通过独立事务元数据完成。这说明 collect
完成不依赖提交行继续驻留在 L1 中。L1 的 `reachable_uncovered` 因此从 9 条
降为 8 条。

把干扰核心改为只读后，连续三次运行均观察到 `P + Read -> P` 58 次和
`A + Read -> A` 5 次。collect 不失效读者的有效副本，因此 collect 阶段的
循环读保持 L1 hit；publish 发出失效后，下一次读 miss 到达正在安装的 P 状态，
从而证明读请求不能越过未完成的 timing memory 安装。Directory 的
`reachable_uncovered` 进一步降为 4 条。

最后，`tests/tm/tcc_read_collect_collision.c` 每轮使用一个新的冷缓存行，让普通
读 miss 与同一行的 commit-data collect 直接竞争。三次运行均正常完成，并且
每次都观察到 `R + CommitData -> R` 5 次和 `C + Read -> C` 10 次。测试同时
检查每个读值只能是事务前的 0 或事务提交后的 phase 值，排除中间值和撕裂值。
这证明无论读请求还是 collect 先到，另一方都会等待当前 Directory 阶段完成。

最后，`tests/tm/tcc_publish_write_collision.c` 先把目标行读入干扰核的 V 状态，
确保随后 store 直接发出 Write，而不是走冷写的 Read+Write 路径。默认网络下，
`STORE_DELAY=2, FINE_NOPS=4` 稳定观察到 `P + Write -> P`。在所有 SimpleNetwork
外部和内部链路均设为合法的 30-cycle latency 后，`STORE_DELAY=10` 稳定观察到
`A + Write -> A`。两种配置均正常结束，最终值只能是事务值或兼容写值，未出现
中间值。因此 Directory 的 21 条可达主路径/并发路径现已全部动态覆盖；余下
11 条均为 ACK 屏障、token 顺序或一次性阶段发送所保护的防御分支。

该写/发布竞态还首次观察到 L1 的 `I + OwnWrite -> I`：提交传播先使本地副本
失效，随后较早发出的本地兼容写广播返回。它证明这一分支确有合法生产者，
并使 L1 的动态覆盖从 24/63 增至 25/63、`reachable_uncovered` 从 8 条降至 7 条。

`tests/tm/tcc_store_commit_collision.c` 让冷 store 的取数阶段与另一核心的事务
publish 竞争，稳定观察到 `IW + Commit -> IW`；`tcc_store_write_collision.c`
则先把目标行保留在写核的 V 状态，再令其命中写与另一核心的冷 store 竞争，
稳定观察到 `IW + OtherWrite -> IW`。两项测试均只接受两个串行顺序对应的最终值。
因此 L1 动态覆盖进一步增至 27/63，`reachable_uncovered` 降至 5 条。

`tests/tm/tcc_ifetch_collision.c` 在共享 RWX 页中按缓存行生成只执行
`mov imm32, %eax; ret` 的独立函数，竞争写只修改同一行中不会执行的 NOP
填充字节。子线程首次调用每个函数制造 instruction miss，父线程分别发送
普通写和事务提交；30-cycle SimpleNetwork 链路稳定观察到
`II + OtherWrite -> II` 与 `II + Commit -> II`，同时所有函数返回值保持正确。
因此 L1 动态覆盖增至 29/63，`reachable_uncovered` 降至 3 条。

## OwnCommit 边界审计

最后三条 `V/IL/II + OwnCommit` 不能仅靠扩大随机测试判断。定向原型证明，
旧 hybrid event 模式在已经取得 token 后仍让 CPU 返回 guest polling loop；若
循环对正在提交的同一代码/数据行发起请求，可分别进入 `II` 或 `IL`，随后形成
CPU 等待读响应、Directory 等待 release、release 等待 CPU 再次执行 TCOMMIT
的环路并触发 deadlock。

修复后的 event-driven 模式把 TCOMMIT 作为完整的体系结构阻塞边界：上下文从
仲裁等待开始，经过 collect、publish、release，一直由 phase ACK 事件推进，直到
提交结束才恢复。`tcc_blocking_commit_boundary.c` 会在任何一次零返回后的循环体
被执行时立即失败，用于防止该缺口回归。历史 polling 配置仍保留为显式性能对照，
因此三条 polling-only 自别名分支暂不伪造为“正确通过”的动态覆盖证据。

修复后的边界测试连续三次均为 `1 suspend / 4 wakeups / 1 event commit`，且
transient `OwnCommit` 为零。交叉回归还通过 TM smoke、双核 RAW 冲突回滚，以及
seed 19、每核 64 个事务的随机线性化检查；随机检查得到 128 commits、37 aborts、
3695 个可验证事件，程序最终状态、trace 投影和独立 checker 三者一致。

## 严格 TCC 提交边界配置

`--tcc-strict-commit-boundary` 是语义配置名：从 TCOMMIT 开始，到 collect、
publish、release 全部完成以前，提交核心不再发出后续取指、load 或 store。
`--tcc-event-driven-commit` 保留为兼容的机制名，两者当前都启用同一条全阶段
阻塞路径；不带这两个选项的历史 polling 模式只用于复现实验，不作为严格语义
验证配置。

在严格配置不变量下，原先的三条 `V/IL/II + OwnCommit` 已从
`reachable_uncovered` 重分类为 `redundant`：状态机仍保留防御处理，但合法严格
执行不应产生这些状态/事件组合。因此动态原始覆盖仍诚实报告 L1 29/63，语义
闭合结果则为 `reachable_uncovered=0`；这表示已解释全部声明转换，并不表示 63
条转换都被动态执行。
