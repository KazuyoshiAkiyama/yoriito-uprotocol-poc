# Performance through the communication path

`codec-bench` measures a codec by itself. A protobuf payload in that bench is 82 B. The numbers here are separate. Each run passes through uP-L2, the codec, L1, and a router. There is one set of numbers per L1. The tool is `net-bench`. The runner is `scripts/run-net-bench.sh`. `scripts/perf-report.py` builds the tables in Results from `docs/perf-results.jsonl`.

## Preconditions

Read this section before the tables. Every number below holds only inside these limits.

- The traffic is inter-process communication on one machine. Every process runs on one VM. Every link is loopback, `127.0.0.1`. The numbers do not include delay, loss, or bandwidth of a real network. They are not numbers for automotive Ethernet or CAN FD.
- The machine is a 2 vCPU VM, an Intel Xeon at 2.1 GHz, with 8 GB of memory, Linux 6.18, inside a container. The client, the server, the routers, and sometimes a broker share those 2 cores. A path with more processes waits on the scheduler more often. p99 and above, and max, show that fight for the CPU more than they show a property of the L1.
- The build is GCC 13.3, Release (`-O3`). zenoh-pico is 1.10, main as of 2026-11-09. mosquitto and libmosquitto are 2.0.18. The broker has `set_tcp_nodelay true`.
- Each case is one run. There is no confidence interval from repeats. Read a difference of a few percent as noise.
- The clock is `CLOCK_MONOTONIC`, in nanoseconds. The sender and the receiver are on the same machine, so one-way delay does not need the clocks to be aligned.

## What was measured

| Question | Method |
|---|---|
| RPC round-trip latency | The client sends an RpcRequest and waits for the echo server's RpcResponse. 5,000 calls in sequence, after 500 warmup calls. The request and the response are the same size. |
| Path length | Direct, with 0 routers and 1 link. 1 router, with 2 links. 2 routers, with 3 links. The 2-router path has the same shape as hpc-app, Central Router, Front Router, chassis-ecu. |
| Cost of a router relay | The difference in p50 across those 3 paths. |
| Message size | Padding in the `reason` field. Requests of 77 B, about 1.1 KB, and about 16 KB. |
| Codec | protobuf, msgpack, and json, switched for the whole path with `POC_CODEC`. RPC through 2 routers. |
| Pub/sub delay distribution | The server publishes 5,000 messages at 1,000 msg/s, with the send time in the message. The client records the gap to the receive time. The router forwards on the reverse path it learned when the subscribe RPC passed through. |
| Pub/sub throughput | The same path sends 100,000 messages with no rate limit. The receiver records the arrival rate and the loss. |
| Startup time | From the moment the client connects to a router that is already up, until the link is up (`WaitReady`), and until the first RPC succeeds. 10 trials. |
| Check against the real stack | The same full process set as the demo. `SignalClient` calls `GetCurrent` and `SetTarget` on a real zone ECU, 2,000 times. |

There are 5 L1 variants. zenoh-pico is the default, and it uses a dedicated send thread. zenoh-pico inline send sets `POC_ZENOH_INLINE_SEND=1`. It skips the handoff to the send thread. It is the old method, kept so the handoff cost can be measured. It is not the default, for the reasons in [docs/l1-swap.md](docs/l1-swap.md) section 5. The other variants are raw TCP, MQTT 5 QoS 0, and MQTT 5 QoS 1.

Sections 4.1 to 4.7 use the `net-bench` echo server. They measure at the Transport Port, `ITransport`. They do not include the provider's checks or the PAL. Section 4.8 includes the Signal API and the real provider.

## What was not measured

- A real network, two machines, or a real ECU microcontroller.
- Several clients at once, or overlapping RPC calls. Every call is in sequence, with 1 request in flight.
- Long-run stability, memory use, or CPU use.
- SOME/IP and gRPC. They are not implemented.
- Behavior when loss or delay is injected.

## Results

