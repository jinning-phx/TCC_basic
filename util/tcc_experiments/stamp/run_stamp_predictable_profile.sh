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
    --tcc-bound-retry-aborts=1
    --tcc-enforce-retry-abort-bound
    --tcc-retry-recovery-timing-check
    --tcc-bound-recovery-pretoken-cycles="${BOUND}"
    --tcc-bound-recovery-token-wait-cycles="${BOUND}"
    --tcc-bound-recovery-execution-cycles="${BOUND}"
    --tcc-bound-recovery-commit-cycles="${BOUND}"
    --tcc-logical-response-bound-check
    --tcc-bound-logical-retry-gap-cycles="${BOUND}"
    --tcc-enforce-logical-retry-gap-deadline
    --tcc-compose-logical-attempt-bound
    --tcc-enforce-logical-execution-deadline
    --tcc-bound-logical-execution-cycles="${BOUND}"
    --tcc-enforce-logical-terminal-pretoken-deadline
    --tcc-bound-logical-terminal-pretoken-cycles="${BOUND}"
    --tcc-token-hold-bound-check
    --tcc-enforce-release-to-grant-deadline
    --tcc-bound-release-to-grant-cycles="${BOUND}"
    --tcc-enforce-idle-head-to-grant-deadline
    --tcc-bound-idle-head-to-grant-cycles="${BOUND}"
    --tcc-fail-stop-protected-service-deadlines
    --tcc-bound-collect-cycles-per-line="${BOUND}"
    --tcc-bound-install-cycles-per-line="${BOUND}"
    --tcc-bound-l1-ack-cycles-per-message="${BOUND}"
    --tcc-bound-release-cycles-per-line="${BOUND}"
    --tcc-bound-control-cycles="${BOUND}"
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
    m_tcc_logical_retry_gap_deadline_misses
    m_tcc_logical_execution_deadline_aborts
    m_tcc_logical_terminal_pretoken_deadline_aborts
    m_tcc_token_hold_phase_bound_violations
    m_tcc_fifo_handoff_deadline_aborts
    m_tcc_idle_head_deadline_aborts
)

predictable=${OUT_ROOT}/predictability.tsv
printf 'benchmark\tcores\tvalidation\tsimTicks\tcommits\taborts\tdeadline_aborts\tviolations\tmax_logical_response\tmax_recovery\tmax_token_hold\tmax_collect\tmax_install\tmax_release\tprotected_token_arms\tprotected_token_completions\tprotected_phase_arms\tprotected_phase_completions\tsame_line_blocks\tmax_same_line_drain_acks\n' \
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
            printf '%s\t%s\tFAIL\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\n' \
                "${app}" "${cores}" >> "${predictable}"
            failed=$((failed + 1))
            continue
        fi
        stats=${out}/stats.txt
        violations=0
        for stat in "${violation_stats[@]}"; do
            violations=$((violations + $(sum_stat "${stats}" "${stat}")))
        done
        deadline_aborts=$(sum_stat "${stats}" m_tm_deadline_aborts)
        validation=PASS
        if (( violations != 0 || deadline_aborts != 0 )); then
            validation=FAIL
        fi
        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
            "${app}" "${cores}" "${validation}" \
            "$(awk '$1=="simTicks" {printf "%.0f", $2; exit}' "${stats}")" \
            "$(sum_stat "${stats}" m_tm_commits)" \
            "$(sum_stat "${stats}" m_tm_aborts)" \
            "${deadline_aborts}" "${violations}" \
            "$(max_stat "${stats}" m_tcc_max_logical_response_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_retry_recovery_total_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_token_hold_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_checked_collect_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_checked_install_cycles)" \
            "$(max_stat "${stats}" m_tcc_max_checked_release_cycles)" \
            "$(sum_stat "${stats}" m_tcc_protected_token_deadline_arms)" \
            "$(sum_stat "${stats}" m_tcc_protected_token_deadline_completions)" \
            "$(sum_stat "${stats}" m_tcc_protected_service_phase_deadline_arms)" \
            "$(sum_stat "${stats}" m_tcc_protected_service_phase_deadline_completions)" \
            "$(sum_stat "${stats}" tccSameLineCommitBlocks)" \
            "$(max_stat "${stats}" maxTccSameLineCommitDrainAcks)" \
            >> "${predictable}"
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
