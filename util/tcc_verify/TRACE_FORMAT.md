# Minimal TCC transaction trace

The checker consumes one JSON object per line. Addresses and values are byte
granular. For data events, `addr` is the program virtual address used by the
ELF/initial-memory oracle and concrete gem5 records also carry `paddr`, the
Ruby physical address used by coherence. The current SE-mode checker assumes
the tested shared region has no virtual aliases; `paddr` remains in the
projected evidence for auditing. Integer fields may be JSON integers or strings
accepted by Python `int(value, 0)`.

Exactly fifteen semantic events are projected:

- `NON_TX_STORE(core, addr, paddr, value)`
- `BEGIN(core, tx)`
- `LOAD(core, tx, addr, paddr, value)`
- `STORE(core, tx, addr, paddr, value)`
- `COMMIT_START(core, tx)`
- `COMMIT_COLLECT(core, tx, order, line)`
- `COMMIT_COLLECT_ACK(core, tx, order, line)`
- `COMMIT_PUBLISH(core, tx, order, line, recipients)`
- `COMMIT_INSTALL_ACK(core, tx, order, line)`
- `COMMIT_PUBLISH_ACK(core, tx, order, line)`
- `COMMIT_LINEARIZE(core, tx, order)`
- `COMMIT_RELEASE(core, tx, order, line)`
- `COMMIT_RELEASE_ACK(core, tx, order, line)`
- `COMMIT_END(core, tx)`
- `ABORT(core, tx, reason)`

The debug log may also contain known non-semantic diagnostic events such as
`PREP_READY`, `PREP_RETRY`, `OVERFLOW_WRITE_SENT`,
`OVERFLOW_WRITE_ACK`, and timing-deadline diagnostics. The projector validates
their tick order, component/core correspondence, and JSON structure, records
their counts in the projection summary, and excludes them from the abstract
transaction history. Unknown event names are still rejected.

A separate JSON object supplies initial committed memory, for example:

```json
{"0x1000": 0, "0x1001": 7}
```

For traces containing dynamic stack addresses, `--infer-initial` records an unknown address on its first LOAD. This bootstrap mode is weaker than a complete initial-memory image and cannot detect a dirty read on that first observation.

The checker updates abstract committed memory at transactional
`COMMIT_LINEARIZE` and at each completed `NON_TX_STORE`.  A nontransactional
write that follows an active transaction's read marks that transaction stale,
so it must abort rather than linearize. `COMMIT_LINEARIZE` is emitted when every
line has completed publish/install and the release barrier opens. `COMMIT_END`
is the later completion marker after all release ACKs. The checker verifies
read-own-write, dirty/stale reads, terminal uniqueness,
the collect/publish/release barriers, per-line send/ACK matching, recipient ACK
counts, commit-start/linearization/end ordering, monotonic commit order, RAW
invalidation, abort isolation, and final committed memory. It models the
transaction-level protocol phases but deliberately does not reproduce every
cache state, arbitration cycle, or network timing detail.

Example:

```jsonl
{"event":"BEGIN","core":0,"tx":1}
{"event":"STORE","core":0,"tx":1,"addr":"0x1000","value":9}
{"event":"COMMIT_START","core":0,"tx":1}
{"event":"COMMIT_COLLECT","core":0,"tx":1,"order":1,"line":"0x1000"}
{"event":"COMMIT_COLLECT_ACK","core":0,"tx":1,"order":1,"line":"0x1000"}
{"event":"COMMIT_PUBLISH","core":0,"tx":1,"order":1,"line":"0x1000","recipients":0}
{"event":"COMMIT_INSTALL_ACK","core":0,"tx":1,"order":1,"line":"0x1000"}
{"event":"COMMIT_LINEARIZE","core":0,"tx":1,"order":1}
{"event":"COMMIT_RELEASE","core":0,"tx":1,"order":1,"line":"0x1000"}
{"event":"COMMIT_RELEASE_ACK","core":0,"tx":1,"order":1,"line":"0x1000"}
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

Project a concrete log into the abstract fifteen-event history with:

```bash
python3 util/tcc_verify/project_gem5_tcc_trace.py \
  --address-range START:END \
  --stats OUTDIR/stats.txt \
  --summary-json OUTDIR/projection.json \
  OUTDIR/debug.log OUTDIR/trace.jsonl
```

The projector rejects malformed or unknown records, decreasing ticks,
component/core mismatches, invalid identifiers and trace/statistics count
mismatches. `--stats` cross-checks transaction boundaries and every phase send
or ACK against `m_tm_*` and `m_tcc_commit_*` counters. In particular, each
written line must produce collect, publish, and release records; collect,
install, remote-publish, and release ACK totals must match their Ruby counters.
Address ranges filter only LOAD/STORE events; all phase, linearization, and
terminal events remain in the abstract history.

Then run the semantic oracle:

```bash
python3 util/tcc_verify/check_tcc_trace.py \
  --initial-memory OUTDIR/initial.json \
  --address-range START:END \
  OUTDIR/trace.jsonl
```

A pass is bounded observational refinement evidence for the recorded execution.
It is not a proof that unobserved C++/SLICC paths implement the full paper.
