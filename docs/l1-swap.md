# How to swap L1 (zenoh-pico, raw TCP, MQTT 5)

uProtocol keeps L2 semantics fixed and lets you swap the L1 under them.
Those semantics are the address, RPC, and Pub/Sub.
This PoC implements 3 L1s under uP-L2.
The same binary, the same node config, and the same scenario are all PASS when only L1 changes.
The switch is 1 environment variable, `POC_L1`.

```sh
scripts/run-l1-matrix.sh        # Run zenoh, tcp, mqtt, and mixed in order and print a table
POC_L1=tcp  scripts/run-demo.sh --check
POC_L1=mqtt scripts/run-demo.sh --check
```

## 1. Results on 2026-12-04 in a clean environment

Output of `scripts/run-l1-matrix.sh`. The scenario is `scripts/run-demo.sh --check` itself.
It starts a new plant, 4 routers, and 5 zone ECUs, runs the 17 hpc-app checks, then checks that Vehicle.Speed is Unavailable after the plant stops.

| L1 | Scenario | Checks | After the plant stops | Time |
|---|---|---|---|---:|
| zenoh (every link is zenoh-pico) | ALL PASS | 17 / 17 | Unavailable | about 20 s |
| tcp (every link is raw TCP) | ALL PASS | 17 / 17 | Unavailable | about 19 s |
| mqtt (every link is MQTT 5, through a broker) | ALL PASS | 17 / 17 | Unavailable | about 19 s |
| mixed (mixed per link) | ALL PASS | 17 / 17 | Unavailable | about 19 s |

mixed uses `POC_L1=zenoh,9511=tcp,9512=mqtt,9503=tcp,9531=mqtt,9505=tcp`.
Part of the backbone is zenoh. front-ecu is TCP. chassis-ecu is MQTT.
The powertrain side is TCP and MQTT. hpc-app is TCP.
The Front Router holds upstream zenoh and downstream TCP and MQTT, 3 kinds at once, and relays uP-L2 messages across L1.
Each node prints this form at startup, `front-router: link chassis-ecu l1=mqtt listen ...`.
The L1 in use goes to stderr, so the log can confirm it.
The broker log showed a protocol v5 connection (`p5`).

ctest adds `integration-demo-l1-tcp`, `-mqtt`, and `-mixed` next to `integration-demo` (zenoh).
That is 7 tests in total. MQTT tests are registered only when mosquitto is present.

## 2. Where the seam is

The Transport Port (`transport-port`) has 2 seams.

```
Application ── Signal API
signal-api
   │ transport_port::ITransport   … Signal API layer ⇔ uProtocol layer (the seam that was already there)
transport-uprotocol (uP-L2: address, RPC correlation, routing, Publish fan-out)
   │ transport_port::ILink        … uP-L2 ⇔ L1 (the seam added this time)
transport-l1 (zenoh / tcp / mqtt implementations. FramedLink is the shared handshake)
```

- `transport_port::ILink` (`transport-port/include/transport_port/link.hpp`) is a 1 to 1 byte pipe to the neighbor node, one message at a time. It has only `Open / Close /
  SendRaw / PeerSeen / SetRawHandler`.
- uP-L2 (`NodeTransport` and `Router`) sees only `ILink`. It used to construct `ZenohLink` with new in 2 places. A factory that takes the L1 by name replaced those places, `transport_l1::MakeLink(l1 , endpoint)`. Routing and subscription learning are unchanged.
- The main and the Provider in Signal API, zone-ecu, router, hpc-app, and signal-gui did not change by 1 line. `git diff 5f917d3 -- signal-api zone-ecu router pal` is empty. The hpc-app and signal-gui diffs are `--set`, `--view`, and signal handling, and they are unrelated to L1. They do not include an L1 header, and they do not know an L1 library name.
- The HELLO and HELLO_ACK handshake, and the queue that absorbs start order, used to live inside ZenohLink. They were lifted into `FramedLink` and are shared by the 3 L1s. A BYE frame was added. It notifies the peer that the other side has left.

## 3. Implementation of each L1

