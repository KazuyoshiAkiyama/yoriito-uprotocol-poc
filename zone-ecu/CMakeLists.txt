add_library(zone-ecu-core src/provider.cpp)
target_include_directories(zone-ecu-core PUBLIC include)
target_link_libraries(zone-ecu-core PUBLIC transport-port pal)
target_compile_options(zone-ecu-core PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra)

add_executable(zone-ecu src/main.cpp)
target_link_libraries(zone-ecu PRIVATE zone-ecu-core transport-uprotocol)
