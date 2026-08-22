# Commit-ready conflict deferral report

## Decision

The broad conflict-aware grace policy was narrowed to protect only an earlier
conflicting reader that has already reached the commit boundary and is waiting
without owning the global token.  This removes delays for readers that are
still computing or blocked in synchronization.

The refined mechanism is functionally correct and selective, but it does not
improve the current Water-Nsquared transaction layout.  Water 64/16 contained
no conflict victim that was already commit-ready, so enabled and disabled
runs were identical.  The feature remains optional and disabled by default.

## Implementation

`TCCSequencer::tmCommit` records the first commit-attempt tick.  Before taking
the token, it asks `RubySystem::tccShouldDeferCommit` whether another
sequencer satisfies all of these conditions:

- it has an active transaction and is already waiting in `tmCommit`;
- it does not already own the global commit token;
- its read set intersects the requester's write set;
- its first commit attempt precedes the requester's attempt.

Equal-tick attempts are ordered by context ID.  The `(attempt tick, context
ID)` order is total, so two conflicting waiters cannot both defer to each
other.  The existing 16-cycle bound still forces progress when the earlier
reader cannot finish.

The change does not alter speculative write buffering, read-version
validation, atomic publication, commit packets, or rollback/restart.

## Build

The final sources passed `git diff --check`, Python syntax checks, and a full
`build/X86_TCC/gem5.opt` build on gem5 25.1.0.1.

## Microbenchmark evidence

### Non-commit-ready conflict filter

`tcc_clone_conflict_v25` has a reader still executing its transaction body
when another core commits a conflicting write.  The enabled and disabled
configurations were exactly equal:

| Mode | simTicks | simInsts | Commits | Aborts | Deferred | Result |
|---|---:|---:|---:|---:|---:|---|
| disabled | 3,263,500 | 4,049 | 2 | 1 | 0 | PASS, final value 15 |
| commit-ready | 3,263,500 | 4,049 | 2 | 1 | 0 | PASS, final value 15 |

This is negative selection evidence: a conflicting reader that has not
reached commit is no longer delayed.

Result directory:

- `/home/bxcui/gem5/benchmarks/results/tcc_commit_ready_filter_micro_20260822`.

### Positive commit-ready conflict

The new `tcc_commit_ready_conflict_v25` test creates two ordered transactions.
The phase-1 transaction reads the shared line and reaches commit first, where
it waits behind the active phase-0 transaction.  The phase-0 transaction then
writes the same line and requests commit.  This deterministically presents an
earlier commit-ready conflicting reader to the policy.

| Mode | simTicks | Commits | Aborts | Deferred | Checks | Deferral cycles | Overrides | Result |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| disabled | 3,038,500 | 2 | 1 | 0 | 0 | 0 | 0 | PASS |
| commit-ready | 3,046,500 | 2 | 1 | 1 | 1 | 16 | 1 | PASS |

The enabled run is 0.2633% slower because this test deliberately makes the
earlier phase-1 reader unable to finish before phase 0.  The important result
is that the expected candidate is detected once, the bound releases phase 0,
and the reader rolls back, restarts, and observes the correct value 5.

Result directory:

- `/home/bxcui/gem5/benchmarks/results/tcc_commit_ready_positive_micro_20260822`.

## No-conflict multicore regression

`tcc_arbiter_pthread_v25` passed at 2, 4, 8, and 16 cores with the policy
enabled.  Every point recorded zero aborts, zero deferrals, and zero deferral
cycles.  Simulated ticks match the existing Basic results exactly.

| Cores | simTicks | Commits | Aborts | Deferred |
|---:|---:|---:|---:|---:|
| 2 | 169,684,000 | 64 | 0 | 0 |
| 4 | 185,080,000 | 128 | 0 | 0 |
| 8 | 220,244,000 | 256 | 0 | 0 |
| 16 | 307,371,000 | 512 | 0 | 0 |

Result directory:

- `/home/bxcui/gem5/benchmarks/results/tcc_commit_ready_arbiter_scaling_20260822`.

## Water 64 molecules, 3 timesteps, 16 cores

Both configurations used TimingSimpleCPU, independent TCC Ruby, eager
conflict abort, 256/2048 backoff with 15-cycle skew, and the 1-cycle/64-byte
commit datapath.

| Mode | simTicks | simInsts | Commits | Aborts | Retries | Wait cycles | Deferred | XTT |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| disabled | 7,046,541,000 | 17,458,214 | 2,560 | 129 | 43 | 20,824 | 0 | 10.0248 |
| commit-ready 16 | 7,046,541,000 | 17,458,214 | 2,560 | 129 | 43 | 20,824 | 0 | 10.0248 |

The exact equality shows that none of Water's observed conflicting readers had
already reached the commit boundary.  The prior broad policy's 0.0131% change
was therefore a scheduling phase effect caused by delaying still-executing
transactions, not a commit-arbitration improvement.

Result directory:

- `/home/bxcui/gem5/benchmarks/results/water_commit_ready_n64_s3_20260822`.

## Low-conflict experiment decision

Water 216/16 was not rerun for this refinement.  The broad policy previously
triggered only 23 deferrals and was already cycle-identical to its baseline;
the commit-ready policy is a strict subset and produced zero candidates in the
higher-conflict Water 64/16 case.  A new 216 run would therefore have little
diagnostic value.  This is an explicit experiment-scope decision, not a claim
that the refined 216 point was reproduced.

## Conclusion and next priority

The implementation now has a sounder arbitration rule: it is selective,
acyclic, bounded, and demonstrably active in the targeted state.  It removes
the broad policy's unnecessary delays, but current Water transactions do not
offer commit-ready victims to protect, so it provides no application
performance gain.

The next useful optimization should move earlier in the conflict lifecycle.
The minimum next experiment is to record the remaining instruction/time
distance from first conflicting read to commit for aborted Water transactions.
That distribution can support a progress-aware policy: delay a writer only
when the victim is empirically near its commit boundary, rather than relying
on a fixed grace window or the binary commit-waiting state.
