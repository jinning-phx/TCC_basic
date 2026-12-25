# TCC 在 gem5 中的设计文档（x86-64 与 RISC-V RV64）

_作者：潘泓锡 · 最后更新：2026-12-26_

## 0. References — 原始论文依据

本文档的 TCC 核心语义、机制边界与设计讨论以下列三篇原始论文为依据。正文中的 ISCA'04、ASPLOS'04 和 Micro'04 分别代指 [1]、[2] 和 [3]。

[1] L. Hammond, V. Wong, M. Chen, B. D. Carlstrom, J. D. Davis, B. Hertzberg, M. K. Prabhu, H. Wijaya, C. Kozyrakis, and K. Olukotun. Transactional Memory Coherence and Consistency. In *Proceedings of the 31st Annual International Symposium on Computer Architecture (ISCA)*, 2004, pp. 102–113. DOI: 10.1109/ISCA.2004.1310767.

[2] L. Hammond, B. D. Carlstrom, V. Wong, B. Hertzberg, M. Chen, C. Kozyrakis, and K. Olukotun. Programming with Transactional Coherence and Consistency (TCC). In *Proceedings of the 11th International Conference on Architectural Support for Programming Languages and Operating Systems (ASPLOS)*, 2004, pp. 1–13. DOI: 10.1145/1024393.1024395.

[3] L. Hammond, B. D. Carlstrom, V. Wong, M. Chen, C. Kozyrakis, and K. Olukotun. Transactional Coherence and Consistency: Simplifying Parallel Hardware and Software. *IEEE Micro*, 24(6), 2004, pp. 92–103. DOI: 10.1109/MM.2004.91.

---

## 1. TCC Semantics — 规范语义与实现口径

我们将从 TCC 论文中提取的语义分为以下四类：

- **P**：论文明确规定的 core TCC 契约；
- **D**：论文未完全规定、本模型必须明确并判定的设计口径；
- **M**：把 P 条目实例化到 ISA、移植路径或访存粒度，不新增语义；
- **O**：论文标为 optional/extended、当前范围不采用的机制。

### 1.1 P：论文核心语义

- **P-1 事务的定义与原子性**
  - 语义：事务是并行工作、通信、缓存一致性与内存一致性的基本单位；一个事务的全部写仅作为一个原子单位提交到共享内存。原子性在“提交”这一级——提交包内部的各个 store 允许被打散与重排，只要不同提交之间不发生重排或重叠。
  - 出处：ISCA'04，Abstract/§2
- **P-2 提交许可与整包原子广播**
  - 语义：提交 = 取得系统级提交许可，并将整个写集作为一个不可与其它事务提交交叠的原子单元发布；包内各行可以分段传输或重排，但不同事务的提交不得重叠或越过。
  - 出处：ISCA'04，§2；ASPLOS'04，§2
- **P-3 投机读与读位**
  - 语义：事务内的 load 一律是投机读，置位该行的读位，用于在他方提交时判断本节点是否读得过早；投机读不改变对外可见状态。
  - 出处：ISCA'04，§2.2
- **P-4 投机写与写缓冲**
  - 语义：事务内的 store 一律是投机写，在事务执行期间留在本节点的写缓冲中，不对外可见。
  - 出处：ISCA'04，§2；ASPLOS'04，§2
- **P-5 依赖违规的检测与回滚**
  - 语义：若他方提交的写覆盖了本地已置读位的行 ⇒ 判定为依赖违规 ⇒ 中断该处理器，回滚到最近的检查点并重新执行。
  - 出处：ISCA'04，§2.2
- **P-6 WAR（读后写）/WAW（写后写）依赖由提交顺序处理**
  - 语义：WAR 和 WAW 不需要额外的逐字依赖检测。WAW 由唯一提交顺序决定最终版本：后提交的写覆盖先提交的写。WAR 由提交前读集版本检查处理：若写事务先提交，读过旧版本的读者会因版本失配而回滚；若读者先提交，写事务随后提交即形成新版本。
  - 出处：ISCA'04，§2；ASPLOS'04，§2；Micro'04，“TCC hardware” 段
- **P-7 提交顺序：最老阶段优先**
  - 语义：提交只允许来自序列中最老阶段（阶段号最小）的事务——这是无条件规则：阶段号更大的事务若先执行到提交点，必须等待。顺序语义来自程序如何分配阶段号：阶段号相同的多个事务之间不施加先后约束，阶段号递增时则强制跨阶段有序。确定性的粒度是阶段而不是事务——跨阶段的先后由语义强制，同一阶段内的多个事务在提交全序中的排列不受约束。
  - 出处：ISCA'04，§2.1；ASPLOS'04，§3；Micro'04，“TCC software” 段与 “Explicit transaction commit ordering” 段
- **P-8 无死锁，但不保证单事务不被饥饿**
  - 语义：阶段方案保证无死锁（系统总有一个处理器在运行最老阶段，因而总能推进提交）；但不保证单个事务不被反复回滚而长期无进展。
  - 出处：ISCA'04，§2.1/§4.2
- **P-9 取得提交许可后不再被作废**
  - 语义：事务取得提交许可后，不再被更早的提交作废。论文据此允许停止维护读位/修改位；本模型保留读集和行版本，用于提交前复检及兼容写串行化，但保持“取得许可后不再被更早提交作废”的最终性质。
  - 出处：ISCA'04，§2.2/§4.4
- **P-10 提交点的寄存器检查点**
  - 语义：处理器核心必须能在每个提交点保存一份寄存器状态检查点，作为其后续事务被作废时的恢复点。这里的“提交点”即事务边界：一段事务在上一个提交点之后开始、以自己的提交点为终点，所以“在每个提交点保存”与“在每段事务开始时保存”是同一个时刻，不是提交时额外再做一次动作。（论文给出两种实现——硬件上用影子寄存器文件 flash-copy，软件上在每段事务开始时用一小段处理程序把活跃寄存器状态刷出；论文未枚举具体寄存器。）
  - 出处：ISCA'04，§2.2
- **P-11 不支持嵌套事务**
  - 语义：论文给出的 TCC 接口与模型只支持扁平事务，不支持嵌套。
  - 出处：ASPLOS'04，§3；Micro'04，“Parallel performance tuning” 段
- **P-12 读输入前先取提交许可**
  - 语义：事务尝试读取输入时，必须先请求提交许可；只有在许可到手之后才真正读取，此后该事务保证不再回滚（否则已读入的输入会随回滚失效）。
  - 出处：ISCA'04，§4.4
- **P-13 容量溢出的处理**
  - 语义：硬件读集满时先进入 victim buffer（读集第二层缓冲）；硬件读集与 victim 两层都满后，才进入持有提交许可的溢出序列化路径。写缓冲或写行集超限时，事务取得提交许可并持有广播网络，后续行按行写穿，直至事务结束。
  - 出处：ISCA'04，§2.2；ASPLOS'04，§2；Micro'04，“TCC hardware” 段

### 1.2 D：本模型明确的设计口径

- **D-1** ：提交完成 = Directory 已完成全部提交行的 collect/install，相关 L1 已完成 publish/失效处理，并且全部必要 ACK（含 release ACK）均已返回。
- **D-2** ：checkpoint 覆盖 PC、全部普通架构寄存器类及显式用户态控制状态白名单。x86-64 为 12 项 misc 白名单加 `RFLAGS`；RISC-V RV64 为 11 项 CSR 白名单。完整列表见 A.5.3 节。
- **D-3** ：把 P-12 的读输入网关推广到所有 syscall（论文对此只说 “may also be helpful … not necessarily required”）。
- **D-4** ：事务外写命中活动读集时，不撤销事务外写，而使活动事务标记为作废（doom）并重新执行。
- **D-5** ：消费式输入和 ELF 加载走 syscall 网关；内容稳定的文件映射读允许直接读取（适用条件：映射内容在事务期间不被外部修改）。

### 1.3 M：ISA 与移植映射

- **M-1 事务内原子/RMW（read-modify-write，读改写）操作**：`TCC_basic` 的共享事务核心统一处理投机读、私有写及可回滚的原子请求，包含通用的 AMO（atomic memory operation，原子内存操作）、swap 与 LR/SC（load-reserved/store-conditional，加载保留/条件存储）请求路径。具体到 ISA：x86-64 的事务内原子 RMW（带 `lock` 前缀的指令及隐式锁定的 `xchg`）拆分为投机读与私有写；RISC-V RV64 的 AMO/swap 和 LR/SC 复用同一事务核心。
- **M-2 gem5 SE（系统调用仿真）输入路径与 mmap**：syscall 经网关；映射读按 D-5 的稳定内容条件处理，映射写在 abort 时可丢弃并重放。
- **M-3 单包 AMO/swap 请求**：x86-64 的原子 RMW 路径不生成单包 AMO/swap；`TCC_basic` 的 RV64 AMO/swap 走私有 RMW overlay，旧值返回 CPU，新值进入写缓冲。
- **M-4 非对齐、跨缓存行、伪共享**：行级版本跟踪覆盖全部受影响行；按字节写缓冲保留精确修改。

### 1.4 O：不采用的 optional 机制

| 编号 | 机制 | 当前处理与后果 |
|---|---|---|
| **O-1** | 双缓冲 | 不采用 |
| **O-2** | 硬件自动切分事务/伪屏障 | 不采用；不承诺广义无饥饿 |
| **O-3** | 本地引用过滤 | 不采用；提交包按完整写集保守处理 |
| **O-4** | 更新型提交包 | 不采用；采用失效/发布与安装路径 |
| **O-5** | 每行多位 read/renamed bits | 不采用；同一 cache line 上不同字的访问可能被保守地判为冲突 |
| **O-6** | 完整源码级事务语言构造 | 不直接实现；应用通过 `tm.h`/inline m5op 接口使用 TCC |

