# Minimal TCC transaction trace

The checker consumes one JSON object per line. Addresses and values are byte
granular. Integer fields may be JSON integers or strings accepted by Python
`int(value, 0)`.

Exactly seven events are defined:

- `BEGIN(core, tx)`
- `LOAD(core, tx, addr, value)`
- `STORE(core, tx, addr, value)`
- `COMMIT_START(core, tx)`
- `COMMIT_LINEARIZE(core, tx, order)`
- `COMMIT_END(core, tx)`
- `ABORT(core, tx, reason)`

A separate JSON object supplies initial committed memory, for example:

```json
{"0x1000": 0, "0x1001": 7}
```

For traces containing dynamic stack addresses, `--infer-initial` records an unknown address on its first LOAD. This bootstrap mode is weaker than a complete initial-memory image and cannot detect a dirty read on that first observation.

The checker updates abstract committed memory at `COMMIT_LINEARIZE`, which is
emitted when every line has completed publish/install and the release barrier
opens. `COMMIT_END` is the later completion marker after all release ACKs. The
checker verifies read-own-write, dirty/stale reads, terminal uniqueness,
commit-start/linearization/end ordering, monotonic commit order, RAW
invalidation, abort isolation, and final committed memory. It deliberately does
not model cache states, individual packets, arbitration cycles, or network
timing.

Example:

```jsonl
{"event":"BEGIN","core":0,"tx":1}
{"event":"STORE","core":0,"tx":1,"addr":"0x1000","value":9}
{"event":"COMMIT_START","core":0,"tx":1}
{"event":"COMMIT_LINEARIZE","core":0,"tx":1,"order":1}
{"event":"COMMIT_END","core":0,"tx":1}
```

## Address scoping

Use `--address-range START:END` (repeatable) when a trace contains stack or
core-private accesses that are modified outside transactions. Transaction
boundaries and terminal events remain fully checked, while LOAD/STORE value
checking is restricted to the declared shared-memory oracle. Supply explicit
initial bytes for that region whenever possible; this is stronger than
`--infer-initial`.

## Concrete gem5 trace projection

`TCC_TRACE` records in a gem5 `RubySequencer` debug log include a simulation
tick and component name in addition to the JSON payload. Do not strip these
fields with `grep | sed`: they are evidence used to validate global tick order
and the correspondence between `l1_cntrlN.sequencer` and payload `core=N`.

Project a concrete log into the abstract seven-event history with:

```bash
python3 util/tcc_verify/project_gem5_tcc_trace.py \
  --address-range START:END \
  --stats OUTDIR/stats.txt \
  --summary-json OUTDIR/projection.json \
  OUTDIR/debug.log OUTDIR/trace.jsonl
```

The projector rejects malformed or unknown records, decreasing ticks,
component/core mismatches, invalid identifiers and trace/statistics count
mismatches. `--stats` cross-checks aggregate `BEGIN`, `COMMIT_LINEARIZE`,
`COMMIT_END`, and `ABORT` counts against `m_tm_begins`, `m_tm_commits`, and
`m_tm_aborts`. Address ranges filter only LOAD/STORE events; all transaction
boundary, linearization, and terminal events remain in the abstract history.

Then run the semantic oracle:

```bash
python3 util/tcc_verify/check_tcc_trace.py \
  --initial-memory OUTDIR/initial.json \
  --address-range START:END \
  OUTDIR/trace.jsonl
```

A pass is bounded observational refinement evidence for the recorded execution.
It is not a proof that unobserved C++/SLICC paths implement the full paper.
