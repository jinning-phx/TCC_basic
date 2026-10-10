#!/usr/bin/env bash
# Reproduce the Genome bounded-retry-priority experiment and a stalled control.
set -uo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../.." && pwd)}
STAMP_ROOT=${STAMP_ROOT:-/home/bxcui/gem5/benchmarks/stamp_source/stamp-gold-tcc-shutdown-verify-20261010/stamp-gold-master}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_genome_retry_priority_$(date -u +%Y%m%dT%H%M%SZ)}
RUN_TIMEOUT=${RUN_TIMEOUT:-180s}
ABS_MAX_TICK=${ABS_MAX_TICK:-2000000000}
GENOME_OPTIONS=${GENOME_OPTIONS:--g32 -s8 -n32 -t2}
CASES=${CASES:-"small_basic:8:512:7:0:0:0 strong_backoff:64:65536:127:0:0:0 bounded_retry:8:512:7:65536:1:64"}

gem5=${GEM5_ROOT}/build/X86_TCC/gem5.opt
config=${GEM5_ROOT}/configs/deprecated/example/se.py
binary=${STAMP_ROOT}/genome/genome
extractor=${GEM5_ROOT}/util/tcc_experiments/extract_tcc_layered_stats.py
export LD_LIBRARY_PATH=/home/bxcui/miniconda3/lib:${LD_LIBRARY_PATH:-}

test -x "${gem5}" || { echo "missing gem5 binary: ${gem5}" >&2; exit 2; }
test -x "${binary}" || { echo "missing Genome binary: ${binary}" >&2; exit 2; }
mkdir -p "${RESULT_ROOT}"
summary=${RESULT_ROOT}/summary.tsv
printf 'case\tbase_backoff\tmax_backoff\tskew\tretry_bound\tmin_aborts\tprogress_margin\texit\tpass\tsim_ticks\thost_seconds\tcommits\taborts\tabort_rate_pct\tmax_consecutive_aborts\tpriority_transactions\tpriority_cycles\tmax_priority_cycles\n' > "${summary}"

stat_sum()
{
    awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

stat_max()
{
    awk -v suffix="$2" '$1 ~ suffix "$" && $2 > maximum {maximum = $2} END {printf "%.0f", maximum + 0}' "$1"
}

stats_files=()
labels=()
for case_spec in ${CASES}; do
    old_ifs=${IFS}; IFS=:; set -- ${case_spec}; IFS=${old_ifs}
    label=$1
    base_backoff=$2
    max_backoff=$3
    skew=$4
    retry_bound=$5
    min_aborts=$6
    progress_margin=$7
    out=${RESULT_ROOT}/${label}
    mkdir -p "${out}"

    command=("${gem5}" -d "${out}" "${config}" -m "${ABS_MAX_TICK}"
             --ruby --cpu-type=TimingSimpleCPU --num-cpus=2
             --tcc-strict-commit-boundary
             --tcc-conflict-backoff-base-cycles="${base_backoff}"
             --tcc-conflict-backoff-max-cycles="${max_backoff}"
             --tcc-conflict-backoff-core-skew-cycles="${skew}")
    if test "${retry_bound}" -ne 0; then
        command+=(--tcc-retry-priority-deferral
                  --tcc-retry-priority-exclusive
                  --tcc-retry-priority-min-aborts="${min_aborts}"
                  --tcc-retry-priority-max-cycles="${retry_bound}"
                  --tcc-retry-priority-progress-margin-instructions="${progress_margin}")
    fi
    command+=(--cmd="${binary}" --options="${GENOME_OPTIONS}")
    printf '%q ' "${command[@]}" > "${out}/command.txt"
    printf '\n' >> "${out}/command.txt"

    /usr/bin/time -p -o "${out}/host_time.txt" timeout "${RUN_TIMEOUT}" \
        "${command[@]}" > "${out}/console.log" 2>&1
    status=$?
    printf '%s\n' "${status}" > "${out}/exit_code.txt"
    pass=0
    if test "${status}" -eq 0 &&
       grep -q 'Sequence matches gene: yes' "${out}/console.log" &&
       grep -q 'Exiting @ tick' "${out}/console.log" &&
       ! grep -Eq 'fatal:|panic:|ERROR:|Simulated exit code not 0' "${out}/console.log"; then
        pass=1
    fi

    stats=${out}/stats.txt
    sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "${stats}")
    host_seconds=$(awk '$1 == "real" {print $2; exit}' "${out}/host_time.txt")
    commits=$(stat_sum "${stats}" m_tm_commits)
    aborts=$(stat_sum "${stats}" m_tm_conflict_aborts)
    max_consecutive=$(stat_max "${stats}" m_tcc_max_consecutive_conflict_aborts)
    priority_transactions=$(stat_sum "${stats}" m_tcc_retry_priority_deferred_transactions)
    priority_cycles=$(stat_sum "${stats}" m_tcc_retry_priority_deferral_cycles)
    max_priority=$(stat_max "${stats}" m_tcc_retry_priority_max_deferral_cycles)
    abort_rate=$(awk -v a="${aborts}" -v c="${commits}" \
        'BEGIN {n=a+c; if (n) printf "%.6f", 100*a/n; else print "0"}')
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "${label}" "${base_backoff}" "${max_backoff}" "${skew}" \
        "${retry_bound}" "${min_aborts}" "${progress_margin}" "${status}" \
        "${pass}" "${sim_ticks}" "${host_seconds}" "${commits}" "${aborts}" \
        "${abort_rate}" "${max_consecutive}" "${priority_transactions}" \
        "${priority_cycles}" "${max_priority}" >> "${summary}"
    stats_files+=("${stats}")
    labels+=("${label}")
done

python3 "${extractor}" "${stats_files[@]}" --labels "${labels[@]}" \
    > "${RESULT_ROOT}/layered_stats.tsv"
cat "${summary}"
