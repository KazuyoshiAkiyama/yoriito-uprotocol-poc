# uP-L2: addressing, RPC correlation, routing, publish fan-out. L1-agnostic:
# it talks to transport_port::ILink and asks transport-l1 for links by name.
add_library(transport-uprotocol src/config.cpp src/node_transport.cpp)
target_include_directories(transport-uprotocol PUBLIC include)
target_link_libraries(transport-uprotocol PUBLIC transport-port signal-codec PRIVATE transport-l1)
target_compile_options(transport-uprotocol PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra)
