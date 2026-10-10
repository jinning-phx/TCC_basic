# TCC per-transaction phase/blocker tracking and Genome bounded retry priority

Date: 2026-10-10
Branch: `tcc-v25-migration`

## 1. Scope

This change adds measured transaction phases and blocker attribution to the
Ruby/TCC execution path, then uses those measurements to implement and test an
opt-in bounded retry-priority policy for STAMP Genome.  All new policy controls
default to disabled, so existing TCC configurations retain their behavior.

## 2. New timing and blocker evidence

Each `TCCSequencer` now records:

- execution: `TSTART` to the first `TCOMMIT` attempt or abort;
- token arbitration: first token request to grant/cancel;
- commit-packet serialization;
- collect, publish, and release acknowledgement phases;
- total and maximum lifetime of aborted transaction attempts;
- the core and transaction serial responsible for the longest token-blocking
  interval;
- the protected retry core and transaction responsible for the longest
  retry-priority interval.

The timing groups expose totals, maxima, transaction/sample counts, and
histograms.  `TCC_BLOCKER` debug records provide the dynamic relation:

```text
waiter core/transaction -> stage -> blocker core/transaction
```

`extract_tcc_layered_stats.py` aggregates the per-core statistics and preserves
the owner fields from the same sequencer that reported the maximum interval.

## 3. Bounded retry-priority rule

The new `--tcc-retry-priority-exclusive` mode is valid only together with
`--tcc-retry-priority-deferral`.  An active retry becomes protected after the
configured number of consecutive conflict aborts.  While it has not passed its
previous conflict progress point plus the configured instruction margin,
remote writers with lower priority defer their commit attempt.

Priority is deterministic:

1. more consecutive conflict aborts;
2. earlier begin tick;
3. lower core ID.

The configured `--tcc-retry-priority-max-cycles` is a cumulative budget for
one competing transaction.  All separate deferral intervals and blocker
changes consume the same budget.  A deadline event wakes an event-driven
commit exactly when the remaining budget expires.  After exhaustion, that
transaction no longer defers for retry priority.  This bounds added
retry-priority interference, but does **not** by itself prove a finite
end-to-end transaction WCL when the number of abort/retry attempts is unbounded.

## 4. Verification

Build:

```text
env PYTHON_CONFIG=/home/bxcui/miniconda3/bin/python3-config \
  scons --ignore-style build/X86_TCC/gem5.opt -j8
```

Results:

- C++ build: PASS;
- Python verification unit tests: 26/26 PASS;
- finite Basic model: 52 states, 70 transitions, PASS;
- phase model: Basic/FIFO/Timestamp PASS;
- randomized two-core linearization, policy disabled: PASS;
- randomized two-core linearization, policy enabled with a 256-cycle budget:
  PASS; observed maximum retry-priority interval = 256 cycles;
- new phase statistics are present and `TCC_BLOCKER` records identify actual
  blocking core/transaction pairs.

## 5. Genome experiment

Reproduction command:

```text
RESULT_ROOT=$PWD/results/tcc_genome_retry_priority_repro_final_20261010 \
RUN_TIMEOUT=180s \
bash util/tcc_experiments/run_stamp_genome_retry_priority.sh
```

Common configuration: gem5 25.1.0.1, Ruby/TCC, TimingSimpleCPU, 2 cores,
strict commit boundary, Genome `-g32 -s8 -n32 -t2`, and a 2,000,000,000-tick
diagnostic ceiling.

| Case | Backoff base/max/skew | Retry priority | Completed | simTicks | Commits | Conflict aborts | Max commit wait | Max priority interval |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| small_basic | 8/512/7 | off | no | 2,000,000,000 | 221 | 2 | 318 | 0 |
| strong_backoff | 64/65536/127 | off | yes | 881,640,500 | 233 | 4 | 314 | 0 |
| bounded_retry | 8/512/7 | min aborts 1, budget 65536, margin 64 | yes | 885,765,000 | 233 | 3 | 8,947 | 8,947 |

All completed Genome runs printed `Sequence matches gene: yes`.  The small
backoff case did not complete by the diagnostic ceiling and had independently
timed out after 600 host seconds without the ceiling.  Bounded retry priority
therefore changes the failing trajectory and restores completion while keeping
the original small backoff settings.  It is 0.47% slower in simulated ticks
than the successful strong-backoff reference and reduces observed conflict
aborts from four to three.  Its maximum commit wait increases because the
policy deliberately grants a bounded exclusive progress window.

## 6. Interpretation and limitation

The result supports the narrow claim that a first-abort-triggered, bounded
exclusive retry window prevents the observed Genome non-completion for this
input and two-core configuration.  It does not establish universal starvation
freedom, a finite whole-transaction WCL, or a performance win over every viable
backoff configuration.  The next experiment should sweep the priority budget
and progress margin on Genome 2/4/8/16 cores and use the new blocker fields to
separate token, serialization, collect, publish, release, and retry-protection
costs.
