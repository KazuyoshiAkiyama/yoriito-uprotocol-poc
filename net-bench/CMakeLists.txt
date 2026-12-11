add_executable(net-bench net_bench.cpp)
target_link_libraries(net-bench PRIVATE signal-api signal-codec transport-uprotocol Threads::Threads)
target_compile_options(net-bench PRIVATE -Wall -Wextra)
