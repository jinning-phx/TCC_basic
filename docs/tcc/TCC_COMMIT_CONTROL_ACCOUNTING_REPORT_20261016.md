# TCC commit control-path accounting report (2026-10-16)

## 1. Goal

The previous FIFO static-bound experiment passed with a configured control
allowance of 256 cycles, but two Genome/16-core commits still contained 36
and 40 cycles that were not assigned to a named commit phase.  This stage
turns that residual into an auditable decomposition before attempting to
tighten the time bound.

For every successful, non-overflow commit checked by the static-bound logic,
the implementation now enforces the accounting identity

```text
token_hold = packet + collect + publish + release + control
control = attributed_control_gaps + unattributed_control
```

The target is `unattributed_control == 0`, not merely a larger empirical
constant.

## 2. Root cause

The commit packet serialization timer completed when the packet first became
ready.  If `buildCommitLine()` subsequently had to wait for a readable Ruby
baseline line, the next `tmCommit()` entry restarted and immediately finished
the packet timer because `m_commit_data_sent` was still false.  The second
zero-cycle sample overwrote the real packet cost.  Consequently, a real
36/40-cycle packet cost appeared as unexplained control time.

This was an accounting-state defect, not an extra 36/40-cycle arbiter delay.

## 3. Implementation

Files changed:

- `src/mem/ruby/system/TCCSequencer.hh`
- `src/mem/ruby/system/TCCSequencer.cc`
- `tests/tm/Makefile`
- `tests/tm/tcc_empty_commit.c`

### 3.1 Packet phase latch

`m_commit_packet_ready` now records that packet serialization has completed,
so data-source retries cannot restart or overwrite that phase.  The associated
`m_commit_packet_bytes` value is frozen and checked on every commit re-entry.
Changing the write-set size after packet readiness is therefore a fatal
invariant violation rather than silent accounting corruption.

### 3.2 Explicit control gaps

Four event-to-action gaps are tracked:

1. data-source retry to the next collect attempt;
2. final collect acknowledgement to publish issue;
3. final publish acknowledgement to release issue;
4. final release acknowledgement to commit completion.

Starting overlapping gaps, finishing the wrong gap, or finishing a gap that
was never started is fatal.  Empty-write commits intentionally skip phases
that have no message or acknowledgement.

The raw transition statistics include all transaction attempts, including
attempts that later abort.  The checked accounting totals include only
successful, non-overflow token holds.  These two populations must not be
compared as if they were identical.

### 3.3 Regression coverage

`tcc_empty_commit.c` performs an empty transaction followed by a one-line
write transaction.  It checks that the empty path does not try to close
nonexistent ACK gaps and that packet state does not leak into the following
transaction.

## 4. Build and tests

### 4.1 Build

```sh
scons build/X86_TCC_OPT/gem5.opt -j8
```

Result: PASS; `build/X86_TCC_OPT/gem5.opt` linked successfully.

### 4.2 Blocking commit boundary microbenchmark

Configuration: one `TimingSimpleCPU`, Ruby `X86_TCC_OPT`, strict commit
boundary, FIFO and token-hold bound checks enabled.

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/tcc_control_gaps_smoke_r3_20261016
```

Result:

```text
PASS: TCOMMIT blocked until collect/publish/release completed
control_accounting_checks = 1
unattributed_control_cycles = 0
token_hold_bound_violations = 0
fifo_wcl_bound_violations = 0
```

### 4.3 Empty then nonempty commit microbenchmark

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/tcc_empty_commit_20261016
```

Result:

```text
PASS: empty and following nonempty commits completed correctly
commits = 2
commit packets = 2
commit lines = 1
control_accounting_checks = 2
unattributed_control_cycles = 0
token_hold_bound_violations = 0
```

### 4.4 STAMP Genome, 16 cores

Workload:

```text
genome -g64 -s8 -n64 -t16
```

Configuration: 16 `TimingSimpleCPU` cores, Ruby `X86_TCC_OPT`, FIFO arbiter,
strict commit boundary, conflict backoff 8..512 cycles with core skew 7,
token-hold and FIFO-WCL checks enabled.  The configured control allowance is
256 cycles.

Result directory:

```text
/home/bxcui/gem5/benchmarks/results/stamp_genome_control_trace_p16_r3_20261016
```

Aggregate result:

| Item | Result |
|---|---:|
| Process exit | 0 |
| Successful commits | 392 |
| Aborts | 97 |
| Data-source retry events | 234 |
| Control-accounting checks | 392 |
| Attributed control cycles | 234 |
| Unattributed control cycles | **0** |
| Token-hold bound violations | 0 |
| Per-phase bound violations | 0 |
| FIFO-WCL bound violations | 0 |
| Maximum checked token hold | 612 cycles |
| Configured token-hold bound | 4932 cycles |
| Maximum packet phase | 67 cycles |
| Maximum collect phase | 431 cycles |
| Maximum publish phase | 249 cycles |
| Maximum release phase | 76 cycles |
| Maximum control phase | 158 cycles |

The two transactions that exposed the original problem now decompose exactly:

```text
core 9, tx 5:
612 = 40 packet + 282 collect + 85 publish + 47 release + 158 control
158 control = 158 attributed + 0 unattributed

core 13, tx 21:
296 = 36 packet + 78 collect + 77 publish + 29 release + 76 control
76 control = 76 attributed + 0 unattributed
```

## 5. What this result proves

- The previously unexplained Genome cycles were identified and repaired.
- Every successful Genome commit in this run has a complete phase
  decomposition.
- Empty and nonempty write-set paths obey the stricter control-gap state
  machine.
- The configured empirical token-hold and FIFO-WCL checks pass for this run.

## 6. What this result does not yet prove

- Data-source availability is not yet statically bounded.  The observed
  maximum is 158 one-cycle retries, but another workload could retry longer.
- The 4932-cycle token-hold bound is therefore still conditional on the
  configured 256-cycle control allowance; it is not yet a hardware proof.
- The measured control gap includes gem5 pseudo-instruction/CPU wakeup timing.
  It must not be presented as a pure RTL state-transition delay.
- This run is evidence for one STAMP input and one arbitration policy, not an
  exhaustive proof over every workload and interleaving.

## 7. Next priority

Remove the unbounded baseline-line retry from the token-hold interval.  The
preferred design is to prepare and freeze every full commit line before token
acquisition; if a baseline line is unavailable, the transaction waits without
owning the global commit resource.  Once all lines are ready, packet, collect,
publish, and release proceed with only bounded message/ACK phases.

The follow-up implementation should also reject transactional data accesses
after `m_commit_waiting` becomes true, making write-set freeze an enforced
architectural invariant rather than only an assumption of strict-boundary
experiments.
