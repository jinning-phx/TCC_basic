#!/usr/bin/env bash
# Build and validate STAMP Kmeans with the RISC-V TCC model.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
cross=${RISCV_CROSS_COMPILE:-riscv64-linux-gnu-}
out=${1:-"$repo/results/riscv_stamp_kmeans.$(date +%Y%m%d-%H%M%S)"}
input="$repo/results/riscv_stamp_inputs/kmeans/color100"
cpus_values=${RISCV_STAMP_CPUS:-"2 4 8 16"}
read -r -a cpu_list <<<"$cpus_values"
skip_build=${RISCV_SKIP_BUILD:-0}

if [[ $skip_build != 1 ]] &&
   ! command -v "${cross}gcc" >/dev/null 2>&1; then
    if [[ -x /tmp/riscv-toolchain/usr/bin/${cross}gcc ]]; then
        export PATH="/tmp/riscv-toolchain/usr/bin:$PATH"
        tool_lib=/tmp/riscv-toolchain/usr/lib/x86_64-linux-gnu
        existing_path=${LD_LIBRARY_PATH:-}
        export LD_LIBRARY_PATH="${tool_lib}${existing_path:+:$existing_path}"
    else
        echo "RISC-V cross compiler not found: ${cross}gcc" >&2
        exit 2
    fi
fi

mkdir -p -- "$out" "$(dirname "$input")"
gzip -dc "$repo/stamp/kmeans/inputs/color100.gz" >"$input.tmp" || {
    echo "FAIL to decompress Kmeans input" >&2
    exit 2
}
mv "$input.tmp" "$input" || exit 2

if [[ $skip_build != 1 ]]; then
    LD_LIBRARY_PATH=${LD_LIBRARY_PATH:-} \
        make -B -C "$repo/stamp/kmeans" -f ../common/Makefile.tcc \
        CC="${cross}gcc" LD="${cross}gcc" M5_LIBS= GEM5_ROOT="$repo" \
        >"$out/build.log" 2>&1 || {
            echo "FAIL Kmeans RISC-V build (see $out/build.log)" >&2
            exit 2
        }
fi

binary="$repo/stamp/kmeans/kmeans.tcc"
if [[ ! -x "$binary" ]]; then
    echo "Kmeans binary was not produced: $binary" >&2
    exit 2
fi

{
    printf 'commit=%s\n' "$(git -C "$repo" rev-parse HEAD)"
    if [[ $skip_build == 1 ]]; then
        printf 'compiler=prebuilt\n'
    else
        printf 'compiler=%s\n' "$("${cross}gcc" --version | head -n 1)"
    fi
    sha256sum "$binary" "$input"
} >"$out/manifest.txt"

run_app()
{
    local target=$1
    local cpus=$2
    local dir=$3
    local gem5="$repo/build/$target/gem5.opt"
    local status

    if [[ ! -x "$gem5" ]]; then
        echo "SKIP $target (binary not built)" >&2
        return 2
    fi

    mkdir -p -- "$dir"
    (
        cd "$repo" &&
        timeout 900s nice -n 19 "$gem5" --listener-mode=off -d "$dir" \
            configs/deprecated/example/se.py \
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cpus" \
            --tcc-event-driven-commit --cmd=stamp/kmeans/kmeans.tcc \
            --options="-m 4 -n 4 -t 0.05 -i \
                results/riscv_stamp_inputs/kmeans/color100 -p $cpus"
    ) >"$dir/console.log" 2>&1
    status=$?

    if [[ $status -eq 0 ]] &&
       ! grep -aEq 'fatal:|panic:|FAIL:|Error:' "$dir/console.log"; then
        return 0
    fi
    echo "FAIL $target ${cpus}c (exit $status; see $dir/console.log)" >&2
    return 1
}

extract_result()
{
    sed -n '/^0 /,/^3 /p' "$1"
}

