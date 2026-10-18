#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_bounded_prepare}
RUN_TIMEOUT=${RUN_TIMEOUT:-3m}
TEST_DELAY_CYCLES=${TEST_DELAY_CYCLES:-5000}

binary=${GEM5_ROOT}/tests/tm/tcc_pretoken_partial_reprepare_v25

make -C "${GEM5_ROOT}/tests/tm" \
    GEM5_ROOT="${GEM5_ROOT}" tcc_pretoken_partial_reprepare_v25

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

run_case()
{
    local name=$1
    local budget=$2
    local expected_begins=$3
    local expected_aborts=$4
    local expected_budget_aborts=$5
    local out=${RESULT_ROOT}/${name}

    mkdir -p "${out}"
    timeout "${RUN_TIMEOUT}" \
        "${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt" \
        --debug-flags=RubySequencer -d "${out}" \
        "${GEM5_ROOT}/configs/deprecated/example/se.py" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
        --tcc-strict-commit-boundary \
        --tcc-event-driven-commit \
        --tcc-bounded-commit-prepare \
        --tcc-commit-prepare-retry-budget="${budget}" \
        --tcc-test-pretoken-delay-cycles="${TEST_DELAY_CYCLES}" \
        --cmd="${binary}" > "${out}/console.log" 2>&1

    local stats=${out}/stats.txt
    grep -q '^PASS:' "${out}/console.log"
    test "$(stat_sum "${stats}" m_tm_begins)" -eq "${expected_begins}"
    test "$(stat_sum "${stats}" m_tm_commits)" -eq 1
    test "$(stat_sum "${stats}" m_tm_aborts)" -eq "${expected_aborts}"
    test "$(stat_sum "${stats}" m_tcc_commit_data_reprepares)" -eq 1
    test "$(stat_sum "${stats}" m_tcc_commit_prepare_failures)" -eq 1
    test "$(stat_sum "${stats}" \
        m_tcc_max_commit_prepare_failures_per_transaction)" -eq 1
    test "$(stat_sum "${stats}" \
        m_tcc_commit_prepare_budget_aborts)" \
        -eq "${expected_budget_aborts}"
    grep -q '"event":"PREP_RETRY"' "${out}/console.log"

    if test "${expected_budget_aborts}" -eq 0; then
        ! grep -q '"event":"PREP_BUDGET_ABORT"' "${out}/console.log"
    else
        grep -q '"event":"PREP_BUDGET_ABORT"' "${out}/console.log"
        grep -q '"event":"ABORT".*"reason":"conflict"' \
            "${out}/console.log"
    fi

    printf 'PASS %s: budget=%s begins=%s commits=1 aborts=%s ' \
        "${name}" "${budget}" "${expected_begins}" "${expected_aborts}"
    printf 'prepare_failures=1 budget_aborts=%s\n' \
        "${expected_budget_aborts}"
}

run_case allow_one 1 1 0 0
run_case zero_retry 0 2 1 1
