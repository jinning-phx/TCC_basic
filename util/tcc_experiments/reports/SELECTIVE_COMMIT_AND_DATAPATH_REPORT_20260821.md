# gem5 v25 TCC commit propagation and datapath optimization

## Objective

This stage targets the fixed cost remaining after conflict-aware backoff and
eager rollback.  Water 64/16/3 commits 2,560 transactions and waits 39,846
cycles in the commit path, while its 4,832 written lines are broadcast to all
16 L1 controllers.  Two ideas were evaluated independently:

1. conservative read-sharer selective commit multicast, to reduce unnecessary
   commit recipients and Ruby network traffic;
2. a one-cycle, 64-byte-per-cycle commit datapath, to reduce serialized packet
   latency.

All performance cases retain the previous best conflict policy:
`--tcc-eager-conflict-abort`, backoff base 256, maximum 2048, and 15-cycle
per-core skew.

## Implementation

Selective multicast is optional and disabled by default.  It is enabled with
`--tcc-selective-commit-broadcast`.

- Every read request conservatively registers its core as a possible cache
  sharer in `RubySystem` before entering Ruby.  Registration before completion
  may create false sharers, but cannot omit a completed read.
- At commit, `RubySystem` converts the recorded core set into one `NetDest`
  multicast destination, excludes the writer (which already deallocates its
  local line), then clears that line's sharer entry.
- A line with no remote sharer injects no invalidation message.
- Full broadcast remains byte-for-byte selectable when the option is disabled.
- Added statistics record actual recipients, recipients removed relative to
  the original all-L1 broadcast, and lines requiring no remote invalidation.

This is a conservative functional directory: stale entries may send an
unnecessary invalidation, but a core that read a line is retained until a
commit to that line.  Cache-replacement removal and directory storage/energy
cost are not yet modeled.

The wide datapath uses existing timing parameters rather than changing TCC
semantics:

```text
--tcc-commit-overhead-cycles=1
--tcc-commit-bytes-per-cycle=64
```

It represents a pipelined one-cycle header and a 512-bit commit transfer path.

## Build and correctness tests

The modified C++ and SLICC protocol build successfully as
`build/X86_TCC/gem5.opt` on gem5 25.1.0.1.

| Test | Configuration | Result | Commit evidence |
|---|---|---|---|
| Default conflict control | 2 cores, filtering off | PASS | 5,156,500 ticks; original all-L1 path preserved |
| `tm_smoke_v25` | 1 core, selective | PASS | 1 commit; 2 written lines; 0 recipients; 2 removed |
| `tcc_clone_conflict_v25` | 2 cores, selective+eager+backoff | PASS | reader rolled back; final value 15; 1 required recipient delivered |
| `tcc_arbiter_pthread_v25 2` | 2 cores, selective | PASS | 64 commits; 2,048 lines; 0 remote recipients; final test PASS |

The conflict test is the critical safety evidence: filtering did not omit the
remote transactional reader, and rollback still occurred.  The independent
test demonstrates that write lines with no remote reader can avoid network
invalidation completely.

## Water high-conflict results

Common configuration: Water-Nsquared, 64 molecules, 3 timesteps, 16 cores,
XTT 10.0248, 2,560 successful commits, and 204,800 logical commit-packet bytes.

### Selective multicast

| Metric | Full broadcast | Selective | Change |
|---|---:|---:|---:|
| simTicks | 7,049,854,500 | 7,055,023,000 | **0.0733% slower** |
| Aborts | 115 | 109 | -5.22% |
| Token retries | 148 | 167 | +12.84% |
| Commit recipients | 77,312 | 491 | **-99.3649%** |
| Zero-recipient lines | 0 | 4,392 | 90.89% of written lines |
| Ruby control messages | 57,407,875 | 57,253,488 | -0.2689% |
| Ruby control bytes | 459,263,000 | 458,027,904 | -0.2689% |