---

## A. Architecture — 系统架构、部件与互联

### A.1 系统总体结构

<table style="width:100%; table-layout:fixed;">
  <tr>
    <td style="text-align:center;">
      <img src="figs/1_总体架构.png" alt="TCC 统一分层架构：应用与 ISA 适配、每核处理器和私有 L1、Ruby Crossbar 与虚拟网络、RubySystem 全局控制、Directory 与 SimpleMemory" style="width:100%; height:auto;" />
      <div>图 1｜TCC 在 gem5 中的统一分层架构</div>
    </td>
  </tr>
</table>
系统按职责划分为四个逻辑层次：

- **接口/ISA 层**：应用宏、内联 m5op、ISA 适配、伪指令分发和 syscall 网关；
- **处理器层**：`TimingSimpleCPU`、每核 `TCCSequencer` 以及私有 L1I/L1D；
- **互联层**：Ruby Crossbar 与各 Ruby 虚拟网络；
- **内存层**：Directory controller 与保存权威数据的 `SimpleMemory`。

> `RubySystem` 是 gem5 侧的全局控制对象，不是单独的硬件互联部件；它维护 commit token（全局唯一提交许可）、全局版本、提交顺序和网络持有状态。图 1 将其与互联层邻近展示，用于表达这些跨核控制关系，不表示它属于物理网络设备。

一次事务调用的具体顺序属于接口与调用链，在 A.2 节中单独说明。

### A.2 三层接口与调用链

事务边界与访存操作通过以下纵向调用链进入 TCC 模型；syscall 网关是同一 Sequencer 的另一受控入口，在 A.4 节与 B.6 节中单独说明。三个接口层分别隔离应用、ISA 和 gem5/Ruby 实现，上层不直接修改下层私有状态：

```text
应用代码
  TM_BEGIN()、TM_END()、TM_RESTART()
        │  ① 应用与移植接口（tm.h）
        ▼
内联 m5op
  m5_tm_begin*、m5_tm_commit、m5_tm_io_begin、m5_tm_phase_barrier
        │  ② ISA 伪指令接口（m5ops.h → pseudo_inst）
        ▼
TCCSequencer public API
  tmBegin*、tmCommit、tmIoBegin、tmAbort、tmRestart、tmAdvancePhase
        │  ③ TCC 模型接口
        ▼
Ruby 协议、配置与统计数据
```

A.1 节按系统中部件的逻辑职责分层；本节按一次调用依次穿过的软件、ISA 和 gem5 接口进行分层。

| 接口层 | 主要入口 | 调用约束 | 对外结果 |
|---|---|---|---|
| ① 应用与移植接口 | `TM_BEGIN()`、`TM_BEGIN_RO()`、`TM_END()`、`TM_RESTART()` | 事务边界不能插入同一共享地址的 load 与依赖该值的 store 之间；不支持嵌套事务 | 表达一个 flat transaction 的开始、结束或重试 |
| ② ISA 伪指令接口 | `M5OP_TM_BEGIN`、`M5OP_TM_BEGIN_PHASE`、`M5OP_TM_BEGIN_ORDERED`、`M5OP_TM_COMMIT`、`M5OP_TM_IO_BEGIN`、`M5OP_TM_ABORT`、`M5OP_TM_RESTART`、屏障类 m5op | m5op 必须内联，checkpoint 的位置必须越过 begin 伪指令；`m5_tm_commit` 与 `m5_tm_io_begin` 的 0/1 结果通过 ISA ABI 返回寄存器回写，`m5_tm_restart` 无返回值 | 把软件事务操作映射为一次不透明指令；保存或恢复 ISA checkpoint |
| ③ TCC 模型接口 | `TCCSequencer::tmBegin()`、`tmBeginOrdered()`、`tmBeginPhase()`、`tmCommit()`、`tmIoBegin()`、`tmAbort()`、`tmRestart()`、`tmAdvancePhase()`，以及 Ruby/SLICC 回调 | `tmCommit()` 以 `true` 表示提交完成、`false` 表示仍需等待或重试；协议回调更新 doom、提交 ACK 与重试状态；外部代码不直接访问读集和写缓冲 | 返回提交是否完成、I/O 许可或重试结果；维持每核事务状态机 |

> `TCCSequencer` 还实现 gem5 `Sequencer` 的 `makeRequest()` 入口。事务外读写按 Ruby 路径执行；事务内 load/store 在同一入口被截获并分流到已提交值读取、读集记录、私有写缓冲和原子 overlay。因此应用不需要依赖另一套访存接口。

### A.3 部件职责

| 层/部件 | 主要文件 | 状态或数据 | 主要职责 |
|---|---|---|---|
| 事务接口 | `include/gem5/m5ops.h`、移植层 `tm.h` | — | 提供 begin、commit、abort、restart、I/O 和 phase 的内联 m5op 或宏 |
| ISA 适配 | `src/arch/generic/tcc.hh`、`src/arch/x86/tcc.cc`、`src/arch/riscv/tcc.cc` | checkpoint、PC、ISA 寄存器与 misc/CSR | 创建与恢复架构检查点；写回同步或异步操作返回寄存器 |
| 伪指令与系统调用 | `src/sim/pseudo_inst.{hh,cc}`、`src/sim/syscall_desc.cc` | 事务 ID、I/O 重试序号、安全回滚 | 分发事务操作；在指令边界执行回滚；在 syscall 前调用 `tcioGate` |
| 每核事务部件 | `src/mem/ruby/system/TCCSequencer.{hh,cc}` | 读集、写缓冲、提交状态、阶段、溢出、I/O、统计 | 实现单核事务状态机、冲突判定、提交快照和 ACK 计数 |
| 全局事务部件 | `src/mem/ruby/system/RubySystem.{hh,cc}` | commit token、全局版本、提交顺序、网络持有、仲裁器 | 跨核串行化提交；仲裁等待者；维护全局版本与提交进度 |
| L1 协议 | `src/mem/ruby/protocol/TCC-cache.sm` | `I`、`V`、`IL`、`II`、`IW`、`ILP`、`IIP`、`IWP` | 维护非独占有效副本；处理数据填充、提交失效、迟到响应和响应计数 |
| Directory 协议 | `src/mem/ruby/protocol/TCC-dir.sm` | `I`、`R`、`W`、`O`、`F`、`C`、`P`、`A` | 保持 Memory 为权威；协调兼容写、溢出写和提交包的 collect/install/release |
| TCC 消息 | `src/mem/ruby/protocol/TCC-msg.sm` | TCC 请求、响应、源 context、commit order | 在 L1、Directory 与 Sequencer 间传递提交、溢出、释放及 ACK |
| 协议装配与配置 | `*.slicc`、`configs/ruby/TCC.py`、`build_opts/*TCC*` | 协议名、仲裁器、容量与延迟参数 | 选择 `TCC`、`TCC_OPT` 或 `TCC_ADAPT` 协议配置并实例化系统 |

### A.4 部件之间的互联

| 起点 → 终点 | 通道/事件 | 方向 | 携带的内容 |
|---|---|---|---|
| CPU → ISA 适配层 | inline m5op 与安全点 | 请求 | 事务操作、sequence/phase、participants |
| ISA 适配层 → `TCCSequencer` | `pseudo_inst::tmbegin()`、`tmcommit()`、`tmabort()`、`tmrestart()`、`tmiobegin()`、`tmphasebarrierinit()`、`tmphasebarrier()` | 请求/控制 | begin/commit/abort/io/phase；同步或异步返回 |
| `TCCSequencer` ⇄ `RubySystem` | 全局 TCC 控制接口 | 双向 | 获取/释放 token、版本推进、网络持有、唤醒等待者 |
| `TCCSequencer` ⇄ L1 | Ruby request/response | 双向 | 普通读写、overflow write、commit data、commit/release 与 ACK |
| L1 ⇄ Directory | Ruby Crossbar | 双向 | 数据请求/响应、commit 发布、失效与发布 ACK |
| Directory ⇄ Memory | Ruby memory queue | 双向 | 权威读写、install 与真实内存 ACK |
| `SyscallDesc` → `TCCSequencer` | `tcioGate`/`tmIoBegin` | 请求/控制 | syscall 前取得提交许可；重试与陈旧请求过滤 |

所有请求和响应沿同一条因果链闭合：

- CPU 发起事务控制请求或访存请求；
- `TCCSequencer` 首先判断请求的处理路径：
  - 若读值完全由本事务写缓冲提供，则直接返回 CPU；
  - 若请求在本地 L1 命中，则经 Sequencer 与本地 L1 完成交互并返回 CPU，不产生跨核协议消息；
  - 若请求需要跨核协调，则作为 Ruby 请求送入协议路径。
- Ruby 请求经 L1、Ruby Crossbar 到达 Directory/Memory，完成协议动作后沿反向路径返回数据响应或 ACK。

提交是否完成由返回路径上的全部必要 ACK 决定，不由请求是否已发出决定。

### A.5 ISA 适配

前四节描述 x86-64 与 RISC-V RV64 共享的体系结构。本节说明同一事务核心如何接纳两种 ISA：只在指令格式、寄存器 ABI、checkpoint 内容和 ISA 特有的原子操作处分别实现，不复制事务状态机或 Ruby 协议。