<!-- BEGIN GENERATED -->
### 4.1 RPC round-trip latency for a small protobuf message, in µs

The request is 77 B and the response is about the same size. 1 request is in flight at a time.

| L1 | path | p50 | p90 | p99 | p99.9 | max | mean | round trips/s | failed |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| zenoh-pico | direct (0 routers) | 121 | 154 | 215 | 1,204 | 2,179 | 128 | 7,772 | 0 |
| zenoh-pico | 1 router | 252 | 340 | 612 | 2,591 | 3,294 | 275 | 3,637 | 0 |
| zenoh-pico | 2 routers | 412 | 563 | 1,068 | 2,996 | 4,588 | 442 | 2,262 | 0 |
| zenoh-pico (inline send) | direct (0 routers) | 87.8 | 113 | 220 | 1,237 | 3,329 | 95.1 | 10,501 | 0 |
| zenoh-pico (inline send) | 1 router | 172 | 219 | 448 | 777 | 2,326 | 183 | 5,457 | 0 |
| zenoh-pico (inline send) | 2 routers | 263 | 362 | 586 | 1,440 | 2,828 | 281 | 3,556 | 0 |
| raw TCP | direct (0 routers) | 89.1 | 117 | 264 | 2,070 | 2,985 | 99.3 | 10,049 | 0 |
| raw TCP | 1 router | 157 | 192 | 331 | 777 | 2,256 | 162 | 6,167 | 0 |
| raw TCP | 2 routers | 218 | 271 | 563 | 1,447 | 3,291 | 233 | 4,293 | 0 |
| MQTT 5 QoS 0 | direct (0 routers) | 166 | 217 | 379 | 1,329 | 3,274 | 179 | 5,577 | 0 |
| MQTT 5 QoS 0 | 1 router | 330 | 436 | 772 | 3,067 | 5,255 | 359 | 2,784 | 0 |
| MQTT 5 QoS 0 | 2 routers | 564 | 723 | 1,716 | 4,229 | 7,486 | 612 | 1,633 | 0 |
| MQTT 5 QoS 1 | direct (0 routers) | 169 | 205 | 361 | 1,783 | 3,017 | 180 | 5,550 | 0 |
| MQTT 5 QoS 1 | 1 router | 370 | 477 | 895 | 2,523 | 3,682 | 393 | 2,547 | 0 |
| MQTT 5 QoS 1 | 2 routers | 518 | 698 | 1,213 | 4,066 | 20,945 | 566 | 1,765 | 0 |

### 4.2 Cost of a router relay, as the difference in RPC p50, in µs

Per router, the round trip passes through the router twice, once for the request and once for the response. It also adds one L1 round trip on one link.

| L1 | direct | 1 router | 2 routers | added by router 1 | added by router 2 | mean per router |
|---|---:|---:|---:|---:|---:|---:|
| zenoh-pico | 121 | 252 | 412 | 131 | 160 | 146 |
| zenoh-pico (inline send) | 87.8 | 172 | 263 | 84.5 | 90.8 | 87.7 |
| raw TCP | 89.1 | 157 | 218 | 67.8 | 61.2 | 64.5 |
| MQTT 5 QoS 0 | 166 | 330 | 564 | 165 | 233 | 199 |
| MQTT 5 QoS 1 | 169 | 370 | 518 | 201 | 148 | 174 |

### 4.3 Effect of message size on RPC p50 and p99, in µs, with protobuf and 1 router

| L1 | 77 B | 1,104 B | 16,465 B |
|---|---:|---:|---:|
| zenoh-pico | 252 / 612 | 258 / 611 | 440 / 1,077 |
| zenoh-pico (inline send) | 172 / 448 | 175 / 415 | 334 / 728 |
| raw TCP | 157 / 331 | 145 / 388 | 193 / 465 |
| MQTT 5 QoS 0 | 330 / 772 | 323 / 867 | 407 / 1,023 |
| MQTT 5 QoS 1 | 370 / 895 | 368 / 797 | 408 / 833 |

