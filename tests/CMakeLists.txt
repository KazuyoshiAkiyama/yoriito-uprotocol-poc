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
set_tests_properties(integration-demo PROPERTIES TIMEOUT 240)
