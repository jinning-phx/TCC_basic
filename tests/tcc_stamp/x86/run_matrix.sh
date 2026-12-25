#!/usr/bin/env bash
# Validate eight bounded-input STAMP applications on x86-64 TCC.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
out=${1:-"$repo/results/x86_stamp_matrix.$(date +%Y%m%d-%H%M%S)"}
target=${X86_STAMP_TARGET:-X86_TCC_OPT}
apps=${X86_STAMP_APPS:-"bayes genome intruder kmeans labyrinth ssca2 vacation yada"}
cpus_values=${X86_STAMP_CPUS:-"2 4 8 16"}
timeout_seconds=${X86_STAMP_TIMEOUT:-1200}
skip_build=${X86_STAMP_SKIP_BUILD:-0}
read -r -a app_list <<<"$apps"
read -r -a cpu_list <<<"$cpus_values"

input_root="$repo/results/x86_stamp_inputs"
mkdir -p -- "$out/logs" "$input_root/kmeans" "$input_root/yada"
out=$(cd -- "$out" && pwd)

gem5="$repo/build/$target/gem5.opt"
m5_build="$repo/util/m5/build/x86/out"
m5_lib="$m5_build/libm5.a"
shared_labyrinth="$repo/tests/tcc_stamp/inputs/labyrinth-tiny.txt"

if [[ $skip_build != 1 ]]; then
    scons -C "$repo/util/m5" build/x86/out/libm5.a \
        -j"$(nproc)" >"$out/logs/m5-build.log" 2>&1 || {
        echo "FAIL x86 m5 library build (see $out/logs/m5-build.log)" >&2
        exit 2
    }
    if [[ ! -x "$gem5" ]]; then
        echo "Missing gem5 model binary: $gem5" >&2
        exit 2
    fi
fi

kmeans_input="$input_root/kmeans/color100"
gzip -dc "$repo/stamp/kmeans/inputs/color100.gz" >"$kmeans_input.tmp" || {
    echo "FAIL to decompress Kmeans input" >&2
    exit 2
}
mv "$kmeans_input.tmp" "$kmeans_input" || exit 2

yada_input="$input_root/yada/spiral.2"
for ext in ele node poly; do
    gzip -dc "$repo/stamp/yada/inputs/spiral.2.$ext.gz" \
        >"$yada_input.$ext" || exit 2
done

build_app()
{
    local app=$1
    local binary="$repo/stamp/$app/$app.tcc"

    if [[ $skip_build == 1 ]]; then
        [[ -x "$binary" ]] && return 0
        echo "Missing prebuilt x86 STAMP binary: $binary" >&2
        return 1
    fi

    make -B -C "$repo/stamp/$app" -f ../common/Makefile.tcc \
        GEM5_ROOT="$repo" M5_LIBS="$m5_lib" \
        >"$out/logs/$app-build.log" 2>&1 || {
        echo "FAIL $app x86 build (see $out/logs/$app-build.log)" >&2
        return 1
    }
    [[ -x "$binary" ]] && return 0
    echo "$app build did not produce $binary" >&2
    return 1
}

app_options()
{
    local app=$1
    local cpus=$2

    case $app in
        bayes)
            printf '%s' "-v16 -r16 -n2 -p20 -s1 -i2 -e2 -t $cpus"
            ;;
        genome)
            printf '%s' "-g64 -s8 -n64 -t $cpus"
            ;;
        intruder)
            printf '%s' "-n 8 -l 16 -a 50 -s 1 -t $cpus"
            ;;
        kmeans)
            printf '%s' "-m 4 -n 4 -t 0.05 -i $kmeans_input -p $cpus"
            ;;
        labyrinth)
            printf '%s' "-i $shared_labyrinth -t $cpus"
            ;;
        ssca2)
            printf '%s' "-s8 -i1.0 -u1.0 -l3 -p3 -t $cpus"
            ;;
        vacation)
            printf '%s' "-c $cpus -n4 -q60 -u90 -r256 -t64"
            ;;
        yada)
            printf '%s' "-a 20 -i $yada_input -t $cpus"
            ;;
        *)
            echo "Unsupported STAMP application: $app" >&2
            return 2
            ;;
    esac
}

