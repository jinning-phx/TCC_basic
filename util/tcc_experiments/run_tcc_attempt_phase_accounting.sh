#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-$(cd "$(dirname "$0")/../.." && pwd)}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_attempt_phase_accounting}
MATRIX_ROOT=${RESULT_ROOT}/logical_matrix

stat_sum()
{
    local stats=$1
    local suffix=$2
    awk -v suffix=".${suffix}" '
        $1 ~ suffix "$" { sum += $2 }
        END { printf "%.0f\n", sum + 0 }
    ' "${stats}"
}

check_exact_decomposition()
{
    local case_name=$1
    local stats=${MATRIX_ROOT}/${case_name}/stats.txt
    local total execution terminal pretoken posttoken samples checks violations
    local split_checks split_violations
    total=$(stat_sum "${stats}" m_tcc_logical_attempt_cycles)
    execution=$(stat_sum "${stats}" m_tcc_logical_attempt_execution_cycles)
    terminal=$(stat_sum "${stats}" m_tcc_logical_attempt_terminal_cycles)
    pretoken=$(stat_sum \
        "${stats}" m_tcc_logical_attempt_terminal_pretoken_cycles)
    posttoken=$(stat_sum \
        "${stats}" m_tcc_logical_attempt_terminal_posttoken_cycles)
    samples=$(stat_sum "${stats}" m_tcc_logical_attempt_phase_samples)
    checks=$(stat_sum \
        "${stats}" m_tcc_logical_attempt_phase_accounting_checks)
    violations=$(stat_sum \
        "${stats}" m_tcc_logical_attempt_phase_accounting_violations)
    split_checks=$(stat_sum \
        "${stats}" m_tcc_logical_attempt_terminal_split_checks)
    split_violations=$(stat_sum \
        "${stats}" m_tcc_logical_attempt_terminal_split_violations)

    test "${samples}" -eq \
        "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_checks)"
    test "${checks}" -eq "${samples}"
    test "${violations}" -eq 0
    test $((execution + terminal)) -eq "${total}"
    test "${split_checks}" -eq "${samples}"
    test "${split_violations}" -eq 0
    test $((pretoken + posttoken)) -eq "${terminal}"
    echo "PASS ${case_name}: samples=${samples} execution=${execution} "\
         "pretoken=${pretoken} posttoken=${posttoken} "\
         "terminal=${terminal} total=${total}"
}

mkdir -p "${RESULT_ROOT}"
RESULT_ROOT="${MATRIX_ROOT}" \
    "${GEM5_ROOT}/util/tcc_experiments/run_tcc_logical_response_bound.sh"

check_exact_decomposition ordinary_positive
check_exact_decomposition conflict_positive
check_exact_decomposition attempt_negative
check_exact_decomposition gap_negative

conflict_stats=${MATRIX_ROOT}/conflict_positive/stats.txt
test "$(stat_sum "${conflict_stats}" \
    m_tcc_logical_attempt_blocked_by_conflict)" -eq 1
test "$(stat_sum "${conflict_stats}" \
    m_tcc_logical_attempt_abort_before_commit)" -eq 1
test "$(stat_sum "${conflict_stats}" \
    m_tcc_logical_attempt_commit_terminals)" -eq 1

# With R=0 every measured response is the serialized recovery attempt.  It is
# deliberately excluded from A, whose P/W/E/C decomposition is checked by the
# recovery-timing matrix instead.
for recovery_case in immediate_positive total_negative; do
    stats=${MATRIX_ROOT}/${recovery_case}/stats.txt
    test "$(stat_sum "${stats}" m_tcc_logical_attempt_phase_samples)" -eq 0
done

echo "PASS attempt blocker attribution: one pre-TCOMMIT conflict abort"
echo "PASS recovery exclusion: A samples remain separate from P/W/E/C"
echo "TCC ordinary-attempt phase-accounting matrix: 6/6 PASS"
