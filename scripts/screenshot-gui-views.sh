#!/bin/bash
# Regenerate the signal-gui view screenshots in docs/ (needs Xvfb + ImageMagick).
# Brings up plant + routers + ECUs headless, poses the vehicle through the
# Signal API (hpc-app --set), then captures signal-gui once per view.
#
#   scripts/screenshot-gui-views.sh [outdir]      (default: docs)
set -u
cd "$(dirname "$0")/.."
BUILD=${BUILD_DIR:-$PWD/build}
OUT=${1:-docs}
LOG=$(mktemp -d /tmp/poc-shots.XXXXXX)
PIDS=""
start() { n=$1; shift; "$@" > "$LOG/$n.log" 2>&1 & PIDS="$PIDS $!"; }
cleanup() { for p in $PIDS; do kill $p 2>/dev/null; done; wait 2>/dev/null; }
trap cleanup EXIT INT TERM

start plant "$BUILD/vehicle-plant/vehicle-plant" --port 9600 --dump-state 3600
sleep 1
for r in central front rear powertrain; do start $r-router "$BUILD/router/router" --config configs/$r-router.conf; done
sleep 2
for z in central front chassis powertrain rear; do start $z-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/$z-ecu.conf --zone $z; done
sleep 7

# Pose: lamps on, left indicator, door + trunk open, wipers, some steering.
"$BUILD/hpc-app/hpc-app" --config configs/hpc-app.conf \
  --set Vehicle.Body.Lights.Headlights=LowBeam \
  --set Vehicle.Body.Lights.Taillights=true \
  --set Vehicle.Body.Lights.Indicators.Left=true \
  --set Vehicle.Cabin.Door.Row1.Left.IsOpen=true \
  --set Vehicle.Body.Trunk.IsOpen=true \
  --set Vehicle.Body.Windshield.Wipers.Front=Low \
  --set Vehicle.Chassis.SteeringWheel.Angle=25 || exit 1
sleep 2

for view in top side rear front; do
  xvfb-run -a -s "-screen 0 1420x920x24" bash -c "
    '$BUILD/signal-gui/signal-gui' --config configs/signal-gui.conf --view $view > '$LOG/gui-$view.log' 2>&1 &
    G=\$!; sleep 6; import -window root '$OUT/signal-gui-view-$view.png'; kill \$G"
  echo "wrote $OUT/signal-gui-view-$view.png"
done