run_app()
{
    local app=$1
    local cpus=$2
    local dir=$3
    local options
    local status
    local commits
    local extra=()

    options=$(app_options "$app" "$cpus") || return 1
    mkdir -p -- "$dir"

    if [[ $app == bayes ]]; then
        extra=(
            --tcc-directory-tbes=16384
            --tcc-write-set-lines=8192
            --tcc-read-set-lines=8192
            --tcc-write-buffer-bytes=1048576
        )
    fi

    {
        printf 'target=%s\n' "$target"
        printf 'cpus=%s\n' "$cpus"
        printf 'gem5=%s\n' "$gem5"
        printf 'options=%s\n' "$options"
    } >"$dir/command.txt"

    (
        cd "$repo" &&
        timeout "${timeout_seconds}s" nice -n 19 "$gem5" \
            --listener-mode=off -d "$dir" \
            configs/deprecated/example/se.py \
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cpus" \
            --tcc-event-driven-commit "${extra[@]}" \
            --cmd="stamp/$app/$app.tcc" --options="$options"
    ) >"$dir/console.log" 2>&1
    status=$?

    commits=$(stat_value "$dir/stats.txt" .m_tm_commits)
    if [[ $status -eq 0 && $commits -gt 0 ]] &&
       ! grep -aEq \
           '([Aa]ssertion.*failed|fatal:|panic:|FAIL:|Error:|core dumped)' \
           "$dir/console.log"; then
        return 0
    fi

    echo "FAIL $app $target ${cpus}c (exit $status, commits $commits; see $dir/console.log)" >&2
    return 1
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

score()
{
    awk '/Actual score =/{print $NF}' "$1" | tail -n 1
}

extract_kmeans()
{
    sed -n '/^0 /,/^3 /p' "$1"
}

compare_kmeans()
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
            if (rows != 4 || FNR != rows)
                exit 1
        }' "$reference" "$candidate"
}

validate_app()
{
    local app=$1
    local reference_log=$2
    local candidate_log=$3

    case $app in
        bayes)
            local expected current
            expected=$(score "$reference_log")
            current=$(score "$candidate_log")
            [[ -n "$expected" && "$current" == "$expected" ]]
            ;;
        genome)
            grep -aq 'Sequence matches gene: yes' "$candidate_log"
            ;;
        intruder)
            local attacks found
            attacks=$(awk -F= '/Num attack/{
                gsub(/[^0-9]/, "", $2); print $2
            }' "$candidate_log")
            found=$(awk -F= '/Num found/{
                gsub(/[^0-9]/, "", $2); print $2
            }' "$candidate_log")
            [[ ${attacks:-0} -gt 0 && ${found:-0} -eq ${attacks:-0} ]]
            ;;
        kmeans)
            local reference_out="$candidate_log.kmeans-reference"
            local candidate_out="$candidate_log.kmeans-candidate"
            extract_kmeans "$reference_log" >"$reference_out"
            extract_kmeans "$candidate_log" >"$candidate_out"
            compare_kmeans "$reference_out" "$candidate_out"
            ;;
        labyrinth)
            local routed
            routed=$(awk '/Paths routed/{print $NF}' "$candidate_log")
            grep -aq 'Maze dimensions = 8 x 8 x 2' "$candidate_log" &&
            grep -aq 'Paths to route  = 4' "$candidate_log" &&
            grep -aq 'Verification passed' "$candidate_log" &&
            [[ ${routed:-0} -gt 0 ]]
            ;;
        ssca2)
            local expected current
            expected=$(grep -a '^SSCA2_ORACLE status=PASS' "$reference_log" |
                tail -n 1)
            current=$(grep -a '^SSCA2_ORACLE status=PASS' "$candidate_log" |
                tail -n 1)
            [[ -n "$expected" && "$current" == "$expected" ]]
            ;;
        vacation)
            grep -aq 'Checking tables... done' "$candidate_log"
            ;;
        yada)
            grep -aq 'Final mesh size                 = 40' "$candidate_log" &&
            grep -aq 'Number of bad triangles = 0' "$candidate_log" &&
            grep -aq 'Final mesh is valid' "$candidate_log"
            ;;
        *)
            return 2
            ;;
    esac
}