### 4.4 Effect of the codec on RPC, including the path, through 2 routers, in µs

| L1 | codec | small request | small p50 | small p99 | large request | large p50 | large p99 |
|---|---|---:|---:|---:|---:|---:|---:|
| zenoh-pico | protobuf | 77 B | 412 | 1,068 | 1,104 B | 401 | 896 |
| zenoh-pico | msgpack | 94 B | 364 | 989 | 1,120 B | 367 | 885 |
| zenoh-pico | json | 386 B | 560 | 1,122 | 1,410 B | 611 | 1,416 |
| raw TCP | protobuf | 77 B | 218 | 563 | 1,104 B | 229 | 478 |
| raw TCP | msgpack | 94 B | 175 | 368 | 1,120 B | 195 | 526 |
| raw TCP | json | 386 B | 356 | 842 | 1,410 B | 430 | 994 |
| MQTT 5 QoS 0 | protobuf | 77 B | 564 | 1,716 | 1,104 B | 560 | 1,276 |
| MQTT 5 QoS 0 | msgpack | 94 B | 557 | 1,534 | 1,120 B | 626 | 1,456 |
| MQTT 5 QoS 0 | json | 386 B | 828 | 1,921 | 1,410 B | 821 | 1,885 |

### 4.5 One-way pub/sub delay distribution when sending at 1,000 msg/s, 66 B, in µs

| L1 | path | p50 | p90 | p99 | p99.9 | max | received / sent | reordering |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| zenoh-pico | direct (0 routers) | 160 | 227 | 338 | 1,818 | 3,031 | 5,000 / 5,000 | 0 |
| zenoh-pico | 1 router | 251 | 380 | 556 | 2,619 | 5,435 | 5,000 / 5,000 | 0 |
| zenoh-pico | 2 routers | 320 | 449 | 702 | 5,744 | 7,643 | 5,000 / 5,000 | 0 |
| zenoh-pico (inline send) | direct (0 routers) | 105 | 165 | 263 | 612 | 708 | 5,000 / 5,000 | 0 |
| zenoh-pico (inline send) | 1 router | 203 | 303 | 466 | 2,597 | 5,169 | 5,000 / 5,000 | 0 |
| zenoh-pico (inline send) | 2 routers | 260 | 372 | 555 | 2,618 | 4,701 | 5,000 / 5,000 | 0 |
| raw TCP | direct (0 routers) | 86.8 | 141 | 267 | 2,693 | 16,422 | 5,000 / 5,000 | 0 |
| raw TCP | 1 router | 173 | 264 | 381 | 2,305 | 3,085 | 5,000 / 5,000 | 0 |
| raw TCP | 2 routers | 200 | 306 | 1,063 | 3,828 | 6,236 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 0 | direct (0 routers) | 198 | 320 | 1,015 | 3,181 | 4,067 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 0 | 1 router | 303 | 446 | 756 | 2,926 | 5,083 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 0 | 2 routers | 444 | 592 | 994 | 4,923 | 5,542 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 1 | direct (0 routers) | 195 | 281 | 428 | 1,961 | 3,158 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 1 | 1 router | 324 | 467 | 688 | 3,269 | 4,595 | 5,000 / 5,000 | 0 |
| MQTT 5 QoS 1 | 2 routers | 436 | 582 | 1,490 | 6,914 | 10,041 | 5,000 / 5,000 | 0 |

### 4.6 Pub/sub throughput with an unlimited send, 66 B

The receiver records the arrival rate and the loss. The p50 delay includes queue time when sending is faster than receiving.

