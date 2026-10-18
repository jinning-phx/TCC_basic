#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/tcc_fifo_e2e_negative_v25}
RUN_TIMEOUT=${RUN_TIMEOUT:-2m}
TEST_DELAY_CYCLES=${TEST_DELAY_CYCLES:-5000}
A_BOUND_CYCLES=${A_BOUND_CYCLES:-1}

binary=${GEM5_ROOT}/tests/tm/tcc_pretoken_partial_reprepare_v25
out=${RESULT_ROOT}/fifo_p2
mkdir -p "${out}"

make -C "${GEM5_ROOT}/tests/tm" \
    GEM5_ROOT="${GEM5_ROOT}" tcc_pretoken_partial_reprepare_v25

timeout "${RUN_TIMEOUT}" \
    "${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt" \
    --debug-flags=RubySequencer -d "${out}" \
    "${GEM5_ROOT}/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --tcc-strict-commit-boundary \
    --tcc-event-driven-commit \
    --tcc-token-hold-bound-check \
    --tcc-fifo-wcl-bound-check \
    --tcc-fifo-end-to-end-bound-check \
    --tcc-bounded-commit-prepare \
    --tcc-commit-prepare-retry-budget=1 \
    --tcc-bound-collect-cycles-per-line=8 \
    --tcc-bound-install-cycles-per-line=9 \
    --tcc-bound-l1-ack-cycles-per-message=1 \
    --tcc-bound-release-cycles-per-line=8 \
    --tcc-bound-control-cycles=32 \
    --tcc-bound-release-to-grant-cycles=16 \
    --tcc-bound-idle-head-to-grant-cycles="${A_BOUND_CYCLES}" \
    --tcc-test-pretoken-delay-cycles="${TEST_DELAY_CYCLES}" \
    --cmd="${binary}" > "${out}/console.log" 2>&1

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" { total += $2 }
        END { print total + 0 }' "$1"
}

stats=${out}/stats.txt
grep -q '^PASS:' "${out}/console.log"
a_checks=$(stat_sum "${stats}" m_tcc_idle_head_to_grant_bound_checks)
a_violations=$(stat_sum "${stats}" m_tcc_idle_head_to_grant_bound_violations)
e2e_violations=$(stat_sum "${stats}" m_tcc_fifo_e2e_bound_violations)
gate_exclusions=$(stat_sum "${stats}" m_tcc_fifo_e2e_bound_test_gate_exclusions)
max_a=$(awk '$1 ~ /m_tcc_max_checked_idle_head_to_grant_cycles$/ &&
             $2 > maximum { maximum = $2 }
             END { print maximum + 0 }' "${stats}")

test "${a_checks}" -ge 1
test "${a_violations}" -ge 1
test "${e2e_violations}" -eq 0
test "${gate_exclusions}" -eq 1

printf 'PASS negative-control: max_A=%s A_bound=%s A_checks=%s ' \
    "${max_a}" "${A_BOUND_CYCLES}" "${a_checks}"
printf 'A_violations=%s gate_exclusions=%s e2e_violations=%s\n' \
    "${a_violations}" "${gate_exclusions}" "${e2e_violations}"
