# TCC 分阶段提交状态转换覆盖报告（2026-10-06）

## 结论

collect/publish/release 协议加入后，SLICC 声明已经从旧版的 L1 43 条、Directory 8 条扩展为 **L1 63 条、Directory 32 条**。旧分类表没有同步更新，覆盖工具因此正确报告了 44 条未分类转换。本轮已修复该验证漂移，并增加单元测试保证今后修改 SLICC 协议时，分类表缺项会立即失败。

合并历史定向 ProtocolTrace 与当前分阶段随机事务 trace 后，已取得动态证据的转换为：

- L1Cache：**23/63**；
- Directory：**14/32**；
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

`R/W + CommitData` 以及 `C/P/A + Read/Write` 存在合法并发生产者，列为可达未覆盖。相反，`C/P + Release`、`P/A + Publish` 等会违反 Sequencer 的 ACK 屏障和全局 token 顺序，目前列为防御路径，不冒充动态覆盖或形式不可达证明。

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

下一步针对 `R/W + CommitData` 与 `C/P/A + Read/Write` 构造受控并发碰撞，
并继续为剩余 9 条 `reachable_uncovered` L1 转换补动态证据或不可达论证。
