add_library(signal-api-types src/types.cpp)
target_include_directories(signal-api-types PUBLIC include)
target_compile_options(signal-api-types PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra)

add_library(signal-api src/client.cpp)
target_include_directories(signal-api PUBLIC include)
target_link_libraries(signal-api PUBLIC transport-port)
target_compile_options(signal-api PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra)
