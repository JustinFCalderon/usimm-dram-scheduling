#!/usr/bin/env bash
# measure.sh -- run one scheduler arm on one workload and record a stamped row.
#
#   tools/measure.sh <binary-name> <workload> [tag]
#
#   tools/measure.sh r-defer bl-fr-1
#   tools/measure.sh r-defer c1-c2-1
#
# Workloads: bl-fr-1 (black+freq), c1-c2-1 (comm1+comm2). These are the two
# runs the ECE209AS CA4 assignment specifies, on 1channel.cfg.
#
# Appends one row to results/edp.csv. It REFUSES to record a row when:
#   - the git tree is dirty (a result must be traceable to a commit)
#   - the run produced an empty output file, or one with no EDP line
#   - the CSV header does not match the schema this script writes
#
# The empty-file check exists because a re-launched redirect once truncated
# four result files to zero bytes and they were committed that way.
#
# Safe to run concurrently: the CSV append is serialised with flock.
 
set -uo pipefail
 
BIN="${1:?usage: measure.sh <binary-name> <workload> [tag]}"
W="${2:?usage: measure.sh <binary-name> <workload> [tag]}"
TAG="${3:-$BIN}"
 
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TREE="$ROOT/third_party/usimm-v1.3"
CSV="$ROOT/results/edp.csv"
OUT="$ROOT/runs/$TAG-$W.txt"
PRB="$ROOT/runs/$TAG-$W.probe"
 
SCHEMA="schema,timestamp_utc,tag,workload,policy,binary,binary_sha256,source,source_sha256,commit,tree,edp_js,cycles,sys_power_w,mem_power_w,read_page_hit_rate,activates,precharges,reads_serviced,reads_merged,reads_total,max_read_wait,mean_read_wait,wall_s"
SCHEMA_V=1
 
die() { echo "FAIL: $*" >&2; exit 1; }
 
case "$W" in
  bl-fr-1) TRACES="input/black input/freq"  ;;
  c1-c2-1) TRACES="input/comm1 input/comm2" ;;
  *) die "unknown workload '$W' (expected bl-fr-1 or c1-c2-1)" ;;
esac
 
[ -x "$TREE/bin/$BIN" ]      || die "no binary $TREE/bin/$BIN -- run tools/build.sh first"
[ -r "$TREE/bin/$BIN.meta" ] || die "no provenance sidecar $BIN.meta -- rebuild with tools/build.sh"
 
# --- provenance -----------------------------------------------------------
SRC="$(awk -F= '$1=="source"{print $2}'        "$TREE/bin/$BIN.meta")"
SRCSHA="$(awk -F= '$1=="source_sha256"{print $2}' "$TREE/bin/$BIN.meta")"
POL="$(awk -F= '$1=="policy"{print $2}'        "$TREE/bin/$BIN.meta")"
BINSHA="$(sha256sum "$TREE/bin/$BIN" | awk '{print $1}')"
META_BINSHA="$(awk -F= '$1=="binary_sha256"{print $2}' "$TREE/bin/$BIN.meta")"
[ "$BINSHA" = "$META_BINSHA" ] || die "binary $BIN has changed since it was built -- rebuild it"
 
COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo none)"
if [ -z "$(git -C "$ROOT" status --porcelain -- ':(exclude)runs' ':(exclude)results' 2>/dev/null)" ]; then TREESTATE=clean; else TREESTATE=dirty; fi
[ "$TREESTATE" = clean ] || die "working tree is dirty -- commit before measuring, or the row is not a result"
 
# --- run ------------------------------------------------------------------
echo "==> $TAG / $W   (policy $POL, commit $COMMIT)"
T0=$(date +%s)
( cd "$TREE" && "bin/$BIN" input/1channel.cfg $TRACES ) > "$OUT" 2> "$PRB"
RC=$?
T1=$(date +%s)
WALL=$((T1 - T0))
[ "$RC" -eq 0 ] || die "simulator exited $RC"
 
# --- refuse to record a run that produced nothing -------------------------
[ -s "$OUT" ] || die "$OUT is empty -- nothing to record"
[ -s "$PRB" ] || die "$PRB is empty -- the probe produced no output"
 
sv()  { awk -v k="$1" '$0 ~ ("^" k) {for(i=1;i<=NF;i++) if($i=="=" || $i==":") {print $(i+1); exit}}' "$OUT"; }
pv()  { awk -v k="$2" '$3==k{print $4}' "$1"; }
 
EDP="$(awk '/^Energy Delay product/     {print $6}' "$OUT")"
CYC="$(awk '/^Total Simulation Cycles/  {print $4}' "$OUT")"
SYSP="$(awk '/^Total system power/      {print $5}' "$OUT")"
MEMP="$(awk '/^Total memory system power/{print $6}' "$OUT")"
RPHR="$(awk '/^Read Page Hit Rate/      {print $6}' "$OUT")"
SERV="$(awk '/^Total Reads Serviced/    {print $5}' "$OUT")"
MERG="$(awk '/^Num reads merged:/       {print $4}' "$OUT")"
ACT="$(pv  "$PRB" fw_activates)"
PRE="$(pv  "$PRB" fw_precharges)"
MXW="$(pv  "$PRB" max_read_wait)"
MNW="$(pv  "$PRB" mean_read_wait)"
 
[ -n "$EDP" ] || die "$OUT has no 'Energy Delay product' line -- refusing to record"
[ -n "$CYC" ] || die "$OUT has no cycle count -- refusing to record"
[ -n "$ACT" ] || die "$PRB has no fw_activates -- was this binary built with the probe?"
TOT=$((SERV + MERG))
 
# --- append, serialised ---------------------------------------------------
mkdir -p "$ROOT/results"
exec 9>"$CSV.lock"
flock 9 || die "could not lock $CSV.lock"
 
if [ ! -f "$CSV" ]; then echo "$SCHEMA" > "$CSV"; fi
HDR="$(head -1 "$CSV")"
[ "$HDR" = "$SCHEMA" ] || die "results/edp.csv header does not match this script's schema"
 
printf '%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n' \
  "$SCHEMA_V" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" "$TAG" "$W" "$POL" "$BIN" "$BINSHA" \
  "$SRC" "$SRCSHA" "$COMMIT" "$TREESTATE" "$EDP" "$CYC" "$SYSP" "$MEMP" "$RPHR" \
  "$ACT" "$PRE" "$SERV" "$MERG" "$TOT" "$MXW" "$MNW" "$WALL" >> "$CSV"
 
flock -u 9
echo "    EDP $EDP   cycles $CYC   activates $ACT   ${WALL}s   -> results/edp.csv"
