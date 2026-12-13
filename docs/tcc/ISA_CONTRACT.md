# TCC ISA Adaptation Contract

The TCC model has one architecture-independent Ruby/sequencer core and a small
ISA adaptation layer. The repository does not duplicate the TCC protocol or
transaction state machine for each instruction set.

## Shared TCC core

The following components are ISA independent:

- `src/mem/ruby/protocol/TCC*.sm`
- `src/mem/ruby/system/TCCSequencer.cc`
- transaction pseudo-operation dispatch in `src/sim/pseudo_inst.cc`
- TCC parameters, commit arbitration, version tracking, conflict detection,
  rollback scheduling, and statistics

The shared sequencer treats transactional stores as private bytes and
transactional loads as committed loads plus a local write overlay.

## ISA-specific checkpoint layer

`src/arch/generic/tcc.hh` defines the checkpoint and pseudo-return interface.
Each ISA supplies:

- a rollback checkpoint for architectural register state and PC
- restoration of user-visible miscellaneous state
- the ABI register used by an asynchronous commit event to return success

The implementations are:

- `src/arch/x86/tcc.cc`
- `src/arch/riscv/tcc.cc`

The x86 checkpoint preserves ordinary/vector/condition-code registers, the
explicit user misc-register whitelist, RFLAGS, and PC. The RISC-V RV64
checkpoint preserves integer, floating-point, and vector register classes,
`status`, `ip`, `ie`, `fflags`, `frm`, and the vector control state
(`vstart`, `vxsat`, `vxrm`, `vcsr`, `vl`, `vtype`), plus PC. The RISC-V
`x0` register and gem5's internal AMO temporary `Ureg0` are not saved.

## TM pseudo-instruction boundary

TM operations must be inline on both ISAs. A call/return wrapper would move the
checkpoint boundary into the wrapper and make rollback resume at the wrong
architectural instruction. `include/gem5/m5ops.h` therefore defines inline
RISC-V RV64 pseudo instructions for:

- `m5_tm_begin`
- `m5_tm_begin_ordered`
- `m5_tm_commit`
- `m5_tm_abort`
- `m5_tm_restart`
- `m5_tm_io_begin`
- `m5_tm_begin_phase`
- `m5_tm_phase_barrier`
- `m5_tm_barrier_init`

## Atomic and read-modify-write operations

The compatibility path outside a transaction supports:

- x86 paired locked-RMW reads and writes
- RISC-V `LR`/`SC`
- RISC-V AMOs, which arrive as a single atomic packet in gem5

For single-packet AMOs, the sequencer serializes owners per cache line and
discards the local clean copy before issuing the operation. This forces the
read side to observe the Directory's latest buffered value and prevents two
AMOs from computing from the same clean-cache snapshot.

RISC-V `LR`/`SC` relies on the normal reservation monitor. A committed write
from another core invalidates the reservation through gem5's locked-snoop
path.

Inside an active TCC transaction, RISC-V AMOs are emulated as a private
read-modify-write: the sequencer reads the committed value, overlays the
transaction's private bytes, applies the AMO functor, returns the original
value to the CPU, and buffers only the new value. The result becomes globally
visible with the rest of the commit packet. A conflicting commit therefore
rolls back the read, returned value, and private write together.

Transactional `LR` becomes a private read with read-set validation. A
successful `SC` that passes the ISA reservation check becomes a private store;
a failed SC never enters Ruby. This preserves the architecturally permitted
SC failure while keeping successful atomic updates rollbackable until commit.

The inline RISC-V m5ops conservatively list `a1` as clobbered for operations
whose shared pseudo-op implementation can return a 32-bit ABI result in both
`a0` and `a1`. Without that declaration a compiler may keep an AMO operand in
`a1` across `m5_tm_begin`, silently replacing the operand.

## Memory ordering boundary

The current basic TCC model does not add a separate fence or memory-model
implementation for RISC-V. Transaction correctness is provided by TCC commit
ordering and conflict detection. Non-transactional synchronization code must
not assume that the basic TCC protocol implements all RVWMO fence
optimizations.
