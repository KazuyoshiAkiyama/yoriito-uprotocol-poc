protobuf_generate_cpp(WIRE_PB_SRCS WIRE_PB_HDRS proto/wire.proto)
add_library(signal-codec src/codec_protobuf.cpp src/codec_msgpack.cpp src/codec_json.cpp ${WIRE_PB_SRCS})
target_include_directories(signal-codec PUBLIC include PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(signal-codec PUBLIC transport-port PRIVATE protobuf::libprotobuf msgpack-cxx)
# msgpack-cxx is header-only in the distro package; fall back to plain include.
if(NOT TARGET msgpack-cxx)
  target_include_directories(signal-codec PRIVATE /usr/include)
endif()

add_executable(codec-bench src/bench_main.cpp)
target_link_libraries(codec-bench PRIVATE signal-codec)
