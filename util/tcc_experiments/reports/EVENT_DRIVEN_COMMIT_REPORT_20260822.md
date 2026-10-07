# gem5 v25 TCC event-driven commit report

## Objective

This stage tests whether guest-side `while (!m5_tm_commit())` polling can be
replaced by simulator events.  The mechanism is optional and disabled by
default through `--tcc-event-driven-commit`.

## Implementation

The implementation connects commit wait state across three layers:

- `TCCSequencer` records whether a transaction is waiting and whether it owns
  the global commit token.
- `RubySystem` notifies waiters when the token is released, an ordered phase
  is removed, or the modeled commit packet reaches its ready tick.
- `pseudo_inst` suspends the corresponding `TimingSimpleCPU` context.  A wake
  event can finish the transaction, discard its register checkpoint, place a
  successful return value in x86 RAX, and reactivate the context.

Conflict restart cancels an outstanding commit wait before restoring the
architectural checkpoint, preventing stale wake events from activating an
aborted path.  Statistics count suspends, wakeups, and transactions completed
by wake events.

Two policies were tested:

1. **all-wait event mode** suspends every transaction that encounters token or
   packet delay;
2. **hybrid event mode** suspends only transactions that do not yet own the
   commit token, while short packet waits retain the original guest polling.

The code evaluated for the August performance study implemented the hybrid
policy because all-wait mode paid one suspend/reactivate operation for every
transaction.  See the October correctness revision below for the current
behavior of the optional flag.

## Build and correctness

The modified C++, generated parameters, and Ruby objects build successfully
as `build/X86_TCC/gem5.opt` on gem5 25.1.0.1.

Correctness tests passed:

- `tm_smoke_v25`: buffered writes, explicit abort, and commit;
- `tcc_clone_conflict_v25`: RAW conflict, rollback, reread, and final value 15;
- `tcc_arbiter_pthread_v25`: 2/4/8/16-core independent transactions;
- default-disabled conflict run: zero event suspends and wakeups.

The legacy two-program ordered test completed both transactions with two
commits, zero aborts, one suspend, two wake notifications, and one event-side
commit.  Its phase-1 program nevertheless prints `FAIL: phase 1 committed
without waiting` because that test defines waiting as observing at least one
zero return from the guest polling loop.  A blocking event-driven commit wakes
with RAX already set to success, so the loop body intentionally does not run.
This legacy assertion is not counted as a passing event-mode test; the Ruby
statistics provide evidence that the ordered wait occurred.  A future
event-aware ordered test should check shared ordering state instead of polling
iterations.

## All-wait mode results

The 2/4/8/16-core arbiter matrix passed all eight polling/event points.  Event
completion reduced simulated instructions by 3.2% to 4.1% and reduced token
retries, but cycle changes were small and non-monotonic: +0.104% at 2 cores,
-0.081% at 4 cores, +0.116% at 8 cores, and 0% at 16 cores (positive means
faster).  This demonstrates reduced busy-wait activity, not a reliable
performance improvement.

On Water-Nsquared 64 molecules, 3 timesteps, and 16 cores:

| Mode | simTicks | simInsts | Aborts | Retries | Wait cycles |
|---|---:|---:|---:|---:|---:|
| Polling 4/16 | 7,049,854,500 | 17,465,563 | 115 | 148 | 39,846 |
| All-wait event 4/16 | 7,051,944,500 | 17,450,617 | 134 | 64 | 24,418 |
| All-wait event 1/64 | 7,051,755,500 | 17,450,644 | 114 | 12 | 7,412 |

All points completed 2,560 transactions and produced XTT 10.0248.  Despite a
38.7% wait reduction in the 4/16 case, it was 0.0296% slower because every
transaction paid context suspend/reactivation overhead and event timing
changed the conflict schedule.

## Hybrid mode results

In the arbiter matrix, hybrid mode produced the same simTicks as polling at 2
and 4 cores, then was 0.117% slower at 8 cores and 0.043% slower at 16 cores.
It still reduced simulated instructions and token retries, but did not improve
application completion time.