The feature achieves its communication objective, but the changed message
timing increases token retries enough to lose 0.0733% performance.  It should
therefore remain an optional communication/energy experiment, not the current
performance default.

### Commit datapath sensitivity

| Datapath | simTicks | Change vs 4/16 | Commit wait cycles | Token retries |
|---|---:|---:|---:|---:|
| 4 cycles, 16 B/cycle | 7,049,854,500 | baseline | 39,846 | 148 |
| 1 cycle, 64 B/cycle | **7,046,541,000** | **-0.0470%** | 20,824 | 43 |
| 0 cycles, 1024 B/cycle | 7,046,541,000 | -0.0470% | 20,824 | 43 |

The 64-byte path cuts measured commit wait by 47.7388%.  The idealized point is
identical because guest `m5_tm_commit` polling has reached its timing
granularity.  Wider hardware would not improve this model without replacing
polling with an event-driven commit wakeup.

Relative to the original delayed Basic TCC result of 7,061,801,500 ticks, the
combined eager+backoff+wide-datapath candidate reaches 7,046,541,000 ticks, an
overall improvement of 0.2161% (speedup 1.00217x).

Combining selective multicast with the wide datapath is not beneficial:
7,052,138,000 ticks, 156 aborts, and 545 recipients.  It preserves the large
communication reduction but is 0.0794% slower than the wide broadcast case.

## Low-conflict control

Water-Nsquared with 216 molecules, 1 timestep, and 16 cores was used as the
low-conflict control.  Both points use eager abort and the 256/2048/15 backoff
policy, complete 4,000 transactions, and produce the same XTT value of
9.21751.

| Metric | 4 cycles, 16 B/cycle | 1 cycle, 64 B/cycle | Change |
|---|---:|---:|---:|
| simTicks | 33,483,350,500 | 33,483,279,000 | **-0.000214%** |
| Commit wait cycles | 63,592 | 32,144 | **-49.4528%** |
| Token retries | 77 | 18 | -76.6234% |
| Successful commits | 4,000 | 4,000 | unchanged |
| Logical packet bytes | 343,040 | 343,040 | unchanged |
| XTT | 9.21751 | 9.21751 | unchanged |

The wide path is performance-neutral at low conflict (speedup 1.000002x),
while still halving commit wait.  This is the intended control outcome: it
does not regress the large workload, but its latency savings are too small a
fraction of total execution time to affect application performance.

## Reproduction paths

- Selective multicast runner:
  `util/tcc_experiments/run_water_selective_commit.sh`
- Datapath runner:
  `util/tcc_experiments/run_water_commit_datapath.sh`
- Microbenchmarks:
  `/home/bxcui/gem5/benchmarks/results/tcc_selective_commit_micro_20260821`
- High-conflict selective comparison:
  `/home/bxcui/gem5/benchmarks/results/water_selective_commit_n64_s3_20260821`
- Selective+wide combination:
  `/home/bxcui/gem5/benchmarks/results/water_selective_wide_n64_s3_20260821`
- Datapath sensitivity:
  `/home/bxcui/gem5/benchmarks/results/water_commit_datapath_n64_s3_20260821`
- Low-conflict wide confirmation:
  `/home/bxcui/gem5/benchmarks/results/water_commit_datapath_n216_s1_20260821`

## Conclusion and next priority

This stage produced two distinct outcomes:

- selective multicast is a successful communication reduction mechanism but
  not a Water performance optimization under the present event ordering;
- a one-cycle 64-byte commit datapath is the new performance candidate and
  expands the high-conflict Water gain from 0.1692% to 0.2161% relative to
  delayed Basic TCC.

The identical wide and ideal results show that commit polling is now the next
software/model bottleneck.  The next mechanism worth implementing is an
event-driven commit-ready wakeup, which suspends a waiting core until the token
and packet time are ready instead of repeatedly executing the guest polling
loop.
