# TCC strict-FIFO preparation admission report (2026-10-18)

## 1. Problem closed by this change

The strict-FIFO arbiter previously admitted a transaction only after
`prepareCommitData()` had produced a complete private commit snapshot.  A
transaction blocked by the current commit owner was therefore outside the
fair queue.  Event-driven wakeup removed polling, but it did not prove
starvation freedom for this pre-admission interval.

This change moves strict-FIFO registration to the first eligible
`tmCommit()` attempt, before commit-data preparation.  The queue head alone is
allowed to prepare when the commit path is idle and the registered one-cycle
sampling interval has elapsed.  Consequently:

1. owner-busy waiting is ordered by the same FIFO as token service;
2. same-cycle arrivals still use `(enqueueTick, contextId)` as the deterministic
   tie-break;
3. only one head can prepare against an idle commit path;
4. a stale private snapshot is rebuilt without losing the request's FIFO
   position;
5. an architectural abort still removes the request through
   `tccCancelCommit()`.

The change is deliberately limited to `tcc_fair_commit_arbiter`.  Basic,
Adaptive, and Timestamp arbitration retain their original policies.

## 2. Code path

### Global arbiter

- `RubySystem::tccRegisterCommitRequest()` performs registered FIFO admission,
  sorted same-cycle insertion, queue statistics, and the cycle `t+1` wakeup.
- `RubySystem::tccCommitMayPrepare()` permits preparation only when the
  requester owns the path or is the eligible FIFO head while the path is idle.
- `RubySystem::tccAcquireCommit()` reuses the registration method, preserving
  the overflow-serialization path and the existing grant checks.

### Per-core sequencer

`TCCSequencer::tmCommit()` now follows this strict-FIFO path:

```text
COMMIT_START
  -> register FIFO request
  -> wait until eligible FIFO head
  -> prepare complete private commit snapshot
  -> acquire token
  -> collect / publish / release
  -> COMMIT_END
```

`TCCSequencer::prepareCommitData()` retains the FIFO request when a prepared
partial-line snapshot becomes stale before grant.  This is safe because no
commit data has escaped; the transaction rebuilds the snapshot at the same
queue position.  A real abort still clears both local and global state.

## 3. Build validation

The following binaries were rebuilt from the modified source:

```text
scons build/X86_TCC/gem5.opt -j8
scons build/X86_TCC_OPT/gem5.opt -j8
scons build/X86_TCC_ADAPT/gem5.opt -j8
```

`git diff --check` also passed.

## 4. Deterministic snapshot/reprepare test

Program: `tests/tm/tcc_pretoken_partial_reprepare_v25`

Configuration: two TimingSimpleCPU cores, strict commit boundary, strict FIFO,
and the verification-only 5000-cycle pre-token gate.

Observed order:

| Tick | Event |
| ---: | --- |
| 282000 | `COMMIT_START`, context 0 |
| 282000 | FIFO enqueue, ready tick 282500 |
| 282500 | first `PREP_READY` |
| 282500 | verification pause starts |
| 2782500 | pause releases |
| 2782500 | second `PREP_READY` after version mismatch |
| 2782500 | FIFO grant |
| 2787000 | commit collect starts |

Oracle:

| Item | Result |
| --- | ---: |
| program exit | PASS / 0 |
| commits | 1 |
| aborts | 0 |
| snapshot reprepares | 1 |
| FIFO enqueues / grants / cancellations | 1 / 1 / 0 |
| FIFO enqueue-to-grant wait | 5001 cycles |

This reverses the old unsafe admission order: FIFO registration is now
visible before `PREP_READY`.  The ordinary same-line write still forces one
reprepare, and both final words remain correct.

## 5. Four-core sustained contention

Program: `tests/tm/tcc_arbiter_pthread_v25`

- 4 cores and 4 pthreads;
- 32 transactions per thread, 128 total;
- 32 private cache lines written per transaction;
- strict FIFO plus the existing token-hold and FIFO service-bound checks.

Result:

| Metric | Value |
| --- | ---: |
| exit / output oracle | 0 / PASS |
| commits / aborts | 128 / 0 |
| FIFO enqueues / grants / cancellations | 128 / 128 / 0 |
| maximum requests ahead | 3 |
| maximum enqueue-to-grant wait | 1130 cycles |
| maximum release-to-next-grant gap | 9 cycles |
| token-hold bound violations | 0 |
| release-to-grant bound violations | 0 |
| ready-service WCL violations | 0 |

The maximum-ahead value of three reaches the expected `N-1` case for four
contexts.  Every admitted request was granted exactly once.

## 6. Regression tests

| Build | Test | Commits | Aborts | FIFO enqueue / grant | Result |
| --- | --- | ---: | ---: | ---: | :---: |
| Basic | blocking commit boundary | 1 | 0 | 0 / 0 | PASS |
| Basic | empty commit | 2 | 0 | 0 / 0 | PASS |
| FIFO | blocking commit boundary | 1 | 0 | 1 / 1 | PASS |
| FIFO | empty commit | 2 | 0 | 2 / 2 | PASS |
| Adaptive | empty commit | 2 | 0 | 0 / 0 | PASS |

These results also confirm that the Basic and Adaptive policies are not
accidentally routed through the new strict-FIFO admission rule.

## 7. Timing claim and remaining boundary at this commit

This change proves a stronger scheduling property, not yet a complete
end-to-end real-time theorem:

- **proved by code and tests:** once a strict-FIFO commit request is eligible
  and registered, owner-busy waiting and preparation order are starvation
  free, with at most `N-1` contexts ahead under the one-request-per-context
  invariant;
- **still checked by the existing formula:** the current
  `WCL_ready <= (N-1)(H+P)+H` machinery measures the ready-to-finish service
  segment and must continue to be labelled `WCL_ready`;
- **not yet a static end-to-end bound:** commit-line source retries, snapshot
  races, and repeated external writes can extend preparation unless their
  interference is bounded or excluded.

For an end-to-end bound, introduce an explicit preparation assumption `A`
and check it separately.  A conservative form is:

```text
WCL_commit <= (N - 1) * (H + G) + A + H
```

where `H` bounds one token hold, `G` bounds a backlogged release-to-next-grant
gap (including the next head's preparation in the current implementation),
and `A` covers registered request sampling plus the no-predecessor head's own
preparation.  Therefore there is no additional standalone one-cycle term.
This was the remaining task at this commit; the later end-to-end report adds
the checker, explicit exclusions, positive runs, and a negative control.  It
still does not establish an unconditional WCL outside the stated assumptions.
