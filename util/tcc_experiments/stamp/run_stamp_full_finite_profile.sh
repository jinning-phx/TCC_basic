#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../../.." && pwd)}

export OUT_ROOT=${OUT_ROOT:-${GEM5_ROOT}/results/stamp_full_finite_profile}
export BENCHMARKS=${BENCHMARKS:-
    "bayes genome intruder kmeans labyrinth ssca2 vacation yada"}
export CORES=${CORES:-"4 8"}
export TIMEOUT=${TIMEOUT:-15m}
export SSCA2_SCALE=${SSCA2_SCALE:-12}
export RETRY_ABORT_BOUND=${RETRY_ABORT_BOUND:-2}
export REQUIRE_ZERO_OVERFLOW=${REQUIRE_ZERO_OVERFLOW:-1}
export TCC_WRITE_BUFFER_BYTES=${TCC_WRITE_BUFFER_BYTES:-8192}
export TCC_WRITE_SET_LINES=${TCC_WRITE_SET_LINES:-256}
export TCC_READ_SET_LINES=${TCC_READ_SET_LINES:-512}

# Common empirical contract for all eight STAMP applications at 4 and 8 cores.
# Keep this profile separate from the tighter Kmeans/Genome/SSCA2 calibration.
export RECOVERY_PRETOKEN_BOUND=${RECOVERY_PRETOKEN_BOUND:-64}
export RECOVERY_TOKEN_WAIT_BOUND=${RECOVERY_TOKEN_WAIT_BOUND:-524288}
export RECOVERY_EXECUTION_BOUND=${RECOVERY_EXECUTION_BOUND:-262144}
export RECOVERY_COMMIT_BOUND=${RECOVERY_COMMIT_BOUND:-32768}
export LOGICAL_RETRY_GAP_BOUND=${LOGICAL_RETRY_GAP_BOUND:-1048576}
export LOGICAL_EXECUTION_BOUND=${LOGICAL_EXECUTION_BOUND:-524288}
export LOGICAL_TERMINAL_PRETOKEN_BOUND=${LOGICAL_TERMINAL_PRETOKEN_BOUND:-524288}

export COLLECT_PER_LINE_BOUND=${COLLECT_PER_LINE_BOUND:-128}
export INSTALL_PER_LINE_BOUND=${INSTALL_PER_LINE_BOUND:-96}
export L1_ACK_PER_MESSAGE_BOUND=${L1_ACK_PER_MESSAGE_BOUND:-2}
export RELEASE_PER_LINE_BOUND=${RELEASE_PER_LINE_BOUND:-8}
export CONTROL_BOUND=${CONTROL_BOUND:-256}

# Strict FIFO admission precedes commit-data preparation, so A/G include the
# same bounded pre-token interval as the terminal-pretoken contract.
export RELEASE_TO_GRANT_BOUND=${RELEASE_TO_GRANT_BOUND:-524288}
export IDLE_HEAD_TO_GRANT_BOUND=${IDLE_HEAD_TO_GRANT_BOUND:-524288}
export COMMIT_PREPARE_RETRY_BUDGET=${COMMIT_PREPARE_RETRY_BUDGET:-524288}

exec bash "${SCRIPT_DIR}/run_stamp_predictable_profile.sh"
