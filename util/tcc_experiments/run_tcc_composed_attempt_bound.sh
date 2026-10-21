#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_composed_attempt_bound}
RUN_TIMEOUT=${RUN_TIMEOUT:-4m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000000}

config=${GEM5_ROOT}/configs/deprecated/example/se.py
gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_empty_commit_v25 \
    tcc_transactional_rmw_v25

stat_sum()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" { total += $2 }
        END { printf "%.0f\n", total + 0 }' "$1"
}

assert_exact_composition()
{
    local stats=$1
    local execution pretoken posttoken attempt response recovery gap retries
    execution=$(stat_sum "${stats}" \
        m_tcc_configured_logical_execution_bound_cycles)
    pretoken=$(stat_sum "${stats}" \
        m_tcc_configured_logical_terminal_pretoken_bound_cycles)
    posttoken=$(stat_sum "${stats}" \
        m_tcc_configured_logical_terminal_posttoken_bound_cycles)
    attempt=$(stat_sum "${stats}" \
        m_tcc_configured_logical_attempt_bound_cycles)
    gap=$(stat_sum "${stats}" \
        m_tcc_configured_logical_retry_gap_bound_cycles)
    recovery=$(stat_sum "${stats}" \
        m_tcc_configured_recovery_total_bound_cycles)
    response=$(stat_sum "${stats}" \
        m_tcc_configured_logical_response_bound_cycles)
    retries=$(stat_sum "${stats}" m_tcc_configured_retry_abort_bound)
    test $((execution + pretoken + posttoken)) -eq "${attempt}"
    test $((retries * (attempt + gap) + recovery)) -eq "${response}"
}

common_args=(
    --ruby
    --cpu-type=TimingSimpleCPU
    --num-cpus=1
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

# Positive evidence: two normal commits must satisfy both the composed attempt
# bound and its protected post-token component.
run_case positive "${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25" \
    --tcc-bound-collect-cycles-per-line=8 \
    --tcc-bound-install-cycles-per-line=9 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=8 \
    --tcc-bound-control-cycles=128
stats=${RESULT_ROOT}/positive/stats.txt
grep -q '^PASS: empty and following nonempty commits completed correctly' \
    "${RESULT_ROOT}/positive/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 2
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 0
test "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_compositions)" \
    -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_checks)" -eq 2
test "$(stat_sum "${stats}" m_tcc_logical_attempt_bound_violations)" -eq 0
test "$(stat_sum "${stats}" \
    m_tcc_logical_attempt_posttoken_bound_checks)" -eq 2
test "$(stat_sum "${stats}" \
    m_tcc_logical_attempt_posttoken_bound_violations)" -eq 0
test "$(stat_sum "${stats}" m_tcc_token_hold_bound_checks)" -eq 2
test "$(stat_sum "${stats}" m_tcc_token_hold_bound_violations)" -eq 0
test "$(stat_sum "${stats}" \
    m_tcc_logical_attempt_phase_accounting_violations)" -eq 0
test "$(stat_sum "${stats}" \
    m_tcc_logical_attempt_terminal_split_violations)" -eq 0
assert_exact_composition "${stats}"

# Deliberately impossible service assumptions prove that the checker is live.
# The transaction is still allowed to commit: once the token is granted and
# publication starts, this model reports a miss instead of rolling back an
# externally visible commit.
run_case posttoken_negative \
    "${GEM5_ROOT}/tests/tm/tcc_transactional_rmw_v25" \
    --tcc-write-set-lines=1 \
    --tcc-bound-collect-cycles-per-line=1 \
    --tcc-bound-install-cycles-per-line=1 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=1 \
    --tcc-bound-control-cycles=0
stats=${RESULT_ROOT}/posttoken_negative/stats.txt
grep -q '^PASS: transactional RMW remained private until commit' \
    "${RESULT_ROOT}/posttoken_negative/console.log"
test "$(stat_sum "${stats}" m_tm_commits)" -eq 1
test "$(stat_sum "${stats}" m_tm_aborts)" -eq 0
test "$(stat_sum "${stats}" \
    m_tcc_logical_attempt_posttoken_bound_checks)" -eq 1
test "$(stat_sum "${stats}" \
    m_tcc_logical_attempt_posttoken_bound_violations)" -gt 0
test "$(stat_sum "${stats}" m_tcc_token_hold_bound_violations)" -gt 0
assert_exact_composition "${stats}"

# Configuration negative: direct A_bound and composed A_bound are mutually
# exclusive so an experiment cannot silently mix two different assumptions.
out=${RESULT_ROOT}/configuration_negative
mkdir -p "${out}"
set +e
timeout "${RUN_TIMEOUT}" "${gem5}" -d "${out}" "${config}" \
    "${common_args[@]}" \
    --tcc-bound-logical-attempt-cycles=1 \
    --tcc-bound-collect-cycles-per-line=8 \
    --tcc-bound-install-cycles-per-line=9 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=8 \
    --tcc-bound-control-cycles=128 \
    --cmd="${GEM5_ROOT}/tests/tm/tcc_empty_commit_v25" \
    > "${out}/console.log" 2>&1
status=$?
set -e
test "${status}" -ne 0
grep -q 'cannot be combined with a manually configured complete attempt bound' \
    "${out}/console.log"

echo "PASS composed positive: A=E+Q+H, outer response bound exact"
echo "PASS protected-service negative: miss observed without post-token abort"
echo "PASS configuration negative: direct and composed bounds rejected"
echo "TCC composed ordinary-attempt bound matrix: 3/3 PASS"