| | zenoh | tcp | mqtt |
|---|---|---|---|
| What it is | a zenoh-pico peer session per link, 1 key expression | 1 TCP connection per link, length prefix frames (u32 BE) | a topic pair per link, libmosquitto, protocol v5 |
| What it relays | none (direct) | none | a broker (mosquitto). Every hop goes through it |
| Link identity | the endpoint host:port | the endpoint host:port | the endpoint port, as `yoriito/up/link/<port>/{c2l,l2c}` |
| How peer loss is detected | BYE only (a forced exit is not detected) | connection drop (immediate) and BYE | BYE registered on the Will (the broker sends it for the client) and BYE |
| Delivery | Reliable on the session. Under overload the sender blocks (backpressure, send queue of 1024) | TCP. Under overload the sender blocks (backpressure) | QoS 0 (the default) or QoS 1 (`POC_MQTT_QOS=1`) |
| Max message | 65,536 B (raised from the zenoh-pico default of 4,096 B. See below) | 16 MiB (our own cap) | depends on the broker setting (256 MiB by default) |
| Extra dependencies | zenoh-pico (built from the bundled source) | none | libmosquitto-dev, and a broker |

The broker only carries bytes for that hop.
The uP-L2 Router still decides where a Signal is delivered. It learns the reverse path when a subscribe RPC passes through.
Broker topic fan-out is not used.
This choice matches the aim of swapping MQTT in as an L1.
A layout that cuts one topic per Signal and lets the broker deliver it is a different design. That layout moves part of the Router role to MQTT.

## 4. How to switch, and the priority

L1 is a per-link attribute. Both ends must match.
Priority, highest first:

1. The environment variable `POC_L1="<>[,<>=<l1>]..."`. The first brackets are the default. Each added field is a port and the name for that port. Examples are `tcp` and `zenoh,9512=mqtt`. The port is the link endpoint port. It is the only value both ends share
2. A link line in the config file, `link <name> connect <ep> l1 <name>`
3. The node default in the config file, `l1 <name>`
4. `zenoh`

The MQTT broker is `POC_MQTT_BROKER=host:port`. The default is 127.0.0.1:1883.
`run-demo.sh` starts a dedicated mosquitto on 127.0.0.1:18830 when `POC_L1` contains mqtt and `POC_MQTT_BROKER` is unset.

### Why this is not a switch at run time

The switch is a setting read at startup. The reasons follow.

- A link is a pair between 2 nodes. Changing L1 requires both ends to move at the same time. Doing that while the nodes run would add a new procedure on top of L2. The procedure would announce the switch, stop sends, decide what to do with unfinished RPCs, handshake on the new L1, and resume. It would also need a rollback when that fails. The thing under test would change from L1 independence to a protocol for switching without stopping.
- What this work needs to show is that layers above L2 do not know L1. The same binary and the same config, with only an environment variable, on 3 L1s and on a mixed layout, is enough.
- On a real vehicle, L1 is a static attribute set by the vehicle configuration. It is not swapped while the vehicle is moving.

A mixed layout is several L1 choices running at the same time on 1 host.
The current code can move L1 in stages by restarting one node at a time.
Restart both ends with the same L1 setting, and the other links stay up.

## 5. What turned up during the work

- zenoh-pico send can stick when the peer drops. A `z_put()` on the session just after the peer process exits sometimes never returns. It waits on the session's internal peer mutex. This was seen on 1.10, in peer mode. The stack is `z_put → _z_write →
  _z_send_n_msg → _z_mutex_rec_lock`, and no thread holding the mutex was found. The old code called `z_put` on the receive thread. When a relay target dies, that router's receive thread stops with it, and shutdown hangs too. It was observed 1 time, right after a forced GUI exit. 33 later forced-exit attempts did not reproduce it. The rate is low. The cause looks like it is in zenoh-pico, but it is not identified. `_zp_unicast_process_peer_event` has a path that returns while it still holds the mutex. That path was confirmed. There is no evidence that this path is the cause. The fix moves zenoh L1 sends onto a dedicated thread per link. If a send does not return in 2 seconds, that link alone is treated as down. On exit, a stuck session is abandoned.
- zenoh-pico limits the message size. The default fragment cap is 4,096 B. A larger uP-L2 message was dropped with no report. The cap was raised to `FRAG_MAX_SIZE=65536` in the top level CMakeLists. Signal updates are about 100 B, so the older scenarios are not affected.
- The MQTT broker leaves Nagle on. mosquitto does not set TCP_NODELAY on sockets toward clients, by default. At QoS 1, RPC fell to about 11 round trips per second. That was with 2 routers. The likely cause is PUBACK lined up with delayed ACK. `set_tcp_nodelay true` brings the same path to about 1,800 round trips per second. The broker that the scripts start includes this setting.
- Messages queued on a link after the peer has left must not go to a different process that connects next. After a drop that follows a connection that already came up, sends are discarded instead of queued. The queue that absorbs start order exists only before the first handshake.
