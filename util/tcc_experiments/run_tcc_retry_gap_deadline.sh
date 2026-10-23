#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_retry_gap_deadline}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000000}

conflict_binary=${GEM5_ROOT}/tests/tm/tcc_repeat_read_conflict_v25
config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

make -C "${GEM5_ROOT}/tests/tm" tcc_repeat_read_conflict_v25

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

check_gap_phases()
{
    local stats=$1
    local expected_gap=$2
    local phased=0
    for stat in \
        m_tcc_max_logical_retry_gap_dispatch_cycles \
        m_tcc_max_logical_retry_gap_scheduled_cycles \
        m_tcc_max_logical_retry_gap_suspend_cycles \
        m_tcc_max_logical_retry_gap_sequencer_wait_cycles; do
        phased=$((phased + $(stat_sum "${stats}" "${stat}")))
    done
    test "$(stat_sum "${stats}" \
        m_tcc_logical_retry_gap_phase_accounting_checks)" -eq 1
    test "$(stat_sum "${stats}" \
        m_tcc_logical_retry_gap_phase_accounting_violations)" -eq 0
    test "${phased}" -eq "${expected_gap}"

    local suspend=0
    for stat in \
        m_tcc_retry_suspend_running_cycles \
        m_tcc_retry_suspend_fault_cycles \
        m_tcc_retry_suspend_translation_cycles \
        m_tcc_retry_suspend_icache_retry_cycles \
        m_tcc_retry_suspend_icache_response_cycles \
        m_tcc_retry_suspend_dcache_retry_cycles \
        m_tcc_retry_suspend_dcache_response_cycles \
        m_tcc_retry_suspend_idle_other_cycles; do
        suspend=$((suspend + $(stat_sum "${stats}" "${stat}")))
    done
    test "$(stat_sum "${stats}" \
        m_tcc_retry_suspend_classification_checks)" -eq 1
    test "$(stat_sum "${stats}" \
        m_tcc_retry_suspend_classification_violations)" -eq 0
    test "${suspend}" -eq "$(stat_sum "${stats}" \
        m_tcc_logical_retry_gap_suspend_cycles)"
    test "$(stat_sum "${stats}" \
        m_tcc_abort_ifetch_response_bound_violations)" -eq 0
    test "$(stat_sum "${stats}" \
        m_tcc_abort_data_response_bound_violations)" -eq 0
    test "$(stat_sum "${stats}" \
        m_tcc_abort_drain_uncovered_gaps)" -eq 0
}

run_case()
{
    local name=$1
    local gap_bound=$2
    local backoff=$3
    local extra_delay=$4
    local out=${RESULT_ROOT}/${name}
    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-conflict-backoff-base-cycles="${backoff}" \
        --tcc-conflict-backoff-max-cycles="${backoff}" \
        --tcc-retry-abort-bound-check \
        --tcc-bound-retry-aborts=1 \
        --tcc-enforce-retry-abort-bound \
        --tcc-retry-recovery-timing-check \
        --tcc-bound-recovery-pretoken-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-token-wait-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-execution-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-recovery-commit-cycles="${GENEROUS_BOUND}" \
        --tcc-logical-response-bound-check \
        --tcc-bound-logical-attempt-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-logical-retry-gap-cycles="${gap_bound}" \
        --tcc-enforce-logical-retry-gap-deadline \
        --tcc-abort-drain-bound-check \
        --tcc-bound-ifetch-response-cycles="${GENEROUS_BOUND}" \
        --tcc-bound-data-response-cycles="${GENEROUS_BOUND}" \
        --tcc-test-retry-gap-extra-delay-cycles="${extra_delay}" \
        --cmd="${conflict_binary}" \
        > "${out}/console.log" 2>&1
    grep -q '^PASS: conflict restarted before a mixed-version reread' \
        "${out}/console.log"
}

run_case on_time_no_clamp 4 1 0
stats=${RESULT_ROOT}/on_time_no_clamp/stats.txt
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_arms)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_met_restarts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_misses)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_backoff_clamps)" -eq 0
test "$(stat_sum "${stats}" m_tcc_max_logical_retry_gap_cycles)" -eq 1
check_gap_phases "${stats}" 1

run_case clamped_positive 4 64 0
stats=${RESULT_ROOT}/clamped_positive/stats.txt
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_backoff_clamps)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_met_restarts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_misses)" -eq 0
test "$(stat_sum "${stats}" m_tcc_max_logical_retry_gap_cycles)" -eq 4
check_gap_phases "${stats}" 4

run_case watchdog_negative 4 64 3
stats=${RESULT_ROOT}/watchdog_negative/stats.txt
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_backoff_clamps)" -eq 1
test "$(stat_sum "${stats}" m_tcc_test_retry_gap_delay_activations)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_misses)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_event_misses)" -eq 1
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_deadline_synchronous_misses)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_retry_gap_bound_violations)" -eq 1
test "$(stat_sum "${stats}" m_tcc_max_logical_retry_gap_cycles)" -eq 7
check_gap_phases "${stats}" 7

printf 'PASS on-time restart: gap=1, no clamp, no deadline miss\n'
printf 'PASS clamped restart: requested=64, effective gap=4, no deadline miss\n'
printf 'PASS watchdog negative control: effective gap=7, event miss=1\n'
printf 'PASS retry-gap phase accounting: dispatch + scheduled + suspend + sequencer = total\n'
printf 'PASS safe-suspension accounting: sampled CPU-state cycles = suspend total\n'
