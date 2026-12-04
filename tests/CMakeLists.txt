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

# The same scenario with the L1 under uP-L2 swapped (see docs/l1-swap.md).
# integration-demo above is the zenoh run; these add plain TCP, MQTT 5 and a
# per-link mix. The MQTT ones need the mosquitto broker and libmosquitto.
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
