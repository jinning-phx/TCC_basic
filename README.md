# TCC_basic

`TCC_basic` is the verified common baseline implementation of Transactional
Coherence and Consistency (TCC) in gem5/Ruby. It is intended as the reusable
starting point for subsequent TCC-related research.

## Baseline

```text
baseline source commit: 76ef0e90e4d7e9cd926553c75ca811ae5a1264ff
release tag: tcc-basic-v1.0.0
ISA: x86-64
mode: gem5 SE
memory system: Ruby
CPU used by the verified STAMP profile: TimingSimpleCPU
build variants: X86_TCC, X86_TCC_OPT
```

The release tree contains the TCC protocol, sequencer, configuration,
pseudo-instruction support, checkpoint/rollback support, and the relevant
semantic and transactional tests.

Obsolete experiment reports, SPLASH-3 material, generated result tables, and
backup files have been removed from the published tree.

## Building

The project uses the standard gem5 build system. For the strict optimized TCC
configuration:

```bash
scons build/X86_TCC_OPT/gem5.opt -j"$(nproc)"
```

For the base TCC configuration:

```bash
scons build/X86_TCC/gem5.opt -j"$(nproc)"
```

## Relationship to the graduation project

The graduation-project version is maintained separately at:

```text
gem5-tcc-modeling-and-analysis
```

It descends from this baseline and adds the final WCL/IWTI experiment,
eight-application O2 evaluation, analysis, and reproducibility package.

## Documentation

The original gem5 documentation is retained in
[`README.gem5.md`](README.gem5.md).

The TCC implementation remains subject to the declared correctness,
configuration, workload, and capacity boundaries recorded by the accompanying
graduation-project evidence.
