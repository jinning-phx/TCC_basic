# TCC Randomized Verification — 2026-09-20

## Evidence correction (2026-10-14)

The original runner constructed its address range from ELF virtual symbols,
while the old Sequencer trace emitted Ruby physical addresses in `addr`. Data
events were therefore eligible to be filtered out even though transaction and
phase events still passed. Historical results before the address fix remain
valid evidence for boundary/terminal/phase counts, but MUST NOT be cited as
byte-level read/write or final-memory evidence.

The trace now emits virtual `addr` and physical `paddr`. The full five-seed,
128-transaction-per-thread matrix was rerun after the fix. All five executions
passed program output, concrete projection, and the independent byte-level
history checker. Each run committed 256 transactions; abort counts were 74,
100, 103, 77, and 82 for seeds 1, 7, 19, 73, and 257 respectively. Results:

`/home/bxcui/gem5/benchmarks/results/tcc_randomized_verify_vaddr_full_20261014`

## Objective

Add a reproducible random-stress layer between directed microbenchmarks and
full applications.  This test does not claim exhaustive proof.  It checks the
implemented TCC contract under many conflicting interleavings and preserves the
seed required to reproduce every run.

## Workload

- Two TimingSimpleCPU cores.
- Eight shared 64-byte-aligned cells.
- Each core completes 128 logical transactions.
- Each transaction chooses two distinct cells using a deterministic xorshift
  generator, reads both values, and atomically increments both.
- Random choices occur before `BEGIN`, so an abort retries the identical
  logical transaction.
- Expected successful commits: 256.
- Expected final sum: 512, independent of commit order.

The program checks the final sum.  The trace checker independently checks BEGIN,
transactional loads/stores in the shared cell region, COMMIT/ABORT sequencing,
RAW invalidation, private-write visibility, and terminal-event uniqueness.

Stack and other core-private addresses are deliberately outside the tracked
range.  They may be changed by non-transactional instructions between
transactions and are not part of the shared-memory oracle.

## Configuration

- gem5 25.1.0.1
- Protocol/build: X86_TCC
- CPU: TimingSimpleCPU
- Cores: 2
- Seeds: 1, 7, 19, 73, 257
- 128 transactions per core
- Basic TCC arbitration
- Ruby transactional trace enabled with `RubySequencer`

Reproduction:

```bash
util/tcc_verify/run_randomized_verification.sh
```

## Results

| Seed | Program | Trace checker | Events | Commits | Aborts | simTicks |
|---:|:---:|:---:|---:|---:|---:|---:|
| 1 | PASS | PASS | 394953 | 256 | 75 | 108056000 |
| 7 | PASS | PASS | 433374 | 256 | 90 | 111950000 |
| 19 | PASS | PASS | 419703 | 256 | 85 | 110919000 |
| 73 | PASS | PASS | 419118 | 256 | 90 | 112744000 |
| 257 | PASS | PASS | 409255 | 256 | 85 | 110397000 |

All 5/5 configurations passed.  Abort rates relative to successful commits range
from 29.3% to 35.2%, so these are genuine conflict/retry tests rather than
conflict-free smoke tests.

## What this establishes

- A conflicting transaction is retried without losing or duplicating a logical
  update.
- The final shared state is consistent with 256 atomic two-cell increments.
- The emitted commit history satisfies the independent checker for the modeled
  shared region.
- Failures are reproducible from a fixed seed.

## Claim boundary

This is bounded random testing, not formal verification.  It currently uses two
cores, one shared-region shape, Basic arbitration, and no forced capacity
overflow.  The next extensions should add 4/8 cores, variable region sizes and
transaction lengths, FIFO/Timestamp arbitration, and fault-injection tests that
demonstrate the checker rejects corrupted histories.