#### A.5.1 ISA 隔离接口

`TCC_basic` 使用下列接口隔离 ISA 状态，协议与事务状态机不因 ISA 复制一份：

```cpp
#include <cstdint>
#include <memory>

namespace gem5
{

class ThreadContext;

namespace tcc
{

class Checkpoint
{
  public:
    virtual ~Checkpoint() = default;
    virtual void restore(ThreadContext *tc) const = 0;
};

using CheckpointPtr = std::unique_ptr<Checkpoint>;

CheckpointPtr createCheckpoint(ThreadContext *tc);
void setPseudoReturnValue(ThreadContext *tc, uint64_t value);

} // namespace tcc

} // namespace gem5
```

`src/arch/generic/tcc.hh` 只定义 checkpoint 和伪指令返回值两个能力；`TCCSequencer`、Ruby 协议、版本检查、回滚调度和统计保持 ISA 无关。

#### A.5.2 TM m5op 编码与 ABI

TM m5op 必须在两个 ISA 上内联，避免调用返回地址改变 checkpoint 位置。两者都把事务操作编码为处理器可见的伪指令，但使用各自 ISA 的指令格式和寄存器 ABI。

| 项目 | x86-64 | RISC-V RV64 |
|---|---|---|
| 编码形式 | `.byte 0x0f, 0x04` 后接 `imm16` 功能号 | `.long 0x7b \| (func << 25)` |
| 参数寄存器 | `RDI`、`RSI` | `a0`、`a1` |
| 返回寄存器 | `RAX`；commit 以 1/0 表示提交完成/继续等待或重试；I/O 以 1/0 表示可以执行/尚未获得许可（继续等待或重试） | `a0`；commit 以 1/0 表示提交完成/继续等待或重试；I/O 以 1/0 表示可以执行/尚未获得许可（继续等待或重试） |
| 编译器副作用 | 按普通函数调用 ABI 保留非返回寄存器 | 保守声明 `a1` 被破坏，覆盖共享伪指令实现可能同时返回 32 位 ABI 值的情况 |
| checkpoint 位置 | 保存 begin m5op 已完成后的下一条指令地址 | 保存 begin m5op 已完成后的下一条指令地址 |

> RISC-V 存在额外约束：begin m5op 的内联汇编必须让编译器知道所有可能被返回路径修改的寄存器。否则寄存器分配器可能跨 begin 保留一个随后被伪指令覆盖的操作数，使 C 语义与 ISA 状态不一致。

#### A.5.3 checkpoint 覆盖

checkpoint 的职责是让事务在冲突后从 begin 之后重新执行，并恢复所有可能影响已执行指令、后续指令或结果比较的架构状态。两种 ISA 都恢复全部普通寄存器类、显式白名单控制和 PC，但白名单内容不同。

| 项目 | x86-64 | RISC-V RV64 |
|---|---|---|
| 普通架构寄存器 | 所有不属于 `MiscRegClass` 的寄存器类，包括通用寄存器、向量/浮点寄存器和条件码寄存器 | 所有不属于 `MiscRegClass` 的寄存器类，包括整数、浮点和 RVV；不保存常量 `x0` 和 gem5 AMO 微操作临时寄存器 `Ureg0` |
| 显式 misc/CSR 白名单 | 12 项：`X87Top`、`Fcw`、`Fsw`、`Ftw`、`Mxcsr`、`Fiseg`、`Fioff`、`Foseg`、`Fooff`、`Fop`、`FsBase`、`GsBase` | 11 项：`status`、`ip`、`ie`、`fflags`、`frm`、`vstart`、`vxsat`、`vxrm`、`vcsr`、`vl`、`vtype` |
| 独立标志状态 | `RFLAGS` 单独保存和恢复 | `status`、`ip`、`ie` 已将中断状态纳入白名单 |
| PC | 保存 begin m5op 之后的下一条指令地址 | 保存 begin m5op 之后的下一条指令地址 |
| 恢复副作用 | `FsBase`、`GsBase` 使用会更新有效段基址的写入路径；其余白名单项按无副作用写恢复 | 白名单 CSR 按无副作用写恢复 |

> checkpoint 的覆盖范围构成设计合同，明确以下必须恢复的状态：
>
> - 全部普通架构寄存器类、ISA 对应的浮点/向量状态、显式白名单中的 misc/CSR 控制状态、x86-64 的 `RFLAGS` 和 PC，必须在每次回滚时成组恢复；
> - 未包含在普通寄存器类或显式白名单中的 misc/CSR、特权状态，以及其他 CPU 型号，不属于当前声明范围。

#### A.5.4 checkpoint 与恢复路径

x86-64 与 RV64 的精确覆盖见 A.5.3 节，行为上的共同要求如下：

- begin 在指令边界创建 checkpoint，并把保存的 PC 推进到 m5op 之后；
- 回滚恢复 checkpoint 的所有寄存器和状态，再覆盖 PC，随后从安全点重新开始执行；
- 恢复前清除当前指令的解码状态和 macro-op 状态，避免它们与新 PC 错配；
- commit 或显式 abort 后释放 checkpoint，不把旧事务状态带到下一次 begin；
- 异常、syscall/I/O 或显式 abort 位于 checkpoint 已释放的不可回滚区时，不能再次触发架构回滚。

#### A.5.5 原子操作与读改写

`TCC_basic` 的共享事务核心为可回滚原子请求定义统一语义：读取已提交值并叠加本事务的私有写，由 CPU 执行相应的原子计算或条件判断，将产生的新值留在私有写缓冲中，并在冲突时随整个事务回滚。读取结果如何进入架构寄存器、更新内存目标或影响标志，由各 ISA 的原子指令语义决定。

| 执行环境与操作 | x86-64 | RISC-V RV64 |
|---|---|---|
| 事务内原子读改写 | x86-64 中具有原子 RMW 语义的操作（包括 `xchg`，以及带 `lock` 前缀的 `cmpxchg`、`xadd` 等）将读取结果返回 CPU 指令执行路径，由该指令完成目标值、返回值和标志计算；产生的新值只进入写缓冲 | RISC-V 的 AMO/swap 在已提交值加私有 overlay 上计算；按 ISA 语义把旧值写入目标寄存器，新值只进入写缓冲 |
| 事务内 LR/SC | 不适用 | LR 进入读集并参与版本校验；SC 成功时成为私有写，架构预留失败时不发 Ruby 请求 |
| 事务外原子 | 成对 locked 读写按 cache line 串行化 | AMO 单包按行串行化并强制读取 Directory 最新值；LR/SC 使用 ISA 预留与 locked-snoop 失效 |
| 与提交许可的关系 | 兼容原子写必须与 token holder 的读集保护串行化 | 兼容原子写同样受 token holder 的读集保护约束，并复用同一套兼容写跟踪机制 |

事务内原子操作遵循以下统一语义：

- 读取已提交值，并叠加本事务已有的私有写；
- 将读取结果返回 CPU 指令执行路径，用于完成原子计算或条件判断；
- 按各 ISA 的指令语义产生目标值、寄存器返回值或标志结果；
- 产生的新值只写入本事务的私有写缓冲，提交前对外不可见；
- 提交前发生冲突时，计算结果、ISA 规定的返回状态和私有写一起回滚；提交后，新值随提交包发布。

共享事务核心统一的是上述事务语义，各 ISA 仍保留自己的原子指令入口：

- x86-64 通过原子 RMW 进入事务原子路径，包括隐式具有锁定语义的 `xchg`，以及带 `lock` 前缀的 `cmpxchg`、`xadd` 等指令；其读取结果由 CPU 指令执行路径用于完成目标值、返回值和标志计算，x86-64 ISA 本身不提供 LR/SC；
- RISC-V RV64 通过 AMO/swap 和 LR/SC 进入同一路径；AMO 按 ISA 语义将旧值写入目标寄存器，LR/SC 则通过架构预留机制判定 SC 是否成功；
- x86-64 不因此获得 LR/SC 指令，RISC-V 也不使用 x86-64 的 `lock` 前缀；两种入口最终都映射到同一套投机读、私有写、冲突回滚和提交发布机制。

事务外原子操作和兼容写没有事务 checkpoint，不能通过回滚撤销，因此必须与提交许可建立保护关系：

- 事务获取提交许可前，等待其读集中相关 cache line 上的在途兼容写完成；
- 持有提交许可期间，阻止新的同线兼容写越过提交者的读集保护；
- 兼容写本身不属于事务，因此保留在已提交状态；若兼容写使活动事务的读集版本失效，则作废并重新执行该活动事务，而不撤销兼容写。

#### A.5.6 内存序边界

- x86-64 继续使用 gem5 现有的 x86 内存序实现，TCC 提交顺序在其上约束跨事务可见性。
- RISC-V 的 basic TCC 增加事务语义与兼容写串行化，但不另行实现完整的 RVWMO fence 优化。
- 因此，RISC-V 非事务同步代码不能仅凭 TCC 提交顺序推断其获得完整 RVWMO 行为；该差异不改变两个 ISA 共用的提交、冲突和回滚核心。

### A.6 状态归属与初始化

部件和连接确定后，下一步要明确每类状态由谁持有、是否属于已提交观察域，以及系统从什么状态开始。A.6 节描述静态归属和初始条件；A.7 节随即列出协议两端的稳定、瞬态及提交状态，状态随事件迁移的完整动态过程在 B 节中展开。

#### A.6.1 状态归属

系统中的状态按其可见域和所有者分为四类。

