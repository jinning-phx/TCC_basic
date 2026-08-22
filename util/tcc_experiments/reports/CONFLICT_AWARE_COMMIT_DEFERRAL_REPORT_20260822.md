# Conflict-aware commit deferral report

> Historical note: this report characterizes the broad active-reader grace
> prototype committed as `bbe8fd7`.  The current implementation narrows the
> policy to earlier commit-ready readers.  See
> `COMMIT_READY_CONFLICT_DEFERRAL_REPORT_20260822.md` for the superseding code
> and results.

## Objective and decision

This stage tested whether a bounded grace period before a conflicting TCC
commit can reduce useful-work loss on Water-Nsquared.  The mechanism is
optional and disabled by default.  When enabled, its tested default bound is
16 cycles.

The result is a valid but small sensitivity result, not a headline
optimization: 12/16-cycle grace improved the 64-molecule, 16-core point by
0.013086%, while longer windows increased both aborts and simulated time.  The
216-molecule low-conflict point was cycle-identical to its existing baseline.
The mechanism should remain experimental and must not replace the current
eager-abort plus conflict-backoff default recommendation.

## Implementation

Before a transaction acquires the global commit token, `TCCSequencer::tmCommit`
asks `RubySystem::tccShouldDeferCommit` whether the committing write set
intersects the read set of another active, non-doomed transaction.  If so, the
writer gives the reader a bounded grace period.  It proceeds as soon as the
conflict disappears or the configured bound expires.

Safety and progress rules are:

- the check runs only before the requester owns the commit token;
- speculative writes remain private and the normal version validation,
  atomic publish, commit packet, and rollback paths are unchanged;
- a reader already marked doomed is not protected;
- the bound is non-zero whenever the mechanism is enabled;
- expiration forces progress and is counted as an override.

Configuration:

- `--tcc-conflict-aware-commit-deferral` enables the mechanism;
- `--tcc-conflict-aware-commit-max-cycles=N` sets the bound;
- the feature is disabled by default and the enabled CLI default is 16 cycles.

Statistics:

- `m_tcc_conflict_commit_deferral_checks`;
- `m_tcc_conflict_commit_deferred_transactions`;
- `m_tcc_conflict_commit_deferral_cycles`;
- `m_tcc_conflict_commit_deferral_overrides`.

## Strategy audit

The first code hypothesis protected only an older transaction whose read set
would be invalidated.  On Water 64/16, 64-, 256-, and 512-cycle trials all
produced zero deferrals and exactly the baseline 7,046,541,000 ticks.  This
proved that the observed Water conflicts were not in the assumed age
direction.  That hypothesis was discarded before the final code.

The final policy protects any active non-doomed conflicting reader for a short,
bounded interval.  This directly covers the observed conflict direction while
retaining forced progress.

## Build and correctness

`build/X86_TCC/gem5.opt` built successfully with gem5 25.1.0.1.

The two-core `tcc_clone_conflict_v25` test passed with the 64-cycle grace:

- final output: shared value reread as 5 and committed as 15;
- 2 committed transactions and 1 conflict abort;
- 1 deferred transaction, 64 grace cycles, and 1 bound override;
- 3,295,500 ticks versus 3,263,500 for the disabled control (+0.980542%).

The microbenchmark intentionally contains a dependency that prevents the
reader from finishing before the writer proceeds.  It therefore verifies
triggering, bounded progress, rollback, and final-state correctness, while also
showing why a long unconditional grace period is unsafe for performance.

After selecting the enabled default, a final regression enabled the mechanism
without passing an explicit bound.  `config.ini` recorded 16 cycles, the test
again passed with final value 15, and it completed in 3,271,500 ticks
(+0.245133% versus the disabled microbenchmark).  This confirms that the final
binary and CLI default agree.

Result directories:

- `/home/bxcui/gem5/benchmarks/results/tcc_oldest_commit_micro_20260822`;
- `/home/bxcui/gem5/benchmarks/results/tcc_reader_grace_micro_20260822`.
- `/home/bxcui/gem5/benchmarks/results/tcc_reader_grace_default_bound_20260822`.

## Water 64 molecules, 3 timesteps, 16 cores

All points used TimingSimpleCPU, independent TCC Ruby, eager conflict abort,
backoff 256/2048 with 15-cycle core skew, and a 1-cycle/64-byte commit
datapath.  All points passed, committed 2,560 transactions, and produced XTT
10.0248.

Speed change uses:

`speed change = (base_simTicks / candidate_simTicks - 1) * 100%`

| Bound | simTicks | Speed change | Aborts | Retries | Commit wait cycles | Deferred txns | Grace cycles | Overrides |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| disabled | 7,046,541,000 | 0% | 129 | 43 | 20,824 | 0 | 0 | 0 |
| 4 | 7,048,403,000 | -0.026417% | 147 | 45 | 21,576 | 92 | 736 | 92 |
| 8 | 7,048,403,000 | -0.026417% | 147 | 45 | 21,576 | 92 | 736 | 92 |
| 12 | 7,045,619,000 | +0.013086% | 133 | 42 | 22,080 | 79 | 1,264 | 79 |
| 16 | 7,045,619,000 | +0.013086% | 133 | 42 | 22,080 | 79 | 1,264 | 79 |
| 24 | 7,048,403,000 | -0.026417% | 221 | 36 | 23,120 | 98 | 2,352 | 98 |
| 32 | 7,051,944,500 | -0.076624% | 198 | 56 | 24,136 | 100 | 3,200 | 100 |
| 64 | 7,053,405,000 | -0.097315% | 226 | 42 | 27,288 | 101 | 6,464 | 101 |
| 256 | 7,059,924,000 | -0.189563% | 283 | 39 | 65,500 | 266 | 44,602 | 88 |

The 12- and 16-cycle points are identical because the guest commit retry
interval maps both bounds to the same effective decision boundary.  The best
point is 0.229682% faster than the earlier delayed Basic result of
7,061,801,500 ticks, but only 0.013086% of that total comes from this stage;
the preceding eager-abort, backoff, and commit-datapath changes provide nearly
all of the gain.

Result directories:

- `/home/bxcui/gem5/benchmarks/results/water_reader_grace_n64_s3_20260822`;
- `/home/bxcui/gem5/benchmarks/results/water_reader_grace_fine_n64_s3_20260822`.

## Water 216 molecules, 1 timestep, 16 cores

The 12-cycle candidate passed with XTT 9.21751 and 4,000 committed
transactions.  It produced 33,483,279,000 ticks, exactly matching the existing
1-cycle/64-byte low-conflict baseline.  It recorded 36 aborts, 23 deferred
transactions, 368 grace cycles, and 23 overrides.  The existing baseline had
29 aborts, so the policy did not improve conflict behavior, but the additional
events were too small to change total completion time.

Result directory:

- `/home/bxcui/gem5/benchmarks/results/water_reader_grace_n216_s1_20260822`.

## Conclusion and next priority

The experiment rejects long conflict-aware commit deferral: longer grace
periods increase overlap, aborts, and completion time.  A 12/16-cycle window
is functionally safe and produces a deterministic but negligible high-conflict
gain with no low-conflict cycle penalty.  It is useful as an experimental
control and evidence about conflict timing, not yet as the main optimization.

The next optimization should use more selective information than “an active
reader exists.”  The minimum useful follow-up is to classify conflicting
readers by distance to commit (already commit-waiting versus still executing)
and grant grace only to commit-ready readers.  That targets transactions that
can actually finish inside the window and avoids delaying a writer for a
reader blocked on synchronization or long computation.
