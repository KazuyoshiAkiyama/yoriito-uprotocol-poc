# net-bench: latency / throughput through the communication path. Like the
# applications it only uses the Signal API / Transport Port; the L1 is picked
# by the node configs and POC_L1.
add_executable(net-bench net_bench.cpp)
target_link_libraries(net-bench PRIVATE signal-api signal-codec transport-uprotocol Threads::Threads)
target_compile_options(net-bench PRIVATE -Wall -Wextra)
