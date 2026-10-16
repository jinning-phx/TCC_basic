#!/usr/bin/env bash
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/tcc_minimal_semantics}
RUN_TIMEOUT=${RUN_TIMEOUT:-90s}
REPETITIONS=${REPETITIONS:-3}
STRICT_COMMIT_BOUNDARY=${STRICT_COMMIT_BOUNDARY:-0}
CONFIG=${GEM5_ROOT}/configs/deprecated/example/se.py
GEM5=${GEM5_ROOT}/build/X86_TCC/gem5.opt
CFLAGS="-O0 -g -std=gnu11 -static -nostdlib -nostartfiles -nodefaultlibs -I${GEM5_ROOT}/include -I${GEM5_ROOT}/util/m5/src"
M5LIB=${GEM5_ROOT}/util/m5/build/x86/out/libm5.a
GEM5_PYTHON_LIB=${GEM5_PYTHON_LIB:-/home/bxcui/miniconda3/lib}

mkdir -p "${RESULT_ROOT}"
printf 'test\trepetition\tcores\texit\tpass\tsim_ticks\tcommits\taborts\trestarts\twrite_overflows\twrite_byte_overflows\twrite_line_overflows\tmax_write_lines\toversize_commits\n' > "${RESULT_ROOT}/summary.tsv"

extra_args=()
if [[ "${STRICT_COMMIT_BOUNDARY}" == 1 ]]; then
    extra_args+=(--tcc-strict-commit-boundary)
fi

build()
{
    output=$1
    source=$2
    shift 2
    gcc ${CFLAGS} "$@" -o "${GEM5_ROOT}/tests/tm/${output}" \
        "${GEM5_ROOT}/tests/tm/${source}" "${M5LIB}"
}

build tcc_waw_war_ordered_v25 tcc_waw_war_ordered.c
build tcc_multiwrite_restore_v25 tcc_multiwrite_restore.c
build tcc_visibility_v25 tcc_visibility.c
build tcc_checkpoint_restore_v25 tcc_checkpoint_restore.c
build tcc_sem_fp_checkpoint_v25 tcc_sem_fp_checkpoint.c
build tcc_x87_env_checkpoint_v25 tcc_x87_env_checkpoint.c
build tcc_segment_base_checkpoint_v25 tcc_segment_base_checkpoint.c
build tcc_explicit_restart_v25 tcc_explicit_restart.c
build tcc_buffered_store_packet_v25 tcc_buffered_store_packet.c
build tcc_atomic_snapshot_v25 tcc_atomic_snapshot.c
build tcc_cross_dirty_line_v25 tcc_cross_dirty_line.c
build tcc_compat_partial_write_v25 tcc_compat_partial_write.c
build tcc_repeat_read_conflict_v25 tcc_repeat_read_conflict.c
for lines in 126 127 128 129; do
    build "tcc_capacity_write_${lines}_v25" tcc_capacity_sweep.c \
        -DWORKING_LINES="${lines}" -DTRANSACTIONS=4 -DACCESS_MODE=1
done

run_one()
{
    name=$1
    repetition=$2
    cores=$3
    binary=$4
    out=${RESULT_ROOT}/${name}_r${repetition}
    mkdir -p "${out}"
    LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
    timeout "${RUN_TIMEOUT}" "${GEM5}" -d "${out}" "${CONFIG}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus="${cores}" \
        --cmd="${GEM5_ROOT}/tests/tm/${binary}" \
        "${extra_args[@]}" \
        > "${out}/console.log" 2>&1
    status=$?
    pass=0
    grep -q '^PASS:' "${out}/console.log" && pass=1
    ticks=$(awk '$1 == "simTicks" {print $2; exit}' "${out}/stats.txt" 2>/dev/null)
    commits=$(awk '$1 ~ /m_tm_commits$/ {x += $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    aborts=$(awk '$1 ~ /m_tm_aborts$/ {x += $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    restarts=$(awk '$1 ~ /m_tm_restart_requests$/ {x += $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    write_overflows=$(awk '$1 ~ /m_tcc_write_overflows$/ {x += $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    write_byte_overflows=$(awk '$1 ~ /m_tcc_write_byte_overflows$/ {x += $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    write_line_overflows=$(awk '$1 ~ /m_tcc_write_line_overflows$/ {x += $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    max_write_lines=$(awk '$1 ~ /m_tm_max_write_set_lines$/ && $2 > x {x = $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    oversize_commits=$(awk '$1 ~ /m_tcc_oversize_commit_packets$/ {x += $2} END {print x + 0}' "${out}/stats.txt" 2>/dev/null)
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "${name}" "${repetition}" "${cores}" "${status}" "${pass}" \
        "${ticks}" "${commits}" "${aborts}" "${restarts}" \
        "${write_overflows}" "${write_byte_overflows}" \
        "${write_line_overflows}" "${max_write_lines}" \
        "${oversize_commits}" >> "${RESULT_ROOT}/summary.tsv"
}

for repetition in $(seq 1 "${REPETITIONS}"); do
    run_one waw_war "${repetition}" 2 tcc_waw_war_ordered_v25
    run_one multiwrite_restore "${repetition}" 2 tcc_multiwrite_restore_v25
    run_one visibility "${repetition}" 2 tcc_visibility_v25
    run_one checkpoint_restore "${repetition}" 2 tcc_checkpoint_restore_v25
    run_one sem_fp_checkpoint "${repetition}" 2 tcc_sem_fp_checkpoint_v25
    run_one x87_env_checkpoint "${repetition}" 2 tcc_x87_env_checkpoint_v25
    run_one segment_base_checkpoint "${repetition}" 2 tcc_segment_base_checkpoint_v25
    run_one explicit_restart "${repetition}" 1 tcc_explicit_restart_v25
    run_one buffered_multiwrite "${repetition}" 1 tcc_buffered_store_packet_v25
    run_one atomic_snapshot "${repetition}" 2 tcc_atomic_snapshot_v25
    run_one cross_dirty_line "${repetition}" 2 tcc_cross_dirty_line_v25
    run_one compat_partial_write "${repetition}" 2 tcc_compat_partial_write_v25
    run_one repeat_read_conflict "${repetition}" 2 tcc_repeat_read_conflict_v25
    run_one capacity_write_126 "${repetition}" 1 tcc_capacity_write_126_v25
    run_one capacity_write_127 "${repetition}" 1 tcc_capacity_write_127_v25
    run_one capacity_write_128 "${repetition}" 1 tcc_capacity_write_128_v25
    run_one capacity_write_129 "${repetition}" 1 tcc_capacity_write_129_v25
done

cat "${RESULT_ROOT}/summary.tsv"
awk -F '\t' 'NR > 1 && ($4 != 0 || $5 != 1) {failed = 1} END {exit failed}' \
    "${RESULT_ROOT}/summary.tsv"
awk -F '\t' '
    # The pseudo-instruction call path contributes one live stack line.
    $1 == "capacity_write_126" && ($12 != 0 || $13 != 127 || $14 != 0) {failed = 1}
    $1 == "capacity_write_127" && ($12 != 0 || $13 != 128 || $14 != 0) {failed = 1}
    $1 == "capacity_write_128" && ($12 == 0 || $13 != 129 || $14 == 0) {failed = 1}
    $1 == "capacity_write_129" && ($12 == 0 || $13 != 130 || $14 == 0) {failed = 1}
    END {exit failed}
' "${RESULT_ROOT}/summary.tsv"
