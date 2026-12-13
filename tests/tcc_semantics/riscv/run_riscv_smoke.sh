#!/usr/bin/env bash
# Small RISC-V TCC smoke suite. Keep concurrency at one simulator at a time.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
gem5=${GEM5_BIN:-"$repo/build/RISCV_TCC_OPT/gem5.opt"}
cross=${RISCV_CROSS_COMPILE:-riscv64-linux-gnu-}

if [[ ! -x "$gem5" ]]; then
    echo "RISC-V gem5 binary not found: $gem5" >&2
    exit 2
fi
if ! command -v "${cross}gcc" >/dev/null 2>&1; then
    if [[ -x /tmp/riscv-toolchain/usr/bin/${cross}gcc ]]; then
        export PATH="/tmp/riscv-toolchain/usr/bin:$PATH"
        tool_lib=/tmp/riscv-toolchain/usr/lib/x86_64-linux-gnu
        existing_path=${LD_LIBRARY_PATH:-}
        export LD_LIBRARY_PATH="${tool_lib}${existing_path:+:$existing_path}"
    else
        echo "RISC-V cross compiler not found: ${cross}gcc" >&2
        exit 2
    fi
fi

out=${1:-"$repo/results/riscv_tcc_smoke.$(date +%Y%m%d-%H%M%S)"}
mkdir -p -- "$out/bin" "$out/logs"

common_flags=(
    -O2 -g -std=gnu11 -static -nostdlib -nostartfiles -nodefaultlibs
    -fno-stack-protector -fno-builtin -no-pie
    -march=rv64gc -mabi=lp64d
    -I"$repo/include" -I"$repo/util/m5/src"
)

compile()
{
    local name=$1
    "${cross}gcc" "${common_flags[@]}" \
        -o "$out/bin/$name" \
        "$repo/tests/tcc_semantics/riscv/$name.c" \
        "$repo/util/m5/src/abi/riscv/m5op.S"
}

compile riscv_tm_smoke || exit 2
compile riscv_atomic || exit 2
compile riscv_atomic_mp || exit 2
compile riscv_conflict || exit 2

failures=0
run_one()
{
    local name=$1
    local cpus=$2
    local log="$out/logs/$name.log"
    local status

    timeout 120s nice -n 19 "$gem5" --listener-mode=off -d "$out/$name" \
        "$repo/configs/deprecated/example/se.py" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cpus" \
        --tcc-event-driven-commit \
        --cmd="$out/bin/$name" >"$log" 2>&1
    status=$?

    if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
       ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log"; then
        echo "PASS $name"
    else
        echo "FAIL $name (gem5 exit $status; see $log)" >&2
        failures=$((failures + 1))
    fi
}

run_one riscv_tm_smoke 1
run_one riscv_atomic 1
run_one riscv_atomic_mp 2
run_one riscv_conflict 2

echo "Output: $out"
(( failures == 0 ))
