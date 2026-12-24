#!/usr/bin/env bash
# Reproduce the bounded Basic-TCC conformance evidence in one command.
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../.." && pwd)}
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_basic_conformance_${STAMP}}
GEM5_BIN=${GEM5_BIN:-${GEM5_ROOT}/build/X86_TCC/gem5.opt}
GEM5=${GEM5_BIN}
CONFIG=${GEM5_ROOT}/configs/deprecated/example/se.py
PYTHON_CONFIG=${PYTHON_CONFIG:-/usr/bin/python3-config}
GEM5_PYTHON_LIB=${GEM5_PYTHON_LIB:-}
export GEM5_PYTHON_LIB
if [[ -n "${GEM5_PYTHON_LIB}" ]]; then
    export LD_LIBRARY_PATH="${GEM5_PYTHON_LIB}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
fi
BUILD=${BUILD:-1}
JOBS=${JOBS:-$(nproc)}
ITERATIONS=${ITERATIONS:-128}
SEEDS=${SEEDS:-"1 7 19"}
RUN_TIMEOUT=${RUN_TIMEOUT:-120s}

mkdir -p "${RESULT_ROOT}/logs"
STATUS_FILE=${RESULT_ROOT}/step_status.tsv
COMMAND_FILE=${RESULT_ROOT}/commands.log
printf 'step\tstatus\telapsed_seconds\tlog\n' > "${STATUS_FILE}"
: > "${COMMAND_FILE}"

record_command()
{
    printf '%q ' "$@" >> "${COMMAND_FILE}"
    printf '\n' >> "${COMMAND_FILE}"
}

run_step()
{
    local name=$1
    shift
    local log=${RESULT_ROOT}/logs/${name}.log
    local start end elapsed
    start=$(date +%s)
    echo "==> ${name}"
    record_command "$@"
    if "$@" > "${log}" 2>&1; then
        end=$(date +%s)
        elapsed=$((end - start))
        printf '%s\tPASS\t%s\t%s\n' "${name}" "${elapsed}" "${log}" >> "${STATUS_FILE}"
        echo "PASS ${name} (${elapsed}s)"
    else
        local status=$?
        end=$(date +%s)
        elapsed=$((end - start))
        printf '%s\tFAIL(%s)\t%s\t%s\n' "${name}" "${status}" "${elapsed}" "${log}" >> "${STATUS_FILE}"
        echo "FAIL ${name}: see ${log}" >&2
        return "${status}"
    fi
}

write_manifest()
{
    {
        echo "timestamp_utc=${STAMP}"
        echo "gem5_root=${GEM5_ROOT}"
        echo "result_root=${RESULT_ROOT}"
        echo "branch=$(git -C "${GEM5_ROOT}" branch --show-current)"
        echo "commit=$(git -C "${GEM5_ROOT}" rev-parse HEAD)"
        echo "tracked_dirty=$(git -C "${GEM5_ROOT}" status --porcelain --untracked-files=no | wc -l)"
        echo "tracked_diff_sha256=$(git -C "${GEM5_ROOT}" diff --no-ext-diff | sha256sum | awk '{print $1}')"
        echo "build=${BUILD}"
        echo "jobs=${JOBS}"
        echo "iterations=${ITERATIONS}"
        echo "seeds=${SEEDS}"
        echo "run_timeout=${RUN_TIMEOUT}"
        echo "arbiter=basic"
        echo "strict_commit_boundary=1"
        echo "cpu_type=TimingSimpleCPU"
        echo "memory_system=Ruby/TCC"
        echo "host=$(hostname)"
        echo "kernel=$(uname -srmo)"
        echo "python=$(python3 --version 2>&1)"
        echo "gcc=$(gcc --version | head -1)"
        if [[ -x "${GEM5}" ]]; then
            echo "gem5_binary_sha256=$(sha256sum "${GEM5}" | awk '{print $1}')"
            echo "gem5_version=$(${GEM5} --version 2>&1 | head -1)"
        fi
    } > "${RESULT_ROOT}/manifest.txt"
    git -C "${GEM5_ROOT}" status --short --branch > "${RESULT_ROOT}/git_status.txt"
    git -C "${GEM5_ROOT}" diff --no-ext-diff > "${RESULT_ROOT}/tracked_changes.patch"
}