**1. 每核私有投机状态**

架构检查点、读集及行版本、victim buffer、写缓冲和写行集由处理器侧的事务上下文或 `TCCSequencer` 持有。这些状态只对当前核和当前事务有效，不属于全局提交观察域。发生冲突时，写缓冲、读集和 victim 被丢弃，架构状态由 checkpoint 恢复；提交后，事务私有状态也不会进入下一笔事务。

**2. 跨核全局控制状态**

commit token 及其等待队列、全局行版本、提交序号和广播网络持有状态由 `RubySystem` 统一维护；在途兼容写集合及兼容 RMW 的行级归属由 `TCCSequencer` 层的跨核共享状态维护。这些状态对多核事务控制路径可见，但不属于某一个事务，不会随单个事务回滚。全局行版本和提交序号按协议单调推进，用于验证读值、确定提交顺序，并防止新的兼容写越过持 token 事务的读集保护。

**3. 已提交观察状态**

L1 中的有效缓存副本、Directory 中的已安装行状态和 Memory 中的权威数据构成已提交观察状态，事务回滚不会撤销这些状态。其中，已提交数据值的改变来自以下写路径：

- 成功事务的提交发布；
- 提交许可的受控 overflow 写穿；
- 事务外兼容写；
- gem5 SE 功能写，包括经 syscall 网关执行的系统调用写，以及符合 D-5 条件的文件映射页填充。

普通 load/ifetch 的数据填充和缓存替换可以改变 L1 副本状态，但不会产生新的已提交版本。行版本在对应写入进入已提交状态时推进：提交写（包括先经历受控写穿、随后进入该事务提交写行集的行）在提交发布时推进，事务外兼容写和 SE 功能写在其写入生效时推进。受控 overflow 写穿始终处于 token 与广播网络保护窗口内，不会被外部数据访问当作独立的部分提交观察。上述写路径产生的已提交数据变化或外部副作用不会随事务回滚撤回。

**4. 协调与观测状态**

ordered phase 的注册与活跃阶段集合由 `TCCSequencer` 与 `RubySystem` 共同维护；phase barrier 的参与者与到达计数由伪指令层的跨核屏障状态维护，并在屏障完成时调用各核的 `tmAdvancePhase()`。两类状态共同约束可提交的最老阶段。提交、冲突、溢出、等待等统计只记录仿真事件，不参与协议正确性判断，也不能回滚。

#### A.6.2 系统复位初始状态

系统复位只发生一次，用于定义仿真开始前的全局状态。此后进入正常运行，这些状态会随提交和兼容写持续变化，不会在下一笔事务开始时重新复位。

| 状态 | 初始值 | 约束作用 |
|---|---|---|
| 每核事务状态 | **IDLE** | 没有执行 begin 前，不允许产生事务读集或私有写 |
| L1 缓存行 | 所有行均为 `I` | 初始数据必须从 Directory/Memory 填充，不能假定存在本地有效副本 |
| Memory 与 Directory | Memory 保存权威初值；Directory 中每条缓存行的状态初始为 `I` | 初始已提交内容由 Memory 定义 |
| commit token | 空闲，等待队列为空 | 任一时刻至多一个事务持有提交许可 |
| 全局行版本与提交顺序 | 未出现的行版本读取为 0；提交序号初始化为 0 | 提交发布（包括已经受控写穿的行）、事务外兼容写或 SE 功能写推进相应行版本；每次成功提交使提交序号递增 |
| 在途兼容写集合 | 空 | 初始不存在尚未完成的兼容写 |
| 广播网络持有状态 | 未持有 | 只有受控溢出写穿才会短暂取得网络 |
| 有序阶段与 phase barrier | 未注册 | ordered 事务需要先注册 sequence/phase，再按最老阶段规则提交 |

#### A.6.3 每笔事务开始时的私有状态

进入下一笔事务时只重置当前核的事务私有状态，不清除已经提交的 L1 内容、Memory、全局行版本、提交序号或 commit token。事务只有在前一笔事务完成清理、当前核处于 **IDLE** 时才能开始。

| 状态 | 事务开始时 | 约束作用 |
|---|---|---|
| 每核事务状态 | 从 **IDLE** 进入活动事务状态 | 每个核同时只执行一笔 flat transaction |
| 每核读集、写缓冲、victim、写行集 | 初始为空，执行事务期间再记录 | 上一笔事务的私有状态不能进入下一笔事务 |
| 每核 checkpoint 槽 | 创建新 checkpoint，PC 指向 begin m5op 之后 | 当前事务冲突时恢复到 begin 之后重执行 |
| ordered phase 信息 | 普通事务不携带；ordered 事务携带自己的（sequence，phase） | 已注册的 ordered 事务只能按最老阶段提交 |
| syscall I/O 重试序号 | 绑定当前事务 | 上一笔事务挂起的 I/O 重试不能在新事务中继续执行 |

### A.7 L1 与 Directory 控制器的状态空间

本节从一致性协议交互的角度放大 L1 与 Directory 两端。L1 controller 位于处理器层的私有缓存子系统，负责本地副本、miss 填充和提交到达时的失效；Directory controller 位于内存侧，负责以 Memory 为权威协调读、兼容写、溢出写以及提交包的 collect/install/release。二者经 Ruby Crossbar 通信，上下展示是因为它们共同维持同一协议，不表示它们属于同一个物理层。

<table style="width:100%; table-layout:fixed;">
  <tr>
    <td style="text-align:center;">
      <img src="figs/2-1_L1状态空间.png" alt="L1 控制器状态空间：I、V、IL/II/IW 与 ILP/IIP/IWP 状态及其迁移" style="width:80%; height:auto;" />
      <div>图 2-1｜L1 控制器的状态空间</div>
    </td>
  </tr>
  <tr>
    <td style="text-align:center;">
      <img src="figs/2-2_Directory状态空间.png" alt="Directory 控制器状态空间：I、R、W、O、F、C、P、A 状态及其迁移" style="width:80%; height:auto;" />
      <div>图 2-2｜Directory 控制器的状态空间</div>
    </td>
  </tr>
</table>

#### A.7.1 处理器侧 L1 controller 状态

| 状态 | 语义 |
|---|---|
| `I` | 当前 L1 无有效副本 |
| `V` | Valid-Clean、非独占副本；并非 MESI 的私有修改态 |
| `IL`、`II`、`IW` | 等待数据读、指令读或 store miss 的填充响应 |
| `ILP`、`IIP`、`IWP` | 等待中的数据读、指令读或 store miss 响应已被提交事件越过；迟到响应必须丢弃，L1 保持无效 |

> 事务内 store 的数据不直接写入 L1，而是留在 `TCCSequencer` 的私有写缓冲中；它不会把投机写值写入 L1 状态机。事务执行期间所需的已提交行读取或指令读取仍按普通 load/ifetch 路径经过 L1，并进入 `IL` 或 `II` 等待填充；`IW` 对应到达 L1 协议层的普通 store miss 写填充。真正改变已提交 L1 副本的写路径是提交包、受控 overflow 写和事务外兼容写。

#### A.7.2 内存侧 Directory controller 状态

| 状态 | 语义 |
|---|---|
| `I` | Directory 空闲，Memory 为权威值，当前没有挂起处理，普通读、写和命令均可进入后续路径 |
| `R` | 已发出 Memory 读请求，正在等待 Memory 返回数据 |
| `W` | 兼容写数据保存在 Directory 中并等待写回；后续兼容写可以继续合并，读请求可直接返回其中的最新数据 |
| `O` | 已取得提交许可的溢出写正在等待真实 Memory ACK |
| `F` | 同址兼容写已经排空，该行被保留给等待提交的事务 |
| `C` | 已完整收集本事务的提交行，但尚未向其它处理器发布或写入 Memory |
| `P` | 提交行已经发布，正在写入 Memory，等待安装完成 |
| `A` | 提交行已经写入 Memory，但尚不能恢复普通访问，等待 `TCC_RELEASE` |

---

## B. Behavior — 生命周期、协议过程与异常处理

Behavior 描述事务随事件发生而改变状态的过程。图中的状态是分析性视图；实现中的底层字段分散在 `TCCSequencer` 与 `RubySystem`。

### B.1 事务生命周期

<table style="width:100%; table-layout:fixed;">
  <tr>
    <td style="text-align:center;">
      <img src="figs/3-1_事务生命周期-正常提交路径.png" alt="事务生命周期正常提交路径：IDLE、ACTIVE/SPECULATIVE、WAIT_ORDER、WAIT_TOKEN、VALIDATE、COMMIT/PUBLISH 及返回 IDLE" style="width:80%; height:auto;" />
      <div>图 3-1｜事务生命周期-正常提交路径</div>
    </td>
  </tr>
  <tr>
    <td style="text-align:center;">
      <img src="figs/3-2_事务生命周期-异常与边界路径.png" alt="事务生命周期异常路径：冲突回滚、容量溢出串行化和 syscall/I/O 不可回滚边界" style="width:80%; height:auto;" />
      <div>图 3-2｜事务生命周期-异常与边界路径</div>
    </td>
  </tr>
</table>

#### B.1.1 各状态的进入条件与结果

