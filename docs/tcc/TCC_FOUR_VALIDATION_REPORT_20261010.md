# TCC 四项正确性验证报告（2026-10-10）

## 1. 验证对象与结论口径

- 仓库：`gem5_v25_tcc`
- 分支：`tcc-v25-migration`
- 提交：`d732eef4a61d8391cfe4a28f03091864de213403`
- gem5：25.1.0.1
- gem5 二进制 SHA-256：`4e2b0e4dc07d5ae5347340bd3ad279695ebe83269ff9591186d30520afc2fbb7`
- 仲裁：Basic 全局提交 token
- 提交边界：strict；`TCOMMIT` 等待 Collect、Publish、Release 全部完成
- CPU/内存系统：TimingSimpleCPU + 独立 Ruby/TCC

本报告的“完成”表示四类实验均在上述版本上获得可复现运行证据。它证明声明范围内的基本 TCC 核心语义，但不等于对任意核心数、任意事务规模以及异常、中断、I/O、嵌套事务的无限状态形式化证明。

## 2. 实验一：独立有限模型与负向控制

### 命令

该实验由一键复现脚本中的前三步执行：

```bash
BUILD=0 ITERATIONS=256 SEEDS='1 7 19 73 257' \
REPETITIONS=1 RUN_TIMEOUT=180s \
RESULT_ROOT=$PWD/results/tcc_four_validation_20261010/conformance \
bash util/tcc_verify/run_basic_conformance_repro.sh
```

### 结果

- 验证器单元测试：26/26 PASS。
- Basic 两核、单地址有限模型：52 个可达状态、70 条转换、4 个终止状态，PASS。
- Collect/Publish/Release 三阶段有限模型：683 个可达状态、1144 条转换、8 个终止状态，最大深度 36，PASS。
- 负向控制能够拒绝 dirty read、stale commit、未开始即提交、linearize 后 abort、Collect ACK 未齐即 Publish、Release ACK 未齐即结束等坏轨迹。

### 能证明什么

验证器不是“任何输入都 PASS”；在有限边界内，合法轨迹均满足私有写、唯一提交者、原子线性化和合法终止事件约束。

### 限制

模型边界为有限核心、有限地址和有限 abort 次数，不能外推为无限状态系统定理。

## 3. 实验二：定向微基准与协议状态转换

### 结果

- 最小事务语义测试：13/13 PASS。
- 协议转换定向测试：11/11 PASS。
- 独立的 129 行容量协议跟踪：PASS。

13 个语义测试覆盖：WAW/WAR、RAW 回滚、多次写合并、未提交写私有、检查点恢复、显式 restart、本核写后读转发、多行原子快照、跨缓存行、兼容部分行写、重复读冲突以及 127/128/129 行容量边界。

关键动态证据包括：

- `multiwrite_restore`、`checkpoint_restore`、`repeat_read_conflict` 各实际产生 1 次 abort；
- `explicit_restart` 产生 26 次 abort 和 26 次 restart；
- `atomic_snapshot` 完成 192 次提交、62 次 abort，未观察到半提交快照；
- 127、128、129 行容量用例各完成 4 次提交。

11 个协议测试覆盖 L1 Replacement、IW/II 等待态、Directory 的 CommitData/Publish/Release 阶段、读写碰撞以及 `TCOMMIT` 全阶段阻塞。

### 状态转换覆盖

- L1：动态观察 28/63 条；分类为 28 条 observed-reachable、30 条 defensive-unproven、5 条 redundant。
- Directory：动态观察 21/32 条；21 条 classified-reachable 全部命中，其余 11 条为 defensive-unproven。
- 分类错误：0。

因此可声称“所有已分类为当前 strict profile 可达的 Directory 转换均被观察”，不能声称所有防御路径已经动态穷举。

## 4. 实验三：随机压力与差分检查

### 配置

- 2 核；每个种子每核 256 个成功事务；
- 种子：1、7、19、73、257；
- 每条轨迹同时执行程序自校验、gem5 日志投影、独立串行历史检查、strict 边界检查和 profile 检查。

### 结果

| seed | commit | abort | abort rate | retries | commit wait cycles | max wait |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 512 | 151 | 22.7753% | 51 | 67,428 | 249 |
| 7 | 512 | 178 | 25.7971% | 41 | 66,886 | 243 |
| 19 | 512 | 186 | 26.6476% | 49 | 67,031 | 245 |
| 73 | 512 | 170 | 24.9267% | 42 | 66,500 | 249 |
| 257 | 512 | 170 | 24.9267% | 49 | 66,952 | 244 |
| 合计 | 2,560 | 855 | 25.0366% | 232 | 334,797 | 249 |

5/5 种子的程序结果、投影结果和独立 trace checker 全部 PASS。大量 abort 说明本实验真正经过冲突、回滚和重试路径，而不是只运行无冲突事务。

### 限制

