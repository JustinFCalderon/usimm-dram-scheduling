#!/usr/bin/env bash
# t2_activates.sh -- exit criterion for the deferred-precharge policy (B2).
#
#   tests/t2_activates.sh <candidate-tag> <baseline-tag> <workload>
#   e.g. tests/t2_activates.sh r-defer q-rowhit bl-fr-1
#
# Reads runs/<tag>-<workload>.txt (stdout) and runs/<tag>-<workload>.probe.
#
# GATE   : fw_activates must be STRICTLY LOWER than the baseline. Finding N
#          established that the sign of the EDP change tracks the sign of the
#          activate change; activates are the mechanism, EDP is a composite.
# GUARDS : the request stream must be untouched -- a scheduler reorders
#          requests, it cannot create or destroy them.
# INFO   : EDP, cycles and precharges reported, never gated on here.
 
set -uo pipefail
 
CT="${1:?usage: t2_activates.sh <candidate-tag> <baseline-tag> <workload>}"
BT="${2:?usage: t2_activates.sh <candidate-tag> <baseline-tag> <workload>}"
W="${3:?usage: t2_activates.sh <candidate-tag> <baseline-tag> <workload>}"
 
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CO="$ROOT/runs/$CT-$W.txt";   CP="$ROOT/runs/$CT-$W.probe"
BO="$ROOT/runs/$BT-$W.txt";   BP="$ROOT/runs/$BT-$W.probe"
for f in "$CO" "$CP" "$BO" "$BP"; do
  [ -r "$f" ] || { echo "cannot read: $f" >&2; exit 2; }
done
 
pv()   { awk -v k="$2" '$3==k{print $4}' "$1"; }          # probe value by label
serv() { awk '/^Total Reads Serviced/ {print $5}' "$1"; }
merg() { awk '/^Num reads merged:/    {print $4}' "$1"; }
edp()  { awk '/^Energy Delay product/ {print $6}' "$1"; }
cyc()  { awk '/^Total Simulation Cycles/{print $4}' "$1"; }
comt() { awk '/^Done: Core/           {print $8}' "$1" | paste -sd' ' - ; }
 
fail=0
chk() {
  if [ "$2" -eq 0 ]; then printf "  PASS  %-22s %s\n" "$1" "$3"
  else                    printf "  FAIL  %-22s %s\n" "$1" "$3"; fail=1; fi
}
 
echo "workload : $W"
echo "candidate: $CT      baseline: $BT"
 
# GUARD 1 -- requests conserved
cs=$(( $(serv "$CO") + $(merg "$CO") ))
bs=$(( $(serv "$BO") + $(merg "$BO") ))
if [ "$cs" = "$bs" ]; then r=0; else r=1; fi
chk "reads conserved" "$r" "candidate=$cs baseline=$bs"
 
# GUARD 2 -- committed instructions per core unchanged
cc=$(comt "$CO"); bb=$(comt "$BO")
if [ "$cc" = "$bb" ]; then r=0; else r=1; fi
chk "committed unchanged" "$r" "candidate=[$cc] baseline=[$bb]"
 
# GATE -- activates must strictly fall
ca=$(pv "$CP" fw_activates); ba=$(pv "$BP" fw_activates)
r=$(awk -v c="$ca" -v b="$ba" 'BEGIN{print (c<b)?0:1}')
d=$(awk -v c="$ca" -v b="$ba" 'BEGIN{printf "%+.4f%%",(c-b)/b*100}')
chk "activates down" "$r" "candidate=$ca baseline=$ba  ($d)"
 
# INFO -- never gates
cp_=$(pv "$CP" fw_precharges); bp_=$(pv "$BP" fw_precharges)
awk -v c="$cp_" -v b="$bp_" 'BEGIN{printf "  INFO  %-22s candidate=%s baseline=%s  (%+.4f%%)\n","precharges",c,b,(c-b)/b*100}'
cc_=$(cyc "$CO"); bc_=$(cyc "$BO")
awk -v c="$cc_" -v b="$bc_" 'BEGIN{printf "  INFO  %-22s candidate=%s baseline=%s  (%+.4f%%)\n","cycles",c,b,(c-b)/b*100}'
ce=$(edp "$CO"); be=$(edp "$BO")
awk -v c="$ce" -v b="$be" 'BEGIN{printf "  INFO  %-22s candidate=%s baseline=%s  (%+.4f%%)\n","EDP",c,b,(c-b)/b*100}'
 
if [ "$fail" -eq 0 ]; then echo "RESULT: PASS"; exit 0
else                       echo "RESULT: FAIL"; exit 1; fi
 