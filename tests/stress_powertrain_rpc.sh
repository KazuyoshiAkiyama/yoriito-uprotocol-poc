#!/bin/bash
set -u
. "$(dirname "$0")/stack.sh"
trap 'stack_stop 10' EXIT
THREADS=${1:-64}
RPCS=${2:-200}
ROUNDS=${3:-2}

stack_start
rc=0
for i in $(seq 1 "$ROUNDS"); do
  echo "--- stress round $i/$ROUNDS: $THREADS threads x $RPCS RPCs ---"
  ( cd "$ROOT" && "$BUILD/tests/rpc-stress" --config configs/hpc-app.conf --threads "$THREADS" --rpcs "$RPCS" ) \
    2>&1 | tee "$STACK_LOGDIR/stress-$i.log"
  [ "${PIPESTATUS[0]}" -eq 0 ] || rc=1
done
OUT=$( cd "$ROOT" && "$BUILD/hpc-app/hpc-app" --config configs/hpc-app.conf --probe Vehicle.Powertrain.Engine.Speed 2>&1 )
echo "$OUT"
echo "$OUT" | grep -q 'availability=Available' || { echo "STRESS FAILED: powertrain route does not answer after the load"; rc=1; }
echo "logs in $STACK_LOGDIR"
[ $rc -eq 0 ] && echo "STRESS TEST PASS" || echo "STRESS TEST FAILED"
exit $rc
