#!/usr/bin/env python3
"""Build docs/perf-compare.json from the raw files of scripts/run-perf-compare.sh.

  scripts/perf-compare.py [raw-dir] [out.json]
      raw-dir default: docs/perf-compare    out default: docs/perf-compare.json

Per case (variant x topology) it lists the RPC p50 (77 B, protobuf, padding 0)
of every run, before and after, and derives the verdict from the medians:
a median lower by 10 % or more is "improved", higher by 10 % or more is
"regressed", anything else is "no_change". The variants default to "zenoh tcp";
set VARIANTS to match a campaign of other variants, e.g.
  VARIANTS=zenoh-inline scripts/perf-compare.py docs/perf-compare/inline docs/perf-compare/inline/compare.json
The "conditions" object is prose and is kept from an existing output file;
fill it in by hand once.
"""
import glob
import json
import os
import statistics
import sys

BASE_COMMIT = "522ce2c2de26889be2b995482276972d4734e4d3"
THRESHOLD = 0.10
VARIANTS = tuple(os.environ.get("VARIANTS", "zenoh tcp").split())
TOPOLOGIES = ("direct", "r1", "r2")

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
raw_dir = sys.argv[1] if len(sys.argv) > 1 else "docs/perf-compare"
out = sys.argv[2] if len(sys.argv) > 2 else "docs/perf-compare.json"
os.chdir(root)


def files(side):
    fs = glob.glob(os.path.join(raw_dir, f"{side}-*.jsonl"))
    return sorted(fs, key=lambda f: int(os.path.basename(f).split("-")[1].split(".")[0]))


def p50s(side):
    vals = {}
    for f in files(side):
        for line in open(f, encoding="utf-8"):
            try:
                r = json.loads(line)
            except ValueError:
                continue
            if r.get("test") == "rpc" and r.get("pad") == 0 and r.get("codec") == "protobuf":
                if r.get("n") != 5000 or r.get("failed") != 0:
                    sys.exit(f"{f}: {r.get('label')} n={r.get('n')} failed={r.get('failed')}")
                vals.setdefault(r["label"], []).append(r["p50_us"])
    return vals


before, after = p50s("before"), p50s("after")
cases, med = [], {}
for v in VARIANTS:
    for t in TOPOLOGIES:
        k = f"{v}|{t}"
        b, a = before.get(k, []), after.get(k, [])
        if len(b) < 3 or len(b) != len(a):
            sys.exit(f"{k}: {len(b)} runs before, {len(a)} after (need 3 or more, same count)")
        mb, ma = statistics.median(b), statistics.median(a)
        verdict = "improved" if ma <= mb * (1 - THRESHOLD) else "regressed" if ma >= mb * (1 + THRESHOLD) else "no_change"
        med[k] = (mb, ma)
        cases.append({"variant": v, "topology": t, "before_p50_us": b, "after_p50_us": a,
                      "before_median_us": mb, "after_median_us": ma,
                      "change_pct": round((ma / mb - 1) * 100, 1), "verdict": verdict})
increment = {}
for v in VARIANTS:
    (db, da), (rb, ra) = med[f"{v}|direct"], med[f"{v}|r2"]
    increment[v] = {"before_us": round((rb - db) / 2, 2), "after_us": round((ra - da) / 2, 2)}

conditions = {"machine": "", "load": "", "method": "", "changes_from_section_1": ""}
try:
    conditions.update(json.load(open(out, encoding="utf-8")).get("conditions", {}))
except (OSError, ValueError):
    pass
rec = {"base_commit": BASE_COMMIT, "conditions": conditions,
       "before_raw": files("before"), "after_raw": files("after"),
       "verdict_rule": "median of the per-run p50: -10 % or more = improved, +10 % or more = regressed, else no_change",
       "cases": cases, "router_increment_per_stage_us": increment}
json.dump(rec, open(out, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
open(out, "a").write("\n")
for c in cases:
    print(f"{c['variant']}|{c['topology']}: {c['before_median_us']:.1f} -> {c['after_median_us']:.1f} us "
          f"({c['change_pct']:+.1f} %) {c['verdict']}")
for v, i in increment.items():
    print(f"{v} Router increment per stage: {i['before_us']:.2f} -> {i['after_us']:.2f} us")
