#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GEM5_ROOT=${GEM5_ROOT:-$(cd -- "${SCRIPT_DIR}/../../.." && pwd)}
STAMP_ARCHIVE=${STAMP_ARCHIVE:-}
STAMP_ROOT=${STAMP_ROOT:-}
DEST_DIR=${DEST_DIR:-}
BUILD_LOG_ROOT=${BUILD_LOG_ROOT:-$GEM5_ROOT/results/stamp_prepare}
PATCH_FILE=$SCRIPT_DIR/stamp-gold-gem5-tcc.patch
ORACLE_PATCH_FILE=$SCRIPT_DIR/stamp-output-oracles.patch
APPS=(bayes genome intruder kmeans labyrinth ssca2 vacation yada)

if [[ -n $STAMP_ARCHIVE ]]; then
  [[ -f $STAMP_ARCHIVE ]] || { echo "missing STAMP_ARCHIVE: $STAMP_ARCHIVE" >&2; exit 2; }
  [[ -n $DEST_DIR ]] || { echo "set DEST_DIR when STAMP_ARCHIVE is used" >&2; exit 2; }
  [[ ! -e $DEST_DIR ]] || { echo "DEST_DIR already exists: $DEST_DIR" >&2; exit 2; }
  mkdir -p "$DEST_DIR"
  unzip -q "$STAMP_ARCHIVE" -d "$DEST_DIR"
  mapfile -t roots < <(find "$DEST_DIR" -type f -path '*/lib/tm.h' -printf '%h\n' | sed 's|/lib$||')
  [[ ${#roots[@]} -eq 1 ]] || { echo "expected exactly one STAMP root in archive" >&2; exit 2; }
  STAMP_ROOT=${roots[0]}
fi

[[ -n $STAMP_ROOT ]] || { echo "set STAMP_ROOT or STAMP_ARCHIVE plus DEST_DIR" >&2; exit 2; }
[[ -f $STAMP_ROOT/lib/tm.h ]] || { echo "invalid STAMP_ROOT: $STAMP_ROOT" >&2; exit 2; }

if ! grep -q 'defined(GEM5_TCC)' "$STAMP_ROOT/lib/tm.h"; then
  patch -d "$STAMP_ROOT" -p1 < "$PATCH_FILE"
else
  for app in "${APPS[@]}"; do
    [[ -f $STAMP_ROOT/$app/Makefile.tcc ]] ||
      { echo "partially patched STAMP root: missing $app/Makefile.tcc" >&2; exit 2; }
  done
  grep -q '_exit(0)' "$STAMP_ROOT/lib/tm.h" ||
    { echo "patched STAMP root has a stale GEM5_TCC shutdown adapter" >&2; exit 2; }
  echo "STAMP tree already carries the GEM5_TCC adapter; patch step skipped."
fi

if ! grep -q 'TCC_ORACLE bayes' "$STAMP_ROOT/bayes/bayes.c"; then
  patch -d "$STAMP_ROOT" -p1 < "$ORACLE_PATCH_FILE"
fi

mkdir -p "$BUILD_LOG_ROOT"
failed=0
for app in "${APPS[@]}"; do
  log=$BUILD_LOG_ROOT/$app.log
  echo "BUILD $app"
  make -C "$STAMP_ROOT/$app" -f Makefile.tcc GEM5_ROOT="$GEM5_ROOT" clean > "$log" 2>&1 || true
  if make -C "$STAMP_ROOT/$app" -f Makefile.tcc GEM5_ROOT="$GEM5_ROOT" >> "$log" 2>&1; then
    echo "PASS $app"
  else
    echo "FAIL $app: see $log" >&2
    failed=1
  fi
done

{
  echo "stamp_root=$STAMP_ROOT"
  echo "gem5_root=$GEM5_ROOT"
  echo "patch_sha256=$(sha256sum "$PATCH_FILE" | awk '{print $1}')"
  echo "oracle_patch_sha256=$(sha256sum "$ORACLE_PATCH_FILE" | awk '{print $1}')"
  echo "apps=${APPS[*]}"
  echo "overall=$([[ $failed -eq 0 ]] && echo PASS || echo FAIL)"
} > "$BUILD_LOG_ROOT/manifest.txt"

echo "STAMP_ROOT=$STAMP_ROOT"
exit "$failed"
