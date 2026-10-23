#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../../.." && pwd)}
STAMP_ROOT=${STAMP_ROOT:?set STAMP_ROOT to the patched STAMP root}
OUT_ROOT=${OUT_ROOT:-${GEM5_ROOT}/results/stamp_predictable_profile}
BENCHMARKS=${BENCHMARKS:-"kmeans genome ssca2"}
CORES=${CORES:-"4 8 16"}
TIMEOUT=${TIMEOUT:-10m}
BOUND=${BOUND:-1000000000}
RUN=${RUN:-1}
RETRY_ABORT_BOUND=${RETRY_ABORT_BOUND:-1}
REQUIRE_ZERO_OVERFLOW=${REQUIRE_ZERO_OVERFLOW:-0}
TCC_WRITE_BUFFER_BYTES=${TCC_WRITE_BUFFER_BYTES:-8192}
TCC_WRITE_SET_LINES=${TCC_WRITE_SET_LINES:-128}
TCC_READ_SET_LINES=${TCC_READ_SET_LINES:-192}
RECOVERY_PRETOKEN_BOUND=${RECOVERY_PRETOKEN_BOUND:-${BOUND}}
RECOVERY_TOKEN_WAIT_BOUND=${RECOVERY_TOKEN_WAIT_BOUND:-${BOUND}}
RECOVERY_EXECUTION_BOUND=${RECOVERY_EXECUTION_BOUND:-${BOUND}}
RECOVERY_COMMIT_BOUND=${RECOVERY_COMMIT_BOUND:-${BOUND}}
LOGICAL_RETRY_GAP_BOUND=${LOGICAL_RETRY_GAP_BOUND:-${BOUND}}
IFETCH_RESPONSE_BOUND=${IFETCH_RESPONSE_BOUND:-${BOUND}}
DATA_RESPONSE_BOUND=${DATA_RESPONSE_BOUND:-${BOUND}}
LOGICAL_EXECUTION_BOUND=${LOGICAL_EXECUTION_BOUND:-${BOUND}}
LOGICAL_TERMINAL_PRETOKEN_BOUND=${LOGICAL_TERMINAL_PRETOKEN_BOUND:-${BOUND}}
RELEASE_TO_GRANT_BOUND=${RELEASE_TO_GRANT_BOUND:-${BOUND}}
IDLE_HEAD_TO_GRANT_BOUND=${IDLE_HEAD_TO_GRANT_BOUND:-${BOUND}}
COLLECT_PER_LINE_BOUND=${COLLECT_PER_LINE_BOUND:-${BOUND}}
INSTALL_PER_LINE_BOUND=${INSTALL_PER_LINE_BOUND:-${BOUND}}
L1_ACK_PER_MESSAGE_BOUND=${L1_ACK_PER_MESSAGE_BOUND:-${BOUND}}
RELEASE_PER_LINE_BOUND=${RELEASE_PER_LINE_BOUND:-${BOUND}}
CONTROL_BOUND=${CONTROL_BOUND:-${BOUND}}
COMMIT_PREPARE_RETRY_BUDGET=${COMMIT_PREPARE_RETRY_BUDGET:-1}

sum_stat()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" { total += $2 }
        END { printf "%.0f", total + 0 }' "$1"
}

max_stat()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" && $2 > maximum { maximum = $2 }
        END { printf "%.0f", maximum + 0 }' "$1"
}

