#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_logical_response_bound}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000000}

arbiter_binary=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25
arbiter_source=${GEM5_ROOT}/tests/tm/tcc_arbiter_pthread_v25.c
conflict_binary=${GEM5_ROOT}/tests/tm/tcc_repeat_read_conflict_v25
config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

gcc -O2 -static -pthread -I "${GEM5_ROOT}/include" \
    "${arbiter_source}" -o "${arbiter_binary}"
make -C "${GEM5_ROOT}/tests/tm" tcc_repeat_read_conflict_v25

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

run_arbiter_case()
{
    local name=$1
    local cores=$2
    local retry_bound=$3
    local attempt_bound=$4
    local gap_bound=$5
    local recovery_bound=$6
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus="${cores}" \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-retry-abort-bound-check \
        --tcc-bound-retry-aborts="${retry_bound}" \
        --tcc-enforce-retry-abort-bound \
        --tcc-retry-recovery-timing-check \
        --tcc-bound-recovery-pretoken-cycles="${recovery_bound}" \
        --tcc-bound-recovery-token-wait-cycles="${recovery_bound}" \
        --tcc-bound-recovery-execution-cycles="${recovery_bound}" \
        --tcc-bound-recovery-commit-cycles="${recovery_bound}" \
        --tcc-logical-response-bound-check \
        --tcc-bound-logical-attempt-cycles="${attempt_bound}" \
        --tcc-bound-logical-retry-gap-cycles="${gap_bound}" \
        --cmd="${arbiter_binary}" --options="${cores}" \
        > "${out}/console.log" 2>&1
    grep -q "^PASS: ${cores} threads completed 32 independent transactions each" \
        "${out}/console.log"
}

run_conflict_case()
{
    local name=$1
    local attempt_bound=$2
    local gap_bound=$3
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-retry-abort-bound-check \
        --tcc-bound-retry-aborts=1 \
        --tcc-enforce-retry-abort-bound \
        --tcc-retry-recovery-timing-check \
        --tcc-bound-recovery-pretoken-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-token-wait-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-execution-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-commit-cycles="${GENEROUS_BOUND}" \
        --tcc-logical-response-bound-check \
        --tcc-bound-logical-attempt-cycles="${attempt_bound}" \
        --tcc-bound-logical-retry-gap-cycles="${gap_bound}" \
        --cmd="${conflict_binary}" \
        > "${out}/console.log" 2>&1
    grep -q '^PASS: conflict restarted before a mixed-version reread' \
        "${out}/console.log"
}

check_exact_sum()
{
    local stats=$1
    local attempts gaps recovery logical
    attempts=$(stat_sum "${stats}" m_tcc_logical_attempt_cycles)
    gaps=$(stat_sum "${stats}" m_tcc_logical_retry_gap_cycles)
    recovery=$(stat_sum "${stats}" m_tcc_retry_recovery_total_cycles)
    logical=$(stat_sum "${stats}" m_tcc_logical_response_cycles)
    test "$((attempts + gaps + recovery))" -eq "${logical}"
}

run_arbiter_case ordinary_positive 3 1 \
    "${GENEROUS_BOUND}" "${GENEROUS_BOUND}" "${GENEROUS_BOUND}"
stats=${RESULT_ROOT}/ordinary_positive/stats.txt
test "$(stat_sum "${stats}" m_tm_commits)" -eq 96
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_response_samples)" -eq 96
test "$(stat_sum "${stats}" m_tcc_logical_response_ordinary_samples)" -eq 96
test "$(stat_sum "${stats}" m_tcc_logical_response_recovery_samples)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_checks)" -eq 96
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_bound_checks)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_response_accounting_violations)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_response_bound_violations)" -eq 0
check_exact_sum "${stats}"

run_conflict_case conflict_positive "${GENEROUS_BOUND}" "${GENEROUS_BOUND}"
stats=${RESULT_ROOT}/conflict_positive/stats.txt
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_response_samples)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_response_ordinary_samples)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_response_recovery_samples)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_checks)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_bound_checks)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_response_accounting_checks)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_response_accounting_violations)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_response_bound_violations)" -eq 0
check_exact_sum "${stats}"

run_arbiter_case attempt_negative 2 1 0 \
    "${GENEROUS_BOUND}" "${GENEROUS_BOUND}"
stats=${RESULT_ROOT}/attempt_negative/stats.txt
test "$(stat_sum "${stats}" m_tm_commits)" -eq 64
test "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_violations)" -eq 64
test "$(stat_sum "${stats}" m_tcc_logical_response_bound_violations)" -eq 0

run_conflict_case gap_negative "${GENEROUS_BOUND}" 0
stats=${RESULT_ROOT}/gap_negative/stats.txt
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_bound_violations)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_response_bound_violations)" -eq 0

run_arbiter_case immediate_positive 3 0 \
    "${GENEROUS_BOUND}" "${GENEROUS_BOUND}" "${GENEROUS_BOUND}"
stats=${RESULT_ROOT}/immediate_positive/stats.txt
test "$(stat_sum "${stats}" m_tm_commits)" -eq 96
test "$(stat_sum "${stats}" m_tcc_logical_response_samples)" -eq 96
test "$(stat_sum "${stats}" m_tcc_logical_response_recovery_samples)" -eq 96
test "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_checks)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_bound_checks)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_response_accounting_violations)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_response_bound_violations)" -eq 0
check_exact_sum "${stats}"

run_arbiter_case total_negative 2 0 0 0 0
stats=${RESULT_ROOT}/total_negative/stats.txt
test "$(stat_sum "${stats}" m_tm_commits)" -eq 64
test "$(stat_sum "${stats}" m_tcc_logical_response_samples)" -eq 64
test "$(stat_sum "${stats}" m_tcc_logical_response_bound_violations)" -eq 64
test "$(stat_sum "${stats}" m_tcc_logical_response_accounting_violations)" -eq 0

printf 'PASS ordinary logical responses: samples=96 violations=0\n'
printf 'PASS conflict logical response: ordinary=1 recovery=1 aborts=1\n'
printf 'PASS attempt negative control: violations=64\n'
printf 'PASS retry-gap negative control: violations=1\n'
printf 'PASS immediate recovery responses: samples=96 violations=0\n'
printf 'PASS total-bound negative control: violations=64\n'
