#!/usr/bin/env bash
set -euo pipefail
out=${1:?result root required}
csv=$out/summary.csv
echo 'workload,mode,cores,status,kmeans_iterations,simTicks,commits,aborts,abort_rate_pct,commit_wait_cycles,max_commit_wait_cycles,timestamp_hol_cycles,timestamp_hol_transactions,max_timestamp_hol_cycles' >"$csv"
for work in low high; do
 for n in 4 8 16; do
  for mode in basic fifo timestamp; do
   d="$out/${work}_${mode}_p${n}"; status=missing
   [[ -f $d/exit.status ]] && status=$(<"$d/exit.status")
   iterations=
   if [[ -f $d/console.log ]]; then
    iterations=$(awk '$1=="KMEANS_ITERATIONS:"{v=$2} END{print v}' "$d/console.log")
   fi
   if [[ -f $d/stats.txt ]]; then
    values=$(awk '$1=="simTicks"{ticks=$2} $1~/m_tm_commits$/{c+=$2} $1~/m_tm_aborts$/{a+=$2} $1~/m_tm_commit_wait_cycles$/{w+=$2} $1~/m_tm_max_commit_wait_cycles$/{if($2>wm)wm=$2} $1~/m_tcc_timestamp_wait_cycles$/{tw+=$2} $1~/m_tcc_timestamp_wait_transactions$/{tt+=$2} $1~/m_tcc_timestamp_max_wait_cycles$/{if($2>twm)twm=$2} END{printf "%.0f,%.0f,%.0f,%.6f,%.0f,%.0f,%.0f,%.0f,%.0f",ticks,c,a,(c+a?100*a/(c+a):0),w,wm,tw,tt,twm}' "$d/stats.txt")
   else values=',,,,,,,,'; fi
   echo "$work,$mode,$n,$status,$iterations,$values" >>"$csv"
  done
 done
done
echo "$csv"
