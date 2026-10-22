#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_protected_commit_memory}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000}

config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_commit_ready_conflict_v25 tcc_memory_queue_contention_v25

stat_sum()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" { total += $2 }
        END { printf "%.0f\n", total + 0 }' "$1"
}

stat_one()
{
    awk -v name="$2" '$1 == name { print $2; found=1; exit }
        END { if (!found) print 0 }' "$1"
}

stat_max()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" && $2 > maximum { maximum = $2 }
        END { printf "%.0f\n", maximum + 0 }' "$1"
}

common_args=(
    --ruby
    --cpu-type=TimingSimpleCPU
    --num-cpus=2
    --num-dirs=1
    --mem-type=SimpleMemory
    --tcc-simple-memory-bandwidth=1GiB/s
    --network=simple
    --topology=Crossbar
    --simple-physical-channels
    --tcc-isolated-commit-network
    --tcc-strict-commit-boundary
    --tcc-event-driven-commit
    --tcc-retry-abort-bound-check
    --tcc-bound-retry-aborts=1
    --tcc-enforce-retry-abort-bound
    --tcc-retry-recovery-timing-check
    --tcc-bound-recovery-pretoken-cycles="${GENEROUS_BOUND}"
    --tcc-bound-recovery-token-wait-cycles="${GENEROUS_BOUND}"
    --tcc-bound-recovery-execution-cycles="${GENEROUS_BOUND}"
    --tcc-bound-recovery-commit-cycles="${GENEROUS_BOUND}"
    --tcc-logical-response-bound-check
    --tcc-bound-logical-retry-gap-cycles="${GENEROUS_BOUND}"
    --tcc-enforce-logical-retry-gap-deadline
    --tcc-compose-logical-attempt-bound
    --tcc-enforce-logical-execution-deadline
    --tcc-bound-logical-execution-cycles="${GENEROUS_BOUND}"
    --tcc-enforce-logical-terminal-pretoken-deadline
    --tcc-bound-logical-terminal-pretoken-cycles="${GENEROUS_BOUND}"
    --tcc-token-hold-bound-check
    --tcc-fail-stop-protected-service-deadlines
    --tcc-bound-collect-cycles-per-line="${GENEROUS_BOUND}"
    --tcc-bound-install-cycles-per-line="${GENEROUS_BOUND}"
    --tcc-bound-l1-ack-cycles-per-message="${GENEROUS_BOUND}"
    --tcc-bound-release-cycles-per-line="${GENEROUS_BOUND}"
    --tcc-bound-control-cycles="${GENEROUS_BOUND}"
)

run_case()
{
    local name=$1
    local binary=$2
    shift 2
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        "${common_args[@]}" "$@" --cmd="${binary}" \
        > "${out}/console.log" 2>&1
}

# Same workload and memory model; only the protected-memory flag differs.
run_case baseline_memory_contention \
    "${GEM5_ROOT}/tests/tm/tcc_memory_queue_contention_v25"
baseline_stats=${RESULT_ROOT}/baseline_memory_contention/stats.txt
grep -q '^PASS: disjoint ordinary and commit memory streams completed' \
    "${RESULT_ROOT}/baseline_memory_contention/console.log"
test "$(stat_sum "${baseline_stats}" m_tm_commits)" -gt 0
test "$(stat_sum "${baseline_stats}" priorityMemRequests)" -eq 0
test "$(stat_sum "${baseline_stats}" ordinaryMemRequests)" -gt 0

run_case protected_memory_contention \
    "${GEM5_ROOT}/tests/tm/tcc_memory_queue_contention_v25" \
    --tcc-protected-commit-memory
protected_stats=${RESULT_ROOT}/protected_memory_contention/stats.txt
grep -q '^PASS: disjoint ordinary and commit memory streams completed' \
    "${RESULT_ROOT}/protected_memory_contention/console.log"
