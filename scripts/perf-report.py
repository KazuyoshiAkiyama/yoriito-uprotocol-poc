#!/usr/bin/env python3
"""Turn the raw net-bench results (JSON lines) into the result tables of
docs/performance.md (the part between the GENERATED markers).

    scripts/perf-report.py [docs/perf-results.jsonl] [docs/performance.md]
"""
import json
import statistics
import sys

SRC = sys.argv[1] if len(sys.argv) > 1 else "docs/perf-results.jsonl"
DOC = sys.argv[2] if len(sys.argv) > 2 else "docs/performance.md"
BEGIN, END = "<!-- BEGIN GENERATED -->", "<!-- END GENERATED -->"

VARIANTS = ["zenoh", "zenoh-inline", "tcp", "mqtt-qos0", "mqtt-qos1"]
VNAME = {
    "zenoh": "zenoh-pico",
    "zenoh-inline": "zenoh-pico (inline send)",
    "tcp": "raw TCP",
    "mqtt-qos0": "MQTT 5 QoS 0",
    "mqtt-qos1": "MQTT 5 QoS 1",
}
TOPOS = ["direct", "r1", "r2"]
TNAME = {"direct": "direct (0 routers)", "r1": "1 router", "r2": "2 routers"}

rows = [json.loads(l) for l in open(SRC) if l.strip()]


def pick(test, variant, topo, codec="protobuf", **kw):
    for r in rows:
        if r["test"] != test or r["label"] != f"{variant}|{topo}" or r["codec"] != codec:
            continue
        if all(r.get(k) == v for k, v in kw.items()):
            return r
    return None


def us(v):
    return f"{v:,.0f}" if v >= 100 else f"{v:.1f}"


def table(header, lines):
    text = lambda i: all(not l[i][:1].isdigit() for l in lines) if lines else i == 0  # text column -> left
    out = ["| " + " | ".join(header) + " |", "|" + "|".join("---" if text(i) else "---:" for i in range(len(header))) + "|"]
    out += ["| " + " | ".join(l) + " |" for l in lines]
    return "\n".join(out)


out = []

# ---- 1. RPC latency by L1 and topology (small message) ----
out.append("### 4.1 RPC round-trip latency for a small protobuf message, in µs\n")
out.append("The request is 77 B and the response is about the same size. 1 request is in flight at a time.\n")
lines = []
for v in VARIANTS:
    for t in TOPOS:
        r = pick("rpc", v, t, pad=0)
        if not r or not r.get("n"):
            continue
        lines.append([VNAME[v], TNAME[t], us(r["p50_us"]), us(r["p90_us"]), us(r["p99_us"]), us(r["p999_us"]),
                      us(r["max_us"]), us(r["mean_us"]), f'{r["rps"]:,.0f}', str(r["failed"])])
out.append(table(["L1", "path", "p50", "p90", "p99", "p99.9", "max", "mean", "round trips/s", "failed"], lines))

# ---- 2. Router relay cost ----
out.append("\n### 4.2 Cost of a router relay, as the difference in RPC p50, in µs\n")
out.append("Per router, the round trip passes through the router twice, once for the request and once for the response. It also adds one L1 round trip on one link.\n")
lines = []
for v in VARIANTS:
    d, a, b = (pick("rpc", v, t, pad=0) for t in TOPOS)
    if not (d and a and b and d.get("n") and a.get("n") and b.get("n")):
        continue
    lines.append([VNAME[v], us(d["p50_us"]), us(a["p50_us"]), us(b["p50_us"]),
                  us(a["p50_us"] - d["p50_us"]), us(b["p50_us"] - a["p50_us"]),
                  us((b["p50_us"] - d["p50_us"]) / 2)])
out.append(table(["L1", "direct", "1 router", "2 routers", "added by router 1", "added by router 2", "mean per router"], lines))

# ---- 3. message size ----
out.append("\n### 4.3 Effect of message size on RPC p50 and p99, in µs, with protobuf and 1 router\n")
pads = sorted({r["pad"] for r in rows if r["test"] == "rpc"})
hdr = ["L1"]
for p in pads:
    r = next((x for x in rows if x["test"] == "rpc" and x["pad"] == p and x["codec"] == "protobuf"), None)
    hdr.append(f'{r["request_bytes"]:,} B' if r else f"pad {p}")
lines = []
for v in VARIANTS:
    line = [VNAME[v]]
    for p in pads:
        r = pick("rpc", v, "r1", pad=p)
        line.append(f'{us(r["p50_us"])} / {us(r["p99_us"])}' if r and r.get("n") else "no data")
    lines.append(line)
out.append(table(hdr, lines))

