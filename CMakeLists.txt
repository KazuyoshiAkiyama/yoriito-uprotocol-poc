cmake_minimum_required(VERSION 3.28)
project(yoriito_uprotocol_poc CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(POC_BUILD_TESTS "Build tests" ON)
option(POC_BUILD_GUI "Build signal-gui (Slint)" ON)
option(POC_BUILD_PLANT "Build vehicle-plant (raylib)" ON)

# ---- third-party sources under .deps/ (see scripts/fetch-deps.sh) ----
if(EXISTS ${CMAKE_SOURCE_DIR}/.deps/zenoh-pico/CMakeLists.txt)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  # zenoh-pico defaults to a 4096-byte fragmented-message limit (sized for
  # microcontrollers); a larger uP-L2 message is silently dropped. Raise it
  # so the zenoh L1 carries the same message sizes as the other L1s.
  set(FRAG_MAX_SIZE 65536 CACHE STRING "" FORCE)
  add_subdirectory(.deps/zenoh-pico ${CMAKE_BINARY_DIR}/zenoh-pico-build EXCLUDE_FROM_ALL)
endif()
if(POC_BUILD_PLANT AND EXISTS ${CMAKE_SOURCE_DIR}/.deps/raylib/CMakeLists.txt)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_X11 ON CACHE BOOL "" FORCE)
  add_subdirectory(.deps/raylib ${CMAKE_BINARY_DIR}/raylib-build EXCLUDE_FROM_ALL)
endif()

find_package(Protobuf REQUIRED)
find_package(Threads REQUIRED)

add_subdirectory(signal-api)
add_subdirectory(transport-port)
add_subdirectory(signal-codec)
add_subdirectory(transport-l1)
add_subdirectory(transport-uprotocol)
add_subdirectory(pal)
add_subdirectory(zone-ecu)
add_subdirectory(router)
add_subdirectory(hpc-app)
add_subdirectory(net-bench)
if(POC_BUILD_PLANT)
  add_subdirectory(vehicle-plant)
endif()
if(POC_BUILD_GUI)
  add_subdirectory(signal-gui)
endif()

if(POC_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