| L1 | path | received msg/s | received / sent | loss | delay p50 |
|---|---:|---:|---:|---:|---:|
| zenoh-pico | direct (0 routers) | 385,033 | 100,000 / 100,000 | 0.0 % | 0.7 ms |
| zenoh-pico | 1 router | 349,785 | 100,000 / 100,000 | 0.0 % | 39.8 ms |
| zenoh-pico | 2 routers | 256,604 | 100,000 / 100,000 | 0.0 % | 62.6 ms |
| zenoh-pico (inline send) | direct (0 routers) | 974,183 | 100,000 / 100,000 | 0.0 % | 7.7 ms |
| zenoh-pico (inline send) | 1 router | 207,801 | 100,000 / 100,000 | 0.0 % | 205.9 ms |
| zenoh-pico (inline send) | 2 routers | 180,232 | 100,000 / 100,000 | 0.0 % | 166.6 ms |
| raw TCP | direct (0 routers) | 906,080 | 100,000 / 100,000 | 0.0 % | 29.0 ms |
| raw TCP | 1 router | 538,692 | 100,000 / 100,000 | 0.0 % | 30.7 ms |
| raw TCP | 2 routers | 217,605 | 100,000 / 100,000 | 0.0 % | 132.0 ms |
| MQTT 5 QoS 0 | direct (0 routers) | 211,488 | 100,000 / 100,000 | 0.0 % | 184.8 ms |
| MQTT 5 QoS 0 | 1 router | 79,050 | 100,000 / 100,000 | 0.0 % | 513.7 ms |
| MQTT 5 QoS 0 | 2 routers | 46,835 | 100,000 / 100,000 | 0.0 % | 1,104.9 ms |
| MQTT 5 QoS 1 | direct (0 routers) | 35,284 | 85,543 / 100,000 | 14.5 % | 1,015.2 ms |
| MQTT 5 QoS 1 | 1 router | 23,192 | 83,316 / 100,000 | 16.7 % | 1,791.3 ms |
| MQTT 5 QoS 1 | 2 routers | 13,999 | 91,389 / 100,000 | 8.6 % | 3,165.2 ms |

### 4.7 Startup time until the link is up, in ms

The client connects to a router that is already up. One column is the time until the handshake finishes (WaitReady). The other is the time until the first RPC succeeds.

| L1 | trials | link up, median | min | max | first successful RPC, median |
|---|---:|---:|---:|---:|---:|
| zenoh-pico | 10 | 621 | 541 | 714 | 622 |
| raw TCP | 10 | 75 | 50 | 151 | 76 |
| MQTT 5 QoS 0 | 10 | 50 | 50 | 51 | 51 |

### 4.8 Check against the real stack, through the Signal API, in µs

The run starts the plant, 4 routers, and 5 zone ECUs. A node in the same role as hpc-app calls a real ECU through SignalClient.

| L1 | operation | Signal | Owner | routers | p50 | p90 | p99 | max | failed |
|---|---|---|---|---:|---:|---:|---:|---:|---:|
| zenoh-pico | GetCurrent | TraveledDistance | central-ecu | 1 | 256 | 353 | 652 | 2,460 | 0 |
| zenoh-pico | GetCurrent | Speed | chassis-ecu | 2 | 408 | 562 | 884 | 3,431 | 0 |
| zenoh-pico | GetCurrent | Powertrain.FuelSystem.Level | rear-ecu | 2 | 404 | 589 | 1,316 | 3,505 | 0 |
| zenoh-pico | SetTarget | Cabin.HVAC.FanSpeed | central-ecu | 1 | 271 | 362 | 632 | 2,457 | 0 |
| zenoh-pico | SetTarget | Body.Lights.Taillights | rear-ecu | 2 | 377 | 480 | 761 | 1,514 | 0 |
| raw TCP | GetCurrent | TraveledDistance | central-ecu | 1 | 148 | 187 | 334 | 1,496 | 0 |
| raw TCP | GetCurrent | Speed | chassis-ecu | 2 | 180 | 254 | 484 | 11,140 | 0 |
| raw TCP | GetCurrent | Powertrain.FuelSystem.Level | rear-ecu | 2 | 214 | 278 | 652 | 8,295 | 0 |
| raw TCP | SetTarget | Cabin.HVAC.FanSpeed | central-ecu | 1 | 141 | 196 | 349 | 2,532 | 0 |
| raw TCP | SetTarget | Body.Lights.Taillights | rear-ecu | 2 | 206 | 257 | 410 | 1,717 | 0 |
| MQTT 5 QoS 0 | GetCurrent | TraveledDistance | central-ecu | 1 | 344 | 452 | 771 | 2,409 | 0 |
| MQTT 5 QoS 0 | GetCurrent | Speed | chassis-ecu | 2 | 584 | 762 | 1,163 | 4,929 | 0 |
| MQTT 5 QoS 0 | GetCurrent | Powertrain.FuelSystem.Level | rear-ecu | 2 | 558 | 748 | 1,298 | 5,071 | 0 |
| MQTT 5 QoS 0 | SetTarget | Cabin.HVAC.FanSpeed | central-ecu | 1 | 363 | 586 | 1,084 | 5,523 | 0 |
| MQTT 5 QoS 0 | SetTarget | Body.Lights.Taillights | rear-ecu | 2 | 619 | 811 | 1,186 | 3,864 | 0 |
<!-- END GENERATED -->

