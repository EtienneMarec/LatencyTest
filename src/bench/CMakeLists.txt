# A heavier game for the benchmarks only: the game itself never links it.
add_library(latency_crowd STATIC crowd.cpp crowd.hpp)
target_include_directories(latency_crowd PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(latency_crowd PUBLIC latency_sim PRIVATE latency_warnings)
