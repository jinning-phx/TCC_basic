#!/usr/bin/env bash
set -euo pipefail

GEM5_ROOT=${GEM5_ROOT:-/home/bxcui/gem5/gem5_v25_tcc}
SPLASH3_ROOT=${SPLASH3_ROOT:-/home/bxcui/gem5/benchmarks/Splash-3-TCC}
script_dir=$(cd "$(dirname "$0")" && pwd)
overlay=${script_dir}/splash3_overlay

test -d "${SPLASH3_ROOT}/codes"
test -f "${GEM5_ROOT}/util/m5/build/x86/out/libm5.a"

cp "${overlay}/codes/Makefile.config" \
   "${SPLASH3_ROOT}/codes/Makefile.config"
cp "${overlay}/codes/kernels/lu/contiguous_blocks/lu.c.in" \
   "${SPLASH3_ROOT}/codes/kernels/lu/contiguous_blocks/lu.c.in"
cp "${overlay}/codes/kernels/fft/fft.c.in" \
   "${SPLASH3_ROOT}/codes/kernels/fft/fft.c.in"

extra_cflags="-DTCC_GEM5 -I${GEM5_ROOT}/include"
extra_ldflags="${GEM5_ROOT}/util/m5/build/x86/out/libm5.a -static -no-pie"

make -C "${SPLASH3_ROOT}/codes/kernels/lu/contiguous_blocks" clean
make -C "${SPLASH3_ROOT}/codes/kernels/lu/contiguous_blocks" -j8 \
    EXTRA_CFLAGS="${extra_cflags}" EXTRA_LDFLAGS="${extra_ldflags}"
make -C "${SPLASH3_ROOT}/codes/kernels/fft" clean
make -C "${SPLASH3_ROOT}/codes/kernels/fft" -j8 \
    EXTRA_CFLAGS="${extra_cflags}" EXTRA_LDFLAGS="${extra_ldflags}"
