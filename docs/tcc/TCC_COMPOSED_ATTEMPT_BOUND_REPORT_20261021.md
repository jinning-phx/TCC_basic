# TCC composed ordinary-attempt bound report

Date: 2026-10-21

## Objective

This stage closes the accounting gap between the reversible transaction
intervals and the protected commit service.  Instead of accepting one opaque,
manually chosen ordinary-attempt bound, the model can now derive it from three
independently identified phases:

```text
A_bound = E_bound + Q_bound + H_bound
```

where:

- `E_bound` is the enforced TSTART-to-first-TCOMMIT execution deadline;
- `Q_bound` is the enforced first-TCOMMIT-to-token-grant deadline;
- `H_bound` is the checked token-grant-to-terminal protected-service bound.

The existing logical-response relation then becomes:

```text
L_logical_bound = R * (E_bound + Q_bound + H_bound + G_bound) + F_bound
```

`R` is the configured maximum number of ordinary retry aborts, `G_bound` is
the abort-to-restart gap bound, and `F_bound` is the separately checked final
serialized-recovery bound.

## Protected-service composition

The post-token component reuses the existing static token-hold budget:

```text
packet_bytes = write_set_capacity * (cache_line_bytes + address_bytes)
H_packet = ceil(packet_bytes / commit_packet_bytes_per_cycle)
H_collect = write_set_capacity * collect_cycles_per_line
H_install = write_set_capacity * install_cycles_per_line
H_l1 = write_set_capacity * core_count * l1_ack_cycles_per_message
H_publish = max(H_install, H_l1)
H_release = write_set_capacity * release_cycles_per_line
H_bound = H_packet + H_collect + H_publish + H_release + H_control
```

The maximum is used for install versus L1 publication because those branches
are issued in parallel in the modeled commit path.  Packet serialization,
collection, publication, release, and fixed control are sequential parts of
the protected interval.

## Implementation

- `src/mem/ruby/system/Sequencer.py` exposes
  `tcc_compose_logical_attempt_bound`.
- `configs/ruby/TCC.py` exposes
  `--tcc-compose-logical-attempt-bound` and wires it to every TCC sequencer.
- `TCCSequencer::logicalAttemptBoundCycles()` computes `E + Q + H` with
  checked 64-bit addition.
- `TCCSequencer::refreshLogicalResponseBounds()` exports the composed attempt,
  post-token, retry-gap, and complete logical-response bounds after all Ruby
  sequencers are registered, so the core-count-dependent `H_l1` term is exact
  for the configured system.
- Both ordinary-abort and ordinary-commit checks now consume the derived
  attempt bound when composition is enabled.
- `recordLogicalAttemptPhases()` checks every eligible committed ordinary
  attempt's token-grant-to-terminal measurement directly against `H_bound`.
- Capacity-overflow serialized transactions are explicitly excluded because
  their write sets exceed the finite capacity assumed by this formula.
- `TCC_ATTEMPT_BOUND` debug records expose every component used in the
  composition.

Configuration fails rather than silently weakening the claim if composition
is requested without execution-deadline enforcement, pre-token-deadline
enforcement, or token-hold checking.  A manually supplied complete attempt
bound and the composed mode are mutually exclusive.

## Irreversibility rule

No new post-token abort path was added.  Before token grant, transaction writes
remain private, so the execution and pre-token watchdogs may abort and restore
the checkpoint.  After token grant, commit data may begin becoming externally
visible; therefore a service-bound miss is recorded as a violation, while the
commit runs to completion.  Correctness is not traded for a timing claim.

## Focused experiment

Reproduction command:

```sh
util/tcc_experiments/run_tcc_composed_attempt_bound.sh
```

The matrix is **3/3 PASS**:

| Case | Purpose | Result |
|---|---|---|
| `positive` | normal composed bound | two commits, zero aborts; two attempt checks and two post-token checks; zero violations |
| `posttoken_negative` | prove the protected-service checker is live | one correct RMW commit, zero aborts; deliberately impossible 12-cycle `H_bound` versus 104 observed cycles; exactly one post-token and token-hold violation |
| `configuration_negative` | prevent ambiguous experiments | combining a direct attempt bound with composition terminates configuration with the expected fatal error |

### Positive bound values

The positive case uses a 128-line write-set capacity and one core:

| Component | Cycles |
|---|---:|
| packet serialization | 580 |
| collect | 1024 |
| directory install | 1152 |
| L1 publication | 128 |
| parallel publish (`max`) | 1152 |
| release | 1024 |
| control margin | 128 |
| **`H_bound`** | **3908** |

With `E_bound = 1,000,000,000` and `Q_bound = 1,000,000,000`, the exported
ordinary-attempt bound is exactly `2,000,003,908` cycles.  The maximum observed
ordinary attempt is 118 cycles and its maximum post-token component is 104
cycles.  Both exact phase identities and all configured bounds report zero
violations.

With `R = 1`, `G_bound = 1,000,000,000`, and
`F_bound = 4,000,000,000`, the exported outer response bound is exactly
`7,000,003,908` cycles, matching the formula above.

## Regression evidence

- static token-bound experiment: 4/8/16-core FIFO runs complete correctly;
- pre-token terminal deadline: **3/3 PASS**;
- ordinary-attempt phase accounting and logical response: **6/6 PASS**;
- execution deadline: **5/5 PASS**;
- retry-gap deadline: **3/3 PASS**;
- serialized-recovery timing: **3/3 PASS**.

The implementation builds in `X86_TCC_OPT`; `X86_TCC` and
`X86_TCC_ADAPT` are also rebuilt before the change is committed.

## What this proves and what it does not

The implementation now proves, for every measured eligible attempt, that the
software-visible attempt accounting is exact and that its three measured
phases are checked against the same three finite configured terms used by the
outer logical-response calculation.  The negative control proves that a
post-token miss is observable and is not incorrectly converted into rollback.

This is still a **conditional timing contract**, not a mathematical proof that
an arbitrary Ruby/network configuration must satisfy `H_bound`.  The current
post-token mechanism checks assumed finite packet, controller, acknowledgement,
and control service budgets.  A universal hardware WCL claim additionally
requires those service assumptions to be guaranteed by the modeled network
and controller schedulers under a documented closed-world traffic model.

## Next minimum task

Make the post-token assumptions executable service guarantees.  The smallest
useful step is to add per-phase deadline/owner tracking for collect, publish,
and release, then either reserve the required Ruby/network service for the
token owner or fail the timing configuration before simulation when the
selected topology cannot provide it.  Because publication is irreversible,
the response to a runtime miss must remain diagnostic or fail-stop rather than
transaction rollback.
