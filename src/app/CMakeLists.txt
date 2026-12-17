add_executable(latency_app main.cpp)
target_link_libraries(latency_app PRIVATE latency_sim raylib latency_warnings)
