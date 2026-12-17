add_library(latency_methods STATIC naive.cpp naive.hpp)
target_link_libraries(latency_methods
    PUBLIC latency_net latency_sim
    PRIVATE latency_protocol latency_warnings)
