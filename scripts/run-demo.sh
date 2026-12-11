#!/bin/bash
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
start() {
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

echo "L1: ${POC_L1:-zenoh (config default)}"
case "${POC_L1:-}" in
  *mqtt*)
    if [ -z "${POC_MQTT_BROKER:-}" ]; then
      command -v mosquitto > /dev/null || { echo "mosquitto broker not found (apt: mosquitto)"; exit 1; }
      MQTT_PORT=${POC_MQTT_PORT:-18830}
      printf 'listener %s 127.0.0.1\nallow_anonymous true\npersistence false\nset_tcp_nodelay true\n' "$MQTT_PORT" > "$LOGDIR/mosquitto.conf"
      start mqtt-broker mosquitto -c "$LOGDIR/mosquitto.conf"
      export POC_MQTT_BROKER="127.0.0.1:$MQTT_PORT"
      sleep 0.5
    fi
    echo "MQTT broker: $POC_MQTT_BROKER (QoS ${POC_MQTT_QOS:-0})"
    ;;
esac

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
sleep 7

echo "--- hpc-app scenario ---"
"$BUILD/hpc-app/hpc-app" --config configs/hpc-app.conf 2>&1 | tee "$LOGDIR/hpc-app.log"
SCENARIO_RC=${PIPESTATUS:-$?}
if [ "$MODE" = "check" ]; then
  grep -q "ALL PASS" "$LOGDIR/hpc-app.log" || { echo "CHECK FAILED: scenario did not pass"; exit 1; }
  echo "--- plant-down check ---"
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