profile_args=(
    --tcc-write-buffer-bytes="${TCC_WRITE_BUFFER_BYTES}"
    --tcc-write-set-lines="${TCC_WRITE_SET_LINES}"
    --tcc-read-set-lines="${TCC_READ_SET_LINES}"
    --num-dirs=1
    --mem-type=SimpleMemory
    --tcc-simple-memory-bandwidth=1GiB/s
    --network=simple
    --topology=Crossbar
    --simple-physical-channels
    --tcc-isolated-commit-network
    --tcc-protected-commit-memory
    --tcc-event-driven-commit
    --tcc-retry-abort-bound-check
    --tcc-bound-retry-aborts="${RETRY_ABORT_BOUND}"
    --tcc-enforce-retry-abort-bound
    --tcc-retry-recovery-timing-check
    --tcc-bound-recovery-pretoken-cycles="${RECOVERY_PRETOKEN_BOUND}"
    --tcc-bound-recovery-token-wait-cycles="${RECOVERY_TOKEN_WAIT_BOUND}"
    --tcc-bound-recovery-execution-cycles="${RECOVERY_EXECUTION_BOUND}"
    --tcc-bound-recovery-commit-cycles="${RECOVERY_COMMIT_BOUND}"
    --tcc-logical-response-bound-check
    --tcc-bound-logical-retry-gap-cycles="${LOGICAL_RETRY_GAP_BOUND}"
    --tcc-enforce-logical-retry-gap-deadline
    --tcc-abort-drain-bound-check
    --tcc-bound-ifetch-response-cycles="${IFETCH_RESPONSE_BOUND}"
    --tcc-bound-data-response-cycles="${DATA_RESPONSE_BOUND}"
    --tcc-compose-logical-attempt-bound
    --tcc-enforce-logical-execution-deadline
    --tcc-bound-logical-execution-cycles="${LOGICAL_EXECUTION_BOUND}"
    --tcc-enforce-logical-terminal-pretoken-deadline
    --tcc-bound-logical-terminal-pretoken-cycles="${LOGICAL_TERMINAL_PRETOKEN_BOUND}"
    --tcc-token-hold-bound-check
    --tcc-fifo-wcl-bound-check
    --tcc-fifo-end-to-end-bound-check
    --tcc-bounded-commit-prepare
    --tcc-commit-prepare-retry-budget="${COMMIT_PREPARE_RETRY_BUDGET}"
    --tcc-enforce-release-to-grant-deadline
    --tcc-bound-release-to-grant-cycles="${RELEASE_TO_GRANT_BOUND}"
    --tcc-enforce-idle-head-to-grant-deadline
    --tcc-bound-idle-head-to-grant-cycles="${IDLE_HEAD_TO_GRANT_BOUND}"
    --tcc-fail-stop-protected-service-deadlines
    --tcc-bound-collect-cycles-per-line="${COLLECT_PER_LINE_BOUND}"
    --tcc-bound-install-cycles-per-line="${INSTALL_PER_LINE_BOUND}"
    --tcc-bound-l1-ack-cycles-per-message="${L1_ACK_PER_MESSAGE_BOUND}"
    --tcc-bound-release-cycles-per-line="${RELEASE_PER_LINE_BOUND}"
    --tcc-bound-control-cycles="${CONTROL_BOUND}"
)
printf -v extra_args '%q ' "${profile_args[@]}"

runner_status=0
if [[ "${RUN}" == 1 ]]; then
    set +e
    STAMP_ROOT="${STAMP_ROOT}" OUT_ROOT="${OUT_ROOT}" MODE=fifo \
        BENCHMARKS="${BENCHMARKS}" CORES="${CORES}" TIMEOUT="${TIMEOUT}" \
        EXTRA_GEM5_ARGS="${extra_args}" \
        "${SCRIPT_DIR}/run_stamp_all_basic.sh"
    runner_status=$?
    set -e
fi

violation_stats=(
    m_tcc_retry_abort_bound_violations
    m_tcc_retry_recovery_phase_accounting_violations
    m_tcc_retry_recovery_phase_bound_violations
    m_tcc_retry_recovery_total_bound_violations
    m_tcc_logical_response_accounting_violations
    m_tcc_logical_response_bound_violations
    m_tcc_logical_attempt_bound_violations
    m_tcc_logical_attempt_phase_accounting_violations
    m_tcc_logical_retry_gap_bound_violations
    m_tcc_logical_retry_gap_phase_accounting_violations
    m_tcc_retry_suspend_classification_violations
    m_tcc_abort_ifetch_response_bound_violations
    m_tcc_abort_data_response_bound_violations
    m_tcc_logical_retry_gap_deadline_misses
    m_tcc_logical_execution_deadline_aborts
    m_tcc_logical_terminal_pretoken_deadline_aborts
    m_tcc_token_hold_phase_bound_violations
    m_tcc_fifo_handoff_deadline_aborts
    m_tcc_idle_head_deadline_aborts
    m_tcc_fifo_wcl_bound_violations
    m_tcc_fifo_e2e_bound_violations
)

predictable=${OUT_ROOT}/predictability.tsv
printf 'benchmark\tcores\tvalidation\tsimTicks\tcommits\taborts\tdeadline_aborts\tviolations\tcoverage_errors\tconfigured_logical_response\tconfigured_recovery\tconfigured_token_hold\tmax_logical_response\tmax_recovery\tmax_checked_token_hold\tmax_collect\tmax_install\tmax_release\tordinary_hold_checks\trecovery_hold_exclusions\toverflow_hold_exclusions\tprotected_token_arms\tprotected_token_completions\tprotected_token_cancellations\tprotected_phase_arms\tprotected_phase_completions\tprotected_phase_cancellations\tsame_line_blocks\tmax_same_line_drain_acks\tread_overflows\twrite_overflows\toverflow_serialized_transactions\tretry_gap_checks\tretry_gap_phase_checks\tmax_retry_gap_dispatch\tmax_retry_gap_scheduled\tmax_retry_gap_suspend\tmax_retry_gap_sequencer_wait\tsuspend_class_checks\tsuspend_total\tsuspend_running\tsuspend_fault\tsuspend_translation\tsuspend_icache_retry\tsuspend_icache_response\tsuspend_dcache_retry\tsuspend_dcache_response\tsuspend_idle_other\tconfigured_ifetch_response\tconfigured_data_response\tifetch_response_checks\tifetch_response_violations\tmax_ifetch_response\tdata_response_checks\tdata_response_violations\tmax_data_response\tabort_drain_uncovered_gaps\tabort_drain_uncovered_cycles\n' \
    > "${predictable}"

