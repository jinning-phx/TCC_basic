#!/usr/bin/env bash
set -euo pipefail

out=${1:?result root required}
csv=$out/summary.csv
echo 'scale,seed,mode,cores,simulator_status,validation,simTicks,hostSeconds,commits,aborts,abort_rate_pct,commit_wait_cycles,max_commit_wait_cycles,commit_retries,timestamp_hol_cycles,timestamp_hol_transactions,max_timestamp_hol_cycles,commit_packet_bytes,commit_data_source_waits,total_edges,application_seconds' >"$csv"

for scale in ${SCALES:-13}; do
  for seed in ${SEEDS:-0}; do
    for cores in ${CORES:-4 8 16}; do
      for mode in ${MODES:-basic fifo timestamp}; do
        suffix="${mode}_p${cores}_s${scale}"
        if (( seed != 0 )); then
          suffix="${suffix}_seed${seed}"
        fi
        d="$out/$suffix"
        simulator_status=missing
        validation=missing
        [[ -f $d/simulator.exit.status ]] && simulator_status=$(<"$d/simulator.exit.status")
        [[ -f $d/validation.status ]] && validation=$(<"$d/validation.status")

        if [[ -f $d/stats.txt ]]; then
          values=$(awk '
          $1=="simTicks"{ticks=$2}
          $1=="hostSeconds"{host=$2}
          $1~/m_tm_commits$/{c+=$2}
          $1~/m_tm_aborts$/{a+=$2}
          $1~/m_tm_commit_wait_cycles$/{w+=$2}
          $1~/m_tm_max_commit_wait_cycles$/{if($2>wm)wm=$2}
          $1~/m_tcc_commit_retries$/{r+=$2}
          $1~/m_tcc_timestamp_wait_cycles$/{tw+=$2}
          $1~/m_tcc_timestamp_wait_transactions$/{tt+=$2}
          $1~/m_tcc_timestamp_max_wait_cycles$/{if($2>twm)twm=$2}
          $1~/m_tcc_commit_packet_bytes$/{pb+=$2}
          $1~/m_tcc_commit_data_source_waits$/{sw+=$2}
          END{printf "%.0f,%.6f,%.0f,%.0f,%.6f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f",ticks,host,c,a,(c+a?100*a/(c+a):0),w,wm,r,tw,tt,twm,pb,sw}
          ' "$d/stats.txt")
        else
          values=$(printf ',%.0s' {1..12})
        fi

        total_edges=
        app_seconds=
        if [[ -f $d/console.log ]]; then
          total_edges=$(awk '$1=="Total" && $2=="no." && $3=="of" && $4=="edges"{v=$6} END{print v}' "$d/console.log")
          app_seconds=$(awk '$1=="Time" && $2=="taken" && $3=="for" && $4=="all"{v=$6} END{print v}' "$d/console.log")
        fi
        echo "$scale,$seed,$mode,$cores,$simulator_status,$validation,$values,$total_edges,$app_seconds" >>"$csv"
      done
    done
  done
done

echo "$csv"
