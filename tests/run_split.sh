#!/bin/bash
# Every check of sim_test, once, over several runs at a time. Usage: tests/run_split.sh <sim_test.exe> <out folder> [runs at once, 8]
cd "$(dirname "$0")/.."; O=$2; mkdir -p "$O"; rm -f "$O"/*.txt "$O"/summary.log; cp "$1" "$O/sim_test_split.exe"; export O
one() { n=$1; s=$SECONDS
  case $n in =*) nice -n 10 "$O/sim_test_split.exe" data 40 ${n#=} ;; *) nice -n 10 "$O/sim_test_split.exe" data 40 only alone,$n ;; esac > "$O/$n.txt" 2>&1
  echo "$n exit $? $((SECONDS-s))s | $(tail -n 1 "$O/$n.txt")" | tee -a "$O/summary.log"; }
export -f one
# every tag the test names, so a new section is never left out; the few with a mode of their own add their extra checks
tags=$(grep -ohE '\b(want|shared)\("[a-z0-9_]+"\)' tests/sim_test.cpp | grep -oE '"[a-z0-9_]+"' | tr -d '"' | sort -u)
{ for t in $tags; do echo $t; done; for m in politics rites voices lore titles papers; do echo "=$m"; done; } | xargs -P "${3:-8}" -I{} bash -c 'one {}'
total=$(grep -c exit "$O/summary.log"); bad=$(grep -vc 'exit 0 ' "$O/summary.log")
echo "runs: $total, not clean: $bad, $SECONDS s"; grep -hE "FAIL" "$O"/*.txt | head -40; [ "$bad" = 0 ]