| 状态 | 进入条件 | 允许的主要行为 | 离开条件 |
|---|---|---|---|
| **IDLE** | 未处在事务中 | — | begin 类 m5op，建立检查点并清空读/写状态 |
| **ACTIVE/SPECULATIVE** | begin 成功 | 投机读、私有写、read-your-writes、容量计数 | 提交、冲突、溢出或 I/O 边界 |
| **WAIT_ORDER** | ordered 事务不是最老 phase | 等待；不得申请越过更老阶段的提交 | 成为最老阶段 |
| **WAIT_TOKEN** | commit 开始但尚无全局令牌 | 排队并接受仲裁 | 获得唯一 commit token |
| **VALIDATE** | 提交快照与预检完成，并已取得 token | 验证快照、部分写所依赖的基准行及读集版本在等待 token 期间未变化 | 通过进入 **COMMIT/PUBLISH**；违反保护条件触发不变量断言 |
| **SERIALIZED** | 两级读集容量均满，或写缓冲、写行集容量耗尽 | 持有 token；写缓冲溢出时持有广播网络并写穿 | 后续访问完成，进入提交流程 |
| **IO_BOUND** | syscall/I/O 前取得提交许可 | 执行不可撤销副作用；此后不回滚 | 继续事务并在提交点完成 |
| **DOOMED** | 冲突提交或兼容写命中活动读集 | 丢弃私有写；等待指令安全点 | 恢复检查点并重新执行 |
| **COMMIT/PUBLISH** | 版本检查与提交快照完成 | 发送 commit data、install、publish、release 并计数 ACK | 全部必需 ACK 到达并释放 token |

### B.2 Begin、投机读与投机写

事务开始与普通执行遵循以下顺序：

1. `m5_tm_begin()`、`m5_tm_begin_phase()` 或 `m5_tm_begin_ordered()` 进入 `pseudo_inst`，并调用对应的 `TCCSequencer::tmBegin()`、`tmBeginPhase()` 或 `tmBeginOrdered()`；
2. 清空读集、写缓冲和事务临时状态，递增事务序号；
3. 保存当前架构检查点，位置推进到 m5op 之后；
4. 加载记录（cache line，committed version）；
5. store 按字节写入私有写缓冲，并记住写过的 cache line；
6. 事务内读取先检查写缓冲：所读字节已全部由私有写覆盖时直接返回；否则先取得 Ruby 路径返回的已提交数据，再用写缓冲覆盖其中已写字节，实现 read-your-writes。

| 操作 | 核心动作 | 可见性 | 失败/边界 |
|---|---|---|---|
| begin | 建 checkpoint、清私有状态 | 不影响公共状态 | 嵌套事务不支持 |
| load | 记录行版本；叠加私有写缓冲 | 自身可见；写值全局不可见 | 读集满后进入 victim |
| store | 按字节写私有写缓冲；记录写行 | 全局不可见 | 字节或行容量超限后串行化 |
| abort | 丢弃私有写；恢复 checkpoint | 已提交状态不变 | 必须从安全指令边界恢复 |

两种 ISA 在 begin、load、store 和 abort 的可见性规则上完全一致。差别只发生在边界实现：

- **x86-64**：begin 保存全部非 misc 寄存器类、12 项用户态 misc 白名单、`RFLAGS` 和推进后的 PC；commit/I/O 的 0/1 结果经 `RAX` 返回。
- **RISC-V RV64**：begin 保存整数、浮点、RVV 和 11 项 CSR 白名单，不保存 `x0` 与 `Ureg0`；commit/I/O 的 0/1 结果经 `a0` 返回。

这些差异只改变“保存和返回哪些 ISA 状态”，不改变“读是投机读、写是私有写、abort 丢弃私有状态并恢复 checkpoint”的事务行为。

### B.3 提交包协议与响应语义

<table style="width:100%; table-layout:fixed;">
  <tr>
    <td style="text-align:center;">
      <img src="figs/4_提交与响应时序.png" alt="提交与响应时序：TCCSequencer 获取 commit token，完成快照与版本检查、提交包 collect/install/publish、必需 ACK 与 token 释放" style="width:100%; height:auto;" />
      <div>图 4｜提交与响应时序</div>
    </td>
  </tr>
</table>

#### B.3.1 提交步骤

1. 若事务已 doomed，或仍有未完成访存，本次提交尝试不能继续，进入中止与重试路径。
2. ordered 事务只有在属于最老 phase 时才可继续申请 token。
3. 将私有写缓冲展开为带完整 cache line 数据的提交快照，并预检读集、victim 读集及部分写所依赖的基准行版本；若发现陈旧版本，则中止并重试。
4. 从 `RubySystem` 获取全局唯一 commit token；获取前等待与读集相关的在途兼容写完成。
5. token 授予后再次验证提交快照、部分写所依赖的基准行及读集版本在等待 token 期间未发生变化；若发生变化，说明协议不变量已被破坏，触发 fatal 断言。
6. `TCC_COMMIT_DATA` 让 Directory 收集完整行数据并返回 `TCC_COLLECT_ACK`。
7. `TCC_COMMIT` 让 Directory 安装到 Memory，并向目标 L1 发布；Directory 返回 `TCC_INSTALL_ACK`，目标 L1 作废副本并返回发布 ACK。
8. `TCC_RELEASE` 释放 Directory 行；全部 ACK 齐备后释放 token 并清理事务状态。

#### B.3.2 消息与语义

| 消息 | 方向 | 语义 |
|---|---|---|
| `TCC_OVERFLOW_WRITE` | Sequencer → Directory | 已取得 token 后发送的串行化写穿行 |
| `TCC_OVERFLOW_ACK` | Directory → Sequencer | 该写穿行已得到真实内存确认 |
| `TCC_COMMIT_DATA` | Sequencer → Directory | 提供一行的完整提交数据，进入 collect |
| `TCC_COLLECT_ACK` | Directory → Sequencer | 完整行已收集 |
| `TCC_COMMIT` | Sequencer → Directory/L1 | 发布并安装提交行；L1 检查读集并作废副本 |
| `TCC_INSTALL_ACK` | Directory → Sequencer | 提交行已经安装到 Memory |
| `TCC_COMMIT_ACK` | L1 → Sequencer | 目标 L1 已完成提交检查、作废副本并确认发布 |
| `TCC_RELEASE` | Sequencer → Directory | 释放已安装在 Directory 中的提交行 |
| `TCC_RELEASE_ACK` | Directory → Sequencer | 行已回到空闲状态 |

提交包可以逐行传输，但不能与另一个事务的提交交叠。提交完成以所有必要 ACK 和 L1 发布结果为准，而不是“请求已经发出”。

### B.4 冲突检测、回滚与安全点

#### B.4.1 冲突来源与处理

| 来源 | 观察点 | 未持 token | 已持 token |
|---|---|---|---|
| 其他事务的提交写命中读集 | `tccObserveCommitLine`/L1 `Commit` 事件 | 标记为作废（doomed），立即或按配置延迟回滚 | 破坏 I-2，触发 `fatal` 断言 |
| 事务外兼容写命中读集 | `tccObserveForeignWrite` | 标记为作废（doomed），保留该兼容写，只重执行读者 | 破坏“持许可后不再失效”，触发保护 |
| 提交前版本复检发现行版本变化 | `tmCommit` | 中止并重试 | 触发不变量断言 |
| 兼容写与 token holder 竞争 | 在途兼容写集合 + 读集检查 | 延迟 token 获取或阻止新的同线兼容写 | 等待兼容写完成后继续 |

#### B.4.2 安全回滚

异步冲突发生时，回滚不会在冲突观测点原地执行。冲突处理首先请求挂起 `TimingSimpleCPU`；线程到达 `fetch()`、`completeIfetch()`、`finishTranslation()` 或 `completeDataAccess()` 的安全点后，通过 `serviceTccSuspend()` 完成挂起，并等待旧路径的在途请求退空。随后 `TmRestartEvent` 调用 `tmRestart()` 建立新的事务尝试，调用 `prepareTccRestart()` 清除旧路径的解码与 macro-op 状态，再从 checkpoint 恢复体系结构状态并重新激活线程。

回滚完成以下结果：

- 丢弃写缓冲、读集、victim 状态和事务临时数据；
- 恢复 A.5.3 节定义的 ISA checkpoint：x86-64 恢复全部非 misc 寄存器类、12 项 misc 白名单、`RFLAGS` 与 PC；RV64 恢复整数、浮点、RVV、11 项 CSR 白名单与 PC；
- 清除当前指令的解码状态与 macro-op 状态，防止旧指令状态被新 PC 复用；
- 由 `tmRestart()` 建立递增的事务序号；checkpoint 恢复后，CPU 从 begin m5op 之后的 PC 重新执行事务。

> 如果 checkpoint 落在 m5op 之前而非之后，回滚后可能重复构造事务或恢复错误指令。因此 x86 与 RISC-V 的 TM m5op 都必须内联，检查点必须推进到 m5op 之后。

### B.5 有序阶段与阶段屏障

- ordered 事务携带（sequence，phase）；
- `RubySystem` 只允许同一 sequence 的最老 phase 进入提交；
- `m5_tm_barrier_init(n)` 与 `m5_tm_phase_barrier()` 维护参与者和到达计数；
- 屏障不通过 guest 共享内存同步，避免把屏障本身引入新的冲突；
- 令牌、最老阶段优先和溢出网络持有共同排除当前设计已声明的结构性等待环，但**不主张无条件无饥饿或通用公平性**。

### B.6 I/O 与 syscall 网关

gem5 SE 的系统调用可能产生无法撤销的副作用，因此 syscall 入口先调用 `pseudo_inst::tcioGate(tc)`。

