#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../../.." && pwd)}

export OUT_ROOT=${OUT_ROOT:-${GEM5_ROOT}/results/stamp_finite_calibration}
export BENCHMARKS=${BENCHMARKS:-"kmeans genome ssca2"}
export CORES=${CORES:-"16"}
export TIMEOUT=${TIMEOUT:-15m}
export SSCA2_SCALE=${SSCA2_SCALE:-12}
export RETRY_ABORT_BOUND=${RETRY_ABORT_BOUND:-2}

# Empirical calibration values for the complete predictable profile.  These
# are finite regression settings with guard margins, not universal RTL WCLs.
export RECOVERY_PRETOKEN_BOUND=${RECOVERY_PRETOKEN_BOUND:-64}
export RECOVERY_TOKEN_WAIT_BOUND=${RECOVERY_TOKEN_WAIT_BOUND:-131072}
export RECOVERY_EXECUTION_BOUND=${RECOVERY_EXECUTION_BOUND:-65536}
export RECOVERY_COMMIT_BOUND=${RECOVERY_COMMIT_BOUND:-8192}
export LOGICAL_RETRY_GAP_BOUND=${LOGICAL_RETRY_GAP_BOUND:-8192}
export LOGICAL_EXECUTION_BOUND=${LOGICAL_EXECUTION_BOUND:-131072}
export LOGICAL_TERMINAL_PRETOKEN_BOUND=${LOGICAL_TERMINAL_PRETOKEN_BOUND:-131072}

# Commit-service assumptions.  The capacity-composed H bound uses these
# values, the write-set capacity, core count, and packet serialization model.
export COLLECT_PER_LINE_BOUND=${COLLECT_PER_LINE_BOUND:-128}
export INSTALL_PER_LINE_BOUND=${INSTALL_PER_LINE_BOUND:-24}
export L1_ACK_PER_MESSAGE_BOUND=${L1_ACK_PER_MESSAGE_BOUND:-2}
export RELEASE_PER_LINE_BOUND=${RELEASE_PER_LINE_BOUND:-8}
export CONTROL_BOUND=${CONTROL_BOUND:-256}
# Strict FIFO admits the request before its commit-data snapshot is ready.
# Therefore A/G cover the bounded pre-token preparation interval, rather than
# only the one-cycle registered arbitration decision.
export RELEASE_TO_GRANT_BOUND=${RELEASE_TO_GRANT_BOUND:-131072}
export IDLE_HEAD_TO_GRANT_BOUND=${IDLE_HEAD_TO_GRANT_BOUND:-131072}
# One preparation failure can occur per retry cycle.  Let the independently
# enforced pre-token deadline be authoritative instead of aborting earlier on
# a smaller polling-count budget.
export COMMIT_PREPARE_RETRY_BUDGET=${COMMIT_PREPARE_RETRY_BUDGET:-131072}

exec bash "${SCRIPT_DIR}/run_stamp_predictable_profile.sh"
