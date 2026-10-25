#!/usr/bin/env bash
# Bounded semantic smoke test for the merged TCC path.
set -uo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
gem5=${GEM5_BIN:-"$repo/build/X86_TCC/gem5.opt"}
m5_build=${M5_BUILD:-"$repo/util/m5/build/x86/out"}

if [[ ! -x "$gem5" || ! -f "$m5_build/libm5.a" ]]; then
    echo "Set GEM5_BIN and M5_BUILD to built gem5 and libm5.a paths." >&2
    exit 2
fi

if [[ $# -gt 0 ]]; then
    out=$1
    if [[ -e "$out" ]]; then
        echo "Output path already exists: $out" >&2
        exit 2
    fi
    mkdir -p -- "$out"
    out=$(cd -- "$out" && pwd)
else
    mkdir -p -- "$repo/results"
    out=$(mktemp -d "$repo/results/tcc_merge_short.XXXXXX")
fi

make -B -C "$repo/tests/tcc_semantics" \
    M5_BUILD="$m5_build" EXTRA_CFLAGS='-DTXNS=80 -DROUNDS=200' \
    sem_random_txn sem_false_violation sem_false_violation_ctl \
    sem_commit_wait sem_waw_war sem_read_overflow \
    sem_write_overflow sem_write_overflow_mp sem_phase_api || exit 2

failures=0
for name in sem_random_txn sem_false_violation sem_false_violation_ctl \
            sem_commit_wait sem_waw_war sem_phase_api; do
    log="$out/$name.log"
    timeout 120s "$gem5" -d "$out/$name" \
        "$repo/configs/deprecated/example/se.py" \
        --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
        --tcc-event-driven-commit \
        --cmd="$repo/tests/tcc_semantics/$name" >"$log" 2>&1
    status=$?
    if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
       ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log"; then
        echo "PASS $name"
    else
        echo "FAIL $name (gem5 exit $status; see $log)" >&2
        failures=$((failures + 1))
    fi
done

name=sem_read_overflow
log="$out/$name.log"
timeout 120s "$gem5" -d "$out/$name" \
    "$repo/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-event-driven-commit \
    --cmd="$repo/tests/tcc_semantics/$name" >"$log" 2>&1
status=$?
if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
   ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log" &&
   grep -aq 'm_tcc_read_overflows[[:space:]]*1[[:space:]]' \
       "$out/$name/stats.txt"; then
    echo "PASS $name (primary and victim exhausted; one overflow)"
else
    echo "FAIL $name (gem5 exit $status; see $log)" >&2
    failures=$((failures + 1))
fi

# This test formerly deadlocked at the directory's default 256-TBE boundary:
# its 256 array lines plus one metadata line require 257 collect entries.
name=sem_write_overflow
log="$out/$name.log"
timeout 120s "$gem5" -d "$out/$name" \
    "$repo/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-event-driven-commit --tcc-write-buffer-bytes=8192 \
    --cmd="$repo/tests/tcc_semantics/$name" >"$log" 2>&1
status=$?
if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
   ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log" &&
   grep -aq 'm_tcc_write_overflows[[:space:]]*1[[:space:]]' \
       "$out/$name/stats.txt"; then
    echo "PASS $name (257 collected lines; one overflow)"
else
    echo "FAIL $name (gem5 exit $status; see $log)" >&2
    failures=$((failures + 1))
fi

# A guest PASS alone does not prove the network-hold path was exercised.
# Require the writer to overflow and the other core to record a real blocked
# data request, then observe completion after release.
name=sem_write_overflow_mp
log="$out/$name.log"
timeout 120s "$gem5" -d "$out/$name" \
    "$repo/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --tcc-event-driven-commit --tcc-write-buffer-bytes=8192 \
    --cmd="$repo/tests/tcc_semantics/$name" >"$log" 2>&1
status=$?
writer_overflows=$(awk '$1 == "system.ruby.l1_cntrl0.sequencer.m_tcc_write_overflows" {print $2}' \
    "$out/$name/stats.txt" 2>/dev/null)
remote_blocks=$(awk '$1 == "system.ruby.l1_cntrl1.sequencer.m_tcc_network_blocked_requests" {print $2}' \
    "$out/$name/stats.txt" 2>/dev/null)
if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
   ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log" &&
   [[ ${writer_overflows:-0} -ge 1 && ${remote_blocks:-0} -ge 1 ]]; then
    echo "PASS $name (writer overflows=$writer_overflows; remote blocked=$remote_blocks)"
else
    echo "FAIL $name (exit=$status; writer overflows=${writer_overflows:-?}; remote blocked=${remote_blocks:-?}; see $log)" >&2
    failures=$((failures + 1))
fi

# Deliberately restore the old undersized directory and demand an explicit
# pre-collect error rather than an infinite commit wait.
name=sem_write_overflow_small_directory
log="$out/$name.log"
timeout 30s "$gem5" -d "$out/$name" \
    "$repo/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 \
    --tcc-event-driven-commit --tcc-directory-tbes=256 \
    --tcc-write-buffer-bytes=8192 \
    --cmd="$repo/tests/tcc_semantics/sem_write_overflow" >"$log" 2>&1
status=$?
if [[ $status -ne 0 && $status -ne 124 ]] &&
   grep -aq 'commit has 257 write-set lines, exceeding configured directory collect capacity 248' "$log"; then
    echo "PASS $name (explicit capacity rejection)"
else
    echo "FAIL $name (gem5 exit $status; see $log)" >&2
    failures=$((failures + 1))
fi

# Regression for a stalled CPU request that survives a conflict abort. The
# transaction marker can clear while RubyPort still owns the retry entry.
make -B -C "$repo/tests/tcc_semantics" \
    M5_BUILD="$m5_build" EXTRA_CFLAGS='-DTXNS=4' sem_random_txn || exit 2
name=sem_random_txn_network_hold_retry
log="$out/$name.log"
timeout 60s "$gem5" -d "$out/$name" \
    "$repo/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --tcc-event-driven-commit --tcc-write-buffer-bytes=64 \
    --cmd="$repo/tests/tcc_semantics/sem_random_txn" >"$log" 2>&1
status=$?
stats="$out/$name/stats.txt"
commits0=$(awk '$1 == "system.ruby.l1_cntrl0.sequencer.m_tm_commits" {print $2}' "$stats" 2>/dev/null)
commits1=$(awk '$1 == "system.ruby.l1_cntrl1.sequencer.m_tm_commits" {print $2}' "$stats" 2>/dev/null)
blocks=$(awk '$1 ~ /\.m_tcc_network_blocked_requests$/ {sum += $2} END {print sum+0}' "$stats" 2>/dev/null)
aborts=$(awk '$1 ~ /\.m_tm_conflict_aborts$/ {sum += $2} END {print sum+0}' "$stats" 2>/dev/null)
if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
   ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log" &&
   [[ ${commits0:-0} -eq 4 && ${commits1:-0} -eq 4 &&
      ${blocks:-0} -ge 1 && ${aborts:-0} -ge 1 ]]; then
    echo "PASS $name (commits=4,4; network blocks=$blocks; aborts=$aborts)"
else
    echo "FAIL $name (exit=$status; commits=${commits0:-?},${commits1:-?}; blocks=${blocks:-?}; aborts=${aborts:-?}; see $log)" >&2
    failures=$((failures + 1))
fi

# Reproduce the high-conflict abort/overflow race that used to leak an old
# CPU store as a nontransactional write and then double-schedule rollback.
make -B -C "$repo/tests/tcc_semantics" \
    M5_BUILD="$m5_build" EXTRA_CFLAGS='-DTXNS=80 -DTXN_SALT=7' sem_random_txn || exit 2
name=sem_random_txn_overflow_abort_drain
log="$out/$name.log"
timeout 120s "$gem5" -d "$out/$name" \
    "$repo/configs/deprecated/example/se.py" \
    --ruby --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --tcc-event-driven-commit --tcc-write-buffer-bytes=64 \
    --cmd="$repo/tests/tcc_semantics/sem_random_txn" >"$log" 2>&1
status=$?
stats="$out/$name/stats.txt"
commits0=$(awk '$1 == "system.ruby.l1_cntrl0.sequencer.m_tm_commits" {print $2}' "$stats" 2>/dev/null)
commits1=$(awk '$1 == "system.ruby.l1_cntrl1.sequencer.m_tm_commits" {print $2}' "$stats" 2>/dev/null)
through=$(awk '$1 ~ /\.m_tcc_write_through_bytes$/ {sum += $2} END {print sum+0}' "$stats" 2>/dev/null)
aborts=$(awk '$1 ~ /\.m_tm_conflict_aborts$/ {sum += $2} END {print sum+0}' "$stats" 2>/dev/null)
if [[ $status -eq 0 ]] && grep -aq 'PASS:' "$log" &&
   ! grep -aEq 'FAIL:|fatal:|panic:|Simulated exit code not 0' "$log" &&
   [[ ${commits0:-0} -eq 80 && ${commits1:-0} -eq 80 &&
      ${through:-0} -ge 1 && ${aborts:-0} -ge 1 ]]; then
    echo "PASS $name (commits=80,80; write-through bytes=$through; aborts=$aborts)"
else
    echo "FAIL $name (exit=$status; commits=${commits0:-?},${commits1:-?}; write-through=${through:-?}; aborts=${aborts:-?}; see $log)" >&2
    failures=$((failures + 1))
fi

abort_count() {
    awk -v core="$2" \
        '$1 == "system.ruby.l1_cntrl" core ".sequencer.m_tm_conflict_aborts" \
         { print $2 }' "$out/$1/stats.txt"
}

if [[ $failures -eq 0 ]]; then
    same=$(abort_count sem_false_violation 0)
    control0=$(abort_count sem_false_violation_ctl 0)
    control1=$(abort_count sem_false_violation_ctl 1)
    if [[ -z "$same" || -z "$control0" || -z "$control1" ||
          $same -le 0 || $control0 -ne 0 || $control1 -ne 0 ]]; then
        echo "FAIL false-violation statistics: same=$same control=$control0,$control1" >&2
        failures=$((failures + 1))
    else
        echo "PASS false-violation statistics: same-line=$same control=0,0"
    fi
fi

echo "Output: $out"
(( failures == 0 ))