| `tcioGate` 返回 | 含义 | 执行动作 |
|---|---|---|
| 0 | 无事务，或已经持有提交许可 | 直接执行 syscall |
| 1 | 在事务中但许可尚未取得 | 挂起并重试该 syscall；输入尚未被消费 |
| 2 | 事务已标记作废，或重启已经启动 | 丢弃旧事务的系统调用，等待重执行后的新事务 |

每次重试还核对事务序号，避免拿旧事务的输入在新事务中继续执行。取得提交许可意味着跨过不可回滚边界：此后不再允许该事务被冲突中止。

### B.7 原子操作、LR/SC 与兼容写

x86-64 与 RISC-V RV64 的事务原子操作进入同一个 `TCCSequencer` 处理路径，但保留各自 ISA 的指令入口。两者的事务内新值都只进入写缓冲，计算结果和返回值随事务冲突一起回滚。

| 执行环境 | x86-64 | RISC-V RV64 |
|---|---|---|
| 事务内原子读改写 | x86-64 的原子 RMW 拆为投机读和私有写，旧值返回 CPU | AMO/swap 在 committed value + private overlay 上执行，旧值返回 CPU |
| 事务内 LR/SC | 不适用 | LR 参与读集校验；SC 经 ISA reservation 判定，成功时成为私有写，失败时不发内存请求 |
| 事务外原子 | locked RMW 按行串行化 | AMO 单包按行串行化并强制读取 Directory 最新值；LR/SC 使用 ISA reservation 与 locked-snoop 失效 |

兼容写与提交许可串行化属于共享事务核心的正式行为，x86-64 与 RV64 使用同一条路径：

- 跟踪每行的在途兼容写；
- 持 token 事务的读集包含某行时，阻止新的同线兼容写；
- 获取 token 前等待相关在途兼容写完成；
- 兼容写完成后重新通知等待提交者。

该规则把 I-2 和 I-9（详见 C.2 节）同时落实到 token 获得前后：提交者进入 token 保护区间之前，相关兼容写必须已经排空；提交者进入保护区间之后，任何命中其读集的新兼容写都不得开始。RISC-V 的 AMO 与 LR/SC 复用这条路径，x86-64 的原子 RMW 也复用同一条行级排空逻辑。

---

## C. Constraint — 资源、时延、不变量与适用范围

### C.1 观察域与五条顶层性质

#### C.1.1 观察域

TCC 允许未提交事务持有私有版本，因此正确性约束只在以下观察域内陈述：

- 已提交的缓存行、内存值及其版本；
- 单个事务内部的程序顺序与 read-your-writes；
- 不同事务之间的提交可见顺序；
- 本文档明确声明的非事务访存、I/O 与 mmap 边界。

检查点、读集、写缓冲、victim buffer 和未提交的 AMO 结果都属于私有投机状态，不在全局提交观察域内。

#### C.1.2 五条顶层性质

这五条性质构成当前模型的正确性合同：C1、C2 对应缓存的 SWMR 与 Data-Value 基本不变量；C3、C4 约束 TCC 特有的原子发布与提交顺序；C5 把回滚对已提交状态和不可撤销副作用的影响纳入同一观察域。上述五条只规定“哪些执行结果合法”，不对单个事务的等待时间、公平性或任意执行下的完成时间作出保证。C.4 节与 I-5 说明继续推进所需的条件以及结构性等待环的排除；除此之外，本文档不主张一般公平性、无饥饿或任意执行下的时间上界。

| 编号 | 性质 | 观察域内的约束 |
|---|---|---|
| C1 | SWMR（Single-Writer Multiple-Reader，单写多读；提交粒度） | 任一已提交地址的有效变化仅由一个具有唯一提交顺序的写引入；同一地址上，不同事务的已提交写不得同时生效 |
| C2 | Data-Value | 事务若要最终提交，其读集在提交时必须对应已提交最新版本；陈旧读不能进入已提交状态 |
| C3 | 原子提交 | 一个事务的全部有效内存写作为一个原子单位生效；不能对外只留下写集合的一部分 |
| C4 | 提交定序 | 非空提交进入唯一全序；ordered 模式不得越过更老 phase |
| C5 | 回滚不可见 | 中止事务的私有写不进入已提交状态；声明的用户可见架构状态恢复；不可撤销副作用必须在取得提交许可后执行，并在执行后不再回滚 |

### C.2 不变量及其执行强制点

I-1…I-10 是实现级支撑条件，用于把 C1…C5 落到代码、统计与运行时断言。

| 编号 | 不变量 | 主要执行机制/强制点 | 违反时表现 |
|---|---|---|---|
| I-1 | 每笔成功事务只完成一次逻辑提交，最终有效内存写集合恰好对外生效一次 | 唯一 commit token + 提交包或受控写穿路径 + 提交计数 | 提交/观察计数不符或终态错误 |
| I-2 | 从取得提交许可到提交前，读集版本不得被更早提交改写 | 提交前读集复检；`tccObserveCommitLine` 对持 token 冲突触发断言 | `fatal`/中止重试 |
| I-3 | 任一提交写必须使读过该行的活动事务可观察地失败 | `tccObserveCommitLine`、版本推进与 doom 传播 | 活动读者应 doom；不能静默使用陈旧读 |
| I-4 | ordered 提交顺序单调，不越过更老 phase | `tccOrderedCanCommit` 只放行最老阶段 | 等待；不得提前提交 |
| I-5 | 等待关系不得形成结构性环 | token 队列、overflow 挂起与统一唤醒 | 不出现结构性永久等待；不主张一般公平性或单事务无饥饿 |
| I-6 | 回滚恢复 A.5.3 节声明范围内全部用户可见架构状态 | x86 `X86Checkpoint`/RV64 `RiscvCheckpoint`；安全指令边界 | 架构结果错误或测试失败 |
| I-7 | 事务内原子/RMW 等价于投机读 + 私有写 | x86 原子 RMW；RV64 AMO/swap 的 overlay；LR/SC 路径 | 旧值、新值或回滚结果错误 |
| I-8 | 事务内 syscall 的不可撤销副作用不得被回滚重做 | `syscall_desc.cc` 的 `tcioGate` + `tmIoBegin` + 重试序号 | 副作用重复、文件状态错误 |
| I-9 | 事务外写不得被任何活动事务读集静默忽略 | 版本推进、`tccObserveForeignWrite`、兼容写串行化 | 活动事务 doom；非事务写本身不被撤销 |
| I-10 | 溢出事务取得提交许可后不得再失效 | `acquireForOverflow`、token/网络持有、写穿 ACK | 不接受写穿后回滚；触发保护或失败停止 |

#### C.2.1 顶层性质与支撑不变量间的映射关系

| 顶层性质 | 支撑不变量 | 推导关系 |
|---|---|---|
| C1 | I-1、I-2、I-4 | 唯一提交点、读集保护与最老阶段约束排除多个同时生效的写者 |
| C2 | I-2、I-3、I-9 | 冲突提交、兼容写或持许可后版本变化都会阻止陈旧读进入提交 |
| C3 | I-1、I-10 | 非溢出写经提交包原子发布；溢出写穿只发生在 token 与网络受控窗口，并随同一事务完成统一提交 |
| C4 | I-1、I-4 | 唯一公告点与阶段约束共同形成提交全序 |
| C5 | I-3、I-6、I-7、I-8、I-9、I-10 | 私有写不入全局；回滚恢复架构状态；不可撤销操作被前置到边界 |
| 继续推进支撑 | I-5 | 说明等待关系无结构性环；不单独构成 C1…C5，也不证明公平性 |

### C.3 容量、服务代价与资源控制点

<table style="width:100%; table-layout:fixed;">
  <tr>
    <td style="text-align:center;">
      <img src="figs/5_约束、控制点与适用范围.png" alt="约束与控制点：私有投机域经容量与 I/O 边界、commit token、快照版本检查和原子提交包门控，进入满足 C1 至 C5 的已提交观察域" style="width:100%; height:auto;" />
      <div>图 5｜约束、控制点与适用范围</div>
    </td>
  </tr>
</table>

#### C.3.1 默认容量参数

下表中的 Directory TBE 指 Directory 的 transient buffer entry，即在途请求缓冲条目；它服务于所有经过 Directory 的在途请求，不专指事务条目。

| 资源 | 参数与默认值 | 控制的约束 | 超限行为 |
|---|---|---|---|
| 硬件读集 | `tcc_read_set_lines = 192` | 记录多少已读行的版本 | 进入 victim buffer |
| 读集 victim | 无独立参数，容量等于 `tcc_read_set_lines`；默认 192 行 | 延迟一部分读集溢出 | victim 也满后调用 `acquireForOverflow()` |
| 私有写缓冲 | `tcc_write_buffer_bytes = 8192` | 限制私有写缓冲中同时保留的不同字节数 | 取得 token/网络并进入受控写穿 |
| 写集合 | `tcc_write_set_lines = 128` | 限制未提交写覆盖的行数 | 同上；写穿按行串行化 |
| 单次发布行容量 | 由 `tcc_directory_tbes` 减去 max(8, 2N) 推导；1,024 个默认 Directory TBE 下，2/4/8/16 核分别为 1,016/1,016/1,008/992 行 | collect 阶段可保留的完整行数量 | 配置阶段校验；超限不支持 |
| Directory TBE | `tcc_directory_tbes = 1024` | Directory 可同时保留的在途请求缓冲条目数 | 不足会限制并发或导致阻塞；最终应用需匹配容量包络 |

#### C.3.2 提交服务代价模型

实现为提交包提供下列串行化服务项：

