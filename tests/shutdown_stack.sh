#!/bin/bash
# Repro test for "zone-ecu hangs on shutdown": start a stack, put it in one of
# the situations below, send SIGTERM to every process and require each one to
# be gone within LIMIT seconds (default 10). A process that is still alive is
# reported by name, its thread backtraces are saved when gdb is available, and
# the test fails.
#
#   tests/shutdown_stack.sh [mode ...]      one fresh stack per mode
# Modes:
#   idle          nothing but the settled stack
#   scenario      after a complete hpc-app scenario
#   under-load    while tests/rpc_stress.cpp is firing RPCs (it is stopped too)
#   plant-down    plant killed 2 s earlier (what run-demo.sh --check does
#                 right before its own cleanup): ECUs are in the PAL reconnect loop
#   dead-routers  all four routers SIGKILLed 1 s earlier: the ECUs' uplink
#                 neighbour died without a BYE and the ECUs keep publishing into it
#   startup       SIGTERM 1.5 s after the ECUs were started (links still settling)
# Default (ctest): under-load plant-down dead-routers.
set -u
. "$(dirname "$0")/stack.sh"
LIMIT=${SHUTDOWN_LIMIT_S:-10}
trap 'stack_stop "$LIMIT"' EXIT
[ $# -gt 0 ] || set -- under-load plant-down dead-routers

# Like stack_start, but without the final settle wait.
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
  # The next stack needs the listen ports back.
  for _ in $(seq 1 20); do
    ss -ltnH 2>/dev/null | awk '{print $4}' | grep -qE ':(9600|95[0-9][0-9])$' || break
    sleep 0.5
  done
done
echo "logs in $STACK_LOGDIR"
[ $rc -eq 0 ] && echo "SHUTDOWN TEST PASS" || echo "SHUTDOWN TEST FAILED"
exit $rc
