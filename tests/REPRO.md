# Reproduction tests and observations for 3 known weaknesses

This note records the reproduction tests and the observations for 3 known weaknesses in the PoC. The known weaknesses are that the scenario is not idempotent, that RPCs on the powertrain route time out, and that zone-ecu can hang on shutdown. Attempt counts and failure counts for the 2 that happen intermittently are also in `tests/repro-results.json`. The values are the same.

All 3 reproduction tests are registered in ctest. Each test starts 1 plant, 4 routers, and 5 zone ECUs with `tests/stack.sh`. The tests judge only results a user can see. Those results are the scenario verdict lines, whether an RPC got a response, and whether the process exited.

## The scenario is not idempotent

`tests/rerun_same_stack.sh` runs the hpc-app scenario 2 times in a row on the same stack. The test requires the 2 runs to end ALL PASS. It also requires the verdict count to match across the 2 runs. The ctest name is `integration-demo-rerun-same-stack`.

Before the fix, the 2nd run of this test failed every time. The verdict was `throttle with EPB on rejected EPB_ENGAGED`. The scenario assumed the state just after the plant starts. That state is stopped, gear P, and EPB applied. The 1st run releases the EPB partway through and ends in that state. On the 2nd run, the reject verdict that assumes the EPB is applied did not hold.

The fix is `ParkVehicle` in `hpc-app/src/main.cpp`. The function uses only the Signal API. It returns the throttle to 0, applies the EPB, waits until the vehicle is stopped, then selects gear P. Each step is checked as delivered by the Current value. The scenario calls this function at the start and at the end.

The scenario no longer depends on vehicle state left by an earlier run. The EPB_ENGAGED verdict itself is unchanged.

## RPC timeouts on the powertrain route under high load

This known weakness was reproduced. The cause was found and fixed.

### Trial conditions

The program that sends many RPCs is `tests/rpc_stress.cpp`. It joins the stack as an hpc-app node and sends RPCs from several threads at once. Most of those RPCs pass through central-router and powertrain-router and are delivered to powertrain-ecu.

SetTarget in that load makes the Owner keep publishing Current on the same route. RPCs on the chassis route and the rear route are mixed in for comparison. Every RPC uses the Signal API default timeout of 3000 ms. If even 1 RPC has no response, that trial counts as a failure.

The reproduction campaign is `tests/repro_campaign.sh stress`. The script fixes the trial count and the conditions. 1 run finishes as 18 trials. The table shows the conditions and the trial counts.

| L1 | Condition | Trials |
|---|---|---|
| zenoh | 16 threads, 5000 RPCs each | 5 |
| zenoh | 64 threads, 2000 RPCs each | 3 |
| zenoh | 16 threads, 5000 RPCs each, with 4 processes that occupy the CPU running alongside | 3 |
| zenoh | 2 clients, each with 16 threads and 5000 RPCs each | 3 |
| tcp | 16 threads, 5000 RPCs each | 2 |
| mqtt | 16 threads, 5000 RPCs each | 2 |

After a failed trial, the stack is started again before the next trial. A route that has lost its link does not recover. Without the restart, 1 event would be counted once for each trial that remains.

### What was observed

On zenoh-pico before the fix (60306bc), 10 of 18 trials failed. After the fix, the same 18 trials all succeeded. These 2 campaigns ran on 2026-12-05 on a VM with 4 cores and took 26.8 minutes together. The table shows the result of each group.

| L1 | Condition | Trials | Failures before the fix | Failures after the fix |
|---|---|---|---|---|
| zenoh | 16 threads, 5000 RPCs each | 5 | 3 | 0 |
| zenoh | 64 threads, 2000 RPCs each | 3 | 3 | 0 |
| zenoh | 16 threads, 5000 RPCs each, 4 processes that occupy the CPU | 3 | 1 | 0 |
| zenoh | 2 clients | 3 | 3 | 0 |
| tcp | 16 threads, 5000 RPCs each | 2 | 0 | 0 |
| mqtt | 16 threads, 5000 RPCs each | 2 | 0 | 0 |

In every one of the 10 failed trials, RPCs on the powertrain route lost responses, from 39 to 95. In 2 of those trials, RPCs on the chassis route and the rear route also lost responses, from 1 to 4 each. In the other 8 trials, RPCs on these 2 routes all got a response. Failures were limited to the zenoh L1. They did not happen on tcp or mqtt.

### Cause and fix

The cause is the zenoh-pico peer-mode stream read. The function is `_z_unicast_peer_read` in `src/transport/unicast/read.c`. zenoh-pico puts a 2 byte length in front of each message on TCP. If a TCP read splits inside those 2 bytes, and the next read takes the rest of the message, the read state stays `_Z_FLOW_STATE_PENDING_SIZE`.

The next message's first byte is then read as the 2nd length byte. That link stops delivering messages in that direction. The more messages are in flight, the more often a read splits inside the length. The failure shows up off and on when RPCs bunch together.

The fix is `scripts/patches/zenoh-pico-stream-size-split.patch`. When the whole message has arrived, the patch sets the read state back to `_Z_FLOW_STATE_INACTIVE`. `scripts/fetch-deps.sh` applies the patch after it fetches zenoh-pico. The patch does not touch the default zenoh send mode or the Signal API.

The ctest `powertrain-rpc-stress` runs `tests/stress_powertrain_rpc.sh`. The test sends from 64 threads, 200 RPCs each, 2 times. It then checks that the powertrain route answers 1 RPC.

## zone-ecu shutdown hang

This known weakness did not reproduce. The shutdown code was left unchanged.

The reproduction test is `tests/shutdown_stack.sh`. It puts the stack into a fixed situation, sends SIGTERM to all 10 processes, and requires every process to exit within 10 seconds. Where gdb is available, it saves a backtrace of any process that remains. The ctest `zone-ecu-shutdown` runs 3 of these situations. They are while RPCs are in flight, after the plant has stopped, and after the routers were forced to exit.

The reproduction campaign is `tests/repro_campaign.sh shutdown`. 1 run finishes as 21 trials. The table shows the situations and the trial counts.

| Situation | Trials |
|---|---|
| A stack that has only been started and left to settle | 3 |
| After the scenario has run 1 time | 3 |
| While `rpc-stress` keeps sending RPCs | 3 |
| After the plant was sent SIGKILL 2 seconds earlier | 3 |
| After the 4 routers were sent SIGKILL 1 second earlier | 3 |
| 1.5 seconds after the ECUs start | 3 |
| `scripts/run-demo.sh --check` and its cleanup (limit 120 seconds) | 3 |

This campaign was run 1 time on 2026-12-05, on the build after the fix. In all 21 trials, every process exited within the time limit. The slowest process exited 0.8 seconds after SIGTERM. `scripts/run-demo.sh --check` returned in 18 to 21 seconds on all 3 runs. The campaign took 4.5 minutes.

The 1 past observation happened during cleanup of `scripts/run-demo.sh --check`. No backtrace from that time remains. The 7 situations above were chosen to cover that cleanup and the places where shutdown can enter a wait. The result that it did not reproduce is limited to these conditions and these trial counts.

## Run the campaigns again

The campaigns are not in ctest. 1 run takes about 13 minutes for stress and about 5 minutes for shutdown. To run them again, build first, then run the next commands in order. The demo uses fixed ports, so you cannot run both at the same time.

```sh
tests/repro_campaign.sh stress   /path/to/outdir
tests/repro_campaign.sh shutdown /path/to/outdir
```

To check the behavior before the fix, make another build of zenoh-pico with the patch removed. Point `BUILD_DIR` at that build.
