add_executable(hpc-app src/main.cpp)
target_link_libraries(hpc-app PRIVATE signal-api transport-uprotocol)
