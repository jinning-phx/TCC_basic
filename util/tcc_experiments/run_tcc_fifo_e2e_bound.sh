#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
RESULT_ROOT=${RESULT_ROOT:-/home/bxcui/gem5/benchmarks/results/tcc_fifo_e2e_bound_v25}
CORES=${CORES:-"4 8 16"}
RUN_TIMEOUT=${RUN_TIMEOUT:-5m}

COLLECT_CYCLES_PER_LINE=${COLLECT_CYCLES_PER_LINE:-8}
INSTALL_CYCLES_PER_LINE=${INSTALL_CYCLES_PER_LINE:-9}
L1_ACK_CYCLES_PER_MESSAGE=${L1_ACK_CYCLES_PER_MESSAGE:-1}
RELEASE_CYCLES_PER_LINE=${RELEASE_CYCLES_PER_LINE:-8}
CONTROL_CYCLES=${CONTROL_CYCLES:-32}
RELEASE_TO_GRANT_CYCLES=${RELEASE_TO_GRANT_CYCLES:-16}
IDLE_HEAD_TO_GRANT_CYCLES=${IDLE_HEAD_TO_GRANT_CYCLES:-16}
COMMIT_PREPARE_RETRY_BUDGET=${COMMIT_PREPARE_RETRY_BUDGET:-1}

export GEM5_ROOT RESULT_ROOT CORES RUN_TIMEOUT
export MODES=fifo
export EXTRA_GEM5_ARGS="--tcc-event-driven-commit \
--tcc-token-hold-bound-check \
--tcc-fifo-wcl-bound-check \
--tcc-fifo-end-to-end-bound-check \
--tcc-enforce-idle-head-to-grant-deadline \
--tcc-enforce-release-to-grant-deadline \
--tcc-bounded-commit-prepare \
--tcc-commit-prepare-retry-budget=${COMMIT_PREPARE_RETRY_BUDGET} \
--tcc-bound-collect-cycles-per-line=${COLLECT_CYCLES_PER_LINE} \
--tcc-bound-install-cycles-per-line=${INSTALL_CYCLES_PER_LINE} \
--tcc-bound-l1-ack-cycles-per-message=${L1_ACK_CYCLES_PER_MESSAGE} \
--tcc-bound-release-cycles-per-line=${RELEASE_CYCLES_PER_LINE} \
--tcc-bound-control-cycles=${CONTROL_CYCLES} \
--tcc-bound-release-to-grant-cycles=${RELEASE_TO_GRANT_CYCLES} \
--tcc-bound-idle-head-to-grant-cycles=${IDLE_HEAD_TO_GRANT_CYCLES}"

bash "${GEM5_ROOT}/util/tcc_experiments/run_tcc_arbiter_scaling.sh"
python3 "${GEM5_ROOT}/util/tcc_experiments/summarize_tcc_fifo_e2e_bound.py" \
    "${RESULT_ROOT}" | tee "${RESULT_ROOT}/fifo_e2e_summary.tsv"
