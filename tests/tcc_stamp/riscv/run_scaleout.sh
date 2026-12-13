#!/usr/bin/env bash
# Validate Bayes, Genome, SSCA2, and Vacation on RISC-V TCC at 2/4/8 cores.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
cross=${RISCV_CROSS_COMPILE:-riscv64-linux-gnu-}
out=${1:-"$repo/results/riscv_stamp_scaleout.$(date +%Y%m%d-%H%M%S)"}
apps=${RISCV_STAMP_APPS:-"bayes genome ssca2 vacation"}
read -r -a app_list <<<"$apps"

if ! command -v "${cross}gcc" >/dev/null 2>&1; then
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

mkdir -p -- "$out/logs"

build_app()
{
    local app=$1
    LD_LIBRARY_PATH=${LD_LIBRARY_PATH:-} \
        make -B -C "$repo/stamp/$app" -f ../common/Makefile.tcc \
        CC="${cross}gcc" LD="${cross}gcc" M5_LIBS= GEM5_ROOT="$repo" \
        >"$out/logs/$app-build.log" 2>&1 || {
            echo "FAIL $app RISC-V build (see $out/logs/$app-build.log)" >&2
            return 1
        }
    [[ -x "$repo/stamp/$app/$app.tcc" ]]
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
        ssca2)
            printf '%s' "-s8 -i1.0 -u1.0 -l3 -p3 -t $cpus"
            ;;
        vacation)
            printf '%s' "-c $cpus -n4 -q60 -u90 -r256 -t64"
            ;;
    esac
}

run_app()
{
    local app=$1
    local target=$2
    local cpus=$3
    local dir="$out/$app/$target-p$cpus"
    local gem5="$repo/build/$target/gem5.opt"
    local status
    local extra=()

    mkdir -p -- "$dir"
    if [[ ! -x "$gem5" ]]; then
        echo "SKIP $app $target (binary not built)" >&2
        return 2
    fi
    if [[ $app == bayes ]]; then
        extra=(
            --tcc-directory-tbes=16384
            --tcc-write-set-lines=8192
            --tcc-read-set-lines=8192
            --tcc-write-buffer-bytes=1048576
        )
    fi

    (
        cd "$repo" &&
        timeout 1200s nice -n 19 "$gem5" --listener-mode=off -d "$dir" \
            configs/deprecated/example/se.py \
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cpus" \
            --tcc-event-driven-commit "${extra[@]}" \
            --cmd="stamp/$app/$app.tcc" \
            --options="$(app_options "$app" "$cpus")"
    ) >"$dir/console.log" 2>&1
    status=$?

    if [[ $status -eq 0 ]] &&
       ! grep -aEq 'fatal:|panic:|FAIL:|Error:' "$dir/console.log"; then
        return 0
    fi
    echo "FAIL $app $target ${cpus}c (exit $status; see $dir/console.log)" >&2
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

validate_app()
{
    local app=$1
    local log=$2
    local candidate=$3
    case $app in
        bayes)
            local expected current delta
            expected=$(score "$candidate")
            current=$(score "$log")
            delta=$(awk -v a="$expected" -v b="$current" \
                'BEGIN { d = a - b; if (d < 0) d = -d; print d }')
            awk -v d="${delta:-1}" 'BEGIN { exit !(d <= 0.000001) }'
            ;;
        genome)
            grep -aq 'Sequence matches gene: yes' "$log"
            ;;
        ssca2)
            local expected current
            expected=$(grep -a '^SSCA2_ORACLE status=PASS' "$candidate" |
                tail -n 1)
            current=$(grep -a '^SSCA2_ORACLE status=PASS' "$log" |
                tail -n 1)
            [[ -n "$expected" && "$current" == "$expected" ]]
            ;;
        vacation)
            grep -aq 'Checking tables... done' "$log"
            ;;
    esac
}

append_summary()
{
    local app=$1
    local target=$2
    local cpus=$3
    local dir=$4
    local result=$5
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$app" "$target" "$cpus" \
        "$(stat_value "$dir/stats.txt" simTicks)" \
        "$(stat_value "$dir/stats.txt" .m_tm_commits)" \
        "$(stat_value "$dir/stats.txt" .m_tm_aborts)" \
        "$(stat_value "$dir/stats.txt" .m_tm_conflict_aborts)" \
        "$result" >>"$summary"
}

summary="$out/summary.tsv"
printf 'app\ttarget\tcpus\tsimTicks\tcommits\taborts\tconflict_aborts\tresult\n' \
    >"$summary"
failures=0

for app in "${app_list[@]}"; do
    if ! build_app "$app"; then
        failures=$((failures + 1))
        continue
    fi

    reference="$out/$app/RISCV_TCC_OPT-p1"
    if run_app "$app" RISCV_TCC_OPT 1 "$reference" &&
       validate_app "$app" "$reference/console.log" \
           "$reference/console.log"; then
        append_summary "$app" RISCV_TCC_OPT 1 "$reference" reference
    else
        echo "FAIL $app 1-core oracle" >&2
        failures=$((failures + 1))
        continue
    fi

    for cpus in 2 4 8; do
        for target in RISCV_TCC RISCV_TCC_OPT RISCV_TCC_ADAPT; do
            dir="$out/$app/$target-p$cpus"
            if run_app "$app" "$target" "$cpus" &&
               validate_app "$app" "$dir/console.log" \
                   "$reference/console.log"; then
                echo "PASS $app $target ${cpus}c application oracle"
                append_summary "$app" "$target" "$cpus" "$dir" PASS
            else
                echo "FAIL $app $target ${cpus}-core oracle" >&2
                failures=$((failures + 1))
            fi
        done
    done
done

{
    printf 'commit=%s\n' "$(git -C "$repo" rev-parse HEAD)"
    printf 'compiler=%s\n' "$("${cross}gcc" --version | head -n 1)"
    binaries=()
    for app in "${app_list[@]}"; do
        binaries+=("$repo/stamp/$app/$app.tcc")
    done
    sha256sum "${binaries[@]}"
} >"$out/manifest.txt"

echo "Output: $out"
(( failures == 0 ))
