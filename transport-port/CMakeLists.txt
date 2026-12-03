add_library(transport-port src/wire.cpp)
target_include_directories(transport-port PUBLIC include)
target_link_libraries(transport-port PUBLIC signal-api-types)
target_compile_options(transport-port PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra)
