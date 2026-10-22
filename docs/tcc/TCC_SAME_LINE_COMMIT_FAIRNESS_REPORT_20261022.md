# TCC same-line commit fairness report (2026-10-22)

## 1. Exposed gap

`tcc_phase_collision_v25` continuously issues ordinary compatibility writes
to the same lines that a phased TCC commit is collecting.  With the protected
SimpleMemory profile the test failed to terminate within 120 seconds.

The first drain implementation bounded one active `W` residency to at most two
memory acknowledgements, but it did not reserve the line after the drain.  The
directory returned from `W` to `I`, woke both inputs, and the generated Ruby
wakeup code examined the ordinary request port before the commit port.  An
ordinary write could therefore recreate `W` before the stalled commit
collected the line.  A bounded drain was repeatedly restarted, so the system
had a liveness gap even though each individual drain was bounded.

A 20,000,000-tick diagnostic before the final fix observed only 2 successful
commits, 103 same-line commit blocks, 102 completed drains, and a maximum of
two acknowledgements per drain.  This separated the already-correct local
drain bound from the missing global reacquisition guarantee.

## 2. State-machine repair

The directory now contains an explicit `F` state: the compatibility write has
drained to authoritative memory, but the cache line is reserved for the
already-blocked commit.

- `TCC-dir.sm:33` declares `F` with `AccessPermission:Busy`.
- `TCC-dir.sm:51` declares the distinct final acknowledgement event
  `MemoryAckForCommit`.
- `TCC-dir.sm:200-209` classifies the final `W` acknowledgement according to
  `CommitBlocked`.
- `TCC-dir.sm:542-549` performs `W -> F`, records the bounded drain, and wakes
  blocked inputs without releasing the TBE.
- Ordinary reads and writes stall in `F`; they cannot recreate `W`.
- `TCC-dir.sm:583-587` performs `F -> C` when the waiting commit data arrives.
- `TCC-dir.sm:271-284` converts the reserved write TBE into the commit TBE
  without exposing an intervening `I` state.

The existing runtime assertion still requires one or two acknowledgements per
armed drain.  `AbstractController` also records commit blocks, deferred writes,
completed drains, and the maximum acknowledgements in a drain.

This establishes the progress chain:

`CommitData observes W -> freeze new writes -> <= 2 memory acks -> F reservation
-> waiting CommitData is the only operation that can acquire the line -> C`.

The guarantee no longer depends on SLICC input-port source order or round-robin
timing.

## 3. Reproducible test

Run:

```bash
bash util/tcc_experiments/run_tcc_same_line_commit_fairness.sh
```

The script uses two TimingSimpleCPU cores, one TCC directory, SimpleNetwork
Crossbar with physical vnet channels, SimpleMemory limited to 1 GiB/s, strict
commit boundaries, event-driven commit, composed logical-attempt checks, and
protected-service fail-stop deadline checks.

| Case | simTicks | commits | aborts | blocks | writes deferred | drains | max drain acks |
|---|---:|---:|---:|---:|---:|---:|---:|
| protected write collision | 21,180,000 | 64 | 0 | 62 | 674 | 62 | 2 |
| shared-queue write collision | 25,154,000 | 64 | 0 | 62 | 438 | 62 | 2 |
| protected read collision | 16,699,500 | 64 | 0 | 0 | 0 | 0 | 0 |

Result: **3/3 PASS**.  The write cases prove that every observed block has a
matching bounded drain and that all 64 transactions finish.  The read case
checks that serialization around the new reservation state does not corrupt
read behavior or prevent completion.

## 4. Regression evidence

- Protected commit memory matrix: **6/6 PASS**.
- Isolated commit network matrix: **5/5 PASS**.
- `X86_TCC_OPT`, `X86_TCC`, and `X86_TCC_ADAPT` all build successfully as ELF
  executables.
- The protected memory performance evidence remains unchanged:
  `simTicks` 17,381,000 -> 9,746,500, total commit wait 26,887 -> 11,499,
  maximum commit wait 442 -> 221, and maximum install wait 386 -> 165.

## 5. Scope of the claim

This repair proves forward progress for the tested single-directory, bounded
SimpleMemory profile when ordinary compatibility traffic and TCC commit data
target the same line.  It does not by itself prove arbitrary multi-directory,
variable-latency DRAM, or unbounded external-interference progress; those
configurations remain outside the admitted protected-service profile.