## How to read the results

The readings below use the tables above. They hold only inside the preconditions. That means one machine, 2 vCPUs, and one run per case.

### RPC, sections 4.1 and 4.8

- On every L1, RPC through 2 routers has a p50 under 1 ms. raw TCP is 218 µs, zenoh-pico is 412 µs, and MQTT 5 QoS 0 is 564 µs. p99 is 0.6 ms to 1.7 ms.
- raw TCP is the fastest on every path. MQTT is about 1.9 to 2.6 times raw TCP. Each MQTT hop goes through the broker, so the message is handed between processes one more time.
- The real stack in section 4.8 sits at the same level as the echo server in section 4.1. The trend against router count matches. One example is raw TCP through 2 routers, 218 µs in section 4.1, and 180 µs to 214 µs for `GetCurrent` on a real ECU. At this resolution, the provider's checks and the PAL calls are buried in the path cost. `SetTarget` and `GetCurrent` are almost the same. The `SetTarget` response is an acceptance notice. It does not wait for the physical actuator.

### Router relay, section 4.2

- The added p50 per router, for an RPC round trip, is about 65 µs on raw TCP and about 88 µs on zenoh-pico inline. Default zenoh-pico is about 146 µs. MQTT is about 170 µs to 200 µs. That increment includes both the router's work, which is decode, a routing-table lookup, and encode, and one extra L1 round trip on the added link. The increment differs by about 3 times across L1s, so the dominant cost is the L1 and the handoff between threads, not the router logic.

### Cost of the zenoh-pico send thread, from section 4.1

- The default path, which hands the send to a dedicated thread, is slower than inline. p50 is about 33 µs slower on the direct path and about 150 µs slower through 2 routers, which is 1.6 times. Each handoff wakes a thread. This machine has few cores, so the gap is likely larger here than on a machine with more cores. The trade is robustness. A peer that drops does not stop the router. The decision is in [docs/l1-swap.md](docs/l1-swap.md) section 5. To prefer the old method, set `POC_ZENOH_INLINE_SEND=1`.

### Message size, section 4.3

- The gap between 77 B and about 1.1 KB is inside the noise. At about 16 KB, p50 rises by about 40 µs on raw TCP and by about 40 µs to 80 µs on MQTT. On zenoh-pico it rises by about 160 µs to 190 µs. zenoh-pico fragments a batch once it passes 2,048 B, and that cost is included.
- A signal update is about 100 B. On the current catalog, size is not the dominant cost.

### Codec, section 4.4

