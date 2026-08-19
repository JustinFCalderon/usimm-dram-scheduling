#!/usr/bin/env bash
# build.sh -- build one named USIMM binary from one scheduler source.
#
#   tools/build.sh <scheduler-source> <policy> <output-name>
#
#   tools/build.sh scheduler/probe2.c 0 q-fcfs
#   tools/build.sh scheduler/probe2.c 1 q-rowhit
#
# Every step is checked. The script exits non-zero and says why on any
# failure, so there is no sequence of manual commands for a mangled paste to
# swallow. Only scheduler.c is ever written into the upstream tree; the tree
# is restored to pristine by third_party/fetch-usimm.sh.
 
set -uo pipefail
 
SRC="${1:?usage: build.sh <scheduler-source> <policy 0|1> <output-name>}"
POL="${2:?usage: build.sh <scheduler-source> <policy 0|1> <output-name>}"
OUT="${3:?usage: build.sh <scheduler-source> <policy 0|1> <output-name>}"
 
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TREE="$ROOT/third_party/usimm-v1.3"
LOG="/tmp/build-$OUT.log"
 
die() { echo "FAIL: $*" >&2; exit 1; }
 
[ -r "$ROOT/$SRC" ] || [ -r "$SRC" ] || die "cannot read scheduler source: $SRC"
[ -r "$ROOT/$SRC" ] && SRC="$ROOT/$SRC"
[ -d "$TREE/src" ] || die "no upstream tree at $TREE -- run third_party/fetch-usimm.sh"
 
# --- source hygiene -------------------------------------------------------
CR="$(grep -c $'\r' "$SRC" || true)"
[ "$CR" = "0" ] || die "$SRC contains $CR carriage returns -- save as Unix (LF)"
 
SRCSHA="$(sha256sum "$SRC" | awk '{print $1}')"
 
# --- install into the tree ------------------------------------------------
cp "$SRC" "$TREE/src/scheduler.c" || die "could not install scheduler.c"
cmp -s "$SRC" "$TREE/src/scheduler.c" || die "scheduler.c does not match $SRC after copy"
 
# --- build ----------------------------------------------------------------
CFLAGS="-std=c99 -Wall -c -g -fcommon -DPOLICY=$POL"
( cd "$TREE/src" && make clean && make CFLAGS="$CFLAGS" ) > "$LOG" 2>&1
BUILD_RC=$?
 
if grep -qiE 'error|warning' "$LOG"; then
  echo "--- compiler diagnostics ---" >&2
  grep -iE -A3 'error|warning' "$LOG" >&2
  die "build produced errors or warnings (full log: $LOG)"
fi
[ "$BUILD_RC" -eq 0 ] || die "make exited $BUILD_RC (full log: $LOG)"
[ -x "$TREE/bin/usimm" ] || die "no binary produced (full log: $LOG)"
 
# --- verify the probe actually landed -------------------------------------
NPROBE="$(strings "$TREE/bin/usimm" | grep -c 'PROBE ch' || true)"
 
# --- name it --------------------------------------------------------------
cp "$TREE/bin/usimm" "$TREE/bin/$OUT" || die "could not name binary $OUT"
BINSHA="$(sha256sum "$TREE/bin/$OUT" | awk '{print $1}')"
 
# --- provenance sidecar, read back by tools/measure.sh ---------------------
{
  echo "source=$(basename "$SRC")"
  echo "source_sha256=$SRCSHA"
  echo "policy=$POL"
  echo "binary_sha256=$BINSHA"
} > "$TREE/bin/$OUT.meta"
 
echo "OK  $OUT"
echo "    source        $(basename "$SRC")"
echo "    POLICY        $POL"
echo "    probe strings $NPROBE"
echo "    source sha256 $SRCSHA"
echo "    binary sha256 $BINSHA"
echo "    meta          bin/$OUT.meta"
echo "    log           $LOG"
