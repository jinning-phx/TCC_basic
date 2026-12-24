#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../.." && pwd)}
RESULT_ROOT=${RESULT_ROOT:-${GEM5_ROOT}/results/tcc_nontransactional_trace}
CONFIG=${GEM5_ROOT}/configs/deprecated/example/se.py
GEM5=${GEM5_BIN:-${GEM5_ROOT}/build/X86_TCC/gem5.opt}
SOURCE=${GEM5_ROOT}/tests/tm/tcc_nontransactional_writer.c
BINARY=${GEM5_ROOT}/tests/tm/tcc_nontransactional_writer_v25
RUN_TIMEOUT=${RUN_TIMEOUT:-120s}
CFLAGS="-O0 -g -std=gnu11 -static -nostdlib -nostartfiles -nodefaultlibs -I${GEM5_ROOT}/include -I${GEM5_ROOT}/util/m5/src"

mkdir -p "${RESULT_ROOT}"
gcc ${CFLAGS} -o "${BINARY}" "${SOURCE}" \
    "${GEM5_ROOT}/util/m5/build/x86/out/libm5.a"

input_hex=$(nm -n "${BINARY}" | awk '$3 == "input" {print "0x" $1; exit}')
output_hex=$(nm -n "${BINARY}" | awk '$3 == "output" {print "0x" $1; exit}')
input=$((input_hex))
output=$((output_hex))
input_end=$((input + 8))
output_end=$((output + 8))

python3 -c 'import json,sys
def add(image, address, value):
    for offset, byte in enumerate(int(value).to_bytes(8, "little")):
        image[hex(address + offset)] = byte
image = {}
add(image, int(sys.argv[1]), int(sys.argv[3]))
add(image, int(sys.argv[2]), int(sys.argv[4]))
print(json.dumps(image, sort_keys=True))' \
    "${input}" "${output}" 1 0 > "${RESULT_ROOT}/initial.json"

python3 -c 'import json,sys
def add(image, address, value):
    for offset, byte in enumerate(int(value).to_bytes(8, "little")):
        image[hex(address + offset)] = byte
image = {}
add(image, int(sys.argv[1]), int(sys.argv[3]))
add(image, int(sys.argv[2]), int(sys.argv[4]))
print(json.dumps(image, sort_keys=True))' \
    "${input}" "${output}" 5 105 > "${RESULT_ROOT}/expected.json"

set +e
LD_LIBRARY_PATH=${GEM5_PYTHON_LIB:-} \
timeout "${RUN_TIMEOUT}" "${GEM5}" --debug-flags=RubySequencer \
    --debug-file=debug.log -d "${RESULT_ROOT}" "${CONFIG}" --ruby \
    --tcc-event-driven-commit --cpu-type=TimingSimpleCPU --num-cpus=2 \
    --cmd="${BINARY}" \
    > "${RESULT_ROOT}/console.log" 2>&1
status=$?
set -e

python3 "${GEM5_ROOT}/util/tcc_verify/project_gem5_tcc_trace.py" \
    --address-range "${input}:${input_end}" \
    --address-range "${output}:${output_end}" \
    --stats "${RESULT_ROOT}/stats.txt" \
    --summary-json "${RESULT_ROOT}/projection.json" \
    "${RESULT_ROOT}/debug.log" "${RESULT_ROOT}/trace.jsonl" \
    > "${RESULT_ROOT}/projection.log" 2>&1

python3 "${GEM5_ROOT}/util/tcc_verify/check_tcc_trace.py" \
    --initial-memory "${RESULT_ROOT}/initial.json" \
    --expected-memory "${RESULT_ROOT}/expected.json" \
    --address-range "${input}:${input_end}" \
    --address-range "${output}:${output_end}" \
    "${RESULT_ROOT}/trace.jsonl" > "${RESULT_ROOT}/checker.log" 2>&1

program_pass=0
grep -q '^PASS: nontransactional writer' "${RESULT_ROOT}/console.log" && \
    program_pass=1
non_tx_stores=$(python3 -c 'import json,sys
print(sum(json.loads(line)["event"] == "NON_TX_STORE" for line in open(sys.argv[1])))' \
    "${RESULT_ROOT}/trace.jsonl")
aborts=$(awk '$1 ~ /m_tm_aborts$/ {x += $2} END {print x + 0}' \
    "${RESULT_ROOT}/stats.txt")

printf 'exit=%s program_pass=%s non_tx_store_bytes=%s aborts=%s\n' \
    "${status}" "${program_pass}" "${non_tx_stores}" "${aborts}"
cat "${RESULT_ROOT}/projection.log"
cat "${RESULT_ROOT}/checker.log"

test "${status}" -eq 0
test "${program_pass}" -eq 1
test "${non_tx_stores}" -eq 8
test "${aborts}" -ge 1