- Through the path, JSON is about 36% to 63% slower than protobuf at p50. zenoh-pico goes from 412 µs to 560 µs, raw TCP from 218 µs to 356 µs, and MQTT from 564 µs to 828 µs. Two things both contribute. The size grows by 5 times, from 77 B to 386 B. Encode and decode repeat once per router.
- msgpack came out equal to protobuf, or a bit faster. zenoh-pico was 364 µs against 412 µs, raw TCP was 175 µs against 218 µs, and MQTT was 557 µs against 564 µs, which is no difference. Each pair is one run. Whether the gap repeats is not known. The result is not "protobuf is clearly faster". The size is 77 B for protobuf and 94 B for msgpack.

### Pub/sub, sections 4.5 and 4.6

- At a steady 1,000 msg/s, every L1 and every path had no loss and no reordering. One-way p50 through 2 routers is 200 µs to 450 µs.
- With an unlimited send, raw TCP and zenoh-pico carried all 100,000 messages. Backpressure blocks the sender. MQTT QoS 0 also had no loss, but the arrival rate fell to about 47,000 msg/s through 2 routers, and the delay from queueing passed 1 second.
- MQTT QoS 1 lost 8.6% to 16.7% on the unlimited send. QoS 1 promises at least one delivery, but the broker drops a message when its outbound queue overflows. That matches mosquitto's default `max_queued_messages` of 1000. The match was not checked by changing the setting. The overload behavior is not what the QoS name suggests. If you use MQTT, measure it with the broker settings included.
- "received msg/s" in section 4.6 is the rate while send, relay, and receive share 2 vCPUs. The spread between cases is large. Default zenoh-pico and inline even swap order. Read it as an order of magnitude.

### Startup time, section 4.7

- Time to bring the link up is about 50 ms for MQTT, about 75 ms for raw TCP, and about 620 ms for zenoh-pico. `WaitReady` polls every 50 ms, so 50 ms is the floor. The MQTT and raw TCP values are mostly that quantization. The zenoh-pico value, about 0.6 seconds, is the time to open the session.
- Startup of the whole demo is the fixed sleeps in `run-demo.sh`, which add up to 10 seconds. That wait dominates for every L1. This round did not tighten it.

## How to reproduce the results

```sh
cmake --build build -j4
scripts/run-net-bench.sh                 # about 15 minutes, overwrites docs/perf-results.jsonl
scripts/perf-report.py                   # regenerates the tables in Results
VARIANTS=tcp scripts/run-net-bench.sh /tmp/tcp.jsonl   # one L1 only
```

Results is the run from 2026-12-04. Only the default zenoh-pico rows were measured again, after the send queue changed from drop-on-overflow to backpressure. Before that change, the unlimited send lost 50% to 87%. The rows for the other L1s are still the first run.

## Before and after the zenoh-pico send-thread handoff

The baseline commit is `522ce2c`. The same measurement was run on that commit and on the changed tree. The summary is `docs/perf-compare.json`. The raw data is under `docs/perf-compare/`.

The text below is an addendum. It does not change the measurements in the sections above. In this addendum, Results means the section headed "Results".

### Preconditions for the before and after comparison

These preconditions differ from Results. Do not compare the absolute values below with the values in Results.

- The machine is a 4 vCPU VM, an AMD EPYC 9D25, with 7.7 GB of memory, Linux 7.0.0-44, inside a container. Results used a 2 vCPU Intel Xeon on Linux 6.18.
- The machine was not reserved for the measurement. Other work on the same VM, builds and short measurements, overlapped some of the time. The 1-minute load average just after each run was 0.23 to 2.09 (`docs/perf-compare/conditions.txt`).
- The method used `scripts/run-net-bench.sh` unchanged. The baseline build and the changed build ran 7 times each, alternating (`scripts/run-perf-compare.sh`). Odd runs started with the baseline. Even runs started with the changed build. Results was one run per case.
- The L1s in the main comparison are default zenoh-pico, the dedicated send thread, and raw TCP (`VARIANTS="zenoh tcp"`). The sample count, the messages, the topology, and `configs/bench` match Results.
- The compared value is the median of 7 runs of RPC p50, for a 77 B protobuf request, over 5,000 calls. No run was excluded. A median change of 10% or more is improved or regressed. Under 10% is no change.
- Both builds are GCC 13.3.0, Release, zenoh-pico `60306bc`.

