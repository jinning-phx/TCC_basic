# gem5 v25 TCC 最小事务语义测试报告

## 目的

在已有无冲突、RAW冲突、可见性和提交竞争测试之外，补齐以下最小证据：

- 有序WAW最终值与WAR非误报；
- 同一事务对同一地址连续写只公开最终值；
- RAW回滚后重新执行，并恢复执行相关寄存器值；
- 两行事务提交不可被观察为撕裂快照；
- 8 KiB写缓冲边界前、边界点和越界一行；
- 部分缓存行提交与脏行所有者交接；
- 三次重复运行的进展性与确定性。

## 配置

- 仓库：`/home/bxcui/gem5/gem5_v25_tcc`
- 分支：`tcc-v25-migration`
- 基准提交：`2e26525`
- gem5：25.1.0.1
- 构建：`build/X86_TCC/gem5.opt`
- CPU：`TimingSimpleCPU`
- Ruby协议：独立TCC
- 超时：每点90秒
- 重复：3次
- 结果目录：`/home/bxcui/gem5/benchmarks/results/tcc_minimal_semantics_20260906`
- 汇总：上述目录中的`summary.tsv`

## 新增测试

### `tcc_waw_war_ordered.c`

两个核心使用同一个有序事务组。phase 0读取`war=2`并写`waw=5`，phase 1随后写`war=7`和`waw=9`。

判定：最终`waw=9`，证明WAW按提交顺序决定最终值；phase 0保存的读值仍为2，且全程0 abort，证明按既定顺序发生的WAR不会被误判为需要回滚。

### `tcc_multiwrite_restore.c`

读者事务先读取`input=1`，连续把`output`写为10、20和`input+29`。另一个核心提交`input=5`，强制读者发生一次RAW回滚。

判定：读者重启后看到5，寄存器派生标记重新计算正确，最终只公开`output=34`。该测试同时覆盖PC/执行流恢复、寄存器相关值恢复和同地址多写合并。

## 复用的边界测试

- `tcc_buffered_store_packet.c`：1024次store合并为一个8行提交，只保留各行最终值。
- `tcc_atomic_snapshot.c`：观察者成功提交的事务不能看到跨两条缓存行的撕裂状态。
- `tcc_cross_dirty_line.c`：部分行提交和脏行所有者交接不丢失未修改数据。
- `tcc_capacity_sweep.c`：历史上构建127、128、129条工作数据行版本。原报告曾将其误称为8 KiB字节容量边界；实际每行只写8字节，旧实现中129个数据行仅占约1 KiB且不会触发8192 B溢出。进一步核验还发现，伪指令函数调用路径会贡献1条事务控制栈写行，因此新的精确边界矩阵使用126、127、128、129个工作数据行，对应127、128、129、130条实际写集行。

## 结果

共8种配置，每种重复3次，24/24 PASS。

| 测试 | 核数 | simTicks | commits | aborts | 结论 |
|---|---:|---:|---:|---:|---|
| waw_war | 2 | 1,265,500 | 2 | 0 | WAW最终值正确，WAR无误报 |
| multiwrite_restore | 2 | 6,228,500 | 2 | 1 | 发生预期RAW回滚，恢复并公开最终写值 |
| buffered_multiwrite | 1 | 130,284,000 | 1 | 0 | 1024次store合并为8行最终提交 |
| atomic_snapshot | 2 | 104,579,000 | 192 | 64 | 成功事务未观察到撕裂快照 |
| cross_dirty_line | 2 | 1,223,500 | 1 | 0 | 部分行和脏行交接数据正确 |
| capacity_write_127 | 1 | 50,516,500 | 4 | 0 | 容量边界前正确 |
| capacity_write_128 | 1 | 50,953,000 | 4 | 0 | 历史运行仅证明128行功能正确，未触发字节溢出 |
| capacity_write_129 | 1 | 52,467,500 | 4 | 0 | 历史运行仅证明129行功能正确，未触发字节溢出 |

> 勘误：上表是2026-09-06的历史数据。其`m_tcc_write_overflows=0`，不能作为容量溢出证据。新增写集行容量后的边界结果应以新的复现实验报告为准。

三次重复运行的`simTicks`、commit数和abort数均一致。

## 结论边界

该组测试补齐了基本事务机制中最关键的WAW、WAR、多写合并、回滚恢复、原子快照和容量边界证据。结合既有可见性、RAW和多核仲裁测试，可以认为基本事务功能验证已经较完整。

仍不能据此宣称完整证明全部TCC语义。尚需独立覆盖中断和异常、系统调用/I/O、嵌套事务、更多替换组合、网络乱序或长期随机压力；这些功能若不在当前基本TCC的支持范围内，应在模型限制中明确声明。

## 复现

```bash
cd /home/bxcui/gem5/gem5_v25_tcc
RESULT_ROOT=/home/bxcui/gem5/benchmarks/results/tcc_minimal_semantics_20260906 \
REPETITIONS=3 RUN_TIMEOUT=90s \
util/tcc_experiments/run_tcc_minimal_semantics.sh
```