expected=0
passed=0
failed=0
for app in ${BENCHMARKS}; do
    for cores in ${CORES}; do
        expected=$((expected + 1))
        out=${OUT_ROOT}/${app}_fifo_p${cores}
        if [[ ! -s "${out}/stats.txt" || ! -s "${out}/validation.status" ||
              "$(cat "${out}/validation.status" 2>/dev/null || true)" != PASS ]]; then
            printf '%s\t%s\tFAIL' "${app}" "${cores}" >> "${predictable}"
            for _ in $(seq 1 55); do printf '\tNA' >> "${predictable}"; done
            printf '\n' >> "${predictable}"
            failed=$((failed + 1))
            continue
        fi
        stats=${out}/stats.txt
        violations=0
        for stat in "${violation_stats[@]}"; do
            violations=$((violations + $(sum_stat "${stats}" "${stat}")))
        done
        deadline_aborts=$(sum_stat "${stats}" m_tm_deadline_aborts)
        commits=$(sum_stat "${stats}" m_tm_commits)
        ordinary_hold_checks=$(sum_stat "${stats}" m_tcc_token_hold_bound_checks)
        recovery_hold_exclusions=$(sum_stat \
            "${stats}" m_tcc_token_hold_bound_retry_recovery_exclusions)
        overflow_hold_exclusions=$(sum_stat \
            "${stats}" m_tcc_token_hold_bound_overflow_exclusions)
        protected_token_arms=$(sum_stat \
            "${stats}" m_tcc_protected_token_deadline_arms)
        protected_token_completions=$(sum_stat \
            "${stats}" m_tcc_protected_token_deadline_completions)
        protected_token_cancellations=$(sum_stat \
            "${stats}" m_tcc_protected_token_deadline_cancellations)
        protected_phase_arms=$(sum_stat \
            "${stats}" m_tcc_protected_service_phase_deadline_arms)
        protected_phase_completions=$(sum_stat \
            "${stats}" m_tcc_protected_service_phase_deadline_completions)
        protected_phase_cancellations=$(sum_stat \
            "${stats}" m_tcc_protected_service_phase_deadline_cancellations)
        read_overflows=$(sum_stat "${stats}" m_tcc_read_overflows)
        write_overflows=$(sum_stat "${stats}" m_tcc_write_overflows)
        overflow_serialized_transactions=$(sum_stat \
            "${stats}" m_tcc_overflow_serialized_transactions)
        retry_gap_checks=$(sum_stat \
            "${stats}" m_tcc_logical_retry_gap_bound_checks)
        retry_gap_phase_checks=$(sum_stat \
            "${stats}" m_tcc_logical_retry_gap_phase_accounting_checks)
        suspend_class_checks=$(sum_stat \
            "${stats}" m_tcc_retry_suspend_classification_checks)
        suspend_total=$(sum_stat \
            "${stats}" m_tcc_logical_retry_gap_suspend_cycles)
        suspend_class_total=0
        for stat in \
            m_tcc_retry_suspend_running_cycles \
            m_tcc_retry_suspend_fault_cycles \
            m_tcc_retry_suspend_translation_cycles \
            m_tcc_retry_suspend_icache_retry_cycles \
            m_tcc_retry_suspend_icache_response_cycles \
            m_tcc_retry_suspend_dcache_retry_cycles \
            m_tcc_retry_suspend_dcache_response_cycles \
            m_tcc_retry_suspend_idle_other_cycles; do
            suspend_class_total=$((suspend_class_total + \
                $(sum_stat "${stats}" "${stat}")))
        done
        abort_drain_uncovered_gaps=$(sum_stat \
            "${stats}" m_tcc_abort_drain_uncovered_gaps)
        coverage_errors=0
        if (( commits != ordinary_hold_checks + recovery_hold_exclusions +
              overflow_hold_exclusions )); then
            coverage_errors=$((coverage_errors + 1))
        fi
        if (( protected_token_arms != protected_token_completions +
              protected_token_cancellations )); then
            coverage_errors=$((coverage_errors + 1))
        fi
        if (( protected_phase_arms != protected_phase_completions +
              protected_phase_cancellations )); then
            coverage_errors=$((coverage_errors + 1))
        fi
        if (( retry_gap_checks != retry_gap_phase_checks )); then
            coverage_errors=$((coverage_errors + 1))
        fi
        if (( retry_gap_phase_checks != suspend_class_checks ||
              suspend_total != suspend_class_total )); then
            coverage_errors=$((coverage_errors + 1))
        fi
        if (( abort_drain_uncovered_gaps != 0 )); then
            coverage_errors=$((coverage_errors + 1))
        fi
        validation=PASS
        if (( violations != 0 || deadline_aborts != 0 ||
              coverage_errors != 0 )); then
            validation=FAIL
        fi
        if (( REQUIRE_ZERO_OVERFLOW != 0 &&
              (read_overflows != 0 || write_overflows != 0 ||
               overflow_serialized_transactions != 0) )); then
            validation=FAIL
        fi
        row=(
            "${app}" "${cores}" "${validation}" \
            "$(awk '$1=="simTicks" {printf "%.0f", $2; exit}' "${stats}")" \
            "${commits}" \
            "$(sum_stat "${stats}" m_tm_aborts)" \
            "${deadline_aborts}" "${violations}" "${coverage_errors}" \
            "$(max_stat "${stats}" m_tcc_configured_logical_response_bound_cycles)" \
            "$(max_stat "${stats}" m_tcc_configured_recovery_total_bound_cycles)" \
            "$(max_stat "${stats}" m_tcc_configured_token_hold_bound_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_logical_response_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_retry_recovery_total_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_checked_token_hold_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_checked_collect_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_checked_install_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_checked_release_cycles)" \
            "${ordinary_hold_checks}" "${recovery_hold_exclusions}" \
            "${overflow_hold_exclusions}" \
            "${protected_token_arms}" "${protected_token_completions}" \
            "${protected_token_cancellations}" \
            "${protected_phase_arms}" "${protected_phase_completions}" \
            "${protected_phase_cancellations}" \
            "$(sum_stat "${stats}" tccSameLineCommitBlocks)" \
            "$(max_stat "${stats}" maxTccSameLineCommitDrainAcks)" \
            "${read_overflows}" "${write_overflows}" \
            "${overflow_serialized_transactions}" \
            "${retry_gap_checks}" "${retry_gap_phase_checks}" \
            "$(max_stat "${stats}" m_tcc_max_logical_retry_gap_dispatch_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_logical_retry_gap_scheduled_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_logical_retry_gap_suspend_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_logical_retry_gap_sequencer_wait_cycles)" \
            "${suspend_class_checks}" "${suspend_total}" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_running_cycles)" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_fault_cycles)" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_translation_cycles)" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_icache_retry_cycles)" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_icache_response_cycles)" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_dcache_retry_cycles)" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_dcache_response_cycles)" \
            "$(sum_stat "${stats}" m_tcc_retry_suspend_idle_other_cycles)" \
            "$(max_stat "${stats}" m_tcc_configured_ifetch_response_bound_cycles)" \
            "$(max_stat "${stats}" m_tcc_configured_data_response_bound_cycles)" \
            "$(sum_stat "${stats}" m_tcc_abort_ifetch_response_bound_checks)" \
            "$(sum_stat "${stats}" m_tcc_abort_ifetch_response_bound_violations)" \
            "$(max_stat "${stats}" m_tcc_max_abort_ifetch_response_cycles)" \
            "$(sum_stat "${stats}" m_tcc_abort_data_response_bound_checks)" \
            "$(sum_stat "${stats}" m_tcc_abort_data_response_bound_violations)" \
            "$(max_stat "${stats}" m_tcc_max_abort_data_response_cycles)" \
            "${abort_drain_uncovered_gaps}" \
            "$(sum_stat "${stats}" m_tcc_abort_drain_uncovered_cycles)"
        )
        (IFS=$'\t'; printf '%s\n' "${row[*]}") >> "${predictable}"
        if [[ "${validation}" == PASS ]]; then
            passed=$((passed + 1))
        else
            failed=$((failed + 1))
        fi
    done
done

cat "${predictable}"
echo "SUMMARY passed=${passed} failed=${failed} expected=${expected} runner_status=${runner_status}"
if (( failed != 0 || runner_status != 0 )); then
    exit 1
fi
echo "PASS ${passed}/${expected}: STAMP application oracles and predictable-profile contracts"
