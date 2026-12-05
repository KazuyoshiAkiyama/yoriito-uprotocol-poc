# Shared by the stack-level tests (sourced, not executed): brings up the same
# ten processes as scripts/run-demo.sh, with the same settle waits, and stops
# them with a bounded SIGTERM. Fixed localhost ports: one stack at a time.
#
#   stack_start            plant, 4 routers, 5 zone ECUs; logs in $STACK_LOGDIR
#   stack_stop <limit_s>   SIGTERM everything; returns 1 and lists the names in
#                          $STACK_SLOW if a process outlives the limit (those
#                          are then SIGKILLed so the ports are freed)
#   stack_kill <name> <signal>   signal one process of the stack by name
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
BUILD=${BUILD_DIR:-$ROOT/build}
STACK_LOGDIR=$(mktemp -d /tmp/poc-stack.XXXXXX)
STACK_PIDS=""
STACK_NAMES=""
STACK_SLOW=""

stack_spawn() { # name, command...
  local name=$1; shift
  ( cd "$ROOT" && exec "$@" ) > "$STACK_LOGDIR/$name.log" 2>&1 &
  STACK_PIDS="$STACK_PIDS $!"
  STACK_NAMES="$STACK_NAMES $name"
}

stack_start() {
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
  sleep 7
}

stack_pid() { # name -> pid
  set -- "$1" $STACK_PIDS
  local want=$1 n; shift
  for n in $STACK_NAMES; do
    [ "$n" = "$want" ] && { echo "$1"; return 0; }
    shift
  done
  return 1
}

stack_kill() { # name, signal
  local p
  p=$(stack_pid "$1") || return 1
  kill -"$2" "$p" 2>/dev/null
}

stack_alive() { # pid; a zombie counts as exited
  local st
  st=$(ps -o stat= -p "$1" 2>/dev/null) || return 1
  case "$st" in Z*|"") return 1;; esac
  return 0
}

stack_stop() { # limit in seconds
  local limit=$1 p n left still deadline
  local t0 dt
  STACK_SLOW=""
  t0=$(date +%s.%N)
  for p in $STACK_PIDS; do kill -TERM "$p" 2>/dev/null; done
  deadline=$(( $(date +%s) + limit ))
  left=$STACK_PIDS
  while [ -n "$left" ]; do
    still=""
    for p in $left; do
      if stack_alive "$p"; then
        still="$still $p"
      else
        dt=$(awk -v a="$t0" -v b="$(date +%s.%N)" 'BEGIN{printf "%.1f", b-a}')
        echo "pid $p exited within $dt s of SIGTERM" >> "$STACK_LOGDIR/shutdown-times.txt"
      fi
    done
    left=$still
    [ -n "$left" ] || break
    [ "$(date +%s)" -lt "$deadline" ] || break
    sleep 0.2
  done
  set -- $STACK_PIDS
  for n in $STACK_NAMES; do
    p=$1; shift
    sed -i "s/^pid $p /$n (pid $p) /" "$STACK_LOGDIR/shutdown-times.txt" 2>/dev/null
    case " $left " in *" $p "*)
      STACK_SLOW="$STACK_SLOW $n"
      # Keep the evidence of where it is stuck before freeing the ports.
      command -v gdb > /dev/null && timeout 20 gdb -p "$p" -batch -ex 'thread apply all bt' \
        > "$STACK_LOGDIR/$n.hang-backtrace.txt" 2>&1
      echo "$n (pid $p) STILL ALIVE $limit s after SIGTERM; SIGKILL sent" >> "$STACK_LOGDIR/shutdown-times.txt"
      kill -KILL "$p" 2>/dev/null;;
    esac
  done
  echo "--" >> "$STACK_LOGDIR/shutdown-times.txt"
  wait $STACK_PIDS 2>/dev/null   # reap; only the stack, not the caller's other jobs
  STACK_PIDS=""; STACK_NAMES=""
  [ -z "$STACK_SLOW" ]
}
