#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_execution_deadline}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000000}
DEADLINE_BOUND=${DEADLINE_BOUND:-2}

config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_empty_commit_v25 \
    tcc_empty_recovery_v25 \
    tcc_transactional_rmw_v25 \
    tcc_repeat_read_conflict_v25 \
    tm_smoke_v25

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

common_args=(
    --ruby
    --cpu-type=TimingSimpleCPU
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
    --tcc-bound-logical-attempt-cycles="${GENEROUS_BOUND}"
    --tcc-bound-logical-retry-gap-cycles="${GENEROUS_BOUND}"
    --tcc-enforce-logical-execution-deadline
)

run_case()
{
    local name=$1
    local cpus=$2
    local bound=$3
    local binary=$4
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        "${common_args[@]}" \
        --num-cpus="${cpus}" \
        --tcc-bound-logical-execution-cycles="${bound}" \
        --cmd="${binary}" \
        > "${out}/console.log" 2>&1
}

run_case on_time 1 "${GENEROUS_BOUND}" \
    "${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25"
stats=${RESULT_ROOT}/on_time/stats.txt
grep -q '^PASS: empty and following nonempty commits completed correctly' \
    "${RESULT_ROOT}/on_time/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_arms)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_met_commits)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_aborts)" -eq 0

run_case watchdog_recovery 1 "${DEADLINE_BOUND}" \
    "${GEM5_ROOT}/tests/tm/tcc_transactional_rmw_v25"
stats=${RESULT_ROOT}/watchdog_recovery/stats.txt
grep -q '^PASS: transactional RMW remained private until commit' \
    "${RESULT_ROOT}/watchdog_recovery/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 1
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_arms)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_event_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_synchronous_aborts)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_recovery_exclusions)" -eq 1
test "$(stat_sum "${stats}" m_tcc_retry_bound_recovery_acquisitions)" -eq 1

run_case empty_recovery 1 "${DEADLINE_BOUND}" \
    "${GEM5_ROOT}/tests/tm/tcc_empty_recovery_v25"
stats=${RESULT_ROOT}/empty_recovery/stats.txt
grep -q '^PASS: empty deadline recovery acquired the token and committed' \
    "${RESULT_ROOT}/empty_recovery/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 1
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_arms)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_recovery_exclusions)" -eq 1
test "$(stat_sum "${stats}" m_tcc_retry_bound_recovery_acquisitions)" -eq 1

run_case conflict_cancellation 2 "${GENEROUS_BOUND}" \
    "${GEM5_ROOT}/tests/tm/tcc_repeat_read_conflict_v25"
stats=${RESULT_ROOT}/conflict_cancellation/stats.txt
grep -q '^PASS: conflict restarted before a mixed-version reread' \
    "${RESULT_ROOT}/conflict_cancellation/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tm_conflict_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_arms)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_cancellations)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_aborts)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_recovery_exclusions)" -eq 1

run_case explicit_abort 1 "${GENEROUS_BOUND}" \
    "${GEM5_ROOT}/tests/tm/tm_smoke_v25"
stats=${RESULT_ROOT}/explicit_abort/stats.txt
grep -q '^PASS: TM buffering, abort, read-own-write and commit' \
    "${RESULT_ROOT}/explicit_abort/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 1
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_arms)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_met_commits)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_cancellations)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_execution_deadline_aborts)" -eq 0

printf 'PASS on-time commit: arms=2, met=2, aborts=0\n'
printf 'PASS watchdog recovery: deadline abort=1, recovery commit=1\n'
printf 'PASS empty recovery: token acquisition=1, recovery commit=1\n'
printf 'PASS conflict cancellation: conflict abort=1, cancellation=1\n'
printf 'PASS explicit abort: cancellation=1, deadline aborts=0\n'
