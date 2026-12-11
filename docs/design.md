# Yoriito × uProtocol distributed in-vehicle Signal architecture PoC. Design document

This document describes the design of the PoC implementation in this repository. The source proposal is
`Yoriito × uProtocol distributed in-vehicle Signal architecture proposal` (2026-12-03).
This implementation turns that minimal PoC configuration into working code.
The configuration is 1 HPC, Zone ECU equivalent nodes, a Router group, and about 21 Signals.

## 1. Layer structure

```
Application (hpc-app / signal-gui)
    │  Signal API (contract is fixed): GetCurrent / SetTarget / GetTarget /
    │  SubscribeCurrent / Unsubscribe
signal-api ─────────────── application boundary
    │  transport_port::ITransport (Send / SetHandler / WaitReady)
transport-port ─────────── Transport Port (abstract boundary)
    │  uP-L2: UUri-like address, RPC correlation, Publish/Subscribe
transport-uprotocol ────── uProtocol implementation (uP-L2. Does not depend on L1)
    │  transport_port::ILink (L1 link abstraction. Open / SendRaw / handler)
transport-l1 ───────────── L1 implementation: zenoh-pico / raw TCP / MQTT 5 (chosen per link)
router / zone-ecu ──────── Distributed Router group / Zone Signal Provider
    │  PAL (IPal): actuator drive and physical state reports
pal ────────────────────── ECU-local boundary
    │  device channel: TCP + length-prefixed protobuf (PlantFrame)
vehicle-plant ──────────── physical plant (stand-in for sensors and actuators)
```

**Codec Port** (signal-codec) crosses the layers. The Codec serializes every WireMessage on the Transport.
The default is Protocol Buffers. The source proposal's policy is to reuse the Yoriito VISS protobuf.
MessagePack and JSON can be swapped in through the same interface, for comparison.
The config key is `codec`. The interface function is `signal_codec::MakeCodec`.
Measured comparison is in `codec-bench`.
On a representative message, protobuf is 82 B/msg, msgpack is 93 B/msg, and json is 383 B/msg.
Measured on this VM on 2026-12-03.

## 2. Signal API and uProtocol mapping

| Signal API | uProtocol pattern | This implementation |
|---|---|---|
| GetCurrent | RPC Request/Response | WireMessage with a correlation ID. The Owner Provider replies. |
| GetTarget | RPC Request/Response | Same as GetCurrent. |
| SetTarget | RPC Request/Response | The reply is accepted or rejected, with a result code and a reason (§5). |
| SubscribeCurrent | Pub/Sub plus subscription management | When the subscribe RPC passes a Router, that Router learns the reverse path. The Owner delivers with Publish. |
| Unsubscribe | Subscription management | Idempotent. Learning on the path is cleared too. |

uEntity is one per ECU or node, for example `front-ecu`. The Resource is the VSS path.
The design does not create a uEntity per Signal. That follows source proposal §6.1.
In a WireMessage, `source` and `sink` are the authority. `signal_path` is the Resource.

## 3. Transport and uProtocol implementation approach

- This implementation **builds uP-L2 itself and uses zenoh-pico for L1**. That is path (2).
  Preferred path (1) is official up-cpp plus the Zenoh transport.
  Its dependencies, up-transport-zenoh-cpp and the Rust build of zenoh-c, come through conan.
  That build cost was too high for what this PoC checks.
  The check is L2 semantics, routing, and failure behavior.
  up-cpp was consulted as the reference for L2 semantics.
- zenoh-pico is used only as a byte pipe per link.
  Each link between nodes is its own Zenoh peer session, with the single key expression `up/link`.
  Address resolution, RPC correlation, and Publish fan-out all run on the uP-L2 side, in this implementation.
  This matches the source proposal. Distributed Routers relay uProtocol messages.
  Delivery is not left to the Transport.
