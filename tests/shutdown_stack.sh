#!/bin/bash
set -u
. "$(dirname "$0")/stack.sh"
LIMIT=${SHUTDOWN_LIMIT_S:-10}
trap 'stack_stop "$LIMIT"' EXIT
[ $# -gt 0 ] || set -- under-load plant-down dead-routers

stack_start_no_settle() {
  local n
  STACK_PIDS=""; STACK_NAMES=""
  stack_spawn plant "$BUILD/vehicle-plant/vehicle-plant" --port 9600 --dump-state 3600
  sleep 1
  for n in central front rear powertrain; do
    stack_spawn $n-router "$BUILD/router/router" --config configs/$n-router.conf
  done
  sleep 2
  for n in central front chassis powertrain rear; do
    stack_spawn $n-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/$n-ecu.conf --zone $n
  done
}

rc=0
for mode in "$@"; do
  load_pid=""
  case "$mode" in
    startup) stack_start_no_settle; sleep 1.5 ;;
    *) stack_start ;;
  esac
  case "$mode" in
    idle|startup) ;;
    scenario)
      ( cd "$ROOT" && "$BUILD/hpc-app/hpc-app" --config configs/hpc-app.conf ) > "$STACK_LOGDIR/scenario.log" 2>&1
      ;;
    under-load)
      ( cd "$ROOT" && exec "$BUILD/tests/rpc-stress" --config configs/hpc-app.conf --threads 8 --rpcs 200000 ) \
        > "$STACK_LOGDIR/load.log" 2>&1 &
      load_pid=$!
      sleep 3
      ;;
    plant-down)
      stack_kill plant KILL
      sleep 2
      ;;
    dead-routers)
      for r in central front rear powertrain; do stack_kill $r-router KILL; done
      sleep 1
      ;;
    *) echo "unknown mode: $mode"; exit 2 ;;
  esac
  if stack_stop "$LIMIT"; then
    echo "shutdown [$mode]: all 10 processes gone within $LIMIT s of SIGTERM (slowest: $(grep -v '^--' "$STACK_LOGDIR/shutdown-times.txt" | tail -1))"
  else
    echo "SHUTDOWN HANG [$mode]: still alive $LIMIT s after SIGTERM:$STACK_SLOW (logs and backtraces in $STACK_LOGDIR)"
    rc=1
  fi
  if [ -n "$load_pid" ]; then kill "$load_pid" 2>/dev/null; wait "$load_pid" 2>/dev/null; fi
  : > "$STACK_LOGDIR/shutdown-times.txt"
  for _ in $(seq 1 20); do
    ss -ltnH 2>/dev/null | awk '{print $4}' | grep -qE ':(9600|95[0-9][0-9])$' || break
    sleep 0.5
  done
done
echo "logs in $STACK_LOGDIR"
[ $rc -eq 0 ] && echo "SHUTDOWN TEST PASS" || echo "SHUTDOWN TEST FAILED"
exit $rc
