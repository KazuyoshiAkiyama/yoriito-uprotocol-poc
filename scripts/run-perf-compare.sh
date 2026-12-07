#!/bin/bash
# Before/after comparison of an optimization: run scripts/run-net-bench.sh,
# unchanged, against two build directories in turn and keep every raw result.
# docs/perf-compare.json is derived from the raw files by scripts/perf-compare.py.
#
#   scripts/run-perf-compare.sh <before-build-dir> <after-build-dir> [out-dir] [reps]
#     out-dir default: docs/perf-compare    reps default: 7
#
# One repetition = one full run-net-bench.sh run per side (VARIANTS, default
# "zenoh tcp"). The side that goes first alternates between repetitions, so a
# drift of the machine during the campaign does not favour one side.
set -u
cd "$(dirname "$0")/.."
[ $# -ge 2 ] || { echo "usage: $0 <before-build-dir> <after-build-dir> [out-dir] [reps]"; exit 2; }
BEFORE=$(cd "$1" && pwd) || exit 2
AFTER=$(cd "$2" && pwd) || exit 2
OUT=${3:-docs/perf-compare}
REPS=${4:-7}
export VARIANTS=${VARIANTS:-zenoh tcp}
mkdir -p "$OUT"
COND=$OUT/conditions.txt
{ echo "date: $(date -u +%FT%TZ)"; echo "nproc: $(nproc)"; grep -m1 'model name' /proc/cpuinfo
  echo "kernel: $(uname -r)"; echo "variants: $VARIANTS"; echo "reps: $REPS"
  echo "loadavg before: $(cat /proc/loadavg)"; } > "$COND"
for rep in $(seq 1 "$REPS"); do
  [ $((rep % 2)) = 1 ] && order="before after" || order="after before"
  for side in $order; do
    [ "$side" = before ] && b=$BEFORE || b=$AFTER
    echo "=== rep $rep / $side ($b)"
    BUILD_DIR=$b scripts/run-net-bench.sh "$OUT/$side-$rep.jsonl" > "$OUT/$side-$rep.log" 2>&1 \
      || echo "run-net-bench.sh failed: rep $rep $side"
    echo "loadavg after rep $rep $side: $(cat /proc/loadavg)" >> "$COND"
  done
done
rm -f "$OUT"/*.log
echo "raw results: $OUT ($(ls "$OUT"/*.jsonl | wc -l) files)"