# ---- 4. codec through the path ----
out.append("\n### 4.4 Effect of the codec on RPC, including the path, through 2 routers, in µs\n")
lines = []
for v in ["zenoh", "tcp", "mqtt-qos0"]:
    for codec in ["protobuf", "msgpack", "json"]:
        small, big = pick("rpc", v, "r2", codec, pad=0), pick("rpc", v, "r2", codec, pad=1024)
        if not small or not small.get("n"):
            continue
        lines.append([VNAME[v], codec, f'{small["request_bytes"]} B', us(small["p50_us"]), us(small["p99_us"]),
                      f'{big["request_bytes"]:,} B' if big else "-",
                      us(big["p50_us"]) if big and big.get("n") else "-",
                      us(big["p99_us"]) if big and big.get("n") else "-"])
out.append(table(["L1", "codec", "small request", "small p50", "small p99", "large request", "large p50", "large p99"], lines))

# ---- 5. pub/sub paced ----
out.append("\n### 4.5 One-way pub/sub delay distribution when sending at 1,000 msg/s, 66 B, in µs\n")
lines = []
for v in VARIANTS:
    for t in TOPOS:
        r = pick("pub_paced", v, t)
        if not r:
            continue
        lines.append([VNAME[v], TNAME[t], us(r["p50_us"]), us(r["p90_us"]), us(r["p99_us"]), us(r["p999_us"]),
                      us(r["max_us"]), f'{r["received"]:,} / {r["sent"]:,}', str(r["out_of_order"])])
out.append(table(["L1", "path", "p50", "p90", "p99", "p99.9", "max", "received / sent", "reordering"], lines))

# ---- 6. pub/sub flood ----
out.append("\n### 4.6 Pub/sub throughput with an unlimited send, 66 B\n")
out.append("The receiver records the arrival rate and the loss. The p50 delay includes queue time when sending is faster than receiving.\n")
lines = []
for v in VARIANTS:
    for t in TOPOS:
        r = pick("pub_flood", v, t)
        if not r:
            continue
        loss = 100.0 * r["lost"] / r["sent"] if r["sent"] else 0
        lines.append([VNAME[v], TNAME[t], f'{r["recv_msgs_per_s"]:,.0f}', f'{r["received"]:,} / {r["sent"]:,}',
                      f"{loss:.1f} %", f'{r["p50_us"] / 1000:,.1f} ms' if r.get("n") else "-"])
out.append(table(["L1", "path", "received msg/s", "received / sent", "loss", "delay p50"], lines))

# ---- 7. start-up ----
out.append("\n### 4.7 Startup time until the link is up, in ms\n")
out.append("The client connects to a router that is already up. One column is the time until the handshake finishes (WaitReady). The other is the time until the first RPC succeeds.\n")
lines = []
for v in ["zenoh", "tcp", "mqtt-qos0"]:
    s = [r for r in rows if r["test"] == "startup" and r["label"] == f"{v}|start"]
    if not s:
        continue
    lu = sorted(r["link_up_ms"] for r in s)
    fr = sorted(r["first_rpc_ms"] for r in s)
    lines.append([VNAME[v], str(len(s)), f"{statistics.median(lu):.0f}", f"{lu[0]:.0f}", f"{lu[-1]:.0f}",
                  f"{statistics.median(fr):.0f}"])
out.append(table(["L1", "trials", "link up, median", "min", "max", "first successful RPC, median"], lines))

# ---- 8. real stack ----
out.append("\n### 4.8 Check against the real stack, through the Signal API, in µs\n")
out.append("The run starts the plant, 4 routers, and 5 zone ECUs. A node in the same role as hpc-app calls a real ECU through SignalClient.\n")
lines = []
for v in ["zenoh", "tcp", "mqtt-qos0"]:
    for r in rows:
        if r["test"] != "signal_api" or r["label"] != f"{v}|stack":
            continue
        lines.append([VNAME[v], r["op"], r["path"].replace("Vehicle.", ""), r["owner"], str(r["routers"]),
                      us(r["p50_us"]), us(r["p90_us"]), us(r["p99_us"]), us(r["max_us"]), str(r["failed"])])
out.append(table(["L1", "operation", "Signal", "Owner", "routers", "p50", "p90", "p99", "max", "failed"], lines))

generated = "\n".join(out) + "\n"
try:
    doc = open(DOC).read()
except FileNotFoundError:
    print(generated)
    sys.exit(0)
if BEGIN in doc and END in doc:
    doc = doc[: doc.index(BEGIN) + len(BEGIN)] + "\n" + generated + doc[doc.index(END):]
    open(DOC, "w").write(doc)
    print(f"updated {DOC} from {SRC} ({len(rows)} records)")
else:
    print(generated)
