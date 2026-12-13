#!/usr/bin/env bash
# Validate representative STAMP applications on the RISC-V TCC model.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)
cross=${RISCV_CROSS_COMPILE:-riscv64-linux-gnu-}
out=${1:-"$repo/results/riscv_stamp_representative.$(date +%Y%m%d-%H%M%S)"}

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

run_app()
{
    local app=$1
    local target=$2
    local cpus=$3
    local options=$4
    local dir="$out/$app/$target-p$cpus"
    local gem5="$repo/build/$target/gem5.opt"
    local status

    mkdir -p -- "$dir"
    if [[ ! -x "$gem5" ]]; then
        echo "SKIP $app $target (binary not built)" >&2
        return 2
    fi

    (
        cd "$repo" &&
        timeout 600s nice -n 19 "$gem5" --listener-mode=off -d "$dir" \
            configs/deprecated/example/se.py \
            --ruby --cpu-type=TimingSimpleCPU --num-cpus="$cpus" \
            --tcc-event-driven-commit --cmd="stamp/$app/$app.tcc" \
            --options="$options"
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

validate_labyrinth()
{
    local log=$1
    local cpus=$2
    grep -aq 'Maze dimensions = 8 x 8 x 2' "$log" &&
    grep -aq 'Paths to route  = 4' "$log" &&
    grep -aq 'Verification passed' "$log" &&
    { [[ $cpus -eq 1 ]] || grep -aq 'Paths routed    = 4' "$log"; }
}

validate_intruder()
{
    local log=$1
    local attacks found
    attacks=$(awk -F= '/Num attack/{gsub(/[^0-9]/, "", $2); print $2}' "$log")
    found=$(awk -F= '/Num found/{gsub(/[^0-9]/, "", $2); print $2}' "$log")
    [[ ${attacks:-0} -gt 0 && ${found:-0} -eq ${attacks:-0} ]]
}

validate_yada()
{
    local log=$1
    grep -aq 'Final mesh size                 = 40' "$log" &&
    grep -aq 'Number of bad triangles = 0' "$log" &&
    grep -aq 'Final mesh is valid' "$log"
}

summary="$out/summary.tsv"
printf 'app\ttarget\tcpus\tsimTicks\tcommits\taborts\tconflict_aborts\tresult\n' \
    >"$summary"
failures=0

if ! "$repo/tests/tcc_stamp/riscv/run_kmeans.sh" "$out/kmeans"; then
    failures=$((failures + 1))
else
    tail -n +2 "$out/kmeans/summary.tsv" |
        awk -F '\t' -v OFS='\t' '{print "kmeans", $0}' >>"$summary"
fi

labyrinth_input="$repo/results/riscv_stamp_inputs/labyrinth/tiny-8x8x2-n4.txt"
mkdir -p -- "$(dirname "$labyrinth_input")"
cp "$repo/tests/tcc_stamp/riscv/inputs/labyrinth-tiny.txt" \
    "$labyrinth_input"

yada_input="$repo/results/riscv_stamp_inputs/yada/spiral.2"
mkdir -p -- "$(dirname "$yada_input")"
for ext in ele node poly; do
    gzip -dc "$repo/stamp/yada/inputs/spiral.2.$ext.gz" \
        >"$yada_input.$ext" || exit 2
done

for app in labyrinth intruder yada; do
    if ! build_app "$app"; then
        failures=$((failures + 1))
        continue
    fi

    case $app in
        labyrinth)
            labyrinth_options="-i results/riscv_stamp_inputs/labyrinth/"
            labyrinth_options+="tiny-8x8x2-n4.txt"
            p1_options="$labyrinth_options -t 1"
            p2_options="$labyrinth_options -t 2"
            validator=validate_labyrinth
            ;;
        intruder)
            p1_options="-n 8 -l 16 -a 50 -s 1 -t 1"
            p2_options="-n 8 -l 16 -a 50 -s 1 -t 2"
            validator=validate_intruder
            ;;
        yada)
            p1_options="-a 20 -i results/riscv_stamp_inputs/yada/spiral.2 -t 1"
            p2_options="-a 20 -i results/riscv_stamp_inputs/yada/spiral.2 -t 2"
            validator=validate_yada
            ;;
    esac

    reference="$out/$app/RISCV_TCC_OPT-p1"
    if run_app "$app" RISCV_TCC_OPT 1 "$p1_options" &&
       "$validator" "$reference/console.log" 1; then
        append_summary "$app" RISCV_TCC_OPT 1 "$reference" reference
    else
        echo "FAIL $app 1-core application oracle" >&2
        failures=$((failures + 1))
        continue
    fi

    for target in RISCV_TCC RISCV_TCC_OPT RISCV_TCC_ADAPT; do
        dir="$out/$app/$target-p2"
        if run_app "$app" "$target" 2 "$p2_options" &&
           "$validator" "$dir/console.log" 2; then
            echo "PASS $app $target 2c application oracle"
            append_summary "$app" "$target" 2 "$dir" PASS
        else
            echo "FAIL $app $target 2-core application oracle" >&2
            failures=$((failures + 1))
        fi
    done
done

{
    printf 'commit=%s\n' "$(git -C "$repo" rev-parse HEAD)"
    printf 'compiler=%s\n' "$("${cross}gcc" --version | head -n 1)"
    sha256sum \
        "$repo/stamp/kmeans/kmeans.tcc" \
        "$repo/stamp/labyrinth/labyrinth.tcc" \
        "$repo/stamp/intruder/intruder.tcc" \
        "$repo/stamp/yada/yada.tcc" \
        "$repo/results/riscv_stamp_inputs/kmeans/color100" \
        "$labyrinth_input" \
        "$yada_input.ele" "$yada_input.node" "$yada_input.poly"
} >"$out/manifest.txt"

echo "Output: $out"
(( failures == 0 ))