append_summary()
{
    local app=$1
    local cpus=$2
    local dir=$3
    local role=$4
    local result=$5
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$app" "$target" "$cpus" "$role" \
        "$(stat_value "$dir/stats.txt" simTicks)" \
        "$(stat_value "$dir/stats.txt" .m_tm_commits)" \
        "$(stat_value "$dir/stats.txt" .m_tm_aborts)" \
        "$(stat_value "$dir/stats.txt" .m_tm_conflict_aborts)" \
        "$result" >>"$summary"
}

append_core_activity()
{
    local app=$1
    local cpus=$2
    local dir=$3
    awk -v app="$app" -v target="$target" -v cpus="$cpus" '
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
            printf "%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\n",
                   app, target, cpus, active, configured,
                   minimum, maximum, total
        }' "$dir/stats.txt" >>"$core_activity"
}

summary="$out/summary.tsv"
printf 'app\ttarget\tcpus\trole\tsimTicks\tcommits\taborts\tconflict_aborts\tresult\n' \
    >"$summary"
core_activity="$out/core_activity.tsv"
printf 'app\ttarget\tcpus\tactive_cores\tconfigured_cores\tmin_commits\tmax_commits\ttotal_commits\n' \
    >"$core_activity"

failures=0
expected=0
for app in "${app_list[@]}"; do
    if ! build_app "$app"; then
        failures=$((failures + 1))
        continue
    fi

    reference="$out/$app/reference-p1"
    if run_app "$app" 1 "$reference" &&
       validate_app "$app" "$reference/console.log" "$reference/console.log"; then
        append_summary "$app" 1 "$reference" reference REF
        append_core_activity "$app" 1 "$reference"
    else
        echo "FAIL $app 1-core reference" >&2
        failures=$((failures + 1))
        continue
    fi

    for cpus in "${cpu_list[@]}"; do
        expected=$((expected + 1))
        dir="$out/$app/matrix-p$cpus"
        if run_app "$app" "$cpus" "$dir" &&
           validate_app "$app" "$reference/console.log" "$dir/console.log"; then
            echo "PASS x86 $app ${cpus}c"
            append_summary "$app" "$cpus" "$dir" matrix PASS
            append_core_activity "$app" "$cpus" "$dir"
        else
            echo "FAIL x86 $app ${cpus}c application oracle" >&2
            failures=$((failures + 1))
            append_summary "$app" "$cpus" "$dir" matrix FAIL
        fi
    done
done

passes=$(awk -F '\t' 'NR > 1 && $4 == "matrix" && $9 == "PASS" {n++}
    END {print n + 0}' "$summary")

{
    printf 'commit=%s\n' "$(git -C "$repo" rev-parse HEAD)"
    printf 'target=%s\n' "$target"
    printf 'apps=%s\n' "$apps"
    printf 'cores=%s\n' "$cpus_values"
    printf 'expected_multi_core=%s\n' "$expected"
    printf 'passed_multi_core=%s\n' "$passes"
    printf 'failures=%s\n' "$failures"
    printf 'overall=%s\n' \
        "$([[ $failures -eq 0 && $passes -eq $expected ]] && echo PASS || echo FAIL)"
    if [[ $skip_build == 1 ]]; then
        printf 'compiler=prebuilt\n'
    else
        printf 'compiler=%s\n' "$(gcc --version | head -n 1)"
        printf 'linker=%s\n' "$(g++ --version | head -n 1)"
    fi
    binaries=()
    for app in "${app_list[@]}"; do
        binaries+=("$repo/stamp/$app/$app.tcc")
    done
    sha256sum "${binaries[@]}" \
        "$kmeans_input" "$shared_labyrinth" \
        "$yada_input.ele" "$yada_input.node" "$yada_input.poly"
} >"$out/manifest.txt"

echo "Output: $out"
[[ $failures -eq 0 && $passes -eq $expected ]]