The Water 64/16/3 hybrid results were:

| Mode | simTicks | simInsts | Aborts | Retries | Suspends | Wait cycles |
|---|---:|---:|---:|---:|---:|---:|
| Hybrid 4/16 | 7,056,189,000 | 17,464,885 | 95 | 124 | 120 | 38,843 |
| Hybrid 1/64 | 7,049,362,000 | 17,457,825 | 153 | 42 | 42 | 20,458 |

Both points produced XTT 10.0248 and completed 2,560 transactions.  Hybrid
4/16 was 0.0899% slower than polling 4/16.  Hybrid 1/64 was 0.0070% faster
than polling 4/16, but 0.0400% slower than the polling 1/64 result of
7,046,541,000 ticks.  Event suspension therefore does not expand the gain of
the current best wide-datapath configuration.

The low-conflict control used Water 216 molecules, 1 timestep, 16 cores, and
the 1/64 datapath.  Hybrid event mode passed with XTT 9.21751, 4,000 commits,
29 aborts, 19 suspends, and 19 event-completed transactions.  It produced
33,483,279,000 ticks, exactly equal to the polling-wide control.  Instructions
fell from 111,041,776 to 111,041,665 and wait cycles fell from 32,144 to
31,981, but neither change affected application completion time.  This
confirms no low-conflict regression and no measurable performance benefit.

## Reproduction paths

- Runner: `util/tcc_experiments/run_water_event_commit.sh`
- All-wait micro results:
  `/home/bxcui/gem5/benchmarks/results/tcc_event_commit_scaling_20260821`
- Hybrid micro results:
  `/home/bxcui/gem5/benchmarks/results/tcc_event_commit_hybrid_scaling_20260822`
- All-wait Water results:
  `/home/bxcui/gem5/benchmarks/results/water_event_commit_n64_s3_20260821`
- Hybrid Water results:
  `/home/bxcui/gem5/benchmarks/results/water_event_commit_hybrid_n64_s3_20260822`
- Hybrid low-conflict result:
  `/home/bxcui/gem5/benchmarks/results/water_event_commit_hybrid_n216_s1_20260822`

## October correctness revision

A later `OwnCommit` state audit found that hybrid mode is not a complete model
of the architectural TCOMMIT boundary.  Once a core owns the token, hybrid mode
returns zero to the guest between collect, publish, and release.  A code/data
aliasing test could therefore issue a request to its own publishing line,
enter `II` or `IL`, and deadlock while the Directory waited for release.

The optional `--tcc-event-driven-commit` mode now keeps the context suspended
through every commit phase.  Phase acknowledgements wake an internal event that
advances the state machine; guest execution resumes only after release finishes
and RAX contains success.  The new `tcc_blocking_commit_boundary.c` regression
fails immediately if its polling-loop body executes.  Three repeats completed
with one suspend, four wakeups, one event-side commit, and no transient
`OwnCommit`.  TM smoke, RAW rollback, and a 128-commit randomized trace also
passed.  Polling remains the default solely to preserve historical experiment
reproduction; strict semantic validation must enable the event-driven option.

## Conclusion

Event-driven completion is functionally correct and demonstrably reduces
busy-wait instructions, commit-token retries, and measured commit wait.  It is
not yet a robust performance optimization because `TimingSimpleCPU` context
suspend/reactivation and changed interleavings offset those savings.  The
feature must remain optional and disabled by default.

The direct completion path currently writes the successful result to the x86
RAX register and is therefore specific to the project's X86_TCC target.  A
portable implementation would need an ISA-neutral deferred pseudo-instruction
return interface.

The current best performance candidate therefore remains eager conflict abort
+ conflict-aware backoff + the 1-cycle/64-byte commit datapath.  Further work
should target conflict scheduling or token handoff directly, rather than
adding another layer of CPU context suspension.
