#!/bin/bash
# Run the through-the-path benchmarks (net-bench) for every L1 and write the
# raw results as JSON lines. docs/performance.md is generated from them by
# scripts/perf-report.py.
#
#   scripts/run-net-bench.sh [results.jsonl]      (default: docs/perf-results.jsonl)
#   QUICK=1 scripts/run-net-bench.sh /tmp/x.jsonl (small sample counts, smoke test)
set -u
cd "$(dirname "$0")/.."
BUILD=${BUILD_DIR:-$PWD/build}
OUT=${1:-docs/perf-results.jsonl}
NB="$BUILD/net-bench/net-bench"
RPC_N=5000; PUB_N=5000; FLOOD_N=100000; SIG_N=2000; STARTS=10
[ -n "${QUICK:-}" ] && { RPC_N=300; PUB_N=500; FLOOD_N=5000; SIG_N=200; STARTS=3; }
# VARIANTS limits the run to some L1 variants (default: all), e.g. to redo one.
VARIANTS=${VARIANTS:-zenoh zenoh-inline tcp mqtt-qos0 mqtt-qos1}
want() { case " $VARIANTS " in *" $1 "*) return 0;; esac; return 1; }
LOG=$(mktemp -d /tmp/poc-bench.XXXXXX)
: > "$OUT"

PIDS=""
start() { n=$1; shift; "$@" > "$LOG/$n.log" 2>&1 & PIDS="$PIDS $!"; }
stop_all() {
  for p in $PIDS; do kill $p 2>/dev/null; done
  sleep 0.4
  for p in $PIDS; do kill -9 $p 2>/dev/null; done
  [ -n "$PIDS" ] && wait $PIDS 2>/dev/null   # only ours: a bare wait would block on the broker
  PIDS=""
}
trap 'stop_all; exit 1' INT TERM
trap stop_all EXIT

# A private broker for the mqtt cases.
MQTT_PORT=${POC_MQTT_PORT:-18831}
printf 'listener %s 127.0.0.1\nallow_anonymous true\npersistence false\nset_tcp_nodelay true\n' "$MQTT_PORT" > "$LOG/mosquitto.conf"
mosquitto -c "$LOG/mosquitto.conf" > "$LOG/broker.log" 2>&1 &
BROKER=$!
trap 'stop_all; kill $BROKER 2>/dev/null; exit 1' INT TERM
trap 'stop_all; kill $BROKER 2>/dev/null' EXIT
export POC_MQTT_BROKER="127.0.0.1:$MQTT_PORT"
sleep 0.5

# variant -> environment
setenv() {
  unset POC_L1 POC_MQTT_QOS POC_ZENOH_INLINE_SEND POC_CODEC
  case "$1" in
    zenoh)        export POC_L1=zenoh ;;
    zenoh-inline) export POC_L1=zenoh POC_ZENOH_INLINE_SEND=1 ;;
    tcp)          export POC_L1=tcp ;;
    mqtt-qos0)    export POC_L1=mqtt POC_MQTT_QOS=0 ;;
    mqtt-qos1)    export POC_L1=mqtt POC_MQTT_QOS=1 ;;
  esac
}

topology_up() {   # direct | r1 | r2
  case "$1" in
    direct) start server "$NB" server --config configs/bench/direct-server.conf ;;
    r1) start router-a "$BUILD/router/router" --config configs/bench/r1-router-a.conf
        start server "$NB" server --config configs/bench/r1-server.conf ;;
    r2) start router-a "$BUILD/router/router" --config configs/bench/r2-router-a.conf
        start router-b "$BUILD/router/router" --config configs/bench/r2-router-b.conf
        start server "$NB" server --config configs/bench/r2-server.conf ;;
  esac
  sleep 1.5
}

echo "== 1. RPC / pub-sub per L1 and topology (protobuf) =="
for v in zenoh zenoh-inline tcp mqtt-qos0 mqtt-qos1; do
  want $v || continue
  for t in direct r1 r2; do
    setenv $v
    topology_up $t
    echo "-- $v / $t"
    "$NB" client --config configs/bench/$t-client.conf --label "$v|$t" \
        --rpc $RPC_N --pads 0,1024,16384 --pub $PUB_N --rate 1000 --flood $FLOOD_N \
        2> "$LOG/client-$v-$t.err" | tee -a "$OUT" | cut -c1-150
    stop_all
  done
done

echo "== 2. codec through the path (2 Routers) =="
for v in zenoh tcp mqtt-qos0; do
  want $v || continue
  for codec in msgpack json; do     # protobuf is covered by step 1
    setenv $v; export POC_CODEC=$codec
    topology_up r2
    echo "-- $v / r2 / $codec"
    "$NB" client --config configs/bench/r2-client.conf --label "$v|r2" --rpc $RPC_N --pads 0,1024 \
        2> "$LOG/client-$v-$codec.err" | tee -a "$OUT" | cut -c1-150
    stop_all
  done
done

echo "== 3. link start-up time (client attaching to a running Router) =="
for v in zenoh tcp mqtt-qos0; do
  want $v || continue
  setenv $v
  topology_up r1
  for k in $(seq 1 $STARTS); do
    "$NB" client --config configs/bench/r1-client.conf --label "$v|start" 2>/dev/null \
      | grep '"startup"' | tee -a "$OUT" | cut -c1-150
    sleep 0.3
  done
  stop_all
done

echo "== 4. real stack through the Signal API (plant + 4 Routers + 5 ECUs) =="
for v in zenoh tcp mqtt-qos0; do
  want $v || continue
  setenv $v
  start plant "$BUILD/vehicle-plant/vehicle-plant" --port 9600 --dump-state 3600
  sleep 0.5
  for r in central front rear powertrain; do start $r-router "$BUILD/router/router" --config configs/$r-router.conf; done
  sleep 1.5
  for z in central front chassis powertrain rear; do start $z-ecu "$BUILD/zone-ecu/zone-ecu" --config configs/$z-ecu.conf --zone $z; done
  sleep 6
  echo "-- $v / real stack"
  "$NB" signal --config configs/hpc-app.conf --n $SIG_N --label "$v|stack" 2> "$LOG/signal-$v.err" \
    | tee -a "$OUT" | cut -c1-150
  stop_all
done

echo "results: $OUT ($(wc -l < "$OUT") records), logs: $LOG"
