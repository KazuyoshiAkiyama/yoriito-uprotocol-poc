#!/bin/bash
# Bring up the whole PoC on localhost: plant + routers + zone ECUs, then run
# the hpc-app scenario. With --check, assertions are verified and the exit
# code reflects them (used by ctest); without it, logs are tailed at the end.
set -u
cd "$(dirname "$0")/.."
ROOT=$(pwd)
BUILD=${BUILD_DIR:-$ROOT/build}
MODE=demo
[ "${1:-}" = "--check" ] && MODE=check

if [ ! -x "$BUILD/hpc-app/hpc-app" ]; then
  echo "binaries not found in $BUILD - configuring and building first"
  cmake -B "$BUILD" -DPOC_BUILD_GUI=OFF > /tmp/poc-build.log 2>&1
  cmake --build "$BUILD" -j4 >> /tmp/poc-build.log 2>&1 || { echo "build failed, see /tmp/poc-build.log"; exit 1; }
fi

LOGDIR=$(mktemp -d /tmp/poc-demo.XXXXXX)
PIDS=""
start() { # name, command...
  name=$1; shift
  "$@" > "$LOGDIR/$name.log" 2>&1 &
  PIDS="$PIDS $!"
  echo "started $name (pid $!)"
}
cleanup() {
  for p in $PIDS; do kill $p 2>/dev/null; done
  wait 2>/dev/null
}
trap cleanup EXIT INT TERM

PLANT_MODE="--dump-state 3600"
start plant "$BUILD/vehicle-plant/vehicle-plant" --port 9600 $PLANT_MODE
sleep 1
start central-router "$BUILD/router/router" --config configs/central-router.conf
start front-router "$BUILD/router/router" --config configs/front-router.conf
start rear-router "$BUILD/router/router" --config configs/rear-router.conf
start powertrain-router "$BUILD/router/router" --config configs/powertrain-router.conf
sleep 2
start central-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/central-ecu.conf --zone central
start front-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/front-ecu.conf --zone front
start chassis-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/chassis-ecu.conf --zone chassis
start powertrain-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/powertrain-ecu.conf --zone powertrain
start rear-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/rear-ecu.conf --zone rear
# Links (zenoh peer sessions + HELLO handshake) take a few seconds to settle;
# nodes may start in any order and keep retrying meanwhile.
sleep 7

echo "--- hpc-app scenario ---"
"$BUILD/hpc-app/hpc-app" --config configs/hpc-app.conf 2>&1 | tee "$LOGDIR/hpc-app.log"
SCENARIO_RC=${PIPESTATUS:-$?}
if [ "$MODE" = "check" ]; then
  grep -q "ALL PASS" "$LOGDIR/hpc-app.log" || { echo "CHECK FAILED: scenario did not pass"; exit 1; }
  echo "--- plant-down check ---"
  # Kill the plant: chassis signals must become Unavailable, not stale.
  for p in $PIDS; do :; done
  pkill -f "vehicle-plant --port 9600" 2>/dev/null
  sleep 2
  OUT=$("$BUILD/hpc-app/hpc-app" --config configs/hpc-app.conf --probe Vehicle.Speed 2>&1)
  echo "$OUT"
  echo "$OUT" | grep -q "availability=Unavailable" || { echo "CHECK FAILED: expected Unavailable after plant stop"; exit 1; }
  echo "CHECK PASS"
fi
echo "logs in $LOGDIR"
[ "$MODE" = "check" ] && exit 0
exit $SCENARIO_RC
