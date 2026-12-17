# The simulation links against nothing: no raylib, no networking.
add_library(latency_sim STATIC sim.cpp sim.hpp)
target_include_directories(latency_sim PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(latency_sim PRIVATE latency_warnings)
