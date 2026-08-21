#!/usr/bin/env bash
# Compare Water-Nsquared under three explicitly labelled controls:
#   mesi       : original program, MESI_Two_Level, configurable shared L2
#   tcc-plain  : original program, TCC cache hierarchy, no TM instructions
#   tcc-basic  : transactionized program, TCC Basic
set -uo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
PLAIN_ROOT=${PLAIN_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3}
TCC_ROOT=${TCC_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/water_cache_controls_20260821}
MODE=${1:?usage: $0 mesi|tcc-plain|tcc-basic}
CORES=${CORES:-"2 4 8 16"}
MOLECULES=${MOLECULES:-64}
STEPS=${STEPS:-1}
NPRINT=${NPRINT:-$STEPS}
CUTOFF=${CUTOFF:-0.0}
RUN_TIMEOUT=${RUN_TIMEOUT:-20m}
L2_SIZE=${L2_SIZE:-2MiB}
L2_ASSOC=${L2_ASSOC:-8}

case "$MODE" in
  mesi)
    build=X86_MESI_Two_Level
    source_root=$PLAIN_ROOT
    label="mesi-l2-${L2_SIZE}"
    extra_args=(--num-l2caches=1 --l2_size="$L2_SIZE" --l2_assoc="$L2_ASSOC")
    ;;
  tcc-plain)
    build=X86_TCC
    source_root=$PLAIN_ROOT
    label="tcc-plain"
    extra_args=()
    ;;
  tcc-basic)
    build=X86_TCC
    source_root=$TCC_ROOT
    label="tcc-basic"
    extra_args=()
    ;;
  *)
    echo "unknown mode: $MODE" >&2
    exit 2
    ;;
esac

gem5="$GEM5_ROOT/build/$build/gem5.opt"
config="$GEM5_ROOT/configs/deprecated/example/se.py"
binary="$source_root/codes/apps/water-nsquared/WATER-NSQUARED"
mode_root="$RESULT_ROOT/$label"
mkdir -p "$mode_root"
test -x "$gem5" || exit 3
test -x "$binary" || exit 4

summary="$mode_root/summary.tsv"
printf 'mode\tmolecules\tsteps\tcores\texit\tpass\tsim_ticks\tsim_insts\tcommits\taborts\tretries\twait_cycles\tpacket_bytes\txtt\thost_seconds\n' > "$summary"

stat_sum() {
  awk -v suffix="$2" '$1 ~ suffix "$" {total += $2} END {printf "%.0f", total + 0}' "$1"
}

for cores in $CORES; do
  out="$mode_root/water_n${MOLECULES}_p${cores}"
  mkdir -p "$out"
  input="$out/input.txt"
  printf '1.5e-16 %s %s 6\n-1 3000 %s 0\n%s %s\n' \
      "$MOLECULES" "$STEPS" "$NPRINT" "$cores" "$CUTOFF" > "$input"
  command=("$gem5" -d "$out" "$config" --ruby
           --cpu-type=TimingSimpleCPU --num-cpus="$cores"
           "${extra_args[@]}" --cmd="$binary" --input="$input")
  printf '%q ' "${command[@]}" > "$out/command.txt"
  printf '\n' >> "$out/command.txt"
  previous_dir=$PWD
  cd "$source_root/codes/apps/water-nsquared"
  /usr/bin/time -p -o "$out/host_time.txt" timeout "$RUN_TIMEOUT" \
      "${command[@]}" > "$out/console.log" 2>&1
  status=$?
  cd "$previous_dir"
  printf '%s\n' "$status" > "$out/exit_code.txt"

  pass=0
  if test "$status" -eq 0 &&
     grep -q 'Exited Happily with XTT' "$out/console.log" &&
     grep -q 'Exiting @ tick' "$out/console.log" &&
     ! grep -Eq 'fatal:|panic:|ERROR:|Simulated exit code not 0' "$out/console.log"; then
    pass=1
  fi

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
  xtt=$(sed -n 's/.*Exited Happily with XTT = \([^ ]*\).*/\1/p' "$out/console.log" | tail -1)
  host_seconds=$(awk '$1 == "real" {print $2; exit}' "$out/host_time.txt")
  printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$label" "$MOLECULES" "$STEPS" "$cores" "$status" "$pass" \
      "$sim_ticks" "$sim_insts" "$commits" "$aborts" "$retries" \
      "$wait_cycles" "$packet_bytes" "$xtt" "$host_seconds" >> "$summary"
done
