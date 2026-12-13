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
    -fno-stack-protector -fno-builtin -fno-tree-vectorize -no-pie
    -march=rv64gcv -mabi=lp64d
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

tests=(
    riscv_tm_smoke
    riscv_atomic
    riscv_atomic_mp
    riscv_conflict
    riscv_read_overflow
    riscv_write_overflow
    riscv_partial_line
    riscv_foreign_write
    riscv_io_begin
    riscv_io_begin_mp
    riscv_order_phase
    riscv_phase_api
    riscv_waw_war
    riscv_random_txn
    riscv_fp_checkpoint
    riscv_vector_checkpoint
    riscv_atomic_in_txn_negative
)

for name in "${tests[@]}"; do
    compile "$name" || exit 2
done

failures=0
run_one()
{
    local name=$1
    local cpus=$2
    local limit=$3
    shift 3
    local log="$out/logs/$name.log"
    local status

    timeout "$limit" nice -n 19 "$gem5" \
        --listener-mode=off -d "$out/$name" \
        "$repo/configs/deprecated/example/se.py" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cpus" \
        --tcc-event-driven-commit \
        "$@" \
        --cmd="$out/bin/$name" >"$log" 2>&1
    status=$?

    if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
       ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log"; then
        echo "PASS $name"
        return 0
    else
        echo "FAIL $name (gem5 exit $status; see $log)" >&2
        return 1
    fi
}

stat_sum_suffix()
{
    local name=$1
    local suffix=$2
    awk -v suffix="$suffix" \
        'index($1, suffix) == length($1) - length(suffix) + 1 {
            sum += $2
         }
         END { print sum + 0 }' \
        "$out/$name/stats.txt"
}

run_with_min_stat()
{
    local name=$1
    local cpus=$2
    local limit=$3
    local suffix=$4
    local minimum=$5
    shift 5

    if ! run_one "$name" "$cpus" "$limit" "$@"; then
        failures=$((failures + 1))
        return
    fi

    local actual
    actual=$(stat_sum_suffix "$name" "$suffix")
    if [[ ${actual:-0} -lt $minimum ]]; then
        echo "FAIL $name statistic $suffix=$actual, expected >= $minimum" >&2
        failures=$((failures + 1))
    else
        echo "PASS $name statistic $suffix=$actual"
    fi
}

run_standard()
{
    if ! run_one "$@"; then
        failures=$((failures + 1))
    fi
}

run_standard riscv_tm_smoke 1 120s
run_standard riscv_atomic 1 120s
run_standard riscv_atomic_mp 2 120s
run_standard riscv_conflict 2 120s
run_with_min_stat riscv_read_overflow 1 180s .m_tcc_read_overflows 1
run_with_min_stat riscv_write_overflow 1 180s .m_tcc_write_overflows 1 \
    --tcc-write-buffer-bytes=8192
run_standard riscv_partial_line 2 180s
run_with_min_stat riscv_foreign_write 2 180s \
    .m_tcc_foreign_write_dooms 1
run_standard riscv_io_begin 1 120s
run_standard riscv_io_begin_mp 2 180s
run_standard riscv_order_phase 2 180s
run_standard riscv_phase_api 2 180s
run_standard riscv_waw_war 2 180s
run_standard riscv_random_txn 2 240s
run_with_min_stat riscv_fp_checkpoint 2 180s .m_tm_conflict_aborts 1
run_with_min_stat riscv_vector_checkpoint 2 180s \
    .m_tm_conflict_aborts 1

negative_log="$out/logs/riscv_atomic_in_txn_negative.log"
negative_status=0
timeout 120s nice -n 19 "$gem5" \
    --listener-mode=off -d "$out/riscv_atomic_in_txn_negative" \
    "$repo/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-event-driven-commit \
    --cmd="$out/bin/riscv_atomic_in_txn_negative" >"$negative_log" 2>&1 ||
    negative_status=$?
if [[ $negative_status -ne 0 && $negative_status -ne 124 ]] &&
   grep -aq 'Atomic/locked request inside basic TCC transaction' \
       "$negative_log"; then
    echo "PASS riscv_atomic_in_txn_negative"
else
    echo "FAIL riscv_atomic_in_txn_negative (exit $negative_status; see $negative_log)" >&2
    failures=$((failures + 1))
fi

echo "Output: $out"
(( failures == 0 ))
