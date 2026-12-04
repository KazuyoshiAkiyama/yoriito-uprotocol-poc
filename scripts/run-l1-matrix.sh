#!/bin/bash
# L1 swap demo: run the very same check scenario (scripts/run-demo.sh --check)
# once per L1 under uP-L2 — same binaries, same node configs, only the POC_L1
# environment variable differs — and print a summary table.
#
#   scripts/run-l1-matrix.sh            # zenoh, tcp, mqtt, mixed
#   scripts/run-l1-matrix.sh tcp mqtt   # a subset
set -u
cd "$(dirname "$0")/.."
MIXED="zenoh,9511=tcp,9512=mqtt,9503=tcp,9531=mqtt,9505=tcp"
CASES=("$@")
[ ${#CASES[@]} -eq 0 ] && CASES=(zenoh tcp mqtt mixed)

OUT=$(mktemp -d /tmp/poc-l1-matrix.XXXXXX)
declare -a ROWS
RC=0
for c in "${CASES[@]}"; do
  l1=$c
  [ "$c" = "mixed" ] && l1=$MIXED
  echo "=================== L1 = $c ==================="
  start=$(date +%s)
  POC_L1="$l1" scripts/run-demo.sh --check > "$OUT/$c.log" 2>&1
  rc=$?
  dur=$(( $(date +%s) - start ))
  pass=$(grep -c '^\[PASS\]' "$OUT/$c.log")
  fail=$(grep -c '^\[FAIL\]' "$OUT/$c.log")
  if [ $rc -eq 0 ] && grep -q "ALL PASS" "$OUT/$c.log" && grep -q "CHECK PASS" "$OUT/$c.log"; then
    verdict="ALL PASS"
  else
    verdict="FAILED"; RC=1
    tail -25 "$OUT/$c.log"
  fi
  grep -E "ALL PASS|FAILURES|CHECK" "$OUT/$c.log"
  ROWS+=("$(printf '%-6s | %-8s | %2s pass / %s fail | plant-down: %-11s | %3ss' "$c" "$verdict" "$pass" "$fail" \
            "$(grep -q 'availability=Unavailable' "$OUT/$c.log" && echo Unavailable || echo '(not seen)')" "$dur")")
done
echo
echo "L1     | scenario | checks             | plant-down check        | time"
echo "-------+----------+--------------------+-------------------------+-----"
for r in "${ROWS[@]}"; do echo "$r"; done
echo "(mixed = POC_L1=$MIXED)"
echo "logs in $OUT"
exit $RC