```text
S(packet_bytes)
  = tcc_commit_overhead_cycles
    + ceil(packet_bytes / tcc_commit_bytes_per_cycle)
```

其中，`packet_bytes` 等于“提交写行数 ×（cache line 字节数 + `sizeof(Addr)`）”；每个提交行包含一份完整 cache line 数据和一份地址字段。

默认值：

```text
tcc_commit_overhead_cycles    = 4 cycles
tcc_commit_bytes_per_cycle    = 16 bytes/cycle
```

该公式只表示仿真器为提交包设置的串行服务代价项，不是整个程序或任意配置下的通用执行时间上界。实际响应时间仍取决于工作负载、容量、核数、冲突重试和外部服务参数。

#### C.3.3 标准输入应用的容量覆盖

容量不是对任意应用都固定的常量。标准输入 Bayes 的写集可达约 5,711/5,712 行，因此正式运行使用明确覆盖：

| 参数 | 通用默认 | Bayes 标准输入覆盖 |
|---|---|---|
| Directory TBE | 1,024 | 16,384 |
| 硬件读集 | 192 行 | 8,192 行 |
| 读集 victim | 192 行 | 8,192 行 |
| 写集合 | 128 行 | 8,192 行 |
| 写缓冲 | 8,192 B | 1,048,576 B |

这说明容量是负载配置合同的一部分；超出合同的结果不能直接与默认配置比较。

### C.4 继续推进条件与通用时间边界

在继续推进与时间边界上，basic TCC 能依赖的机制是提交串行化、冲突保护与受控回滚。若没有额外的工作负载、容量和调度约束，请求数、token 持有区间和外部服务时间都可能继续增长，因此不能仅由“程序最终终止”推出对任意执行的通用时间上界。

| 约束层 | 已有控制 | 可作出的结论 | 不作出的结论 |
|---|---|---|---|
| basic TCC | 唯一 token；commit packet ACK；overflow token/network hold；phase ordering | 非空提交不重叠；已提交状态满足当前声明性质 | 任意程序具有通用时间上界；无饥饿 |
| 仲裁变体 | `TCC_OPT` 严格 FIFO；`TCC_ADAPT` 自适应；默认 `TCC` | 改变等待顺序与冲突压力 | 仅凭协议变体即得到任意配置的通用时间上界 |
| 仿真参数 | commit overhead、bytes/cycle、conflict backoff、retry priority | 描述有限的服务预算与等待成本 | 把配置常量当成实测上限 |

### C.5 异常、不可回滚与非事务访存边界

| 情形 | 约束 | 后果 |
|---|---|---|
| 读集两层容量均满 | 写缓冲仍私有，但必须尽快取得 token，避免继续产生不可控读集 | 进入串行化溢出；取得 token 后不可再因更早提交失效 |
| 写缓冲溢出 | 持 token + 广播网络；后续行写穿 Memory | 写穿发生在不可回滚窗口；依靠 I-10 保证取得许可后不再回滚 |
| syscall/输入 | 读输入前取得提交许可 | 副作用执行后不回滚；新事务不能复用旧事务输入 |
| 事务外普通写命中活动读集 | 不撤销非事务写，使活动读者 doom 并重执行 | 属于第三种语义：既非 strong atomicity，也非 weak atomicity |
| mmap 普通 load | 文件映射 load 与普通访存无法可靠区分 | 只有在映射内容稳定且可重放时才符合当前 syscall 网关边界 |
| RISC-V 普通非事务同步 | basic TCC 没有额外实现 RVWMO fence 优化 | 不能把 TCC 提交序当成完整 RISC-V 内存模型实现 |

### C.6 实现的论文 optional 边界

| 论文 optional 项 | 当前状态 | 后果 |
|---|---|---|
| O-1 双缓冲 | 未实现 | 不主张相关提交带宽优化 |
| O-2 硬件自动切分事务/伪屏障 | 未实现 | 大事务仍受容量合同约束；不依靠伪屏障强行推进 |
| O-3 本地引用过滤 | 未实现 | 不做基于栈地址的额外过滤优化 |
| O-4 更新型提交包 | 未实现 | 采用失效/发布与安装路径提供基础语义 |
| O-5 多位重命名位 | 未实现 | 不依赖多位重命名提升冲突容忍 |
| O-6 完整源码级事务语言支持 | 未实现 | 通过 TM m5op/`tm.h` 适配提供实验接口 |

这些机制被论文标为可选或扩展。未实现它们不否定 basic TCC 的提交、读值、回滚与有序阶段语义，但会限制可用性结论的外推范围。

### C.7 适用平台、规模与非主张

#### C.7.1 适用边界

| 维度 | 当前声明 |
|---|---|
| 模拟器 | gem5，架构级/事件驱动 |
| CPU | `TimingSimpleCPU` |
| 模式 | gem5 SE |
| 存储系统 | Ruby + TCC L1/Directory + Memory |
| ISA | x86-64；RISC-V RV64 |
| 系统配置 | 已声明的参数、核数、输入与容量 |
| 事务嵌套 | 不支持，与论文 basic 模型一致 |
| 互联可靠性 | 不建模丢包与链路错误；提交完成依赖控制消息送达 |

#### C.7.2 明确不主张

- 周期精确或 RTL 等价；
- C++/SLICC 实现到抽象规格的形式化精化证明；
- 对任意程序、任意交错、任意核数、任意容量和任意内存/网络参数的保证；
- 无条件无饥饿或一般公平性；
- 完整 RVWMO fence 语义；
- 把有限 STAMP 应用和输入配置下的结果外推为任意程序、任意配置的通用时间上界。

#### C.7.3 `TCC_basic` 构建目标

A.5 节给出两个 ISA 的适配结构。`TCC_basic` 中与本文对应的构建目标如下：

| `TCC_basic` 构建目标 | ISA | 协议仲裁 | 声明用途 |
|---|---|---|---|
| `TCC_basic`: `X86_TCC`/`X86_TCC_OPT`/`X86_TCC_ADAPT` | x86-64 | `TCC`/`TCC_OPT`/`TCC_ADAPT` | 双 ISA TCC 核心上的 x86-64 功能与语义验证 |
| `TCC_basic`: `RISCV_TCC`/`RISCV_TCC_OPT`/`RISCV_TCC_ADAPT` | RV64 | `TCC`/`TCC_OPT`/`TCC_ADAPT` | 双 ISA TCC 核心上的 RISC-V 功能与语义验证 |

### C.8 关键设计取舍

下列选择定义了本模型的实现形态，也直接总结了 C.1–C.7 节中的能力和边界。

| 设计点 | 当前选择 | 选择理由 | 代价或范围 |
|---|---|---|---|
| 读集验证 | 记录 cache line 与已提交行版本，提交前复检 | 用同一条版本推进路径处理提交写（包括先经历受控写穿的行）和事务外写（包括兼容写及 SE 功能写）；状态量不随每个字增长 | 同一 cache line 上不同字的访问可能被判为冲突，即接受保守误报 |
| L1 一致性状态 | L1 使用 `I`、`V` 干净副本，Memory/Directory 保持权威 | 提交包通过 Directory 安装并按需失效 L1，不需要在多个核间维护独占 owner | 每次有效变更最终经过 Directory，不能把提交写成核间 ownership 转移 |
| 提交串行化 | `RubySystem` 提供全局唯一 commit token；每个要完成的提交都先取得该 token | 为提交提供一个可判定的线性化点，并排除两个非空提交同时发布 | 所有提交都串行通过 token；高并发提交受 token 仲裁与服务率限制 |
| 提交传输 | 写集按 cache line 传输，但整笔事务的 collect-install-release 不重叠 | 允许底层逐行搬运，同时不把“传输交错”暴露成两个事务的提交交错 | 必须完整等待 collect、install、publish 和 release ACK |
| 冲突粒度 | 行级写集合与行级版本 | 粒度与 Ruby/L1 行协议一致，便于把读写冲突落实到协议消息 | 接受 false sharing；没有 per-word read bits 或 read filtering |
| 兼容写 | 不撤销事务外写，而是排空相关在途写并 doom 活动读者 | 非事务代码没有 checkpoint，不能被回滚；事务读者可以重执行 | 形成第三种 mixed-access 语义，不等同于 strong 或 weak atomicity 的任一简单标签 |
| 不可撤销副作用 | syscall/I/O 前取得 commit token，之后进入不可回滚区 | 防止输入、文件或系统调用副作用随事务回滚而重复执行 | 取得许可后不再允许冲突回滚；不可撤销副作用必须在取得提交许可后执行 |
| ISA 复用 | 一份 ISA 无关的 sequencer 和 Ruby 协议，只把 checkpoint 与伪指令 ABI 下沉到 ISA 层 | 避免为两个 ISA 维护两套事务状态机，保证共享机制只有一套语义 | ISA 差异需在少量接口合同中显式列出，不能假设两个 ISA 的寄存器状态完全相同 |
| 通用时间上界 | basic TCC 不承诺任意程序、容量和调度条件下的通用完成时间上界 | 把已论证的事务安全性质与调度及时间预算分开 | basic 核心不能仅由程序终止或有限次实验宣称存在通用时间上界 |
| 等待关系 | 当前设计排除已声明的结构性等待环，但不承诺无饥饿 | basic TCC 需要避免协议级死锁，但论文没有要求调度器对无限竞争的公平性 | 事务可能在有限冲突下反复重试；不主张任意 workload 的完成时间上界 |

---

## V. Validation — 验证框架、最终证据与结论边界

