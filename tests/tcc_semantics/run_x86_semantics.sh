#!/usr/bin/env bash
# Complete x86-64 TCC semantic matrix.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
gem5=${GEM5_BIN:-"$repo/build/X86_TCC/gem5.opt"}
m5_build=${M5_BUILD:-"$repo/util/m5/build/x86/out"}
run_timeout=${RUN_TIMEOUT:-180s}

if [[ ! -x "$gem5" || ! -f "$m5_build/libm5.a" ]]; then
    echo "Set GEM5_BIN and M5_BUILD to built gem5 and libm5.a paths." >&2
    exit 2
fi

if [[ $# -gt 0 ]]; then
    out=$1
    if [[ -e "$out" ]]; then
        echo "Output path already exists: $out" >&2
        exit 2
    fi
    mkdir -p -- "$out"
    out=$(cd -- "$out" && pwd)
else
    mkdir -p -- "$repo/results"
    out=$(mktemp -d "$repo/results/tcc_x86_semantics.XXXXXX")
fi

work=$(mktemp -d "$repo/tests/tcc_semantics/.tcc-run.XXXXXX")
cleanup_work()
{
    find "$work" -mindepth 1 -maxdepth 1 -type f -delete 2>/dev/null || true
    rmdir "$work" 2>/dev/null || true
}
trap cleanup_work EXIT

cp "$repo/tests/tcc_semantics/tcc_io_probe.bin" "$work/"

make -B -C "$repo/tests/tcc_semantics" M5_BUILD="$m5_build" \
    sem_rmw sem_commit_wait sem_read_overflow sem_write_overflow \
    sem_write_overflow_mp sem_order_phase sem_io_begin sem_io_begin_mp \
    sem_random_txn sem_io_auto sem_fp_checkpoint sem_locked_rmw \
    sem_syscall_pseudo_overflow sem_waw_war sem_s12_permission \
    sem_partial_line sem_foreign_write sem_mmap_io sem_mmap_store \
    sem_mmap_replay sem_false_violation sem_false_violation_ctl \
    sem_phase_api || exit 2

summary="$out/summary.tsv"
printf 'test\tcores\texit\tresult\tcommits\taborts\tconflict_aborts\tread_overflows\twrite_overflows\tforeign_write_dooms\n' \
    > "$summary"
failures=0

run_one()
{
    local name=$1
    local cores=$2
    local binary=$3
    shift 3

    local sim_dir="$out/$name"
    local log="$sim_dir/console.log"
    local stats="$sim_dir/stats.txt"
    local status=0
    local passed=0
    mkdir -p -- "$sim_dir"

    (
        cd "$work" || exit 2
        timeout "$run_timeout" "$gem5" -d "$sim_dir" \
            "$repo/configs/deprecated/example/se.py" \
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cores" \
            --tcc-event-driven-commit --tcc-strict-commit-boundary \
            "$@" --cmd="$binary"
    ) >"$log" 2>&1
    status=$?

    if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
       ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log"; then
        passed=1
    fi

    local commits=0
    local aborts=0
    local conflicts=0
    local read_overflows=0
    local write_overflows=0
    local foreign_write_dooms=0
    if [[ -f "$stats" ]]; then
        read -r commits aborts conflicts read_overflows write_overflows \
            foreign_write_dooms < <(
            awk '
                $1 ~ /\.m_tm_commits$/ {commits += $2}
                $1 ~ /\.m_tm_aborts$/ {aborts += $2}
                $1 ~ /\.m_tm_conflict_aborts$/ {conflicts += $2}
                $1 ~ /\.m_tcc_read_overflows$/ {reads += $2}
                $1 ~ /\.m_tcc_write_overflows$/ {writes += $2}
                $1 ~ /\.m_tcc_foreign_write_dooms$/ {dooms += $2}
                END {print commits+0, aborts+0, conflicts+0, reads+0, writes+0, dooms+0}
            ' "$stats"
        )
    fi

    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$name" "$cores" "$status" "$passed" "$commits" "$aborts" \
        "$conflicts" "$read_overflows" "$write_overflows" \
        "$foreign_write_dooms" >>"$summary"

    if (( passed == 1 )); then
        echo "PASS $name"
        return 0
    fi

    echo "FAIL $name (gem5 exit $status; see $log)" >&2
    failures=$((failures + 1))
    return 1
}

run_one sem_rmw 1 "$repo/tests/tcc_semantics/sem_rmw"
run_one sem_commit_wait 2 "$repo/tests/tcc_semantics/sem_commit_wait"
run_one sem_read_overflow 1 "$repo/tests/tcc_semantics/sem_read_overflow"
run_one sem_write_overflow 1 "$repo/tests/tcc_semantics/sem_write_overflow" \
    --tcc-write-buffer-bytes=8192
run_one sem_write_overflow_mp 2 "$repo/tests/tcc_semantics/sem_write_overflow_mp" \
    --tcc-write-buffer-bytes=8192
run_one sem_order_phase 2 "$repo/tests/tcc_semantics/sem_order_phase"
run_one sem_io_begin 1 "$repo/tests/tcc_semantics/sem_io_begin"
run_one sem_io_begin_mp 2 "$repo/tests/tcc_semantics/sem_io_begin_mp"
run_one sem_random_txn 2 "$repo/tests/tcc_semantics/sem_random_txn"
run_one sem_io_auto 1 "$repo/tests/tcc_semantics/sem_io_auto"
run_one sem_fp_checkpoint 2 "$repo/tests/tcc_semantics/sem_fp_checkpoint"
run_one sem_locked_rmw 2 "$repo/tests/tcc_semantics/sem_locked_rmw"
run_one sem_syscall_pseudo_overflow 2 \
    "$repo/tests/tcc_semantics/sem_syscall_pseudo_overflow"
run_one sem_waw_war 2 "$repo/tests/tcc_semantics/sem_waw_war"
run_one sem_s12_permission 2 "$repo/tests/tcc_semantics/sem_s12_permission"
run_one sem_partial_line 2 "$repo/tests/tcc_semantics/sem_partial_line"
run_one sem_foreign_write 2 "$repo/tests/tcc_semantics/sem_foreign_write"
run_one sem_mmap_io 1 "$repo/tests/tcc_semantics/sem_mmap_io"
run_one sem_mmap_store 1 "$repo/tests/tcc_semantics/sem_mmap_store"
run_one sem_mmap_replay 2 "$repo/tests/tcc_semantics/sem_mmap_replay"
run_one sem_false_violation 2 "$repo/tests/tcc_semantics/sem_false_violation"
run_one sem_false_violation_ctl 2 \
    "$repo/tests/tcc_semantics/sem_false_violation_ctl"
run_one sem_phase_api 2 "$repo/tests/tcc_semantics/sem_phase_api"

make -B -C "$repo/tests/tcc_semantics" M5_BUILD="$m5_build" \
    EXTRA_CFLAGS='-DTXN_SALT=7' sem_random_txn || exit 2
cp "$repo/tests/tcc_semantics/sem_random_txn" "$work/sem_random_txn_salt7"
run_one sem_random_txn_salt7 2 "$work/sem_random_txn_salt7"

make -B -C "$repo/tests/tcc_semantics" M5_BUILD="$m5_build" \
    EXTRA_CFLAGS='-DTXN_SALT=29' sem_random_txn || exit 2
cp "$repo/tests/tcc_semantics/sem_random_txn" "$work/sem_random_txn_salt29"
run_one sem_random_txn_salt29 2 "$work/sem_random_txn_salt29"

stat_value()
{
    local test=$1
    local column=$2
    awk -F '\t' -v test="$test" -v column="$column" \
        'NR == 1 {for (i = 1; i <= NF; ++i) if ($i == column) col = i}
         $1 == test {print $col}' "$summary" | tail -1
}

if [[ $(stat_value sem_read_overflow read_overflows) -lt 1 ]]; then
    echo "FAIL sem_read_overflow did not record a read-set overflow" >&2
    failures=$((failures + 1))
fi

if [[ $(stat_value sem_write_overflow write_overflows) -lt 1 ]]; then
    echo "FAIL sem_write_overflow did not record a write-buffer overflow" >&2
    failures=$((failures + 1))
fi

if [[ $(stat_value sem_foreign_write foreign_write_dooms) -lt 1 ]]; then
    echo "FAIL sem_foreign_write did not record a foreign-write doom" >&2
    failures=$((failures + 1))
fi

same_line=$(stat_value sem_false_violation conflict_aborts)
control=$(stat_value sem_false_violation_ctl conflict_aborts)
if [[ ${same_line:-0} -le 0 || ${control:-1} -ne 0 ]]; then
    echo "FAIL false-violation statistics: same=$same_line control=$control" >&2
    failures=$((failures + 1))
fi

echo "Output: $out"
(( failures == 0 ))
