#!/usr/bin/env bash
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
PLAIN_ROOT=${PLAIN_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3}
TCC_ROOT=${TCC_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/splash3_lu_fft_formal_fixed_20260810}
MODE=${1:?usage: $0 mesi|basic|fifo|adaptive}
CORES=${CORES:-"2 4 8 16"}
RUN_TIMEOUT=${RUN_TIMEOUT:-10m}

case "$MODE" in
  mesi) build=X86_MESI_Two_Level; source_root=$PLAIN_ROOT ;;
  basic) build=X86_TCC; source_root=$TCC_ROOT ;;
  fifo) build=X86_TCC_OPT; source_root=$TCC_ROOT ;;
  adaptive) build=X86_TCC_ADAPT; source_root=$TCC_ROOT ;;
  *) echo "unknown mode: $MODE" >&2; exit 2 ;;
esac

gem5="$GEM5_ROOT/build/$build/gem5.opt"
config="$GEM5_ROOT/configs/deprecated/example/se.py"
mode_root="$RESULT_ROOT/$MODE"
mkdir -p "$mode_root"
summary="$mode_root/summary.tsv"
printf 'mode\tbenchmark\tcores\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tretries\twait_cycles\tpacket_bytes\thost_seconds\n' > "$summary"

stat_sum() {
  awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

for benchmark in lu fft; do
  case "$benchmark" in
    lu)
      binary="$source_root/codes/kernels/lu/contiguous_blocks/LU"
      option_tail='-n128 -b16 -t'
      ;;
    fft)
      binary="$source_root/codes/kernels/fft/FFT"
      option_tail='-m12 -t'
      ;;
  esac
  test -x "$binary" || exit 3
  for cores in $CORES; do
    out="$mode_root/${benchmark}_p${cores}"
    mkdir -p "$out"
    opts="-p$cores $option_tail"
    command=("$gem5" -d "$out" "$config" --ruby
             --cpu-type=TimingSimpleCPU --num-cpus="$cores"
             --cmd="$binary" --options="$opts")
    printf '%q ' "${command[@]}" > "$out/command.txt"
    printf '\n' >> "$out/command.txt"
    /usr/bin/time -p -o "$out/host_time.txt" timeout "$RUN_TIMEOUT" \
        "${command[@]}" > "$out/console.log" 2>&1
    status=$?
    printf '%s\n' "$status" > "$out/exit_code.txt"
    pass=0
    grep -q 'TEST PASSED' "$out/console.log" && pass=1
    sim_ticks=0; sim_insts=0; commits=0; aborts=0; retries=0
    wait_cycles=0; packet_bytes=0
    if test -s "$out/stats.txt"; then
      sim_ticks=$(awk '$1 == "simTicks" {print $2; exit}' "$out/stats.txt")
      sim_insts=$(stat_sum "$out/stats.txt" simInsts)
      commits=$(stat_sum "$out/stats.txt" m_tm_commits)
      aborts=$(stat_sum "$out/stats.txt" m_tm_aborts)
      retries=$(stat_sum "$out/stats.txt" m_tcc_commit_retries)
      wait_cycles=$(stat_sum "$out/stats.txt" m_tm_commit_wait_cycles)
      packet_bytes=$(stat_sum "$out/stats.txt" m_tcc_commit_packet_bytes)
    fi
    host_seconds=$(awk '$1 == "real" {print $2; exit}' "$out/host_time.txt")
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$MODE" "$benchmark" "$cores" "$status" "$pass" "$sim_ticks" \
        "$sim_insts" "$commits" "$aborts" "$retries" "$wait_cycles" \
        "$packet_bytes" "$host_seconds" >> "$summary"
  done
done
