# TCC write-set bound and capacity audit (2026-10-16)

## Result

The TCC model now has two independent capacity controls:

- `--tcc-write-buffer-bytes` (default 8192): number of distinct speculative
  bytes retained by the sequencer;
- `--tcc-write-set-lines` (default 128): number of distinct cache lines in a
  non-overflow transaction write set.

The line parameter is the `W_max` input for publish-fanout and timing
analysis.  It cannot be derived as `8192 / 64 = 128`: a transaction that
writes one byte in every line can touch up to 8192 lines before reaching the
old byte limit.

## Implementation

The parameter is wired through:

```
configs/ruby/TCC.py
  -> TCCSequencer.tcc_write_set_lines
  -> TCCSequencer::m_write_set_capacity
  -> writeLinesWouldOverflow()
```

For every transactional store, the sequencer separately predicts newly
buffered bytes and newly touched cache lines.  Crossing either limit acquires
the global token and enters the existing serialized-overflow fallback.  The
following statistics distinguish the causes and expose the observed size:

- `m_tm_max_write_buffer_bytes`;
- `m_tm_max_write_set_lines`;
- `m_tcc_write_overflows`;
- `m_tcc_write_byte_overflows`;
- `m_tcc_write_line_overflows`;
- `m_tcc_oversize_commit_packets`.

`m_tcc_oversize_commit_packets` is important: a serialized fallback preserves
functional completion but can publish more than `W_max` lines.  Therefore the
static non-overflow timing claim is valid only when both the overflow and
oversize-commit counters are zero.

## Historical evidence correction

The older minimal-semantics report described 127/128/129 payload-line tests as
an 8 KiB boundary.  That interpretation was incorrect.  Each payload line
writes only one 64-bit value, so 129 payload lines occupy about 1 KiB of the
byte buffer.  Historical result files confirm
`m_tcc_write_overflows = 0`.

There is also one control-stack line in the architectural transaction because
the pseudo-instruction commit path is invoked as a function.  Consequently:

```
actual write-set lines = payload lines + 1 control-stack line
```

The corrected matrix reports both quantities and uses the measured complete
write set for boundary assertions.

## Verification

- source diff check: PASS;
- Python configuration compilation: PASS;
- TCC unit/model/trace tests: 39/39 PASS;
- Basic/FIFO/Adaptive builds (`X86_TCC`, `X86_TCC_OPT`,
  `X86_TCC_ADAPT`): PASS;
- FIFO and Adaptive 128-line boundary smoke runs: 2/2 PASS;
- corrected write-line boundary matrix: 4/4 PASS;
- independent byte-overflow cause test: PASS.

Line-bound result root:

```
results/tcc_write_set_line_bound_20261016_v2
```

| Payload lines | Actual max write-set lines | Line overflows | Byte overflows | Serialized fallbacks | Oversize commits | Result |
|---:|---:|---:|---:|---:|---:|:---:|
| 126 | 127 | 0 | 0 | 0 | 0 | PASS |
| 127 | 128 | 0 | 0 | 0 | 0 | PASS |
| 128 | 129 | 4 | 0 | 4 | 4 | PASS |
| 129 | 130 | 4 | 0 | 4 | 4 | PASS |

All cases completed four commits, zero aborts, and produced the correct final
memory values.  Thus 128 actual lines fit; the 129th actual line enters the
serialized fallback exactly at the configured boundary.

The reverse test used `--tcc-write-buffer-bytes=1024` and
`--tcc-write-set-lines=8192`:

```
results/tcc_write_byte_bound_20261016_v1
```

It observed four byte overflows, zero line overflows, and four serialized
fallbacks.  This demonstrates that the two causes are independently connected
to runtime behavior.

FIFO and Adaptive smoke result root:

```
results/tcc_write_set_line_arbiter_smoke_20261016_v2
```

Both modes completed four commits with zero line overflows and an observed
maximum of exactly 128 write-set lines.

A combined-cause test used a 512-byte limit and a 128-line limit, causing the
byte threshold to be crossed before the line threshold:

```
results/tcc_write_combined_bound_20261016_v1
```

It recorded four transaction overflows, four byte-threshold crossings, four
later line-threshold crossings, and four oversize commits.  This confirms that
the per-cause state remains observable after serialized fallback begins,
without double-counting the transaction-level overflow event.

## Static consequences for a fitting transaction

For `W <= W_max`, cache line size `B`, address metadata size `A`, and `N` L1
controllers, the current path has these traffic-count bounds:

```
commit packet bytes <= W_max * (B + A)
collect ACKs        <= W_max
install ACKs        <= W_max
release ACKs        <= W_max
L1 publish ACKs     <= W_max * N
```

With the defaults `W_max=128`, `B=64`, `A=8`, commit overhead 4 cycles, and
16 bytes/cycle:

```
maximum modeled packet bytes = 128 * (64 + 8) = 9216 bytes
packet serialization bound   = 4 + ceil(9216 / 16) = 580 cycles
```

At 4/8/16 cores, the non-selective L1-ACK count bounds are respectively
512/1024/2048 per transaction.  Selective multicast can reduce the observed
count but does not increase this worst-case bound.

## What is and is not proved

This work closes the missing **traffic-count bound** for transactions that fit
the configured line capacity.  It does not yet prove a complete cycle bound
for token hold `H`, because directory, network queue, and memory service times
still need finite service assumptions or explicit bounded models.

The valid FIFO form remains:

```
WCL <= (N - 1) * (H_bound + P_bound) + H_bound
```

The new `W_max` and 580-cycle packet term are inputs to `H_bound`; measured
maxima are evidence, not substitutes for a proven service-time bound.

## Next priority

1. add bounded/parameterized service assumptions for network and directory
   queues;
2. calculate a design-time `H_bound(W_max,N)` from packet, collect, publish,
   and release terms;
3. assert every non-overflow observed token hold against that bound;
4. treat any overflow or oversize commit as outside the predictable profile.