这比旧的 3 种子 × 128 次实验扩大了一倍事务长度并增加两个种子，但仍未达到 PMSI 工作中的千万级随机请求规模。

## 5. 实验四：STAMP 八应用真实程序验证

### 统一配置

```bash
STAMP_ROOT=/home/bxcui/gem5/benchmarks/stamp_source/\
stamp-gold-tcc-shutdown-verify-20261010/stamp-gold-master \
OUT_ROOT=$PWD/results/tcc_four_validation_20261010/stamp_all_p2_backoff64 \
CORES='2' \
BENCHMARKS='bayes genome intruder kmeans labyrinth ssca2 vacation yada' \
TIMEOUT=10m BACKOFF_BASE=64 BACKOFF_MAX=65536 BACKOFF_SKEW=127 \
bash util/tcc_experiments/stamp/run_stamp_all_basic.sh
```

所有程序采用同一 Basic/strict 配置和同一退避参数。固定输入使用仓库相对路径，避免绝对路径改变 guest argv 和内存布局。

### 结果

| 应用 | 核数 | 判定 | simTicks | commit | abort | abort rate | max commit wait |
|---|---:|---|---:|---:|---:|---:|---:|
| Bayes | 2 | PASS | 2,654,526,500 | 115 | 24 | 17.2662% | 131,506 |
| Genome | 2 | PASS | 881,640,500 | 233 | 4 | 1.6878% | 314 |
| Intruder | 2 | PASS | 824,661,000 | 122 | 5 | 3.9370% | 348 |
| Kmeans | 2 | PASS | 2,847,547,000 | 135 | 11 | 7.5342% | 174 |
| Labyrinth | 2 | PASS | 924,463,000 | 12 | 3 | 20.0000% | 569 |
| SSCA2 | 2 | PASS | 140,356,480,000 | 47,259 | 12 | 0.0254% | 225 |
| Vacation | 2 | PASS | 14,909,196,000 | 256 | 1 | 0.3891% | 376 |
| Yada | 2 | PASS | 1,716,237,500 | 51 | 1 | 1.9231% | 2,539 |

合计：8/8 PASS，48,183 次成功提交、61 次 abort。这里的合计 abort rate 为 `61 / (48,183 + 61) = 0.1264%`，受 SSCA2 大量低冲突事务主导，不能用来代表每个应用。

### 判定强度

- Genome 检查 `Sequence matches gene: yes`；Labyrinth 使用程序内部 `Verification passed`；Vacation 执行表一致性检查；SSCA2、Bayes、Intruder、Kmeans 使用完成标志和输出字段检查。
- Yada 上游树关闭了 `mesh_check`，因此这里只能证明程序完成、存在 TCC 提交、无 fatal/assertion 且输出 valid marker，不能声称独立网格正确性 oracle 已完成。
- 当前结果是 2 核全应用正确性闭环，不是 4/8/16 核性能矩阵。

### Genome 进度问题

默认退避 `base=8,max=512,skew=7` 下，当前 Genome 二进制在 `Sequencing gene` 阶段达到 600 秒上限；扩大为 `base=64,max=65536,skew=127` 后正常完成。该结果说明基本语义并未失败，但默认冲突管理存在对线程交错敏感的活锁风险。后续应将“有界进度/退化保护”作为独立机制问题，而不能把增大退避窗口直接包装成性能优化收益。

## 6. 总结

四类验证实验均已在当前提交上完成并留下原始证据：

1. 有限模型和负向控制证明验证器具有错误区分能力；
2. 定向测试覆盖核心事务语义、边界和当前 strict profile 的可达状态转换；
3. 随机差分在 2,560 次成功提交和 855 次真实回滚中保持合法串行历史；
4. STAMP 八应用在统一 2 核 Basic/strict/退避配置下 8/8 完成。

因此，可以表述为：**当前 Basic TCC 在声明的 SE、扁平事务、TimingSimpleCPU 和有限容量范围内，已经形成“独立模型—定向路径—随机交错—真实应用”四层验证闭环。**

仍不能表述为：已经证明与论文在无限状态下完全等价，或异常/中断/I/O/嵌套事务与所有核心规模均已验证。

## 7. 原始证据位置

- 总复现包：`results/tcc_four_validation_20261010/conformance/`
- 步骤状态：`results/tcc_four_validation_20261010/conformance/step_status.tsv`
- 随机结果：`results/tcc_four_validation_20261010/conformance/strict_random/summary.tsv`
- 微基准结果：`results/tcc_four_validation_20261010/conformance/minimal_semantics/summary.tsv`
- 迁移覆盖：`results/tcc_four_validation_20261010/conformance/transition_coverage.json`
- STAMP 结果：`results/tcc_four_validation_20261010/stamp_all_p2_backoff64/summary.tsv`
- 每个模拟点的命令、`config.ini`、`config.json`、`stats.txt` 和 `console.log` 位于各自结果子目录。
