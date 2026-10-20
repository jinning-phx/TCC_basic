#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_retry_recovery_timing}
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

run_conflict_case()
{
    local name=$1
    local execution_bound=$2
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
        --tcc-bound-recovery-execution-cycles="${execution_bound}" \
        --tcc-bound-recovery-commit-cycles="${GENEROUS_BOUND}" \
        --cmd="${conflict_binary}" \
        > "${out}/console.log" 2>&1
    grep -q '^PASS: conflict restarted before a mixed-version reread' \
        "${out}/console.log"
}

check_conflict_common()
{
    local name=$1
    local stats=${RESULT_ROOT}/${name}/stats.txt
    test "$(stat_sum "${stats}" m_tm_begins)" -eq 3
    test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
    test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_bound_recovery_commits)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_timing_samples)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_phase_accounting_checks)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_phase_accounting_violations)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_timing_abort_exclusions)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_no_early_token_exclusions)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_phase_bound_checks)" -eq 4
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_total_bound_checks)" -eq 1
}

run_immediate_case()
{
    local out=${RESULT_ROOT}/immediate_r0
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus=3 \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-retry-abort-bound-check \
        --tcc-bound-retry-aborts=0 \
        --tcc-enforce-retry-abort-bound \
        --tcc-retry-recovery-timing-check \
        --tcc-bound-recovery-pretoken-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-token-wait-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-execution-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-commit-cycles="${GENEROUS_BOUND}" \
        --cmd="${arbiter_binary}" --options=3 \
        > "${out}/console.log" 2>&1
    grep -q '^PASS: 3 threads completed 32 independent transactions each' \
        "${out}/console.log"

    local stats=${out}/stats.txt
    test "$(stat_sum "${stats}" m_tm_commits)" -eq 96
    test "$(stat_sum "${stats}" m_tm_aborts)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_timing_samples)" -eq 96
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_phase_accounting_checks)" -eq 96
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_phase_accounting_violations)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_phase_bound_checks)" -eq 384
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_phase_bound_violations)" -eq 0
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_total_bound_checks)" -eq 96
    test "$(stat_sum "${stats}" m_tcc_retry_recovery_total_bound_violations)" -eq 0
}

run_conflict_case conflict_positive "${GENEROUS_BOUND}"
check_conflict_common conflict_positive
positive_stats=${RESULT_ROOT}/conflict_positive/stats.txt
test "$(stat_sum "${positive_stats}" m_tcc_retry_recovery_phase_bound_violations)" -eq 0
test "$(stat_sum "${positive_stats}" m_tcc_retry_recovery_total_bound_violations)" -eq 0

run_conflict_case conflict_execution_negative 0
check_conflict_common conflict_execution_negative
negative_stats=${RESULT_ROOT}/conflict_execution_negative/stats.txt
test "$(stat_sum "${negative_stats}" m_tcc_retry_recovery_execution_bound_violations)" -eq 1
test "$(stat_sum "${negative_stats}" m_tcc_retry_recovery_phase_bound_violations)" -eq 1
test "$(stat_sum "${negative_stats}" m_tcc_retry_recovery_total_bound_violations)" -eq 0
grep -q 'protected-execution phase .* exceeds configured bound 0 cycles' \
    "${RESULT_ROOT}/conflict_execution_negative/console.log"

run_immediate_case

printf 'PASS conflict timing positive: samples=1 phase_violations=0\n'
printf 'PASS execution negative control: execution_violations=1\n'
printf 'PASS immediate timing matrix: samples=96 accounting_violations=0\n'
