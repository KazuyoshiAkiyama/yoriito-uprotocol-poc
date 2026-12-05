#!/bin/bash
# Regression test for the non-idempotent scenario: start ONE stack and run the
# hpc-app scenario twice in a row without restarting anything in between.
# Both runs must end ALL PASS with the same number of checks. At adfc910 the
# second run failed "throttle with EPB on rejected EPB_ENGAGED", because the
# first run left the parking brake released and the scenario took the
# power-on vehicle state for granted.
set -u
. "$(dirname "$0")/stack.sh"
trap 'stack_stop 10' EXIT

stack_start
rc_all=0
first_pass=""
for i in 1 2; do
  log=$STACK_LOGDIR/scenario-run$i.log
  ( cd "$ROOT" && "$BUILD/hpc-app/hpc-app" --config configs/hpc-app.conf ) > "$log" 2>&1
  rc=$?
  pass=$(grep -c '^\[PASS\]' "$log")
  fail=$(grep -c '^\[FAIL\]' "$log")
  echo "run $i: rc=$rc pass=$pass fail=$fail"
  grep -E '^\[FAIL\]|^== scenario done' "$log"
  if [ $rc -ne 0 ] || [ "$fail" -ne 0 ] || ! grep -q 'scenario done: ALL PASS' "$log"; then
    echo "RERUN FAILED: run $i did not pass on the same stack"
    rc_all=1
  fi
  [ -n "$first_pass" ] || first_pass=$pass
  if [ "$pass" != "$first_pass" ]; then
    echo "RERUN FAILED: run $i made $pass checks, run 1 made $first_pass"
    rc_all=1
  fi
done
echo "logs in $STACK_LOGDIR"
[ $rc_all -eq 0 ] && echo "RERUN PASS: scenario passed twice on one stack ($first_pass checks each)"
exit $rc_all