compare_results()
{
    local reference=$1
    local candidate=$2
    awk '
        NR == FNR {
            rows = FNR
            for (i = 1; i <= NF; i++)
                expected[FNR, i] = $i
            next
        }
        {
            if (NF != 10)
                exit 1
            for (i = 1; i <= NF; i++) {
                delta = $i - expected[FNR, i]
                if (delta < 0)
                    delta = -delta
                if (delta > 0.00001)
                    exit 1
            }
        }
        END {
            if (FNR != rows)
                exit 1
        }' "$reference" "$candidate"
}

stat_value()
{
    local file=$1
    local suffix=$2
    awk -v suffix="$suffix" '
        length($1) >= length(suffix) &&
        substr($1, length($1) - length(suffix) + 1) == suffix {
            sum += $2
        }
        END { print sum + 0 }' "$file"
}

append_core_activity()
{
    local target=$1
    local cpus=$2
    local dir=$3
    awk -v target="$target" -v cpus="$cpus" '
        $1 ~ /^system\.ruby\.l1_cntrl[0-9]+\.sequencer\.m_tm_commits$/ {
            value = $2 + 0
            configured++
            total += value
            if (value > 0)
                active++
            if (configured == 1 || value < minimum)
                minimum = value
            if (configured == 1 || value > maximum)
                maximum = value
        }
        END {
            if (configured == 0) {
                minimum = 0
                maximum = 0
            }
            printf "kmeans\t%s\t%s\t%d\t%d\t%d\t%d\t%d\n",
                   target, cpus, active, configured,
                   minimum, maximum, total
        }' "$dir/stats.txt" >>"$core_activity"
}

failures=0
summary="$out/summary.tsv"
printf 'target\tcpus\tsimTicks\tcommits\taborts\tconflict_aborts\toutput_match\n' \
    >"$summary"
core_activity="$out/core_activity.tsv"
printf 'app\ttarget\tcpus\tactive_cores\tconfigured_cores\tmin_commits\tmax_commits\ttotal_commits\n' \
    >"$core_activity"

reference="$out/RISCV_TCC_OPT-p1"
if run_app RISCV_TCC_OPT 1 "$reference"; then
    extract_result "$reference/console.log" >"$out/reference.out"
    printf 'RISCV_TCC_OPT\t1\t%s\t%s\t%s\t%s\t%s\n' \
        "$(stat_value "$reference/stats.txt" simTicks)" \
        "$(stat_value "$reference/stats.txt" .m_tm_commits)" \
        "$(stat_value "$reference/stats.txt" .m_tm_aborts)" \
        "$(stat_value "$reference/stats.txt" .m_tm_conflict_aborts)" \
        reference >>"$summary"
    append_core_activity RISCV_TCC_OPT 1 "$reference"
else
    failures=$((failures + 1))
fi

for cpus in "${cpu_list[@]}"; do
    for target in RISCV_TCC RISCV_TCC_OPT RISCV_TCC_ADAPT; do
        dir="$out/$target-p$cpus"
        if ! run_app "$target" "$cpus" "$dir"; then
            failures=$((failures + 1))
            continue
        fi

        extract_result "$dir/console.log" >"$dir/result.out"
        if [[ -f "$out/reference.out" ]] &&
           compare_results "$out/reference.out" "$dir/result.out"; then
            match=PASS
            printf 'absolute tolerance 1e-5: PASS\n' >"$dir/output.diff"
            echo "PASS $target ${cpus}c output matches within 1e-5"
        else
            match=FAIL
            diff -u "$out/reference.out" "$dir/result.out" \
                >"$dir/output.diff" || true
            echo "FAIL $target ${cpus}c output differs from the 1-core reference" >&2
            failures=$((failures + 1))
        fi

        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
            "$target" "$cpus" \
            "$(stat_value "$dir/stats.txt" simTicks)" \
            "$(stat_value "$dir/stats.txt" .m_tm_commits)" \
            "$(stat_value "$dir/stats.txt" .m_tm_aborts)" \
            "$(stat_value "$dir/stats.txt" .m_tm_conflict_aborts)" \
            "$match" >>"$summary"
        append_core_activity "$target" "$cpus" "$dir"
    done
done

echo "Output: $out"
(( failures == 0 ))