### What the change does

The only change that was kept is in `transport-l1/src/zenoh_link.cpp`. When the queue is empty, the send thread does not wait on the condition variable immediately. For up to 200 µs it polls the queue length and yields the CPU. If no frame arrives in that window, it then waits on the condition variable. On RPC the next frame arrives after one round trip, so the send thread can take that frame before it waits. A wakeup per frame is no longer required.

The following behavior is unchanged.

- A dedicated thread still sends. It passes frames one by one, in queue order, to `z_put`. It does not batch them, so reordering and dropped frames do not increase.
- If a link stalls for 2 seconds, that link alone is marked down.
- On exit, a stuck session is abandoned.
- A full queue applies backpressure to the caller.
- After a link has connected and then dropped, sends on it are discarded.
- The default send method is still the dedicated send thread.

### RPC p50 before and after, in µs, median of 7 runs

| L1 | path | before | after | change | verdict | before range | after range |
|---|---|---|---|---|---|---|---|
| zenoh-pico | direct | 42.1 | 32.5 | -22.8% | improved | 40.9 to 55.8 | 30.0 to 34.6 |
| zenoh-pico | 1 router | 78.6 | 58.3 | -25.8% | improved | 77.0 to 87.5 | 55.6 to 72.1 |
| zenoh-pico | 2 routers | 122.2 | 89.4 | -26.8% | improved | 119.3 to 164.4 | 83.9 to 93.8 |
| raw TCP | direct | 26.8 | 25.4 | -5.2% | no change | 22.1 to 29.3 | 25.3 to 29.2 |
| raw TCP | 1 router | 48.7 | 48.0 | -1.4% | no change | 44.9 to 52.5 | 46.6 to 64.8 |
| raw TCP | 2 routers | 72.7 | 74.6 | +2.6% | no change | 63.5 to 103.2 | 69.1 to 76.5 |

The increment per router is (2 routers minus direct) divided by 2.

| L1 | before | after |
|---|---|---|
| zenoh-pico | 40.0 | 28.5 |
| raw TCP | 23.0 | 24.6 |

- Default zenoh-pico is improved on direct, on 1 router, and on 2 routers. On every path, the maximum of the 7 runs after the change is below the minimum of the 7 runs before it. The increment per router went from about 40 µs to about 28 µs.
- The widths, -22.8%, -25.8%, and -26.8%, are the medians of these 7 runs. Before the change, direct ranged from 40.9 µs to 55.8 µs across runs, so another occasion can move the width. Direct is a small absolute value, and a few microseconds moves the percent a lot. Do not treat the width itself as a guaranteed figure.
- A check measurement did move the width. It used the same machine and the same two builds. Each build ran the full count of 5,000 RPC calls, 7 times, alternating. The check was done twice. Default zenoh-pico changed by -10.0% and -24.9% on direct, by -33.0% and -26.9% on 1 router, and by -26.1% and -19.3% on 2 routers. The sign matched the table both times. Some direct runs were smaller than the table's -22.8%, so read the direct improvement as about 10% to 25%. The raw data for this check is not in the repository.
- raw TCP is no change on all 3 paths. Only the zenoh-pico send thread changed, so an unchanged raw TCP result is what the setup predicts. The +2.6% on 2 routers sits inside the per-run range, which was 63.5 µs to 103.2 µs before the change.
- raw TCP direct splits into runs near 25 µs and runs at about 28 µs or above. Runs at about 28 µs or above appear on the baseline build and on the changed build. They are not an effect of the change. Each build had 12 alternating direct RPC measurements, at the same full count of 5,000. 7 of the high runs were on the baseline and 5 were on the changed build (`docs/perf-compare/tcp-direct-check.jsonl`). All 24 rows have `n` = 5000 and `failed` = 0. The medians of that check are 28.0 µs for the baseline and 25.8 µs for the changed build. p50 changed with the CPU pair the server and the client were pinned to, so the cause is taken to be process placement on CPUs. The median of 7 moves by about 12% with the count of runs at about 28 µs or above. The check measurement also saw raw TCP direct at +11.8% and +12.3%.
- Only p50 was compared. p99 and above vary too much from run to run, and they were not compared.

