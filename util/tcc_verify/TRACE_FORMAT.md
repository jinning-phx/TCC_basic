# Minimal TCC transaction trace

The checker consumes one JSON object per line. Addresses and values are byte
granular. Integer fields may be JSON integers or strings accepted by Python
`int(value, 0)`.

Exactly six events are defined:

- `BEGIN(core, tx)`
- `LOAD(core, tx, addr, value)`
- `STORE(core, tx, addr, value)`
- `COMMIT_START(core, tx)`
- `COMMIT_END(core, tx)`
- `ABORT(core, tx, reason)`

A separate JSON object supplies initial committed memory, for example:

```json
{"0x1000": 0, "0x1001": 7}
```

For traces containing dynamic stack addresses, `--infer-initial` records an unknown address on its first LOAD. This bootstrap mode is weaker than a complete initial-memory image and cannot detect a dirty read on that first observation.

The first version checks read-own-write, dirty/stale reads, terminal uniqueness,
commit-start ordering, RAW invalidation, abort isolation, and final committed
memory. It deliberately does not model cache states, packets, arbitration
cycles, or network timing.

Example:

```jsonl
{"event":"BEGIN","core":0,"tx":1}
{"event":"STORE","core":0,"tx":1,"addr":"0x1000","value":9}
{"event":"COMMIT_START","core":0,"tx":1}
{"event":"COMMIT_END","core":0,"tx":1}
```

## Address scoping

Use `--address-range START:END` (repeatable) when a trace contains stack or
core-private accesses that are modified outside transactions. Transaction
boundaries and terminal events remain fully checked, while LOAD/STORE value
checking is restricted to the declared shared-memory oracle. Supply explicit
initial bytes for that region whenever possible; this is stronger than
`--infer-initial`.