- Link setup uses a HELLO/HELLO_ACK handshake.
  Nodes retry each other, so startup order does not matter.
  Sends before the handshake are queued for a short time.
- **L1 is swappable.** Added on 2026-12-04.
  `transport_port::ILink` sits between uP-L2 and L1.
  Besides zenoh-pico, raw TCP and MQTT 5 are implemented as L1.
  The same scenario is all PASS for the 3 kinds and for mixed setups.
  The byte-pipe role of zenoh-pico, stated above, stays.
  The other L1 links are used the same way.
  Details are in [l1-swap.md](l1-swap.md). Performance comparison is in [performance.md](performance.md).
- **Beyond the Transport Port.** SOME/IP and gRPC are not implemented.
  To plug in an L1, implement ILink. To replace L2 as well, implement ITransport.
  On a production vehicle, **uP over SOME/IP is the primary choice**.
  It fits AUTOSAR ara::com and SOME/IP assets.
  Zenoh is for HPC and for development environments.

## 4. Topology and Signal Owner

The hierarchy follows a zonal E/E architecture from a production vehicle.

```
                 ┌─────────────┐
   hpc-app ──────│   Central   │────── signal-gui
   central-ecu ──│   Router    │   (Ethernet backbone aggregation point)
                 └──┬───┬───┬──┘
        ┌───────────┘   │   └───────────┐
   Front Router    Powertrain Router   Rear Router
    │        │          │                │
 front-ecu  chassis-ecu  powertrain-ecu   rear-ecu
            (2 hops via Front, engine bay placement)
```