test "$(stat_sum "${protected_stats}" m_tm_commits)" -gt 0
test "$(stat_sum "${protected_stats}" priorityMemRequests)" -gt 0
test "$(stat_sum "${protected_stats}" priorityMemOverOrdinary)" -gt 0
test "$(stat_sum "${protected_stats}" maxPriorityMemQueueDelayCycles)" -gt 0

run_case protected_two_core_conflict \
    "${GEM5_ROOT}/tests/tm/tcc_commit_ready_conflict_v25" \
    --tcc-protected-commit-memory
conflict_stats=${RESULT_ROOT}/protected_two_core_conflict/stats.txt
grep -q '^PASS: earlier commit-ready reader was bounded then restarted' \
    "${RESULT_ROOT}/protected_two_core_conflict/console.log"
test "$(stat_sum "${conflict_stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${conflict_stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${conflict_stats}" priorityMemRequests)" -gt 0

# Admission control: the flag is a certificate request, not a best-effort hint.
out=${RESULT_ROOT}/missing_isolation_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 --num-dirs=1 \
    --mem-type=SimpleMemory --tcc-protected-commit-memory \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
test "${status}" -ne 124
grep -q 'TCC protected commit memory requires --tcc-isolated-commit-network' \
    "${out}/console.log"

out=${RESULT_ROOT}/wrong_memory_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 --num-dirs=1 \
    --network=simple --topology=Crossbar --simple-physical-channels \
    --tcc-isolated-commit-network --tcc-protected-commit-memory \
    --tcc-fail-stop-protected-service-deadlines \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
test "${status}" -ne 124
grep -q 'TCC protected commit memory requires --mem-type=SimpleMemory' \
    "${out}/console.log"

out=${RESULT_ROOT}/multi_directory_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 --num-dirs=2 \
    --mem-type=SimpleMemory \
    --network=simple --topology=Crossbar --simple-physical-channels \
    --tcc-isolated-commit-network --tcc-protected-commit-memory \
    --tcc-fail-stop-protected-service-deadlines \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
test "${status}" -ne 124
grep -q 'TCC protected commit memory currently requires --num-dirs=1' \
    "${out}/console.log"

summary=${RESULT_ROOT}/summary.tsv
printf 'mode\tsimTicks\tcommits\taborts\tcommit_wait_cycles\tmax_commit_wait_cycles\tmax_install_wait_cycles\tordinary_mem\tpriority_mem\tpriority_over_ordinary\tpriority_backpressure\tmax_priority_queue_cycles\n' \
    > "${summary}"
for mode in baseline_memory_contention protected_memory_contention; do
    stats=${RESULT_ROOT}/${mode}/stats.txt
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "${mode}" \
        "$(stat_one "${stats}" simTicks)" \
        "$(stat_sum "${stats}" m_tm_commits)" \
        "$(stat_sum "${stats}" m_tm_aborts)" \
        "$(stat_sum "${stats}" m_tm_commit_wait_cycles)" \
        "$(stat_max "${stats}" m_tm_max_commit_wait_cycles)" \
        "$(stat_max "${stats}" m_tcc_max_commit_install_wait_cycles)" \
        "$(stat_sum "${stats}" ordinaryMemRequests)" \
        "$(stat_sum "${stats}" priorityMemRequests)" \
        "$(stat_sum "${stats}" priorityMemOverOrdinary)" \
        "$(stat_sum "${stats}" priorityMemBackpressure)" \
        "$(stat_sum "${stats}" maxPriorityMemQueueDelayCycles)" \
        >> "${summary}"
done

cat "${summary}"
echo 'PASS paired baseline: default path remains the ordinary memory queue'
echo 'PASS protected contention: commit memory requests use and win priority service'
echo 'PASS protected conflict: commit/abort/retry correctness is preserved'
echo 'PASS missing-isolation negative: incomplete profile is rejected'
echo 'PASS wrong-memory negative: variable DRAM service is rejected'
echo 'PASS multi-directory negative: unsupported topology is rejected'
echo 'TCC protected commit memory matrix: 6/6 PASS'
