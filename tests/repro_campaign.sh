#!/bin/bash
# Bounded repro campaign for the two intermittent weaknesses. The trial counts
# and conditions below are fixed; the script runs them once and stops. It is
# not part of ctest (stress takes about 13 minutes, shutdown about 5); its
# outcome is recorded in tests/repro-results.json and tests/REPRO.md.
#
#   tests/repro_campaign.sh stress   [outdir]    18 trials, weakness 2
#   tests/repro_campaign.sh shutdown [outdir]    21 trials, weakness 3
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
WHAT=${1:?stress or shutdown}
OUT=${2:-$(mktemp -d /tmp/poc-campaign.XXXXXX)}
mkdir -p "$OUT"
SUMMARY=$OUT/$WHAT-summary.txt
: > "$SUMMARY"
T0=$(date +%s)
trials=0
failures=0
note() { echo "$*" | tee -a "$SUMMARY"; }

campaign_stress() {
  . "$HERE/stack.sh"
  trap 'stack_stop 10' EXIT
  # trial <label> <command...>: one load run; a failure is a non-zero exit of
  # rpc-stress, i.e. at least one unanswered (or wrongly answered) RPC.
  trial() {
    local label=$1; shift
    trials=$((trials + 1))
    if ( cd "$ROOT" && "$@" ) > "$OUT/stress-$trials.log" 2>&1; then
      note "trial $trials [$label] ok: $(grep '^stress:' "$OUT/stress-$trials.log" | tr '\n' ' ')"
    else
      failures=$((failures + 1))
      note "trial $trials [$label] FAILED: $(grep -E '^stress:|^route|^precondition' "$OUT/stress-$trials.log" | tr '\n' ' ')"
      # A route that lost a link stays dead, so the next trial gets a fresh
      # stack; otherwise one event would be counted once per remaining trial.
      mkdir -p "$OUT/stress-$trials-stack" && cp "$STACK_LOGDIR"/*.log "$OUT/stress-$trials-stack/"
      stack_stop 10 || note "note: slow shutdown after failed trial $trials:$STACK_SLOW"
      sleep 2
      stack_start
    fi
  }
  local S="$BUILD/tests/rpc-stress" i
  two_clients() {
    "$S" --config configs/signal-gui.conf --threads 16 --rpcs 5000 > "$OUT/stress-second-client.log" 2>&1 &
    local second=$! rc=0
    "$S" --config configs/hpc-app.conf --threads 16 --rpcs 5000 || rc=1
    wait $second || rc=1
    grep -E '^stress:' "$OUT/stress-second-client.log"
    return $rc
  }
  with_cpu_hogs() {
    local hogs="" k rc
    for k in 1 2 3 4; do ( while :; do :; done ) & hogs="$hogs $!"; done
    "$@"; rc=$?
    kill $hogs 2>/dev/null; wait $hogs 2>/dev/null
    return $rc
  }

  note "== zenoh (default L1) =="
  stack_start
  for i in $(seq 1 5); do trial "zenoh 16 threads x 5000" "$S" --threads 16 --rpcs 5000; done
  for i in $(seq 1 3); do trial "zenoh 64 threads x 2000" "$S" --threads 64 --rpcs 2000; done
  for i in $(seq 1 3); do trial "zenoh 16 x 5000 + 4 CPU hogs" with_cpu_hogs "$S" --threads 16 --rpcs 5000; done
  for i in $(seq 1 3); do trial "zenoh two clients, 16 x 5000 each" two_clients; done
  stack_stop 10 || note "note: slow shutdown after the zenoh trials:$STACK_SLOW"
  sleep 2
  for l1 in tcp mqtt; do
    note "== POC_L1=$l1 =="
    export POC_L1=$l1
    if [ $l1 = mqtt ]; then
      printf 'listener 18830 127.0.0.1\nallow_anonymous true\npersistence false\nset_tcp_nodelay true\n' > "$OUT/mosquitto.conf"
      mosquitto -c "$OUT/mosquitto.conf" > "$OUT/mosquitto.log" 2>&1 &
      BROKER=$!
      export POC_MQTT_BROKER=127.0.0.1:18830
      sleep 0.5
    fi
    stack_start
    for i in 1 2; do trial "$l1 16 threads x 5000" "$S" --threads 16 --rpcs 5000; done
    stack_stop 10 || note "note: slow shutdown after the $l1 trials:$STACK_SLOW"
    [ $l1 = mqtt ] && { kill $BROKER 2>/dev/null; wait $BROKER 2>/dev/null; }
    unset POC_L1
    sleep 2
  done
  trap - EXIT
}

campaign_shutdown() {
  local mode i
  for mode in idle scenario under-load plant-down dead-routers startup; do
    for i in 1 2 3; do
      trials=$((trials + 1))
      if bash "$HERE/shutdown_stack.sh" $mode > "$OUT/shutdown-$trials.log" 2>&1; then
        note "trial $trials [$mode] ok: $(grep '^shutdown \[' "$OUT/shutdown-$trials.log")"
      else
        failures=$((failures + 1))
        note "trial $trials [$mode] HANG: $(grep 'SHUTDOWN HANG' "$OUT/shutdown-$trials.log")"
      fi
    done
  done
  # The path on which the hang was once seen: run-demo.sh --check and its own
  # cleanup (kill + wait). A hang shows as the 120 s timeout (exit 124).
  for i in 1 2 3; do
    trials=$((trials + 1))
    local t=$(date +%s) rc
    ( cd "$HERE/.." && timeout 120 scripts/run-demo.sh --check ) > "$OUT/shutdown-$trials.log" 2>&1
    rc=$?
    if [ $rc -eq 124 ]; then
      failures=$((failures + 1))
      note "trial $trials [run-demo --check] HANG: still running after 120 s"
      pkill -KILL -x zone-ecu; pkill -KILL -x router; pkill -KILL -x vehicle-plant
    else
      note "trial $trials [run-demo --check] ok: rc=$rc, returned after $(( $(date +%s) - t )) s"
    fi
    sleep 2
  done
}

case "$WHAT" in
  stress) campaign_stress ;;
  shutdown) campaign_shutdown ;;
  *) echo "usage: $0 stress|shutdown [outdir]"; exit 2 ;;
esac
note "RESULT $WHAT: trials=$trials failures=$failures duration_s=$(( $(date +%s) - T0 ))"
[ $failures -eq 0 ]
