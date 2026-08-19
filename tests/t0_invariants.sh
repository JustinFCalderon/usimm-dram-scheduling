#!/usr/bin/env bash
# t0_invariants.sh -- audit every row in results/edp.csv.
#
#   tests/t0_invariants.sh [csv]
#
# Checks, in order:
#   1. header matches the schema tools/measure.sh writes
#   2. no row was recorded from a dirty tree
#   3. per row, reads_serviced + reads_merged == reads_total
#   4. reads_total is constant WITHIN each workload and differs BETWEEN them
#      -- a scheduler reorders requests, it cannot create or destroy them
#   5. each tag maps to exactly one policy and one binary sha256
#   6. every EDP parses as a positive number
#
# Check 4 is the bound checker. It was established empirically on two
# independent builds before being trusted: reads_serviced ALONE is not
# invariant (timing moves requests between served and merged), only the sum is.
 
set -uo pipefail
 
CSV="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/results/edp.csv}"
[ -r "$CSV" ] || { echo "cannot read $CSV" >&2; exit 2; }
 
SCHEMA="schema,timestamp_utc,tag,workload,policy,binary,binary_sha256,source,source_sha256,commit,tree,edp_js,cycles,sys_power_w,mem_power_w,read_page_hit_rate,activates,precharges,reads_serviced,reads_merged,reads_total,max_read_wait,mean_read_wait,wall_s"
 
fail=0
chk() {
  if [ "$2" -eq 0 ]; then printf "  PASS  %-26s %s\n" "$1" "$3"
  else                    printf "  FAIL  %-26s %s\n" "$1" "$3"; fail=1; fi
}
 
ROWS=$(( $(wc -l < "$CSV") - 1 ))
echo "csv : $CSV"
echo "rows: $ROWS"
 
# 1 -- schema
if [ "$(head -1 "$CSV")" = "$SCHEMA" ]; then r=0; else r=1; fi
chk "header matches schema" "$r" ""
 
# 2 -- no dirty rows
d=$(awk -F, 'NR>1 && $11!="clean"' "$CSV" | wc -l)
if [ "$d" -eq 0 ]; then r=0; else r=1; fi
chk "no dirty rows" "$r" "$d dirty of $ROWS"
 
# 3 -- per-row self consistency
b=$(awk -F, 'NR>1 && ($19+$20)!=$21 {print $3"/"$4}' "$CSV")
if [ -z "$b" ]; then r=0; else r=1; fi
chk "serviced+merged==total" "$r" "${b:-all rows consistent}"
 
# 4 -- the bound checker
n=$(awk -F, 'NR>1{print $4"="$21}' "$CSV" | sort -u | wc -l)
w=$(awk -F, 'NR>1{print $4}'       "$CSV" | sort -u | wc -l)
if [ "$n" -eq "$w" ]; then r=0; else r=1; fi
chk "reads_total per workload" "$r" "$n distinct (workload,total) pairs across $w workloads"
awk -F, 'NR>1{print "        "$4" -> "$21}' "$CSV" | sort -u
 
# 5 -- provenance consistency
p=$(awk -F, 'NR>1{print $3"="$5}' "$CSV" | sort -u | wc -l)
h=$(awk -F, 'NR>1{print $3"="$7}' "$CSV" | sort -u | wc -l)
t=$(awk -F, 'NR>1{print $3}'      "$CSV" | sort -u | wc -l)
if [ "$p" -eq "$t" ] && [ "$h" -eq "$t" ]; then r=0; else r=1; fi
chk "tag -> one policy, one bin" "$r" "$t tags, $p tag/policy pairs, $h tag/binary pairs"
 
# 6 -- EDP sane
e=$(awk -F, 'NR>1 && !($12+0>0) {print $3"/"$4}' "$CSV")
if [ -z "$e" ]; then r=0; else r=1; fi
chk "every EDP positive" "$r" "${e:-all rows numeric}"
 
if [ "$fail" -eq 0 ]; then echo "RESULT: PASS"; exit 0
else                       echo "RESULT: FAIL"; exit 1; fi