### zenoh-pico inline before and after, in µs, median of 7 runs

zenoh-pico inline (`POC_ZENOH_INLINE_SEND=1`) was measured the same way, 7 alternating runs (`VARIANTS=zenoh-inline`). The summary is `docs/perf-compare/inline/compare.json`. The raw data is under `docs/perf-compare/inline/`. Inline does not start the send thread, so it does not run the changed code. A path the change should not affect shows the measurement scatter.

| path | before | after | change | verdict | before range | after range |
|---|---|---|---|---|---|---|
| direct | 27.5 | 31.6 | +14.9% | regressed | 27.0 to 31.3 | 27.5 to 54.8 |
| 1 router | 57.2 | 51.9 | -9.3% | no change | 53.4 to 103.0 | 51.5 to 58.5 |
| 2 routers | 85.6 | 85.3 | -0.4% | no change | 80.3 to 92.9 | 80.6 to 108.6 |

- By the verdict rule, direct is regressed, and that result is recorded as measured. It is not judged to be an effect of the change. Inline does not run the changed code. p50 clustered near 27 µs and near 31 µs both before and after. Runs at about 31 µs or above were 2 of 7 before and 4 of 7 after. That difference in count set the difference in the median.
- On direct, the median of 7 can differ by about 4 µs, about 15%, with no relation to the change. Read the default zenoh-pico direct improvement, from 42.1 µs to 32.5 µs, with that gap included.
- The inline measurement was run twice. The table shows the second run. That run took a measurement lock, and it had no failures.
- The first run was discarded as a whole. 1 of 42 rows had a failed RPC, and 2 other rows were missing a result line. Failures and missing rows happened both before and after. The cause was not identified. Other work may have been measuring on the same port at the same time. The raw data is in `docs/perf-compare/inline-discarded/`.

### Limits of this change

- While it polls, the send thread uses CPU. A link with no traffic starts waiting 200 µs after its last send, and then it uses no CPU. The extra CPU use was not measured.
- The measured machine has 4 vCPUs. The 2 vCPU machine in Results was not measured for this change. With fewer cores the poll contends with other threads, so the same improvement is not guaranteed.
- Only sequential RPC was compared. Pub/sub values are in the raw data. They were not compared before and after.

### Router relay changes that had no effect and were reverted

The router relay path decodes, looks up the routing table, and encodes again. These changes were tried on that path.

- Reuse `Router::Forward`'s encode buffer, one buffer per thread.
- Reuse `FramedLink::SendFrame`'s frame buffer, one buffer per thread.
- Call `getenv` for `POC_TRACE` once at startup, not once per message.

The baseline build and the trial build were measured on raw TCP, 12 alternating runs each. The config was the same `configs/bench`. The RPC was a 77 B protobuf payload, at the same full count of 5,000 as the main measurement. The sample count was not shortened. All 72 rows have `n` = 5000 and `failed` = 0. The raw data is `docs/perf-compare/router-trial.jsonl`.

| path | baseline p50 median | trial p50 median |
|---|---|---|
| direct | 25.6 | 29.0 |
| 1 router | 49.4 | 49.2 |
| 2 routers | 70.3 | 69.7 |

On paths that pass through a router, the difference is 1% or less. That is smaller than the spread from run to run, which was 44.0 µs to 85.1 µs for the 1-router baseline. The direct path does not pass through a router, so its difference is not an effect of this change. No improvement was confirmed, so these changes were reverted. The router relay code has no difference from the baseline commit.
