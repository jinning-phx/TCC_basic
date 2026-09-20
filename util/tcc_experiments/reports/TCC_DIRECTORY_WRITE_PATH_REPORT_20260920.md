# TCC Directory 普通写数据路径报告（2026-09-20）

## 结论

已完成当前优先项：普通非事务写不再通过 `functionalAccess` 绕过 Ruby，而是以真实消息经过 L1、Ruby 网络、Directory W 状态和 Memory timing port。Directory 的 8 条声明转换现已全部获得 ProtocolTrace 动态证据。

该结论只适用于 ordinary compatibility write。显式事务的多行 commit data 仍以原子 `functionalAccess` 安装，尚未实现带收集/发布屏障的论文式数据提交包。

## 实现

- `TCC-cache.sm:269-298`：Store hit/miss 都向全部 L1 和映射 Directory 发送 WRITE 数据消息。
- `TCC-cache.sm:53-58,339-344`：Store miss 在 IW TBE 中保存原 CPU 请求的字节偏移和长度，避免 refill 时误读已经出队的 mandatory request。
- `TCC-dir.sm:152-185`：Directory 保存写数据及范围，并向真实 memory queue 发出 `addr + offset, Len=size` 的部分写。
- `TCC-dir.sm:128-136`：部分写返回的字节地址重新按缓存行对齐，以匹配并释放 Directory TBE。
- `TCCSequencer.cc:463-487`：删除普通写对物理内存的直接 functional write；版本更新和 locked-RMW 处理保留。

必须采用部分写而非整行写。两个核心可能持有同一行的旧清洁副本并修改不同字段；若转发整行，后到的旧行会覆盖先到核心已经更新的其他字段。

## 新增微基准

`tests/tm/tcc_compat_partial_write.c` 包含两个阶段：

1. 两个核心先缓存同一行，再并发写该行两个不同的 8 字节字段，检查两项更新都保留；
2. 写者更新读者已缓存的另一行，读者持续读取，制造 Directory `W + Read -> W` 碰撞并检查最终数据。

## 验证结果

构建：

```bash
scons -j8 build/X86_TCC/gem5.opt
```

结果：成功。

最小语义回归：

```bash
REPETITIONS=1 RUN_TIMEOUT=120s \
RESULT_ROOT=results/tcc_directory_write_final_v2 \
util/tcc_experiments/run_tcc_minimal_semantics.sh
```

共 11 个点，11/11 PASS。新测试为 2 核、`simTicks=1515000`、0 commit、0 abort；它隔离验证普通写路径，不依赖事务提交逻辑。

ProtocolTrace 分类检查：

- L1Cache：18/43 已观测；另有 9 条可达未覆盖、15 条防御性未证、1 条冗余；
- Directory：8/8 已观测；
- 分类清单与 SLICC 声明一致，无 classification error。

抽象模型仍通过：

```text
PASS: states=52 transitions=70 terminal=4 max_aborts=1
```

trace checker 单元测试：5/5 PASS。

## 当前边界与下一步

这一步证明普通写真实占用 Ruby/Directory/Memory 事件路径，并验证部分行更新不会丢失同一行其他字段；它没有证明事务多行提交包的数据传输已经周期精确。

下一优先项是把 concrete `TCC_TRACE` 投影到抽象参考模型自动比较，同时设计具有收集、原子发布和 acknowledgement 屏障的 transaction commit-data 协议，再进入 SystemC/RTL 细化。
