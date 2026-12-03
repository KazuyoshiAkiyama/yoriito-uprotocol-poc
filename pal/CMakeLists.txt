protobuf_generate_cpp(PLANT_PB_SRCS PLANT_PB_HDRS proto/plant.proto)
add_library(plant-proto ${PLANT_PB_SRCS})
target_include_directories(plant-proto PUBLIC ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(plant-proto PUBLIC protobuf::libprotobuf)

add_library(pal src/plant_pal_client.cpp)
target_include_directories(pal PUBLIC include)
target_link_libraries(pal PUBLIC signal-api-types plant-proto PRIVATE Threads::Threads)
target_compile_options(pal PRIVATE -Wall -Wextra)
