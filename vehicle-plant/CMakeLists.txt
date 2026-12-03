add_executable(vehicle-plant src/main.cpp)
target_link_libraries(vehicle-plant PRIVATE raylib plant-proto Threads::Threads)
target_compile_options(vehicle-plant PRIVATE -Wall -Wextra)
