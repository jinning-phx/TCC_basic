#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_same_line_commit_fairness}
RUN_TIMEOUT=${RUN_TIMEOUT:-3m}
GENEROUS_BOUND=${GENEROUS_BOUND:-1000000}

gem5=${GEM5_ROOT}/build/X86_TCC_OPT/gem5.opt
config=${GEM5_ROOT}/configs/deprecated/example/se.py

make -C "${GEM5_ROOT}/tests/tm" \
    tcc_phase_collision_v25 tcc_phase_read_collision_v25

stat_sum()
{
    awk -v suffix=".$2" '$1 ~ suffix "$" { total += $2 }
        END { printf "%.0f\n", total + 0 }' "$1"
}

stat_one()
{
    awk -v name="$2" '$1 == name { print $2; found=1; exit }
        END { if (!found) print 0 }' "$1"
}

common_args=(
    --ruby
    --cpu-type=TimingSimpleCPU
    --num-cpus=2
    --num-dirs=1
    --mem-type=SimpleMemory
    --tcc-simple-memory-bandwidth=1GiB/s
    --network=simple
    --topology=Crossbar
    --simple-physical-channels
    --tcc-isolated-commit-network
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
    --tcc-fail-stop-protected-service-deadlines
    --tcc-bound-collect-cycles-per-line="${GENEROUS_BOUND}"
    --tcc-bound-install-cycles-per-line="${GENEROUS_BOUND}"
    --tcc-bound-l1-ack-cycles-per-message="${GENEROUS_BOUND}"
    --tcc-bound-release-cycles-per-line="${GENEROUS_BOUND}"
    --tcc-bound-control-cycles="${GENEROUS_BOUND}"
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
    grep -q '^PASS: compatibility accesses overlapped phased commits' \
        "${out}/console.log"
    test "$(stat_sum "${out}/stats.txt" m_tm_commits)" -eq 64
    test "$(stat_sum "${out}/stats.txt" m_tm_aborts)" -eq 0
}

# The formerly non-terminating case: protected commit traffic and ordinary
# compatibility writes continuously target the same directory lines.
run_case protected_write_collision \
    "${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25" \
    --tcc-protected-commit-memory
protected_stats=${RESULT_ROOT}/protected_write_collision/stats.txt
blocks=$(stat_sum "${protected_stats}" tccSameLineCommitBlocks)
drains=$(stat_sum "${protected_stats}" tccSameLineCommitDrains)
max_acks=$(stat_sum "${protected_stats}" maxTccSameLineCommitDrainAcks)
test "${blocks}" -gt 0
test "${blocks}" -eq "${drains}"
test "${max_acks}" -ge 1
test "${max_acks}" -le 2

# The reservation state belongs to the directory protocol, so it must also
# guarantee progress when commit and ordinary writes share the memory queue.
run_case shared_write_collision \
    "${GEM5_ROOT}/tests/tm/tcc_phase_collision_v25"
shared_stats=${RESULT_ROOT}/shared_write_collision/stats.txt
test "$(stat_sum "${shared_stats}" tccSameLineCommitBlocks)" -gt 0
test "$(stat_sum "${shared_stats}" maxTccSameLineCommitDrainAcks)" -le 2

# Reads must remain serialized behind the reserved commit without corrupting
# the final value or preventing all 64 transactions from completing.
run_case protected_read_collision \
    "${GEM5_ROOT}/tests/tm/tcc_phase_read_collision_v25" \
    --tcc-protected-commit-memory

summary=${RESULT_ROOT}/summary.tsv
printf 'case\tsimTicks\tcommits\taborts\tcommit_blocks\twrites_deferred\tcommit_drains\tmax_drain_acks\n' \
    > "${summary}"
for name in protected_write_collision shared_write_collision protected_read_collision; do
    stats=${RESULT_ROOT}/${name}/stats.txt
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "${name}" \
        "$(stat_one "${stats}" simTicks)" \
        "$(stat_sum "${stats}" m_tm_commits)" \
        "$(stat_sum "${stats}" m_tm_aborts)" \
        "$(stat_sum "${stats}" tccSameLineCommitBlocks)" \
        "$(stat_sum "${stats}" tccSameLineWritesDeferred)" \
        "$(stat_sum "${stats}" tccSameLineCommitDrains)" \
        "$(stat_sum "${stats}" maxTccSameLineCommitDrainAcks)" \
        >> "${summary}"
done

cat "${summary}"
echo 'PASS 3/3: same-line commit reservation guarantees forward progress'