finalize_bundle()
{
    local status=$?
    set +e
    write_manifest
    {
        echo "# Basic TCC conformance reproduction"
        echo
        echo "- overall: $([[ ${status} -eq 0 ]] && echo PASS || echo FAIL)"
        echo "- commit: $(git -C "${GEM5_ROOT}" rev-parse HEAD)"
        echo "- arbiter: Basic"
        echo "- commit boundary: strict"
        echo "- output: ${RESULT_ROOT}"
        echo
        echo "## Step status"
        echo
        echo '```text'
        cat "${STATUS_FILE}"
        echo '```'
        if [[ -f "${RESULT_ROOT}/strict_random/summary.tsv" ]]; then
            echo
            echo "## Strict randomized summary"
            echo
            echo '```text'
            awk -F '\t' 'NR == 1 || $1 == "strict"' "${RESULT_ROOT}/strict_random/summary.tsv"
            echo '```'
        fi
        if [[ -f "${RESULT_ROOT}/transition_coverage.json" ]]; then
            echo
            echo "## Transition coverage"
            echo
            python3 - "${RESULT_ROOT}/transition_coverage.json" <<'PY'
import json, sys
data = json.load(open(sys.argv[1]))
for machine in ("L1Cache", "Directory"):
    row = data[machine]
    print(f"- {machine}: observed {row['observed']}/{row['declared']}; "
          f"classified={row.get('classification_counts', {})}")
print(f"- classification_errors: {len(data.get('classification_errors', []))}")
PY
        fi
    } > "${RESULT_ROOT}/SUMMARY.md"
    find "${RESULT_ROOT}" -type f ! -name SHA256SUMS -print0 | sort -z | \
        xargs -0 sha256sum > "${RESULT_ROOT}/SHA256SUMS"
    exit "${status}"
}
trap finalize_bundle EXIT

write_manifest

if [[ "${BUILD}" == 1 ]]; then
    run_step build env PYTHON_CONFIG="${PYTHON_CONFIG}" \
        scons --ignore-style -C "${GEM5_ROOT}" "build/X86_TCC/gem5.opt" -j"${JOBS}"
else
    printf 'build\tSKIP\t0\texisting binary\n' >> "${STATUS_FILE}"
fi
[[ -x "${GEM5}" ]] || { echo "missing ${GEM5}" >&2; exit 2; }

if [[ ! -f "${GEM5_ROOT}/util/m5/build/x86/out/libm5.a" ]]; then
    run_step build_m5 scons -C "${GEM5_ROOT}/util/m5" \
        build/x86/out/libm5.a -j"${JOBS}"
fi

run_step unit_tests bash -lc \
    "cd '${GEM5_ROOT}/util/tcc_verify' && python3 -m unittest discover -v"
run_step model_basic python3 "${GEM5_ROOT}/util/tcc_verify/model_check_basic_tcc.py"
run_step model_phases_basic python3 \
    "${GEM5_ROOT}/util/tcc_verify/model_check_tcc_phases.py" --mode basic
run_step strict_random env \
    GEM5_ROOT="${GEM5_ROOT}" GEM5_BIN="${GEM5}" \
    RESULT_ROOT="${RESULT_ROOT}/strict_random" \
    ITERATIONS="${ITERATIONS}" SEEDS="${SEEDS}" RUN_TIMEOUT="${RUN_TIMEOUT}" \
    bash "${GEM5_ROOT}/util/tcc_verify/run_strict_commit_boundary_compare.sh"
run_step x86_semantics env \
    GEM5_BIN="${GEM5}" M5_BUILD="${GEM5_ROOT}/util/m5/build/x86/out" \
    RUN_TIMEOUT="${RUN_TIMEOUT}" \
    bash "${GEM5_ROOT}/tests/tcc_semantics/run_x86_semantics.sh" \
    "${RESULT_ROOT}/x86_semantics"
run_step directed_transitions env \
    GEM5_ROOT="${GEM5_ROOT}" GEM5_BIN="${GEM5}" \
    RESULT_ROOT="${RESULT_ROOT}/directed" \
    RUN_TIMEOUT="${RUN_TIMEOUT}" \
    bash "${GEM5_ROOT}/util/tcc_verify/run_protocol_transition_directed.sh"

WRITE_OVERFLOW_OUT=${RESULT_ROOT}/write_overflow_protocol
mkdir -p "${WRITE_OVERFLOW_OUT}"
run_step write_overflow_protocol bash -lc \
    "timeout '${RUN_TIMEOUT}' '${GEM5}' --debug-flags=ProtocolTrace --debug-file=protocol.log -d '${WRITE_OVERFLOW_OUT}' '${CONFIG}' --ruby --cpu-type=TimingSimpleCPU --num-cpus=1 --tcc-event-driven-commit --tcc-strict-commit-boundary --tcc-write-buffer-bytes=8192 --cmd='${GEM5_ROOT}/tests/tcc_semantics/sem_write_overflow' > '${WRITE_OVERFLOW_OUT}/console.log' 2>&1 && grep -q '^PASS:' '${WRITE_OVERFLOW_OUT}/console.log'"

run_step transition_coverage python3 \
    "${GEM5_ROOT}/util/tcc_verify/protocol_transition_coverage.py" \
    --l1 "${GEM5_ROOT}/src/mem/ruby/protocol/TCC-cache.sm" \
    --directory "${GEM5_ROOT}/src/mem/ruby/protocol/TCC-dir.sm" \
    --trace-root "${RESULT_ROOT}/directed" \
    --trace "${WRITE_OVERFLOW_OUT}/protocol.log" \
    --classification "${GEM5_ROOT}/util/tcc_verify/protocol_transition_classification.json" \
    --json "${RESULT_ROOT}/transition_coverage.json"

echo "PASS: Basic TCC conformance bundle written to ${RESULT_ROOT}"
