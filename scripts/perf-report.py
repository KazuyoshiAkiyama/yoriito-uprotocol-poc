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
    "zenoh-inline": "zenoh-pico（inline 送信）",
    "tcp": "素の TCP",
    "mqtt-qos0": "MQTT 5 QoS 0",
    "mqtt-qos1": "MQTT 5 QoS 1",
}
TOPOS = ["direct", "r1", "r2"]
TNAME = {"direct": "直結（Router 0）", "r1": "Router 1 段", "r2": "Router 2 段"}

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
out.append("### 4.1 RPC 往復レイテンシ（小メッセージ、protobuf、µs）\n")
out.append("要求 77 B・応答ほぼ同サイズ。逐次実行（同時に未完了の要求は 1 件）。\n")
lines = []
for v in VARIANTS:
    for t in TOPOS:
        r = pick("rpc", v, t, pad=0)
        if not r or not r.get("n"):
            continue
        lines.append([VNAME[v], TNAME[t], us(r["p50_us"]), us(r["p90_us"]), us(r["p99_us"]), us(r["p999_us"]),
                      us(r["max_us"]), us(r["mean_us"]), f'{r["rps"]:,.0f}', str(r["failed"])])
out.append(table(["L1", "経路", "p50", "p90", "p99", "p99.9", "max", "平均", "往復/s", "失敗"], lines))

# ---- 2. Router relay cost ----
out.append("\n### 4.2 Router 中継のコスト（RPC p50 の差分、µs）\n")
out.append("1 段あたり = 往復で Router を 2 回通過（要求と応答）＋リンク 1 本ぶんの L1 往復。\n")
lines = []
for v in VARIANTS:
    d, a, b = (pick("rpc", v, t, pad=0) for t in TOPOS)
    if not (d and a and b and d.get("n") and a.get("n") and b.get("n")):
        continue
    lines.append([VNAME[v], us(d["p50_us"]), us(a["p50_us"]), us(b["p50_us"]),
                  us(a["p50_us"] - d["p50_us"]), us(b["p50_us"] - a["p50_us"]),
                  us((b["p50_us"] - d["p50_us"]) / 2)])
out.append(table(["L1", "直結", "1 段", "2 段", "1 段目の増分", "2 段目の増分", "1 段あたり平均"], lines))

# ---- 3. message size ----
out.append("\n### 4.3 メッセージサイズの影響（RPC p50 / p99、µs、protobuf、Router 1 段）\n")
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
        line.append(f'{us(r["p50_us"])} / {us(r["p99_us"])}' if r and r.get("n") else "不達")
    lines.append(line)
out.append(table(hdr, lines))

# ---- 4. codec through the path ----
out.append("\n### 4.4 コーデックの影響（経路込み、Router 2 段、RPC、µs）\n")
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
out.append(table(["L1", "codec", "小: 要求サイズ", "小: p50", "小: p99", "大: 要求サイズ", "大: p50", "大: p99"], lines))

# ---- 5. pub/sub paced ----
out.append("\n### 4.5 Pub/Sub の片道遅延分布（1,000 msg/s で送出、66 B、µs）\n")
lines = []
for v in VARIANTS:
    for t in TOPOS:
        r = pick("pub_paced", v, t)
        if not r:
            continue
        lines.append([VNAME[v], TNAME[t], us(r["p50_us"]), us(r["p90_us"]), us(r["p99_us"]), us(r["p999_us"]),
                      us(r["max_us"]), f'{r["received"]:,} / {r["sent"]:,}', str(r["out_of_order"])])
out.append(table(["L1", "経路", "p50", "p90", "p99", "p99.9", "max", "受信 / 送信", "順序逆転"], lines))

# ---- 6. pub/sub flood ----
out.append("\n### 4.6 Pub/Sub スループット（無制限送出、66 B）\n")
out.append("受信側で観測した到着レートと欠落。遅延 p50 は送出が受信より速いぶんの滞留（キュー待ち）を含む。\n")
lines = []
for v in VARIANTS:
    for t in TOPOS:
        r = pick("pub_flood", v, t)
        if not r:
            continue
        loss = 100.0 * r["lost"] / r["sent"] if r["sent"] else 0
        lines.append([VNAME[v], TNAME[t], f'{r["recv_msgs_per_s"]:,.0f}', f'{r["received"]:,} / {r["sent"]:,}',
                      f"{loss:.1f} %", f'{r["p50_us"] / 1000:,.1f} ms' if r.get("n") else "-"])
out.append(table(["L1", "経路", "受信 msg/s", "受信 / 送出", "欠落", "遅延 p50"], lines))

# ---- 7. start-up ----
out.append("\n### 4.7 起動時間（リンク確立まで、ms）\n")
out.append("起動済みの Router にクライアントが接続し、ハンドシェイク完了（WaitReady）までと、最初の RPC 成功まで。\n")
lines = []
for v in ["zenoh", "tcp", "mqtt-qos0"]:
    s = [r for r in rows if r["test"] == "startup" and r["label"] == f"{v}|start"]
    if not s:
        continue
    lu = sorted(r["link_up_ms"] for r in s)
    fr = sorted(r["first_rpc_ms"] for r in s)
    lines.append([VNAME[v], str(len(s)), f"{statistics.median(lu):.0f}", f"{lu[0]:.0f}", f"{lu[-1]:.0f}",
                  f"{statistics.median(fr):.0f}"])
out.append(table(["L1", "試行", "リンク確立 中央値", "最小", "最大", "初回 RPC 成功 中央値"], lines))

# ---- 8. real stack ----
out.append("\n### 4.8 実スタックでの照合（Signal API 経由、µs）\n")
out.append("プラント＋Router 4＋Zone ECU 5 を起動し、hpc-app と同じ立場のノードから SignalClient で実 ECU を呼ぶ。\n")
lines = []
for v in ["zenoh", "tcp", "mqtt-qos0"]:
    for r in rows:
        if r["test"] != "signal_api" or r["label"] != f"{v}|stack":
            continue
        lines.append([VNAME[v], r["op"], r["path"].replace("Vehicle.", ""), r["owner"], str(r["routers"]),
                      us(r["p50_us"]), us(r["p90_us"]), us(r["p99_us"]), us(r["max_us"]), str(r["failed"])])
out.append(table(["L1", "操作", "Signal", "Owner", "Router 段数", "p50", "p90", "p99", "max", "失敗"], lines))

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
