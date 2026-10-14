# TCC Mixed Transactional/Nontransactional Trace Report (2026-10-14)

## Objective

Extend the executable history oracle beyond transaction-only writes. A
completed ordinary CPU store must update abstract committed memory immediately,
and any active transaction that already read the same byte must abort rather
than commit stale state.

## Implementation

- `TCCSequencer::tccPostDataAccess` emits `NON_TX_STORE` only after a successful
  Ruby write has updated its DataBlock and committed-line version.
- Failed store-conditionals return before the event is emitted.
- The concrete event contains `addr` (program virtual address) and `paddr`
  (Ruby physical address) for every written byte.
- The projector retains both addresses but filters the oracle region by virtual
  `addr`, matching ELF symbols and explicit initial-memory images.
- The independent checker updates committed memory at `NON_TX_STORE` and marks
  every active transaction that already read the address as stale.

The virtual/physical distinction is essential. The first run exposed that the
old trace stored physical addresses in `addr` while verification scripts used
ELF virtual symbols. The program and phase projection passed, but every target
data event was filtered and the final-memory oracle failed. This was an
evidence bug, not a TCC data-path failure. The corrected format preserves both
address spaces and prevents that false confidence.

## Directed mixed-history result

`tcc_nontransactional_writer` executes this schedule:

1. core 1 begins a transaction and reads `input == 1`;
2. core 0 completes an ordinary nontransactional store `input = 5`;
3. core 1's first attempt aborts on version validation;
4. retry reads 5, transactionally writes `output = 105`, and commits.

Result:

- program exit 0 and PASS marker;
- 8 projected `NON_TX_STORE` byte events for the 64-bit input;
- 1 conflict abort;
- 63 projected target/history events;
- concrete projector PASS;
- independent history and exact final-memory oracle PASS.

Results directory:

`/home/bxcui/gem5/benchmarks/results/tcc_nontransactional_trace_20261014_r2`

## Randomized regression after address correction

The five standard seeds were rerun with 128 transactions per thread:

| Seed | Program | Projection | Oracle | Commits | Aborts | Projected events |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | PASS | PASS | PASS | 256 | 74 | 16873 |
| 7 | PASS | PASS | PASS | 256 | 100 | 17343 |
| 19 | PASS | PASS | PASS | 256 | 103 | 17311 |
| 73 | PASS | PASS | PASS | 256 | 77 | 16903 |
| 257 | PASS | PASS | PASS | 256 | 82 | 16949 |

Results directory:

`/home/bxcui/gem5/benchmarks/results/tcc_randomized_verify_vaddr_full_20261014`

## Scope boundary

This evidence covers ordinary CPU stores completed through the modeled Ruby
path in gem5 SE mode. It does not establish rollback semantics for syscalls,
DMA, device writes, I/O, exceptions, or arbitrary non-CPU observers.
