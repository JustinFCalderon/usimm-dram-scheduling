#!/usr/bin/env bash
# t1_rowhit.sh -- exit criterion for the page-hit scheduler.
#
#   tests/t1_rowhit.sh <candidate-output> <baseline-output>
#
# GATE   : candidate Read Page Hit Rate must be STRICTLY greater than baseline.
# GUARDS : the request stream must be untouched. A scheduler reorders
#          requests; it cannot create or destroy them.
# EDP is reported for information and is deliberately NOT a gate here.

set -uo pipefail

CAND="${1:?usage: t1_rowhit.sh <candidate-output> <baseline-output>}"
BASE="${2:?usage: t1_rowhit.sh <candidate-output> <baseline-output>}"
for f in "$CAND" "$BASE"; do
  [ -r "$f" ] || { echo "cannot read: $f" >&2; exit 2; }
done

rphr() { awk '/^Read Page Hit Rate/   {print $6}' "$1"; }
serv() { awk '/^Total Reads Serviced/ {print $5}' "$1"; }
merg() { awk '/^Num reads merged:/    {print $4}' "$1"; }
edp()  { awk '/^Energy Delay product/ {print $6}' "$1"; }
comt() { awk '/^Done: Core/           {print $8}' "$1" | paste -sd' ' - ; }

fail=0
chk() {
  if [ "$2" -eq 0 ]; then printf "  PASS  %-22s %s\n" "$1" "$3"
  else                    printf "  FAIL  %-22s %s\n" "$1" "$3"; fail=1; fi
}

echo "candidate: $CAND"
echo "baseline : $BASE"

# GUARD 1 -- requests conserved: serviced + merged is invariant
cs=$(( $(serv "$CAND") + $(merg "$CAND") ))
bs=$(( $(serv "$BASE") + $(merg "$BASE") ))
if [ "$cs" = "$bs" ]; then r=0; else r=1; fi
chk "reads conserved" "$r" "candidate=$cs baseline=$bs"

# GUARD 2 -- every core commits the same instruction count
cc=$(comt "$CAND"); bb=$(comt "$BASE")
if [ "$cc" = "$bb" ]; then r=0; else r=1; fi
chk "committed unchanged" "$r" "candidate=[$cc] baseline=[$bb]"

# GATE -- row-buffer hit rate must strictly improve
ch=$(rphr "$CAND"); bh=$(rphr "$BASE")
r=$(awk -v c="$ch" -v b="$bh" 'BEGIN{print (c>b)?0:1}')
chk "row hit rate up" "$r" "candidate=$ch baseline=$bh"

# INFO -- never a gate in this test
ce=$(edp "$CAND"); be=$(edp "$BASE")
awk -v c="$ce" -v b="$be" 'BEGIN{
  printf "  INFO  %-22s candidate=%s baseline=%s  (%+.4f%%)\n","EDP",c,b,(c-b)/b*100 }'

if [ "$fail" -eq 0 ]; then echo "RESULT: PASS"; exit 0
else                       echo "RESULT: FAIL"; exit 1; fi