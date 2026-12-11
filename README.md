# Yoriito × uProtocol distributed in-vehicle Signal PoC

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue.svg)](LICENSE)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C.svg)](#build)

This C++ PoC is a working build of the architecture proposal.
The proposal keeps the Yoriito VSS and Signal API contract.
It replaces the central Data Broker, Kura, with a Signal Owner per Zone ECU and a Distributed Router Network.
The design is in [the design notes](docs/design.md).

## Structure

```
 signal-gui (Slint) ──┐                        ┌── vehicle-plant (raylib, physics)
 hpc-app (CLI) ───────┤  Signal API            │        ▲ device channel
                      ▼                        │        │ (PAL)
              Central Router ── Front Router ──┴─ front-ecu / chassis-ecu
                      ├────── Powertrain Router ── powertrain-ecu
                      └────── Rear Router ──────── rear-ecu
```

- Applications use only the Signal API. The calls are GetCurrent, SetTarget, GetTarget, SubscribeCurrent, and Unsubscribe.
- Communication is uProtocol. The uP-L2 layer is our own implementation. Under it, L1 has 3 implementations, zenoh-pico, raw TCP, and MQTT 5. You swap it per link with `POC_L1`. The default is zenoh. The same scenario is all PASS when L1 changes. See [docs/l1-swap.md](docs/l1-swap.md). SOME/IP and gRPC are not implemented. The same seam can take them.
- The Payload Codec Port defaults to Protocol Buffers. You can switch it to MessagePack or JSON. `codec-bench` compares size and conversion cost.
- Routers only deliver. The authoritative copy of each Signal value sits with that zone's Owner, the Signal Provider and the Local Signal Store.
- vehicle-plant stands in for the real sensors and actuators beyond the ECUs. It is a physics plant. An ECU updates Current only from the plant's measured reports. The 3D view follows the plant's physical state.
- signal-gui is the representative app on the Signal API client side. It is a Slint GUI. It is not tied to the plant.

There are 21 signals.
central has 3, front has 6, chassis has 5, powertrain has 4, and rear has 3.
Owner assignment crosses VSS branch with physical placement.
Remaining fuel is Rear because of the tank position, and similar signals follow that rule.
The list is in docs/design.md §4.1.

## Build

Dependencies are CMake 3.28+, a C++17 compiler, protobuf, msgpack, and nlohmann-json.
On Ubuntu, install `protobuf-compiler libprotobuf-dev libmsgpack-cxx-dev nlohmann-json3-dev`.
For graphics, install `libgl1-mesa-dev libglu1-mesa-dev libx11-dev libxrandr-dev libxinerama-dev
libxcursor-dev libxi-dev libxkbcommon-dev libfontconfig1-dev`.
To use the MQTT L1, install `libmosquitto-dev mosquitto`.
Fetch zenoh-pico and raylib as source and build them with the project.
The signal-gui CMake fetches Slint with FetchContent. That fetch uses the Rust toolchain.

```sh
scripts/fetch-deps.sh
cmake -B build
cmake --build build -j4
```

## Run

The bundled demo starts the plant, 4 routers, and 5 ECUs, then runs the hpc-app scenario.

```sh
scripts/run-demo.sh          # Demo
scripts/run-demo.sh --check  # Check mode (same as the ctest integration-demo)
POC_L1=tcp scripts/run-demo.sh --check    # Switch L1 to raw TCP (mqtt works the same way)
scripts/run-l1-matrix.sh     # Run zenoh, tcp, mqtt, and mixed in order and print a table
scripts/run-net-bench.sh     # Measure performance through the communication path (about 15 minutes)
```

Start each program from the repository root. Start order does not matter. Links reconnect on their own.

```sh
build/vehicle-plant/vehicle-plant --port 9600            # Physics plant (3D)
# Headless, physics only. --dump-state 3600
build/router/router --config configs/central-router.conf
build/router/router --config configs/front-router.conf
build/router/router --config configs/rear-router.conf
build/router/router --config configs/powertrain-router.conf
build/zone-ecu/zone-ecu --config configs/front-ecu.conf --zone front
build/zone-ecu/zone-ecu --config configs/chassis-ecu.conf --zone chassis
build/zone-ecu/zone-ecu --config configs/powertrain-ecu.conf --zone powertrain
build/zone-ecu/zone-ecu --config configs/rear-ecu.conf --zone rear
build/zone-ecu/zone-ecu --config configs/central-ecu.conf --zone central
build/hpc-app/hpc-app --config configs/hpc-app.conf      # CLI scenario
build/signal-gui/signal-gui --config configs/signal-gui.conf  # GUI
build/signal-gui/signal-gui --view side                  # View at startup (top|side|rear|front). UI buttons switch it too
build/signal-gui/signal-gui --dump-state 10              # Headless check of the GUI
build/hpc-app/hpc-app --set Vehicle.Body.Trunk.IsOpen=true   # Any SetTarget. More than one is allowed
```

## Tests

```sh
ctest --test-dir build --output-on-failure
```

- codec-roundtrip checks that the 3 codecs match on a round trip.
- provider-accept-reject checks accepted and rejected codes with FakePal and loopback. The codes include OUT_OF_RANGE, NOT_SETTABLE, EPB_ENGAGED, UNSAFE_STATE, and UNAVAILABLE when the plant is stopped, among other codes.
- codec-bench-runs checks that the bench runs to completion.
- integration-demo starts every process for real. It requires the hpc-app scenario to be all PASS, and Vehicle.Speed to become Unavailable after the plant stops.
- integration-demo-l1-tcp, -mqtt, and -mixed run the same checks with another L1. MQTT tests are registered only when mosquitto is present.

## Documentation

- [the design notes](docs/design.md). Layer structure, topology and the Owner table, the split of SetTarget into accepted and delivered, the closed loop between each ECU and the plant, failure domains, AUTOSAR CP porting notes, the plant GLB body, and GUI view switching.
- [docs/l1-swap.md](docs/l1-swap.md). How to swap L1 among zenoh-pico, TCP, and MQTT 5. The seam, the implementation, how to switch, and problems found during the work.
- [the performance notes](docs/performance.md). Performance measured through the communication path. Preconditions, measurement design, result tables by L1, and how to read them.