The drawing is not the only constraint. **The node config files (configs/*.conf) enforce the topology.**
Each node has only the links written in its config.
chassis-ecu has only 1 link, to the Front Router. It cannot reach the backbone directly.
The Router forwarding table is static, and the config file supplies it.
The table maps destination authority to the next hop.
The premise is that the table is generated from vehicle configuration data.
Source proposal §9 takes "static vehicle configuration data" as the starting point.

A Router only forwards. It does not hold the authoritative copy of Signal values. It does not interpret what a value means.
Publish forwarding fans out on the reverse path learned when SubscribeCurrent passed through.

### 4.1 Signal list (21) and owners

Assignment is the VSS branch × the physical placement of the device.
Front and rear lamps are split by physical position.
Fuel level is owned by Rear because the tank is at the rear of the vehicle.

| # | VSS path | Owner | Kind | Type | Notes |
|---|---|---|---|---|---|
| 1 | Vehicle.Cabin.HVAC.Temperature | central | actuator | Double 16 to 32 °C | Current is measured room temperature. Target is the set temperature. |
| 2 | Vehicle.Cabin.HVAC.FanSpeed | central | actuator | Int 0 to 8 | |
| 3 | Vehicle.TraveledDistance | central | sensor | Double km | Distance traveled |
| 4 | Vehicle.Body.Lights.Headlights | front | actuator | Text Off/LowBeam/HighBeam | Headlights |
| 5 | Vehicle.Body.Lights.Indicators.Left | front | actuator | Bool | |
| 6 | Vehicle.Body.Lights.Indicators.Right | front | actuator | Bool | |
| 7 | Vehicle.Body.Windshield.Wipers.Front | front | actuator | Text Off/Intermittent/Low/High | |
| 8 | Vehicle.Cabin.Door.Row1.Left.IsOpen | front | actuator | Bool | Front-seat left door |
| 9 | Vehicle.Exterior.AirTemperature | front | sensor | Double °C | Outside air temperature (front of the vehicle) |
| 10 | Vehicle.Chassis.SteeringWheel.Angle | chassis | actuator | Double −45 to 45 ° | |
| 11 | Vehicle.Chassis.Brake.ParkingBrake.IsEngaged | chassis | actuator | Bool | EPB |
| 12 | Vehicle.Chassis.Brake.PedalPosition | chassis | sensor | Double % | Computed from the plant's braking behavior |
| 13 | Vehicle.Speed | chassis | sensor | Double km/h | |
| 14 | Vehicle.Chassis.Wheel.FrontLeft.Speed | chassis | sensor | Double km/h | |
| 15 | Vehicle.Powertrain.Transmission.SelectedGear | powertrain | actuator | Text P/R/N/D | Current is the gear that is actually engaged |
| 16 | Vehicle.Powertrain.Throttle.Request | powertrain | actuator | Double 0 to 100 % | Drive torque request |
| 17 | Vehicle.Powertrain.Engine.Speed | powertrain | sensor | Double rpm | |
| 18 | Vehicle.Powertrain.Engine.IsRunning | powertrain | sensor | Bool | |
| 19 | Vehicle.Powertrain.FuelSystem.Level | rear | sensor | Double % | Rear because of tank position |
| 20 | Vehicle.Body.Lights.Taillights | rear | actuator | Bool | Tail lamps |
| 21 | Vehicle.Body.Trunk.IsOpen | rear | actuator | Bool | |

## 5. SetTarget, accepted separate from delivered

```
App ──SetTarget RPC──▶ Router group ──▶ Provider
Provider: checks (exists→settable→type→range/enum→plant connection→vehicle-state interlock)
Provider ──PAL Drive──▶ Plant (the physics starts to move)
Provider ──reply: ACCEPTED / rejected (result code+reason)──▶ App
Plant ──State report──▶ PAL ──▶ Current in the Local Store follows
Provider ──Publish(NotifyCurrent)──▶ subscribers (App / GUI)
```

- ACCEPTED on the RPC means only that the request was accepted.
  Physical delivery is confirmed by a change in Current, through the subscription notification.
- The result codes are `ACCEPTED`, `OUT_OF_RANGE`, `INVALID_TYPE`, `NOT_SETTABLE`, `NOT_FOUND`, `UNAVAILABLE`, `EPB_ENGAGED`, `UNSAFE_STATE`, `GEAR_PARK` (reserved), `TIMEOUT`, and `INTERNAL_ERROR`.
- Examples of checks that depend on state follow. The Provider decides from the vehicle state reported by the plant.
  - Steering of 90° returns OUT_OF_RANGE. The defined range is ±45°.
  - A gear change while moving, at speed > 1 km/h, returns UNSAFE_STATE.
  - In gear D or R, throttle > 5% while EPB is engaged returns EPB_ENGAGED.
  - Throttle in gear P is accepted, but it produces no drive force. The reason string states that. The plant also does not drive in P.
  - Opening a door or the trunk while moving, at > 5 km/h, returns UNSAFE_STATE.
  - SetTarget on a sensor returns NOT_SETTABLE. A type mismatch returns INVALID_TYPE.

## 6. Closed loop between the ECU and the plant

vehicle-plant is the stand-in for the real sensors and actuators connected beyond the ECU.
It is not a user of the Signal API.
Each Zone ECU PAL is the client of the device channel.
The plant holds the authoritative copy of the physics.

- PAL sends the plant actuator drive values, per device key.
- The plant sends PAL the measured physical state, per device key, plus a vehicle-state summary.
  The summary is engaged gear, EPB, and vehicle speed. It is reported at 20 Hz.
- **Current in the Local Signal Store is updated only from plant reports.**
  The ECU does not turn an accepted Target into Current.
- Plant physics are integrated at 50 Hz.
  Steering follows a servo, with a speed limit.
  Gear engagement is delayed by 0.6 s.
  Throttle is integrated into acceleration, including drag, braking, and EPB hold.
  Room temperature uses a first-order lag.
  Door and trunk open and close travel, fuel consumption, and distance accumulation are integrated too, along with other effects.
- When the plant stops, the PAL link drops. The Provider sets Availability of its Signals to Unavailable and publishes that.
  GetCurrent does not return the old value as the current value (has_value=false, Quality=Stale).

The device channel is the ECU-local boundary.
On a production vehicle it corresponds to the in-ECU bus or harness.
In the PoC it is localhost TCP plus length-prefixed protobuf (`pal/proto/plant.proto`).

## 7. Failure domains and recovery

| Failure | Behavior | Recovery |
|---|---|---|
| Router stop | The path under that Router breaks. On the subscriber side, affected Signals show as unable to respond, or as Unavailable. Local processing in the Zone under it continues. | Restarting the Router establishes the links again, with the HELLO handshake again. Subscriptions are relearned when the app Subscribes again, or when a subscribe RPC that is still alive is resent. |
| Owner (Zone ECU) stop | RPCs to its Signals time out. The app side gets TIMEOUT. Publish stops, so subscribers can detect staleness. | After the ECU restarts, Availability is published again once the plant state has been read. The app Subscribes again and resynchronizes to the latest values. |
| Plant stop | Every Signal on that ECU becomes Unavailable. SetTarget is rejected with UNAVAILABLE. | When the plant restarts, PAL reconnects on its own, and Current resumes from measurements. |
| App disconnect | Subscription learning on the Router can go stale when the link drops. In the PoC, the next Subscribe relearns it. | Reconnect, Subscribe again, and synchronize the snapshot. |

Every update carries a sequence and a timestamp for that Owner.
The subscriber can detect duplicates, reordering, and old values.

## 8. Component list

| Component | Contents |
|---|---|
| signal-api | Signal API types and the client implementation. This is the contract itself. |
| signal-codec | Codec Port. protobuf (default), msgpack, json, and `codec-bench`. |
| transport-port | Transport Port abstractions (WireMessage, ITransport, and ILink for the L1 link) and a loopback for tests. |
| transport-uprotocol | uP-L2 implementation (addressing, RPC correlation, routing, and subscription learning). It does not depend on L1. |
| transport-l1 | L1 link implementations (zenoh-pico, TCP, and MQTT 5) and the shared handshake. |
| net-bench | A tool that measures performance through the communication path. |
| pal | The PAL interface, the client of the plant device channel, and FakePal for tests. |
| zone-ecu | Zone Provider, Local Signal Store, and Local VSS Registry. Started from the zone config. |
| router | Distributed Router. Forwards only, and holds no authoritative copy. |
| hpc-app | CLI scenario runner, for regression checks. |
| vehicle-plant | Physical plant and 3D display (raylib). Does not use the Signal API. |
| signal-gui | GUI on the app side (Slint). A representative app that uses only the Signal API. |

## 9. Notes on porting to AUTOSAR CP

- The core (signal-api, transport-port, transport-uprotocol, and zone-ecu-core) does not use exceptions or RTTI.
  It builds with `-fno-exceptions -fno-rtti`.
  It is a subset written with the AUTOSAR C++14 guidelines in mind.
- POSIX dependencies are kept inside the boundary.
  Sockets exist only inside the PAL implementation and the Zenoh link implementation.
  Signal logic and Provider logic do not depend on the OS.
- On the core path, dynamic allocation is limited to initialization and to message construction.
  On CP, the premise is replacement with static allocation or a pool.
  std::string and std::vector in WireMessage are marked as replacement targets.
- Codec protobuf is treated as a boundary adapter.
  On CP, the generated code and the library are candidates for replacement by nanopb or a similar library.
- The primary Transport on a production vehicle is uP over SOME/IP (§3).
  Because the Transport Port exists, the Signal API and the Provider can swap Transport with no change to themselves.

## 10. Build and run

```sh
scripts/fetch-deps.sh          # zenoh-pico / raylib / Slint prebuilt versions fetched into .deps/
cmake -B build                 # Slint is expanded by FetchContent (signal-gui)
cmake --build build -j4
ctest --test-dir build         # unit and integration tests
scripts/run-demo.sh            # plant, Router, ECU, and hpc-app scenario launched together
```

See the README to start each process on its own.

`scripts/fetch-deps.sh` uses curl to fetch the prebuilt Slint (tar.gz) into `.deps/`.
`signal-gui/CMakeLists.txt` uses that file when the file is present.
CMake checks the SHA256.
If the file is absent, CMake fetches it from the URL, as before.
This exists because, in a clean-environment check, configure kept stopping in the middle of that fetch.
What the isolation found follows.

- The stopped cmake sent `CONNECT` to the proxy for the redirect target `release-assets.githubusercontent.com:443`, then kept waiting for a response.
  strace confirmed that. The tar.gz stayed at 0 bytes.
  `CONNECT` to `github.com` and to `codeload.github.com` does get a response, so the raylib fetch succeeds from cmake too.
- When `/usr/bin/curl` sends that same `CONNECT`, with the same bytes and the same credentials, `200` returns in about 0.2 seconds.
  Copy `/usr/bin/curl` to another path and run it, and there is no response, as with cmake.
  A raw socket from Python also gets no response.
  Repeating these in alternation did not change the result.
- The cause is that the egress proxy in this environment allows a connection to this host only from `/usr/bin/curl`.
  This is not a transient network drop.
  A timeout or a retry does not fix it.

## 11. Plant body model, GLB assets

The 3D body in vehicle-plant uses GLB assets generated with Forma.
Forma is a pure-Rust headless 3D modeling engine for AI agents, under GPL-3.0.
Forma is used only as a tool. The generated GLB is that tool's output.
If an asset is missing or cannot be loaded, drawing falls back to the previous raylib primitives.
Physics and behavior are the same either way.

- `assets/body.forma` builds `assets/body.glb`. The body is a sedan.
  It has a beveled lower body, a glass cabin, a roof, bumpers, and a grille.
  It also has headlights, tail lights, mirrors, and a shark fin.
  The wheel arches are cut out to match the real wheel positions.
- `assets/wheel.forma` builds `assets/wheel.glb`. The asset is 1 wheel, centered on its rotation center.
  The wheel is a tire, a rim, spokes, and a hub.
  The plant instances it as 4 wheels, spins them with speed, and yaws the front wheels by the steering angle.
- The dimensions match the plant's physical footprint.
  Overall length is 4.4 m. Overall width is 1.8 m.
  Wheel radius is 0.35 m. Wheelbase is ±1.35 m.
- In the GLB, forward is +X and up is +Y.
  In plant coordinates, forward is −Z.
  Drawing applies a +90° rotation about the Y axis to align them.
- For GLB drawing, wheel tread is ±0.78 m.
  The outer face of the tire, 0.25 m wide, is then flush with the side of the body, 1.8 m wide.
  If the tread stayed at the primitive-drawing value of ±0.85 m, the tire would stick out of the arch by 7.5 cm.
  Only the GLB tread is moved inward.
- The GLB model is drawn with simple lighting.
  A custom GLSL 330 shader supplies directional Lambert light plus ambient light.
  The raylib default shader is unlit, so a solid-color body goes flat and the wheel-arch cutouts cannot be distinguished.
  That is why the custom shader is used.
  If the shader cannot be compiled, drawing returns to the default shader and stays unlit.
- Lamps, indicators, doors, the trunk lid, wipers, and other parts that move with state are still drawn as primitives on top of the GLB.
  The closed trunk lid is set at a height that rests on the rear-deck top, y=0.90 m.

Commands that lock the camera and write a screenshot for checks.

```sh
# azimuth 0=directly behind / 90=right side / 180=front / 270=left side. Draw 30 frames, write a PNG, and exit
build/vehicle-plant/vehicle-plant --camera-azimuth 150 --camera-distance 9 \
    --camera-height 3.5 --screenshot docs/vehicle-glb-screenshot.png
```

![GLB body from the front right](vehicle-glb-screenshot.png)

![Left side, left rear, and overhead](vehicle-glb-views.png)

A clean-environment check on 2026-12-04 used Ubuntu 24.04, Xvfb, and llvmpipe.
The images above confirm that the body, the cabin, and the 4 wheels are drawn.
Those images also confirm that the headlight side, plant coordinate −Z, is the direction of travel.
The wheel arches and the real wheels are concentric in the same images.

Regenerate with these commands.

```sh
npx -y forma-3d eval --strict --scene --out assets/body.glb assets/body.forma
npx -y forma-3d eval --strict --scene --out assets/wheel.glb assets/wheel.forma
```

Asset search can be overridden with the `POC_ASSET_DIR` environment variable.
If it is unset, search uses a path relative to the executable and `assets/` in the current directory.

## 12. signal-gui vehicle visualization and view switching

The center of signal-gui makes the vehicle silhouette itself the state display
(`docs/signal-gui-vehicle-style.png`).
The silhouette can be seen from 4 views.
Switch them with the **TOP / SIDE / REAR / FRONT** buttons at the top center.
The view at startup is `--view top|side|rear|front`.
Every view is driven by the same Current values. Only the projection changes.
Speed, gear, EPB, throttle and brake, engine, fuel, and room temperature stay on screen in every view.

| View | State readable in that view | Parts that SetTarget on click |
|---|---|---|
| TOP (previous) | Headlights, low or high by beam length. Tail lamps and brake lamps. Front and rear indicators. Front-wheel steer angle. Front-seat left door. Trunk. Wipers. | Headlights, left and right indicators, the door, the trunk, and tail lamps. |
| SIDE (left side, forward to the left) | Front-seat left door open or closed, shown as an opening plus a door panel that looks shortened. Trunk lid opening. Headlights and the beam. Tail lamps and brake lamps. Left indicator at the front, the rear, and the fender. Wheel rotation proportional to vehicle speed. Body pitch from throttle and brake. EPB mark above the rear wheel. Ride height against the ground line. | Headlights, the left indicator, the door, the trunk, and tail lamps. |
| REAR (from directly behind) | Tail lamps. Brake lamps, including the high-mount lamp. Left and right indicators. Trunk lid opening, with the opening visible. Front-seat left door sticking out to the left. | Tail lamps, left and right indicators, the trunk, and the door. |
| FRONT (from the front. Vehicle left is screen right) | Headlights, with the beam glow changing size between low and high. Left and right indicators. Wiper motion. Front-wheel steer angle. When steered, the tread is visible and the width grows. Front-seat left door sticking out on the right of the screen. | Headlights, left and right indicators, the wipers (windshield), and the door. |

REAR and FRONT show L and R labels so left and right are not swapped.
SIDE pitch and wheel rotation are not Signals.
They are visual only. The GUI derives them from Current, which here is throttle, brake, gear, and vehicle speed.

![TOP](signal-gui-view-top.png)
![SIDE](signal-gui-view-side.png)
![REAR](signal-gui-view-rear.png)
![FRONT](signal-gui-view-front.png)

The 4 images above can be regenerated with `scripts/screenshot-gui-views.sh`.
The script starts the stack headless.
It builds a pose with `hpc-app --set <VSS path>=<value>`, then captures each view.
The pose is headlights low, tail lamps, left indicator, door open, trunk open, wipers Low, and steering 25°.

The typeface is fixed to Inter.
The files ship in `signal-gui/ui/fonts/`.
`app.slint` sets them with `default-font-family`.
`SLINT_EMBED_RESOURCES embed-files` embeds them in the executable.
Before the typeface was fixed, none was set, and drawing used the host default sans-serif.
On a host whose default typeface differs from the machine that took the 4 images above, `fc-match
sans-serif` returns Noto Sans.
The vehicle drawing is the same, but glyph width and position shift.
RMSE against the images in docs was about 0.12.
A comparison that changed only the default typeface gave Noto Sans 0.120, Liberation Sans 0.116, and Inter 0.020.
