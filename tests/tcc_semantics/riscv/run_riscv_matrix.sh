#!/usr/bin/env bash
# Run the RISC-V semantic suite against every built TCC protocol variant.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
out=${1:-"$repo/results/riscv_tcc_matrix.$(date +%Y%m%d-%H%M%S)"}
mkdir -p -- "$out"

failures=0
ran=0
for target in RISCV_TCC RISCV_TCC_OPT RISCV_TCC_ADAPT; do
    gem5="$repo/build/$target/gem5.opt"
    if [[ ! -x "$gem5" ]]; then
        echo "SKIP $target (binary not built)" >&2
        continue
    fi

    ran=$((ran + 1))
    if GEM5_BIN="$gem5" \
        "$repo/tests/tcc_semantics/riscv/run_riscv_smoke.sh" \
        "$out/$target"; then
        echo "PASS matrix $target"
    else
        echo "FAIL matrix $target" >&2
        failures=$((failures + 1))
    fi
done

if [[ $ran -eq 0 ]]; then
    echo "No RISC-V TCC binaries were found." >&2
    exit 2
fi

echo "Output: $out"
(( failures == 0 ))