Validation 回答三个相互关联、但证据类型不同的问题：

- P-1…P-13、D-1…D-5 与 M-1…M-4 是否在实现中有明确落点；
- 在已提交观察域内，C1…C5 是否由实现机制维持；
- 事务模型是否能支持完整程序路径，并在多核真实应用上产生正确结果。

### V.1 观察域与结论对象

验证对象是 `TCC_basic` 中运行于 `TimingSimpleCPU`、Ruby、TCC L1/Directory 和 `SimpleMemory` 上的 x86-64 与 RISC-V RV64 basic TCC。未提交事务的 checkpoint、读集、写缓冲和私有 AMO 结果不属于全局观察域；它们只在事务内部程序顺序和回滚语义中受约束。

验证要说明的是：

- 已提交状态中的有效变化满足 SWMR 与 Data-Value；
- 非空提交具有唯一定序，事务写集作为整体发布；
- 被回滚的投机写不进入已提交状态，架构状态可以恢复到 begin；
- 溢出、I/O、原子操作和事务外访存仍被限制在 C.5 节声明的路径和边界内。

### V.2 四步验证框架

| 步骤 | 要完成的工作 | 产物 |
|---|---|---|
| **V-A 固定观察域和目标** | 先把“正确”限定在已提交状态，再列出 C1…C5 五条可检查性质 | 明确观察域、顶层性质和逐条语义；未提交私有状态不混入判断 |
| **V-B 分解实现子目标** | 把 C1…C5 分解为 I-1…I-10，逐条绑定代码中的状态、检查点和强制行为 | 性质 → 不变量 → 实现落点；每个子目标都有可见的维持或终止路径 |
| **V-C 构造分层证据** | 定向测试逐条触发机制，随机事务检查交错，真实应用检查端到端结果，抽象模型检查有限状态系统中的不变量保持与反例 | 单机制证据、随机交错证据、真实负载证据和抽象模型证据相互补足 |
| **V-D 冻结并核对证据** | 在相同源码提交上构建目标二进制，核对输入、配置、应用结果判据（oracle）、事务统计和产物哈希，再限定结论外推范围 | 可复现的最终证据包；每个数字同时带源码、构建和判定口径 |

四步之后形成如下论证关系：

```text
V-A  C1…C5（已提交观察域）
        ↑
V-B  I-1…I-10（实现不变量与强制点）
        ↑
V-C  定向语义、随机交错、机器检验、真实应用
        ↑
V-D  同一代码基线上的构建、输入、oracle、统计与来源绑定关系
```

### V.3 性质、不变量与证据的对应

| 顶层性质 | 主要支撑不变量 | 定向与运行期证据 | 机器检验或端到端证据 |
|---|---|---|---|
| C1 SWMR | I-1、I-2、I-4 | commit wait、并发提交、ordered phase 用例；提交计数与序列统计 | 有界抽象模型检查 token 保护与最老阶段约束；STAMP 多核运行 |
| C2 Data-Value | I-2、I-3、I-9 | WAR/WAW、foreign write、随机读写、溢出和 false sharing 用例 | 有界抽象模型检查持 token 后的读集稳定性与冲突见证；定向和随机事务复验 |
| C3 原子提交 | I-1、I-10 | 多行/多字提交、写缓冲溢出、提交包 ACK 统计 | 对比提交前后应用结果；核对提交行数与真实内存写 ACK |
| C4 提交定序 | I-1、I-4 | phase order、phase barrier、commit wait | 有界抽象模型检查最老阶段单调性；随机提交历史与 STAMP 多核矩阵 |
| C5 回滚不可见 | I-3、I-6…I-10 | checkpoint、FP/RVV、locked RMW/AMO/LR/SC、syscall/I/O、mmap 和溢出用例 | 随机事务的恰好一次提交与终态、各应用专属 oracle |
| 继续推进支撑 | I-5 | token 队列、溢出挂起与统一唤醒路径；所有矩阵运行均完成 | 等待图的机制论证；不据此推出一般公平性或无饥饿 |

`TCC_basic` 的抽象模型检查由两类互补的有界检查组成。Python 有限状态检查器对 `basic`、`fifo` 和 `timestamp` 调度抽象下的有限状态系统进行穷举，检查提交发布、版本验证、回滚与提交定序；另一组独立的 Z3 机制模型在 2 个节点、2 条 cache line、每节点最多 2 笔事务的设置上检查初始状态蕴含不变量（Init ⇒ Inv）以及状态转换保持不变量（Inv ∧ T ⇒ Inv′），并对移除 token 保护的变体给出 I-2 反例。两类检查都只提供声明边界内的有限抽象模型支撑，不是任意规模或任意长度执行的无界证明，也不是 C++/SLICC 实现到抽象模型的形式化精化证明。

### V.4 x86-64 验证结果

#### V.4.1 语义与协议验证

x86-64 按与 RISC-V 相同的四步验证框架执行语义与协议检查。其语义套件包含 22 个不同的源码级场景；其中随机事务场景以 3 个确定性种子重复执行。按“不同语义场景”计数时，21 个定向场景加 1 个随机事务场景，合计 22/22：

| 验证层 | 结果 | 覆盖内容 |
|---|---|---|
| 定向语义微基准 | 21/21 PASS | begin/commit/abort、read-your-writes、WAR/WAW、读写集溢出、ordered phase、checkpoint、locked RMW、syscall/I/O、mmap、事务外写、非对齐和伪共享 |
| 随机事务场景 | 3/3 个随机种子 PASS | 同一源码级场景在 2 核、每个种子 3,000 笔事务下重复；每笔逻辑事务恰好提交一次且无丢失更新 |
| 不同语义场景合计 | **22/22 PASS** | 21 个定向场景与 1 个随机事务场景 |

每项用例除检查程序输出外，还核对相应的提交、冲突、溢出、提交等待和 I/O 统计，确认目标机制实际执行。

#### V.4.2 STAMP 应用验证

在 `TCC_basic` 声明的有界输入下，8 个 STAMP 应用分别运行在 2、4、8、16 个 x86-64 核上：

```text
8 applications × 4 core counts = 32/32 PASS
```

每个运行点使用应用专属 oracle 判断结果，并要求至少发生一次事务提交、无异常退出、无断言或 `fatal`。该矩阵验证完整程序路径，不以性能结果作为正确性依据。

### V.5 RISC-V RV64 验证结果

RISC-V RV64 实现按照与 x86-64 相同的四步验证框架执行语义、协议和应用验证。

#### V.5.1 三种协议上的语义矩阵

最终验证源码在 `TCC`、`TCC_OPT` 和 `TCC_ADAPT` 三种协议构建上运行同一组 19 项 RISC-V 语义场景：

```text
19 scenarios × 3 protocol builds = 57/57 PASS
```

覆盖范围包括：

- begin、commit、abort、checkpoint、read-your-writes、ordered phase 和 phase barrier；
- 整数、浮点控制状态、RVV 寄存器与 RVV 控制状态在冲突重试后的恢复；
- 读集溢出、写缓冲溢出、partial line、非对齐写与 false sharing；
- foreign write、WAR/WAW、随机事务、冲突回滚和提交串行化；
- syscall/I/O 的许可取得与不可回滚边界；
- 事务内 AMO/swap 的旧值返回、私有 overlay 和回滚；
- 事务内 LR/SC 的成功、失败和双核冲突；
- 事务外 AMO、LR/SC 及双核原子串行化。

计数器核对确认相应事务路径实际被触发，例如读写溢出、foreign write 导致的 doom、冲突 abort、AMO 发出次数和双核 LR/SC 重试次数。

#### V.5.2 STAMP 全矩阵

8 个 STAMP 应用在三种协议和 2、4、8、16 核下得到：

| 项目 | 行数 | 结果 |
|---|---|---|
| 多核应用运行 | 96 | 96/96 PASS |
| 单核参考运行 | 8 | 全部完成，用于生成或校验应用 oracle |
| 合计 | 104 | 0 失败 |
| 16 核活跃性 | 24 个 16 核运行点 | 每个点均有 16/16 个 transaction sequencer 产生提交活动 |

应用 oracle 与 8 个应用一一对应：

- Bayes：分数与单核参考精确一致；
- Genome：基因重建序列匹配；
- Intruder：检测出的攻击数与生成攻击数一致；
- Kmeans：簇中心在浮点容差 1e-5 内与单核参考一致；
- Labyrinth：应用路径校验通过；
- SSCA2：顶点/边计数、前缀索引、端点范围和确定性邻接校验和一致；
- Vacation：表不变量检查通过；
- Yada：最终网格有效且坏三角形数为 0。

每个协议构建使用独立二进制；同一应用 oracle 不因仲裁器变化而改变。

### V.6 结论与边界

据此可以作出的结论是：

> 在已提交观察域和 C.7 节声明的平台范围内，`TCC_basic` 的 x86-64 与 RISC-V RV64 实现具有明确的语义落点，并分别按照同一四步验证框架完成定向语义、随机事务、机器检验和真实应用验证，因此满足由 I-1…I-10 支撑的 C1…C5。

该结论不等于：

- C++/SLICC 实现到抽象模型的逐行形式精化；
- RTL 级正确性、时序收敛或任意实现等价；
- 对任意程序、输入、核数和互联参数的正确性外推；
- 无条件无饥饿或一般调度公平性；
- 把有限 STAMP 运行外推为任意程序或配置的通用执行时间上界；
- 完整 RVWMO fence 语义；当前实现只覆盖本文声明的事务与兼容写边界。
