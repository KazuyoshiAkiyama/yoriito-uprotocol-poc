add_executable(codec-test codec_test.cpp)
target_link_libraries(codec-test PRIVATE signal-codec)
add_test(NAME codec-roundtrip COMMAND codec-test)

add_executable(provider-test provider_test.cpp)
target_link_libraries(provider-test PRIVATE signal-api zone-ecu-core transport-port)
add_test(NAME provider-accept-reject COMMAND provider-test)

add_test(NAME codec-bench-runs COMMAND codec-bench)

add_test(NAME integration-demo
  COMMAND ${CMAKE_SOURCE_DIR}/scripts/run-demo.sh --check
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(integration-demo PROPERTIES TIMEOUT 240
  ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR}" RESOURCE_LOCK demo-ports)

# The same scenario with the L1 under uP-L2 swapped (docs/l1-swap.md): tcp always, mqtt and mixed when mosquitto is installed.
find_program(POC_MOSQUITTO mosquitto PATHS /usr/sbin /usr/local/sbin)
set(_l1_cases tcp)
if(POC_MOSQUITTO AND MOSQUITTO_FOUND)
  list(APPEND _l1_cases mqtt mixed)
endif()
foreach(l1 ${_l1_cases})
  add_test(NAME integration-demo-l1-${l1}
    COMMAND ${CMAKE_SOURCE_DIR}/scripts/run-l1-matrix.sh ${l1}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  set_tests_properties(integration-demo-l1-${l1} PROPERTIES TIMEOUT 240
    ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR}" RESOURCE_LOCK demo-ports)
endforeach()

# Repro tests for the three known weaknesses (observations: tests/REPRO.md). First, scenario idempotence: one stack, the scenario twice in a row.
add_test(NAME integration-demo-rerun-same-stack
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/rerun_same_stack.sh
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# Powertrain-route RPCs under concurrent RPC + publish load.
add_executable(rpc-stress rpc_stress.cpp)
target_link_libraries(rpc-stress PRIVATE signal-api transport-uprotocol Threads::Threads)
add_test(NAME powertrain-rpc-stress
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/stress_powertrain_rpc.sh
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# Shutdown: every process of a loaded stack exits on SIGTERM.
add_test(NAME zone-ecu-shutdown
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/shutdown_stack.sh
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

set_tests_properties(integration-demo-rerun-same-stack powertrain-rpc-stress zone-ecu-shutdown
  PROPERTIES TIMEOUT 120 ENVIRONMENT "BUILD_DIR=${CMAKE_BINARY_DIR}" RESOURCE_LOCK demo-ports)
